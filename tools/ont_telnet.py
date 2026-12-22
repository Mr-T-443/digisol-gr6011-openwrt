#!/usr/bin/env python3
"""Minimal telnet client for the DG-GR6011 stock CLI / linux shell.

Handles IAC option refusal, login, and command execution.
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
    def __init__(self, host="192.168.3.1", port=23, timeout=5.0):
        self.s = socket.create_connection((host, port), timeout=timeout)
        self.s.settimeout(0.2)
        self.buf = b""
        self.raw_log = bytearray()

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass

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
            if cmd in (DO, DONT, WILL, WONT):
                if i + 2 >= len(data):
                    break
                opt = data[i + 2]
                if cmd == DO:
                    out += bytes([IAC, WONT, opt])
                elif cmd == WILL:
                    out += bytes([IAC, DONT, opt])
                i += 3
            elif cmd == SB:
                j = data.find(bytes([IAC, SE]), i + 2)
                if j == -1:
                    break
                i = j + 2
            elif cmd == IAC:
                out.append(IAC)
                i += 2
            else:
                i += 2
        return bytes(out)

    def _pump(self, timeout=0.2):
        end = time.time() + timeout
        got = b""
        while time.time() < end:
            try:
                d = self.s.recv(4096)
            except socket.timeout:
                continue
            if not d:
                break
            self.raw_log += d
            clean = self._negotiate(d)
            if clean:
                self.s.sendall(clean)
                self.buf += clean
                got += clean
        return got

    def wait_for(self, patterns, timeout=6.0):
        if isinstance(patterns, (bytes, str)):
            patterns = [patterns]
        pats = [p.encode() if isinstance(p, str) else p for p in patterns]
        end = time.time() + timeout
        while time.time() < end:
            for p in pats:
                if p in self.buf:
                    idx = self.buf.find(p) + len(p)
                    out, self.buf = self.buf[:idx], self.buf[idx:]
                    return p, out
            self._pump(0.2)
        out, self.buf = self.buf, b""
        return None, out

    def drain(self, timeout=0.5):
        end = time.time() + timeout
        while time.time() < end:
            self._pump(0.15)
        out, self.buf = self.buf, b""
        return out

    def send(self, data):
        if isinstance(data, str):
            data = data.encode()
        self.s.sendall(data)

    def sendline(self, line):
        self.send(line + "\r\n")

    def login(self, user="admin", password="", timeout=6.0):
        p, out = self.wait_for([b"login: ", b"Login: "], timeout)
        if not p:
            return False, out + b"\n<no login prompt>"
        self.sendline(user)
        p, out2 = self.wait_for([b"Password: ", b"login: "], timeout)
        out += out2
        if p != b"Password: ":
            return False, out
        self.sendline(password)
        p, out3 = self.wait_for([b"> ", b"# ", b"$ ", b"Error!", b"login: ", b"CLI busy"], timeout)
        out += out3
        return p in (b"> ", b"# ", b"$ "), out

    def run_cli(self, cmd, timeout=6.0):
        self.sendline(cmd)
        return self.drain(timeout)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="192.168.3.1")
    ap.add_argument("--user", default="admin")
    ap.add_argument("--password", default=None, help="device login password (or set ONT_PASSWORD; prompted if omitted)")
    ap.add_argument("--shell", action="store_true", help="run enterlinuxshell first")
    ap.add_argument("cmd", nargs="*")
    args = ap.parse_args()
    if args.password is None:
        args.password = os.environ.get("ONT_PASSWORD") or getpass.getpass(f"Password for {args.user}@{args.host}: ")
    t = Telnet(args.host)
    try:
        ok, out = t.login(args.user, args.password)
        sys.stdout.buffer.write(out)
        print("\n[login ok=%s]" % ok)
        if not ok:
            return 1
        if args.shell:
            t.sendline("enterlinuxshell")
            time.sleep(0.5)
            out = t.drain(1.0)
            sys.stdout.buffer.write(out)
            p, out2 = t.wait_for([b"Password: ", b"# ", b"$ ", b"> "], 2.0)
            sys.stdout.buffer.write(out2)
            if p == b"Password: ":
                return 2
        for c in args.cmd:
            out = t.run_cli(c)
            sys.stdout.buffer.write(out)
        return 0
    finally:
        t.close()


if __name__ == "__main__":
    sys.exit(main())
