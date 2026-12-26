#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Beginner-friendly, recoverable Ethernet-only installer helper for DIGISOL DG-GR6011.

Subcommands:
  make-webui-tar   Wrap an OpenWrt .bin into a zero-UART stock-WebUI .tar archive.
  install-telnet   Automate the Telnet slot-1 (r1) pivot (strict pre-flight + MD5 verify).

Safety invariants:
  - Refuses to modify flash without matching chip-ID (0x96032000), MTD layout,
    MTD char devices, required tools, exact boot env, and free RAM checks.
  - Never writes to boot (mtd0), env/env2 (mtd1/2), config (mtd3), or opt3 (mtd7).
  - Writes mtd5 (r0) first, verifies full 6 MiB 0xff-padded MD5 readback, and only
    then writes mtd4 (k0); both partitions get up to 3 readback attempts. Never
    sets boot slot or reboots on mismatch or nv setenv failure.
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
MIN_AVAIL_KB = 10240
EXPECTED_CHIP_ID = "0x96032000"
REQUIRED_TOOLS = ("/bin/flash_erase", "/bin/nc", "/bin/md5sum", "/bin/nv")
REQUIRED_MTD_DEVS = ("/dev/mtd4", "/dev/mtd5")
EXPECTED_MTDS = (
    ("mtd4", "00280000", "k0"),
    ("mtd5", "00600000", "r0"),
    ("mtd6", "00600000", "r1"),
)


def _as_text(data) -> str:
    if isinstance(data, (bytes, bytearray)):
        return data.decode("utf-8", "replace")
    return str(data)


def _strip_cmd_echo(out: str, cmd: str) -> str:
    lines = _as_text(out).replace("\r\n", "\n").replace("\r", "\n").splitlines()
    kept = []
    skipped_echo = False
    for line in lines:
        s = line.strip()
        if not skipped_echo and (
            s == cmd or s.startswith(cmd + " ; echo") or s.startswith(cmd + ";")
        ):
            skipped_echo = True
            continue
        kept.append(line)
    return "\n".join(kept)


def _connect_shell(host: str, port: int, user: str, password: str, timeout: float):
    tn = collect.Telnet(host, port, timeout=timeout)
    tn.read_until([r"login:", r"Login:", r"name:"], timeout=timeout)
    tn.sendline(user)
    tn.read_until([r"assword:"], timeout=10)
    tn.sendline(password)
    resp = _as_text(tn.read_until([r">\s*$", r"#\s*$", r"Error!"], timeout=10))
    if "Error!" in resp or not re.search(r"[>#]\s*$", resp):
        tn.close()
        raise RuntimeError("Telnet login failed (check user/password and enable Telnet on LAN)")
    tn.sendline("enterlinuxshell")
    sh = _as_text(tn.read_until([r"#\s*$", r"\$\s*$"], timeout=10))
    if not re.search(r"[#$]\s*$", sh):
        tn.close()
        raise RuntimeError("enterlinuxshell did not yield a shell prompt")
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


def _transfer_and_verify(tn, local_ip: str, tcp_port: int, tmp_name: str,
                         data: bytes, want_file_md5: str) -> None:
    th, err = _serve_bytes(local_ip, tcp_port, data)
    time.sleep(0.15)
    collect.shell_run(tn, f"nc {local_ip} {tcp_port} > {tmp_name}", timeout=90)
    th.join(timeout=65)
    if th.is_alive():
        collect.shell_run(tn, f"rm -f {tmp_name}", timeout=10)
        raise RuntimeError(f"TCP transfer thread timed out for {tmp_name}")
    if err:
        collect.shell_run(tn, f"rm -f {tmp_name}", timeout=10)
        raise RuntimeError(f"TCP transfer failed for {tmp_name}: {err[0]}")
    got = _extract_md5(collect.shell_run(tn, f"md5sum {tmp_name}", timeout=30))
    if got != want_file_md5:
        collect.shell_run(tn, f"rm -f {tmp_name}", timeout=10)
        raise RuntimeError(f"transfer MD5 mismatch on {tmp_name}: got={got} want={want_file_md5}")
    print(f"transfer MD5 OK: {tmp_name} ({got})")


def _flash_part_telnet(tn, local_ip: str, tcp_port: int, tmp_name: str,
                       mtd_dev: str, data: bytes, want_file_md5: str,
                       want_readback_md5: str, dry_run: bool) -> None:
    if dry_run:
        print(f"[dry-run] would send {len(data)} B -> {tmp_name}, verify {want_file_md5}, flash {mtd_dev}")
        return
    _transfer_and_verify(tn, local_ip, tcp_port, tmp_name, data, want_file_md5)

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


def _check_chip_id(tn) -> None:
    cmd = f"dmesg | grep -i {EXPECTED_CHIP_ID}"
    raw = _strip_cmd_echo(collect.shell_run(tn, cmd), cmd)
    pat = rf"(?i)(?<![0-9a-f]){re.escape(EXPECTED_CHIP_ID)}(?![0-9a-f])"
    if not re.search(pat, raw):
        raise RuntimeError(f"expected RTL9603CVD chip ID {EXPECTED_CHIP_ID} not found in dmesg")


def _check_mtd_layout(tn) -> None:
    cmd = "cat /proc/mtd"
    mtd = _strip_cmd_echo(collect.shell_run(tn, cmd), cmd)
    for dev, sz, lbl in EXPECTED_MTDS:
        pat = rf'^{dev}:\s+{sz}\s+00001000\s+"{lbl}"'
        if not re.search(pat, mtd, re.M):
            raise RuntimeError(f"unexpected {dev} layout in /proc/mtd:\n{mtd}")


def _parse_env_value(output: str, key: str) -> str:
    prefix = f"{key}="
    for line in output.splitlines():
        s = line.strip()
        if s.startswith(prefix):
            return s[len(prefix):].strip()
    return ""


def _check_env_value(tn, key: str, want: str) -> None:
    cmd = f"nv getenv {key}"
    raw = _strip_cmd_echo(collect.shell_run(tn, cmd), cmd)
    got = _parse_env_value(raw, key)
    if got != want:
        raise RuntimeError(f"unexpected {key}: got={got!r} want={want!r}")


def _check_tools(tn) -> None:
    cmd = "ls " + " ".join(REQUIRED_TOOLS)
    raw = _strip_cmd_echo(collect.shell_run(tn, cmd), cmd)
    found = set()
    for line in raw.splitlines():
        s = line.strip()
        if not s or s.startswith("ls:") or "No such file" in s:
            continue
        found.update(s.split())
    for tool in REQUIRED_TOOLS:
        if tool not in found:
            raise RuntimeError(f"missing stock tool {tool}")


def _check_mtd_chardevs(tn) -> None:
    for dev in REQUIRED_MTD_DEVS:
        cmd = f"test -c {dev} && echo MTD_CHAR_OK"
        raw = _strip_cmd_echo(collect.shell_run(tn, cmd), cmd)
        if "MTD_CHAR_OK" not in {line.strip() for line in raw.splitlines()}:
            raise RuntimeError(f"missing MTD char device: {dev}")


def _parse_avail_ram_kb(meminfo: str) -> int:
    avail = None
    free = None
    for line in meminfo.splitlines():
        m = re.match(r"^(MemAvailable|MemFree):\s*(\d+)\s*kB\b", line.strip(), re.I)
        if not m:
            continue
        if m.group(1).lower() == "memavailable":
            avail = int(m.group(2))
        else:
            free = int(m.group(2))
    if avail is not None:
        return avail
    return -1 if free is None else free


def _check_ram(tn) -> None:
    cmd = "cat /proc/meminfo"
    raw = _strip_cmd_echo(collect.shell_run(tn, cmd), cmd)
    avail_kb = _parse_avail_ram_kb(raw)
    if avail_kb < 0:
        raise RuntimeError("unable to determine free RAM from /proc/meminfo")
    if avail_kb < MIN_AVAIL_KB:
        raise RuntimeError(f"insufficient free RAM: {avail_kb} KiB < {MIN_AVAIL_KB} KiB")


def _preflight(tn) -> str:
    _check_chip_id(tn)
    _check_mtd_layout(tn)
    _check_env_value(tn, "img0_kernel", "b4100000")
    _check_env_value(tn, "sw_valid1", "1")
    _check_tools(tn)
    _check_mtd_chardevs(tn)
    _check_ram(tn)
    cmd = "cat /proc/cmdline"
    return _strip_cmd_echo(collect.shell_run(tn, cmd), cmd)


def _set_boot_slot_and_reboot(tn, slot: int) -> None:
    cmd = (
        f"nv setenv sw_commit {slot} && nv setenv sw_active {slot} "
        "&& nv setenv sw_tryactive 2 && echo NV_SET_OK"
    )
    out = _strip_cmd_echo(collect.shell_run(tn, cmd), cmd)
    if "NV_SET_OK" not in {line.strip() for line in out.splitlines()}:
        raise RuntimeError(f"nv setenv failed for slot {slot}; aborting reboot")
    collect.shell_run(tn, "sync; reboot")


def _load_image_parts(image_path: pathlib.Path):
    raw = image_path.read_bytes()
    if len(raw) <= K0_SIZE or len(raw) > webui_tar.MAX_BIN_SIZE:
        raise ValueError(f"unexpected image size {len(raw)} B")
    k0 = raw[:K0_SIZE]
    r0 = raw[K0_SIZE:]
    r0_pad = r0 + b"\xff" * (R0_SIZE - len(r0))
    return (
        k0,
        r0,
        hashlib.md5(k0).hexdigest(),
        hashlib.md5(r0).hexdigest(),
        hashlib.md5(r0_pad).hexdigest(),
    )


def _handle_r0_pivot(tn, dry_run: bool) -> int:
    if dry_run:
        print(
            "[dry-run] Unit booted on slot 0 (r0); would set sw_commit=1, "
            "sw_active=1, sw_tryactive=2 and reboot into slot 1 (r1)."
        )
        return 0
    print("Unit booted on slot 0 (r0). Pivoting cleanly to slot 1 (r1)...")
    _set_boot_slot_and_reboot(tn, 1)
    print("Rebooting into slot 1 (r1). Re-run this command in ~45 s.")
    return 0


def cmd_install_telnet(args) -> int:
    k0, r0, k0_md5, r0_md5, pad_md5 = _load_image_parts(args.image)
    password = os.environ.get("ONT_PASSWORD") or getpass.getpass(f"Password for {args.user}@{args.host}: ")
    tn = _connect_shell(args.host, args.port, args.user, password, args.timeout)
    try:
        cmdline = _preflight(tn)
        if re.search(r"(?:^|\s)root=31:5(?:\s|$)", cmdline):
            return _handle_r0_pivot(tn, args.dry_run)
        if not re.search(r"(?:^|\s)root=31:6(?:\s|$)", cmdline):
            raise RuntimeError(f"unexpected root device in cmdline: {cmdline}")
        print("Confirmed slot 1 (r1); pre-flight passed.")
        _flash_part_telnet(tn, args.local_ip, args.tcp_port, "/tmp/part_r0.bin",
                           "/dev/mtd5", r0, r0_md5, pad_md5, args.dry_run)
        _flash_part_telnet(tn, args.local_ip, args.tcp_port + 1, "/tmp/part_k0.bin",
                           "/dev/mtd4", k0, k0_md5, k0_md5, args.dry_run)
        if not args.dry_run:
            _set_boot_slot_and_reboot(tn, 0)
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
