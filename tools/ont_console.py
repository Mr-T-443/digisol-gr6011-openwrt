#!/usr/bin/env python3
"""Tiny expect-style helper for the DG-GR6011 UART console (/dev/ttyUSB0).

Only used to drive the stock login prompt and run read-only commands.
"""
import argparse
import getpass
import os
import re
import sys
import time

import serial


class Console:
    def __init__(self, dev="/dev/ttyUSB0", baud=115200):
        self.s = serial.Serial(dev, baud, timeout=0.1)

    def close(self):
        self.s.close()

    def drain(self, seconds=0.25):
        end = time.time() + seconds
        out = b""
        while time.time() < end:
            d = self.s.read(65536)
            if d:
                out += d
        return out

    def wait(self, patterns, timeout=5.0):
        """Wait until any bytes in *patterns* show up; return (data, matched_or_None)."""
        end = time.time() + timeout
        out = b""
        while time.time() < end:
            d = self.s.read(65536)
            if d:
                out += d
                for p in patterns:
                    if p in out:
                        return out, p
        return out, None

    def sync_login(self, tries=10):
        """Get to a fresh `login: ` prompt."""
        buf = b""
        for _ in range(tries):
            self.s.write(b"\r\n")
            out, _ = self.wait([b"login: ", b"Password: "], 0.6)
            buf += out
            if out.rstrip().endswith(b"login:"):
                self.drain(0.1)
                return buf
            if b"Password:" in out:
                self.s.write(b"\x03")
                time.sleep(0.2)
                buf += self.drain(0.2)
        return buf

    def login(self, user, password):
        self.sync_login()
        self.s.write(user.encode() + b"\r\n")
        out, p = self.wait([b"Password: ", b"login: "], 3.0)
        if p != b"Password: ":
            return False, out
        self.s.write(password.encode() + b"\r\n")
        out2, p2 = self.wait([b"# ", b"$ ", b"login: ", b"> "], 5.0)
        ok = p2 in (b"# ", b"$ ", b"> ")
        return ok, out + out2

    def cmd(self, line, timeout=5.0, mark=b"__DONE__"):
        self.s.write(line.encode() + b"; echo " + mark.encode() + b"\r\n")
        end = time.time() + timeout
        out = b""
        while time.time() < end:
            d = self.s.read(65536)
            if d:
                out += d
                if mark.encode() in out:
                    break
        # also grab trailing prompt
        out += self.drain(0.2)
        return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", nargs="?", default="id")
    ap.add_argument("--user", default="admin")
    ap.add_argument("--password", default=None, help="device login password (or set ONT_PASSWORD; prompted if omitted)")
    ap.add_argument("--dev", default="/dev/ttyUSB0")
    args = ap.parse_args()
    if args.password is None:
        args.password = os.environ.get("ONT_PASSWORD") or getpass.getpass(f"Password for {args.user}: ")
    c = Console(args.dev)
    try:
        ok, out = c.login(args.user, args.password)
        print(f"login({args.user}): {'OK' if ok else 'FAIL'}", file=sys.stderr)
        if not ok:
            print(repr(out[-600:]), file=sys.stderr)
            return 1
        out = c.cmd(args.cmd)
        # strip echo of our own marker
        sys.stdout.buffer.write(out)
    finally:
        c.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
