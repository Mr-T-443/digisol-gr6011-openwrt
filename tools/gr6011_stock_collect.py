#!/usr/bin/env python3
"""Read-only stock-info collector for the DIGISOL DG-GR6011 (VSOL HG322G) ONU.

Connects to the stock firmware's telnet CLI, runs `enterlinuxshell`, then runs
a list of read-only commands and saves the transcript. Optionally dumps the
raw SPI NOR MTD partitions over a TCP connection from the ONU's busybox `nc`.

Usage:
    python gr6011_stock_collect.py info 192.168.3.1 --user admin --password "$ONT_PASSWORD"
    python gr6011_stock_collect.py dump 192.168.3.1 --user admin --password "$ONT_PASSWORD" --out dumps

Requires: Python 3.8+, stock ONU reachable on the LAN, telnet enabled
(Web UI: Security -> Login Privilege -> Telnet on LAN) and the admin login.
The script never writes to the device's flash.
"""
import argparse
import getpass
import os
import re
import socket
import sys
import time

IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240


class Telnet:
    """Minimal telnet client (handles IAC option negotiation, strips telnet bytes)."""

    def __init__(self, host, port, timeout=10):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(0.3)
        self.buf = b""

    def _negotiate(self, data):
        out = bytearray()
        i = 0
        while i < len(data):
            b = data[i]
            if b != IAC:
                out.append(b)
                i += 1
                continue
            if i + 1 >= len(data):
                break
            cmd = data[i + 1]
            if cmd == IAC:
                out.append(IAC)
                i += 2
            elif cmd in (DO, DONT, WILL, WONT):
                if i + 2 >= len(data):
                    break
                opt = data[i + 2]
                # Refuse every option except echo/suppress-go-ahead that servers expect
                if cmd == WILL and opt in (1, 3):  # ECHO, SGA
                    self.sock.sendall(bytes([IAC, DO, opt]))
                elif cmd == DO and opt in (1, 3):
                    self.sock.sendall(bytes([IAC, WILL, opt]))
                elif cmd == WILL:
                    self.sock.sendall(bytes([IAC, DONT, opt]))
                elif cmd == DO:
                    self.sock.sendall(bytes([IAC, WONT, opt]))
                i += 3
            elif cmd == SB:
                j = data.find(bytes([IAC, SE]), i + 2)
                i = len(data) if j < 0 else j + 2
            else:
                i += 2
        return bytes(out)

    def read_until(self, patterns, timeout=20.0, quiet=False):
        """Read until any regex in patterns matches accumulated text, or timeout."""
        if isinstance(patterns, (str, bytes)):
            patterns = [patterns]
        pats = [re.compile(p) for p in patterns]
        text = self.buf.decode("utf-8", "replace")
        deadline = time.time() + timeout
        while True:
            for p in pats:
                if p.search(text):
                    return text
            if time.time() > deadline:
                return text
            try:
                chunk = self.sock.recv(65536)
                if not chunk:
                    time.sleep(0.05)
                    continue
                text += self._negotiate(chunk).decode("utf-8", "replace")
            except socket.timeout:
                continue

    def sendline(self, line):
        self.sock.sendall(line.encode() + b"\r\n")

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def shell_run(tn, cmd, timeout=25.0):
    """Run one command in the BusyBox shell and return its output (without marker)."""
    marker = "__GR6011_DONE_%d__" % int(time.time() * 1000 % 1000000)
    tn.buf = b""
    full = "%s ; echo ; echo %s" % (cmd, marker)
    tn.sendline(full)
    out = tn.read_until([marker + r"\s*"], timeout=timeout)
    out = out.replace(marker, "")
    out = out.replace("\r\n", "\n").replace("\r", "")
    return out.strip("\n")


# Read-only commands run on the stock ONU (busybox ash compatible).
INFO_COMMANDS = [
    ("identity", "cat /etc/version /etc/custname 2>/dev/null; uname -a; cat /proc/version"),
    ("cpuinfo", "cat /proc/cpuinfo"),
    ("cmdline", "cat /proc/cmdline"),
    ("mtd", "cat /proc/mtd; echo; ls -la /dev/mtd* /dev/mtdblock* 2>/dev/null"),
    ("mtd_sysfs", "for d in /sys/class/mtd/mtd*; do echo \"$d: $(cat $d/name 2>/dev/null) size=$(cat $d/size 2>/dev/null) erasesize=$(cat $d/erasesize 2>/dev/null) offset=$(cat $d/offset 2>/dev/null)\"; done"),
    ("dmesg", "dmesg"),
    ("meminfo", "cat /proc/meminfo | head -5; free"),
    ("partitions", "cat /proc/partitions"),
    ("nv_getenv", "nv getenv; echo rc=$?"),
    ("nv_help", "nv 2>&1 | head -40"),
    ("flash_help", "flash 2>&1 | head -40"),
    ("mib_pon", "for k in PON_MODE PON_SPEED GPON_SN PON_VENDOR_ID GPON_PLOAM_PWD LOID LOID_PWD GPON_ONU_MODEL GPON_ONU_SW_VER GPON_ONU_HW_VER PON_MAC_ADDR WAN_MODE LAN_IP LAN_NETMASK DHCP_SERVER; do echo \"$k=$(mib get $k 2>&1)\"; done"),
    ("mib_list", "mib 2>&1 | head -30"),
    ("fiber_proc", "ls -la /proc/ca_rtk /proc/fiber* /proc/exception /proc/luna_watchdog 2>/dev/null; echo '--- fiber_mode'; cat /proc/fiber_mode 2>/dev/null; echo '--- ponmisc'; cat /proc/ca_rtk/ponmisc 2>/dev/null"),
    ("proc_misc", "ls /proc | tr '\\n' ' '"),
    ("config_files", "ls -la /var/config /var/config_static /config 2>/dev/null"),
    ("scfg", "cat /var/config/scfg.txt 2>/dev/null | head -80; echo '--- default'; cat /config/default_scfg.txt 2>/dev/null | head -80"),
    ("rtkbosa_files", "ls -la /var/config/*bosa* /var/config/*.data /var/config_static/* 2>/dev/null; for f in /var/config/rtkbosa*_checksum /var/config_static/rtkbosa*_checksum; do echo \"== $f\"; cat $f 2>/dev/null; echo; done; md5sum /var/config/rtkbosa* /var/config_static/rtkbosa* /var/config/*.data 2>/dev/null"),
    ("scripts_list", "ls -la /etc/scripts /etc/init.d /etc/modules-load.d 2>/dev/null"),
    ("leds_sysfs", "ls -la /sys/class/leds 2>/dev/null; for l in /sys/class/leds/*; do echo \"== $l trigger=$(cat $l/trigger 2>/dev/null) brightness=$(cat $l/brightness 2>/dev/null)\"; done"),
    ("gpio_sysfs", "ls /sys/class/gpio 2>/dev/null; cat /sys/kernel/debug/gpio 2>/dev/null | head -60"),
    ("led_scripts", "for f in /etc/scripts/mpctl_led_label_trigger.sh /etc/scripts/board_init.sh /etc/scripts/fw_loaded.sh /etc/scripts/lan_recovery.sh /etc/scripts/mib_led*.sh /etc/board_init.sh /etc/fw_loaded.sh; do [ -f \"$f\" ] && { echo \"===== $f\"; cat \"$f\"; }; done; ls /*.sh /*/*.sh 2>/dev/null | head -40"),
    ("mib_led_cfg", "grep -riE 'LED_|GPIO|gpio' /var/config/*.xml /etc/*.xml 2>/dev/null | head -80"),
    ("ifconfig", "ifconfig -a; echo '--- route'; route -n; echo '--- ip link'; ip link 2>/dev/null"),
    ("switch_diag", "diag 2>&1 | head -20; echo '--- sw'; diag sw 2>&1 | head -40"),
    ("net_ports", "ls /sys/class/net; for n in /sys/class/net/*; do echo \"== $n $(cat $n/address 2>/dev/null)\"; done"),
    ("mdio_phys", "ethctl 2>&1 | head -20"),
    ("modules", "lsmod; cat /proc/modules"),
    ("kallsyms", "ls -la /proc/kallsyms /proc/config.gz 2>/dev/null; head -5 /proc/kallsyms 2>/dev/null"),
    ("fonts_misc", "ls -la /proc/bootinfo /proc/rtk* /proc/switch* /proc/pon* 2>/dev/null; cat /proc/version"),
    ("fwu_env", "cat /proc/mtd; echo; ls -la /var/config | head -40"),
    ("i2c_debug", "ls -la /sys/bus/i2c/devices 2>/dev/null; ls /sys/bus/i2c/devices/*/name 2>/dev/null | while read f; do echo \"$f: $(cat $f)\"; done"),
    ("omci_scripts", "for f in /etc/runomci.sh /etc/runsdk.sh /etc/insdrv.sh /etc/scripts/*europa* /etc/scripts/PON_serdes_disable.sh /etc/scripts/rtkbosa.sh; do [ -f \"$f\" ] && { echo \"===== $f\"; cat \"$f\"; }; done"),
]


def cmd_info(args):
    tn = Telnet(args.host, args.port)
    login = tn.read_until([rb"login:", rb"Login:", rb"name:", rb"#", rb">"], timeout=args.timeout)
    sys.stdout.write(login)
    tn.sendline(args.user)
    pw = tn.read_until([rb"Password:", rb"password:"], timeout=10)
    tn.sendline(args.password)
    prompt = tn.read_until([rb">\s*$", rb"#\s*$", rb"Login incorrect"], timeout=10)
    sys.stdout.write(prompt)
    if b"incorrect" in prompt.lower() or not re.search(rb"[>#]\s*$", prompt):
        print("Login to CLI failed (check --user/--password)", file=sys.stderr)
        return 1
    tn.sendline("enterlinuxshell")
    sh = tn.read_until([rb"#\s*$", rb"\$\s*$"], timeout=10)
    sys.stdout.write(sh)
    if not re.search(rb"[#$]\s*$", sh):
        print("enterlinuxshell did not yield a shell prompt; continuing anyway", file=sys.stderr)
    out_path = args.out or "stock-info.txt"
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        for name, cmd in INFO_COMMANDS:
            sys.stdout.write("[%s] ... " % name)
            sys.stdout.flush()
            res = shell_run(tn, cmd, timeout=args.cmd_timeout)
            f.write("\n============================ %s ============================\n" % name)
            f.write("$ %s\n%s\n" % (cmd, res))
            f.flush()
            sys.stdout.write("ok (%d lines)\n" % (res.count("\n") + 1))
    tn.sendline("exit")
    tn.close()
    print("saved:", out_path)
    return 0


def cmd_dump(args):
    """Dump raw MTD partitions from the ONU to the local machine via TCP."""
    os.makedirs(args.out, exist_ok=True)
    # Ask the ONU for local IP used to reach us is provided by user (--local-ip)
    tn = Telnet(args.host, args.port)
    tn.read_until([rb"login:", rb"Login:", rb"name:"], timeout=args.timeout)
    tn.sendline(args.user)
    tn.read_until([rb"assword:"], timeout=10)
    tn.sendline(args.password)
    tn.read_until([rb">\s*$", rb"#\s*$"], timeout=10)
    tn.sendline("enterlinuxshell")
    tn.read_until([rb"[#$]\s*$"], timeout=10)
    mtd_out = shell_run(tn, "cat /proc/mtd")
    print(mtd_out)
    sizes = {}
    for line in mtd_out.splitlines():
        m = re.match(r"^(mtd\d+):\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+\"([^\"]+)\"", line)
        if m:
            sizes[m.group(1)] = (int(m.group(2), 16), m.group(4))
    # For A/B layout, mtd6 duplicates mtd5 size; dump all by size
    for mtd, (size, label) in sizes.items():
        if args.only and mtd not in args.only and label not in args.only:
            continue
        local = os.path.join(args.out, "%s-%s.bin" % (mtd, label.replace(" ", "_")))
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("0.0.0.0", args.port_dump))
        srv.listen(1)
        srv.settimeout(30)
        tn.buf = b""
        tn.sendline("nc %s %d < /dev/%s; echo __NC_DONE__" % (args.local_ip, args.port_dump, mtd))
        conn, addr = srv.accept()
        conn.settimeout(30)
        got = 0
        with open(local, "wb") as f:
            while True:
                try:
                    data = conn.recv(65536)
                except socket.timeout:
                    break
                if not data:
                    break
                f.write(data)
                got += len(data)
        conn.close()
        srv.close()
        tn.read_until([r"__NC_DONE__"], timeout=30)
        print("%s %-10s -> %s (%d / %d bytes)" % (mtd, label, local, got, size))
    tn.sendline("exit")
    tn.close()
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=["info", "dump"])
    ap.add_argument("host", nargs="?", default="192.168.3.1")
    ap.add_argument("--port", type=int, default=23)
    ap.add_argument("--user", default="admin")
    ap.add_argument("--password", default=None, help="device login password (or set ONT_PASSWORD; prompted if omitted)")
    ap.add_argument("--out", default=None, help="output file (info) or directory (dump)")
    ap.add_argument("--timeout", type=float, default=15.0)
    ap.add_argument("--cmd-timeout", type=float, default=30.0)
    ap.add_argument("--local-ip", default=None, help="host IP reachable from the ONU (for dump)")
    ap.add_argument("--port-dump", type=int, default=45678)
    ap.add_argument("--only", action="append", help="only dump these mtd names/labels")
    args = ap.parse_args()
    if args.password is None:
        args.password = os.environ.get("ONT_PASSWORD") or getpass.getpass(f"Password for {args.user}@{args.host}: ")
    if args.mode == "info":
        return cmd_info(args)
    if not args.local_ip:
        ap.error("dump requires --local-ip (e.g. 192.168.3.100)")
    return cmd_dump(args)


if __name__ == "__main__":
    sys.exit(main())

