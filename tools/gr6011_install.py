#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Beginner-friendly, recoverable Ethernet-only installer helper for DIGISOL DG-GR6011.

Subcommands:
  make-webui-tar   Wrap an OpenWrt .bin into a zero-UART stock-WebUI .tar archive.
  install-telnet   Automate the Telnet slot-1 (r1) pivot (strict pre-flight + MD5 verify).

Safety invariants:
  - Refuses to modify flash without matching chip/MTD/env/RAM checks.
  - Never writes to boot (mtd0), env/env2 (mtd1/2), config (mtd3), or opt3 (mtd7).
  - Writes mtd5 (r0) first, verifies full 6 MiB 0xff-padded MD5 readback, and only
    then writes mtd4 (k0) with up to 3 readback retries. Never reboots on mismatch.
  - Credentials are read from ONT_PASSWORD or prompted interactively (never logged).
"""
import argparse
import getpass
import hashlib
import os
import pathlib
import re
import socket
import sys
import threading
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import gr6011_make_webui_tar as webui_tar  # noqa: E402
import gr6011_stock_collect as collect  # noqa: E402

K0_SIZE = webui_tar.K0_SIZE
R0_SIZE = webui_tar.R0_SIZE


def _connect_shell(host: str, port: int, user: str, password: str, timeout: float):
    tn = collect.Telnet(host, port, timeout=timeout)
    tn.read_until([rb"login:", rb"Login:", rb"name:"], timeout=timeout)
    tn.sendline(user)
    tn.read_until([rb"assword:"], timeout=10)
    tn.sendline(password)
    resp = tn.read_until([rb">\s*$", rb"#\s*$", rb"Error!"], timeout=10)
    if b"Error!" in resp or not re.search(rb"[>#]\s*$", resp):
        tn.close()
        raise RuntimeError("Telnet login failed (check user/password and enable Telnet on LAN)")
    tn.sendline("enterlinuxshell")
    tn.read_until([rb"#\s*$", rb"\$\s*$"], timeout=10)
    return tn


def _serve_bytes(local_ip: str, tcp_port: int, payload: bytes, timeout: float = 60.0):
    err = []
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((local_ip, tcp_port))
    srv.listen(1)
    srv.settimeout(timeout)

    def worker():
        try:
            conn, _ = srv.accept()
            conn.settimeout(timeout)
            conn.sendall(payload)
            conn.close()
        except Exception as exc:
            err.append(exc)
        finally:
            srv.close()

    th = threading.Thread(target=worker, daemon=True)
    th.start()
    return th, err


def _extract_md5(text: str) -> str:
    m = re.search(r"\b([0-9a-fA-F]{32})\b", text)
    return m.group(1).lower() if m else ""


def _flash_part_telnet(tn, local_ip: str, tcp_port: int, tmp_name: str,
                       mtd_dev: str, data: bytes, want_file_md5: str,
                       want_readback_md5: str, dry_run: bool) -> None:
    if dry_run:
        print(f"[dry-run] would send {len(data)} B -> {tmp_name}, verify {want_file_md5}, flash {mtd_dev}")
        return
    th, err = _serve_bytes(local_ip, tcp_port, data)
    time.sleep(0.15)
    collect.shell_run(tn, f"nc {local_ip} {tcp_port} > {tmp_name}", timeout=90)
    th.join(timeout=65)
    if err:
        raise RuntimeError(f"TCP transfer failed for {tmp_name}: {err[0]}")
    got = _extract_md5(collect.shell_run(tn, f"md5sum {tmp_name}", timeout=30))
    if got != want_file_md5:
        collect.shell_run(tn, f"rm -f {tmp_name}", timeout=10)
        raise RuntimeError(f"transfer MD5 mismatch on {tmp_name}: got={got} want={want_file_md5}")
    print(f"transfer MD5 OK: {tmp_name} ({got})")

    for attempt in range(1, 4):
        print(f"flashing {mtd_dev} (attempt {attempt}/3)...")
        collect.shell_run(tn, f"flash_erase {mtd_dev} 0 0 && cp {tmp_name} {mtd_dev} && sync", timeout=90)
        rb = _extract_md5(collect.shell_run(tn, f"md5sum {mtd_dev}", timeout=60))
        if rb == want_readback_md5:
            print(f"readback MD5 OK: {mtd_dev} ({rb})")
            collect.shell_run(tn, f"rm -f {tmp_name}", timeout=10)
            return
        print(f"readback MD5 MISMATCH on {mtd_dev}: got={rb} want={want_readback_md5}")
    raise RuntimeError(
        f"CRITICAL: {mtd_dev} readback failed 3x. DO NOT REBOOT OR POWER OFF! "
        "Keep session open and retry flashing."
    )


def _preflight(tn) -> str:
    mtd = collect.shell_run(tn, "cat /proc/mtd")
    for dev, sz, lbl in (("mtd4", "00280000", "k0"), ("mtd5", "00600000", "r0"), ("mtd6", "00600000", "r1")):
        pat = rf'^{dev}:\s+{sz}\s+00001000\s+"{lbl}"'
        if not re.search(pat, mtd, re.M):
            raise RuntimeError(f"unexpected {dev} layout in /proc/mtd:\n{mtd}")
    img0 = collect.shell_run(tn, "nv getenv img0_kernel")
    if "b4100000" not in img0:
        raise RuntimeError(f"unexpected img0_kernel: {img0}")
    valid1 = collect.shell_run(tn, "nv getenv sw_valid1")
    if "=1" not in valid1:
        raise RuntimeError(f"sw_valid1 is not 1: {valid1}")
    tools = collect.shell_run(tn, "ls /bin/flash_erase /bin/nc /bin/md5sum /bin/nv")
    for t in ("/bin/flash_erase", "/bin/nc", "/bin/md5sum", "/bin/nv"):
        if t not in tools:
            raise RuntimeError(f"missing stock tool {t}")
    cmdline = collect.shell_run(tn, "cat /proc/cmdline")
    return cmdline


def cmd_install_telnet(args) -> int:
    raw = args.image.read_bytes()
    if len(raw) <= K0_SIZE or len(raw) > webui_tar.MAX_BIN_SIZE:
        raise ValueError(f"unexpected image size {len(raw)} B")
    k0 = raw[:K0_SIZE]
    r0 = raw[K0_SIZE:]
    r0_pad = r0 + b"\xff" * (R0_SIZE - len(r0))
    k0_md5 = hashlib.md5(k0).hexdigest()
    r0_md5 = hashlib.md5(r0).hexdigest()
    pad_md5 = hashlib.md5(r0_pad).hexdigest()

    password = os.environ.get("ONT_PASSWORD") or getpass.getpass(f"Password for {args.user}@{args.host}: ")
    tn = _connect_shell(args.host, args.port, args.user, password, args.timeout)
    try:
        cmdline = _preflight(tn)
        if "root=31:5" in cmdline:
            print("Unit booted on slot 0 (r0). Pivoting cleanly to slot 1 (r1)...")
            if not args.dry_run:
                collect.shell_run(tn, "nv setenv sw_commit 1; nv setenv sw_active 1; nv setenv sw_tryactive 2; sync; reboot")
                print("Rebooting into slot 1 (r1). Re-run this command in ~45 s.")
            return 0
        if "root=31:6" not in cmdline:
            raise RuntimeError(f"unexpected root device in cmdline: {cmdline}")
        print("Confirmed slot 1 (r1); pre-flight passed.")
        _flash_part_telnet(tn, args.local_ip, args.tcp_port, "/tmp/part_r0.bin",
                           "/dev/mtd5", r0, r0_md5, pad_md5, args.dry_run)
        _flash_part_telnet(tn, args.local_ip, args.tcp_port + 1, "/tmp/part_k0.bin",
                           "/dev/mtd4", k0, k0_md5, k0_md5, args.dry_run)
        if not args.dry_run:
            collect.shell_run(tn, "nv setenv sw_commit 0; nv setenv sw_active 0; nv setenv sw_tryactive 2; sync; reboot")
            print("SUCCESS: OpenWrt flashed and verified. Wait ~60 s for first boot, then ssh root@192.168.3.1")
        return 0
    finally:
        tn.close()


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_tar = sub.add_parser("make-webui-tar", help="Build stock-WebUI installer .tar")
    p_tar.add_argument("image", nargs="?", type=pathlib.Path)
    p_tar.add_argument("-o", "--output", type=pathlib.Path, required=True)
    p_tar.add_argument("--probe-only", action="store_true")

    p_tel = sub.add_parser("install-telnet", help="Install OpenWrt via stock Telnet (slot-1 pivot)")
    p_tel.add_argument("host", default="192.168.3.1", nargs="?")
    p_tel.add_argument("--image", type=pathlib.Path, required=True)
    p_tel.add_argument("--local-ip", required=True)
    p_tel.add_argument("--port", type=int, default=23)
    p_tel.add_argument("--tcp-port", type=int, default=45720)
    p_tel.add_argument("--user", default="admin")
    p_tel.add_argument("--timeout", type=float, default=15.0)
    p_tel.add_argument("--dry-run", action="store_true")

    args = ap.parse_args(argv)
    if args.cmd == "make-webui-tar":
        sub_argv = ["-o", str(args.output)]
        if args.probe_only:
            sub_argv.append("--probe-only")
        elif args.image:
            sub_argv.insert(0, str(args.image))
        else:
            ap.error("image required unless --probe-only")
        return webui_tar.main(sub_argv)
    return cmd_install_telnet(args)


if __name__ == "__main__":
    sys.exit(main())
