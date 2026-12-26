#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host mock unit tests for gr6011_install.py (cmd_install_telnet CLI).

Audited edge cases not asserted as passing contracts (documented in
docs/MEDIA-CONVERTER-GUIDE.md so future fixes do not break these tests):
  - _preflight() omits a free-RAM / /dev/mtd char-device / chip-ID check.
  - _preflight() checks `"=1" not in valid1` and `"b4100000" not in img0`
    by substring rather than exact value equality.
  - _preflight() runs `ls /bin/...` without filtering the echoed command
    line, so over a real echoing Telnet PTY missing tools can false-pass.
  - _flash_part_telnet() does not delete /tmp/part_*.bin when the TCP worker
    reports an error in `err`.
"""
import argparse
import contextlib
import hashlib
import io
import os
import pathlib
import shutil
import socket
import sys
import tempfile
import unittest
from unittest import mock

REPO = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO / "tools"))
import gr6011_install as inst  # noqa: E402
import gr6011_make_webui_tar as webui_tar  # noqa: E402

STD_MTD = (
    'dev:    size   erasesize  name\n'
    'mtd0: 00080000 00001000 "boot"\n'
    'mtd1: 00040000 00001000 "env"\n'
    'mtd2: 00040000 00001000 "env2"\n'
    'mtd3: 00080000 00001000 "config"\n'
    'mtd4: 00280000 00001000 "k0"\n'
    'mtd5: 00600000 00001000 "r0"\n'
    'mtd6: 00600000 00001000 "r1"\n'
    'mtd7: 00080000 00001000 "opt3"\n'
)

STD_TOOLS = "/bin/flash_erase\n/bin/md5sum\n/bin/nc\n/bin/nv"
FAKE_HOST = "192.0.2.1"
FAKE_LOCAL = "192.0.2.2"
FAKE_PW = "synthetic-test-password"


class FakeTelnet:
    """Minimal mock of gr6011_stock_collect.Telnet."""

    def __init__(self, host, port, timeout=10, login_resp=b"admin> "):
        self.host = host
        self.port = port
        self.timeout = timeout
        self.login_resp = login_resp
        self.sent = []
        self.closed = False
        self._reads = [b"login: ", b"Password: ", login_resp, b"# "]
        self._read_idx = 0

    def read_until(self, patterns, timeout=20.0, quiet=False):
        if self._read_idx < len(self._reads):
            data = self._reads[self._read_idx]
            self._read_idx += 1
            return data
        return b""

    def sendline(self, line):
        self.sent.append(line)

    def close(self):
        self.closed = True


class FakeThread:
    def __init__(self):
        self.joined = False

    def join(self, timeout=None):
        self.joined = True


def make_image_data(size: int) -> bytes:
    """Create deterministic synthetic image bytes of exact length."""
    seed = hashlib.sha256(b"gr6011-unit-test-image").digest()
    repeats = (size + len(seed) - 1) // len(seed)
    return (seed * repeats)[:size]


def image_hashes(raw: bytes):
    k0 = raw[:inst.K0_SIZE]
    r0 = raw[inst.K0_SIZE:]
    r0_pad = r0 + b"\xff" * (inst.R0_SIZE - len(r0))
    return (
        hashlib.md5(k0).hexdigest(),
        hashlib.md5(r0).hexdigest(),
        hashlib.md5(r0_pad).hexdigest(),
    )


class InstallTelnetCliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp(prefix="gr6011_cli_"))
        self.img_path = self.tmp / "openwrt-test.bin"
        self.raw = make_image_data(inst.K0_SIZE + 123456)
        self.img_path.write_bytes(self.raw)
        self.k0_md5, self.r0_md5, self.pad_md5 = image_hashes(self.raw)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def _make_args(self, *, dry_run: bool = False, tcp_port: int = 45720,
                   image: pathlib.Path = None):
        return argparse.Namespace(
            host=FAKE_HOST,
            port=23,
            user="admin",
            timeout=5.0,
            image=image or self.img_path,
            local_ip=FAKE_LOCAL,
            tcp_port=tcp_port,
            dry_run=dry_run,
        )

    def _run_install(self, *, cmdline="console=ttyS0,115200 root=31:6",
                     mtd=STD_MTD, img0="img0_kernel=b4100000",
                     valid1="sw_valid1=1", tools=STD_TOOLS,
                     md5_responses=None, tcp_errors=None,
                     dry_run=False, image=None, tcp_port=45720,
                     capture_stdout=True):
        """Run cmd_install_telnet with mocked Telnet, shell_run, and TCP server."""
        tn = FakeTelnet(FAKE_HOST, 23, timeout=5.0)
        cmds = []
        served = []
        md5_map = dict(md5_responses or {})
        tcp_err_map = dict(tcp_errors or {})

        def fake_shell(sock, cmd, timeout=25.0):
            cmds.append(cmd)
            if cmd == "cat /proc/mtd":
                return mtd
            if cmd == "nv getenv img0_kernel":
                return img0
            if cmd == "nv getenv sw_valid1":
                return valid1
            if cmd == "ls /bin/flash_erase /bin/nc /bin/md5sum /bin/nv":
                return tools
            if cmd == "cat /proc/cmdline":
                return cmdline
            if cmd.startswith("md5sum "):
                target = cmd.split()[1]
                val = md5_map.get(target)
                if isinstance(val, list):
                    md5 = val.pop(0) if val else ""
                elif val is not None:
                    md5 = val
                elif target == "/tmp/part_r0.bin":
                    md5 = self.r0_md5
                elif target == "/dev/mtd5":
                    md5 = self.pad_md5
                elif target == "/tmp/part_k0.bin":
                    md5 = self.k0_md5
                elif target == "/dev/mtd4":
                    md5 = self.k0_md5
                else:
                    md5 = ""
                return f"{md5}  {target}"
            return ""

        def fake_serve(local_ip, port, payload, timeout=60.0):
            served.append((local_ip, port, len(payload), hashlib.md5(payload).hexdigest()))
            err = list(tcp_err_map.get(port, []))
            return FakeThread(), err

        out_buf = io.StringIO()
        cm = contextlib.redirect_stdout(out_buf) if capture_stdout else contextlib.nullcontext()
        with (
            mock.patch.dict(os.environ, {"ONT_PASSWORD": FAKE_PW}, clear=False),
            mock.patch.object(inst.collect, "Telnet", return_value=tn) as m_telnet,
            mock.patch.object(inst.collect, "shell_run", side_effect=fake_shell),
            mock.patch.object(inst, "_serve_bytes", side_effect=fake_serve),
            mock.patch.object(inst.time, "sleep"),
            cm,
        ):
            args = self._make_args(dry_run=dry_run, tcp_port=tcp_port, image=image)
            try:
                rc = inst.cmd_install_telnet(args)
                exc = None
            except Exception as e:
                rc = None
                exc = e
        return rc, exc, tn, cmds, served, m_telnet, out_buf.getvalue()

    def test_happy_path_r1_writes_mtd5_before_mtd4_and_reboots(self):
        rc, exc, tn, cmds, served, _, _ = self._run_install(tcp_port=45800)
        self.assertIsNone(exc)
        self.assertEqual(rc, 0)
        self.assertTrue(tn.closed)

        # Two TCP transfers: r0 on port, k0 on port + 1.
        self.assertEqual(len(served), 2)
        self.assertEqual(served[0], (FAKE_LOCAL, 45800, len(self.raw) - inst.K0_SIZE, self.r0_md5))
        self.assertEqual(served[1], (FAKE_LOCAL, 45801, inst.K0_SIZE, self.k0_md5))

        # Exact ordering: transfer/flash/readback/cleanup mtd5 strictly before mtd4.
        idx_nc_r0 = cmds.index(f"nc {FAKE_LOCAL} 45800 > /tmp/part_r0.bin")
        idx_md5_r0_tmp = cmds.index("md5sum /tmp/part_r0.bin")
        idx_flash_mtd5 = cmds.index("flash_erase /dev/mtd5 0 0 && cp /tmp/part_r0.bin /dev/mtd5 && sync")
        idx_md5_mtd5 = cmds.index("md5sum /dev/mtd5")
        idx_rm_r0 = cmds.index("rm -f /tmp/part_r0.bin")
        idx_nc_k0 = cmds.index(f"nc {FAKE_LOCAL} 45801 > /tmp/part_k0.bin")
        idx_md5_k0_tmp = cmds.index("md5sum /tmp/part_k0.bin")
        idx_flash_mtd4 = cmds.index("flash_erase /dev/mtd4 0 0 && cp /tmp/part_k0.bin /dev/mtd4 && sync")
        idx_md5_mtd4 = cmds.index("md5sum /dev/mtd4")
        idx_rm_k0 = cmds.index("rm -f /tmp/part_k0.bin")
        idx_nv = cmds.index(
            "nv setenv sw_commit 0; nv setenv sw_active 0; nv setenv sw_tryactive 2; sync; reboot"
        )

        self.assertLess(idx_nc_r0, idx_md5_r0_tmp)
        self.assertLess(idx_md5_r0_tmp, idx_flash_mtd5)
        self.assertLess(idx_flash_mtd5, idx_md5_mtd5)
        self.assertLess(idx_md5_mtd5, idx_rm_r0)
        self.assertLess(idx_rm_r0, idx_nc_k0)
        self.assertLess(idx_nc_k0, idx_md5_k0_tmp)
        self.assertLess(idx_md5_k0_tmp, idx_flash_mtd4)
        self.assertLess(idx_flash_mtd4, idx_md5_mtd4)
        self.assertLess(idx_md5_mtd4, idx_rm_k0)
        self.assertLess(idx_rm_k0, idx_nv)

        # Ensure r0 readback hash differs from unpadded r0 hash (verifying 0xff padding).
        self.assertNotEqual(self.r0_md5, self.pad_md5)

    def test_r0_auto_pivot_zero_erases(self):
        rc, exc, tn, cmds, served, _, _ = self._run_install(cmdline="root=31:5")
        self.assertIsNone(exc)
        self.assertEqual(rc, 0)
        self.assertTrue(tn.closed)
        self.assertEqual(served, [])
        self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
        self.assertFalse(any(c.startswith("nc ") for c in cmds))
        self.assertIn(
            "nv setenv sw_commit 1; nv setenv sw_active 1; nv setenv sw_tryactive 2; sync; reboot",
            cmds,
        )

    def test_preflight_bad_mtd_layouts_abort(self):
        cases = {
            "bad_mtd4_size": STD_MTD.replace("00280000", "00200000"),
            "bad_mtd5_size": STD_MTD.replace('00600000 00001000 "r0"', '00500000 00001000 "r0"'),
            "bad_mtd6_size": STD_MTD.replace('00600000 00001000 "r1"', '00500000 00001000 "r1"'),
            "bad_label": STD_MTD.replace('"k0"', '"k1"'),
            "bad_erasesize": STD_MTD.replace('00280000 00001000 "k0"', '00280000 00010000 "k0"'),
            "missing_mtd5": "\n".join(line for line in STD_MTD.splitlines() if not line.startswith("mtd5:")),
        }
        for name, bad_mtd in cases.items():
            with self.subTest(case=name):
                _, exc, tn, cmds, served, _, _ = self._run_install(mtd=bad_mtd)
                self.assertIsInstance(exc, RuntimeError)
                self.assertIn("/proc/mtd", str(exc))
                self.assertEqual(served, [])
                self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
                self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
                self.assertTrue(tn.closed)

    def test_preflight_bad_img0_kernel_aborts(self):
        _, exc, tn, cmds, served, _, _ = self._run_install(img0="img0_kernel=b4200000")
        self.assertIsInstance(exc, RuntimeError)
        self.assertIn("img0_kernel", str(exc))
        self.assertEqual(served, [])
        self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
        self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
        self.assertTrue(tn.closed)

    def test_preflight_bad_sw_valid1_aborts(self):
        for val in ("sw_valid1=0", "sw_valid1=", ""):
            with self.subTest(valid1=val):
                _, exc, tn, cmds, served, _, _ = self._run_install(valid1=val)
                self.assertIsInstance(exc, RuntimeError)
                self.assertIn("sw_valid1", str(exc))
                self.assertEqual(served, [])
                self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
                self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
                self.assertTrue(tn.closed)

    def test_preflight_missing_stock_tools_abort(self):
        for missing in ("/bin/flash_erase", "/bin/nc", "/bin/md5sum", "/bin/nv"):
            with self.subTest(missing=missing):
                tools_out = "\n".join(line for line in STD_TOOLS.splitlines() if line != missing)
                _, exc, tn, cmds, served, _, _ = self._run_install(tools=tools_out)
                self.assertIsInstance(exc, RuntimeError)
                self.assertIn(f"missing stock tool {missing}", str(exc))
                self.assertEqual(served, [])
                self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
                self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
                self.assertTrue(tn.closed)

    def test_unexpected_root_device_aborts(self):
        _, exc, tn, cmds, served, _, _ = self._run_install(cmdline="root=31:7")
        self.assertIsInstance(exc, RuntimeError)
        self.assertIn("unexpected root device", str(exc))
        self.assertEqual(served, [])
        self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
        self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
        self.assertTrue(tn.closed)

    def test_transfer_md5_mismatch_r0_deletes_tmp_and_zero_erase(self):
        bad_md5 = "0" * 32
        _, exc, tn, cmds, served, _, _ = self._run_install(
            md5_responses={"/tmp/part_r0.bin": bad_md5}
        )
        self.assertIsInstance(exc, RuntimeError)
        self.assertIn("transfer MD5 mismatch", str(exc))
        self.assertEqual(len(served), 1)
        self.assertIn("rm -f /tmp/part_r0.bin", cmds)
        self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
        self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
        self.assertFalse(any("reboot" in c for c in cmds))
        self.assertTrue(tn.closed)

    def test_transfer_md5_mismatch_k0_deletes_tmp_without_mtd4_erase(self):
        bad_md5 = "f" * 32
        _, exc, tn, cmds, _, _, _ = self._run_install(
            md5_responses={"/tmp/part_k0.bin": bad_md5}
        )
        self.assertIsInstance(exc, RuntimeError)
        self.assertIn("transfer MD5 mismatch", str(exc))
        self.assertIn("rm -f /tmp/part_k0.bin", cmds)
        self.assertTrue(any(c.startswith("flash_erase /dev/mtd5") for c in cmds))
        self.assertFalse(any(c.startswith("flash_erase /dev/mtd4") for c in cmds))
        self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
        self.assertFalse(any("reboot" in c for c in cmds))
        self.assertTrue(tn.closed)

    def test_mtd5_readback_mismatch_3x_aborts_before_mtd4(self):
        bad_md5 = "1" * 32
        _, exc, tn, cmds, served, _, _ = self._run_install(
            md5_responses={"/dev/mtd5": [bad_md5, bad_md5, bad_md5]}
        )
        self.assertIsInstance(exc, RuntimeError)
        self.assertIn("CRITICAL", str(exc))
        self.assertIn("/dev/mtd5", str(exc))
        self.assertEqual(len(served), 1)
        mtd5_erases = [c for c in cmds if "flash_erase /dev/mtd5" in c]
        self.assertEqual(len(mtd5_erases), 3)
        self.assertFalse(any("mtd4" in c for c in cmds))
        self.assertFalse(any("part_k0.bin" in c for c in cmds))
        # Temp file retained on readback failure for manual retry.
        self.assertNotIn("rm -f /tmp/part_r0.bin", cmds)
        self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
        self.assertFalse(any("reboot" in c for c in cmds))
        self.assertTrue(tn.closed)

    def test_mtd4_readback_mismatch_3x_no_reboot_no_sw_commit(self):
        bad_md5 = "2" * 32
        _, exc, tn, cmds, served, _, _ = self._run_install(
            md5_responses={"/dev/mtd4": [bad_md5, bad_md5, bad_md5]}
        )
        self.assertIsInstance(exc, RuntimeError)
        self.assertIn("CRITICAL", str(exc))
        self.assertIn("DO NOT REBOOT", str(exc))
        self.assertIn("/dev/mtd4", str(exc))
        self.assertEqual(len(served), 2)
        mtd4_erases = [c for c in cmds if "flash_erase /dev/mtd4" in c]
        self.assertEqual(len(mtd4_erases), 3)
        # Temp file retained on readback failure for manual retry.
        self.assertNotIn("rm -f /tmp/part_k0.bin", cmds)
        self.assertFalse(any("sw_commit" in c for c in cmds))
        self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
        self.assertFalse(any("reboot" in c for c in cmds))
        self.assertTrue(tn.closed)

    def test_mtd5_readback_retry_succeeds_on_attempt_2(self):
        bad_md5 = "3" * 32
        rc, exc, tn, cmds, _, _, _ = self._run_install(
            md5_responses={"/dev/mtd5": [bad_md5, self.pad_md5]}
        )
        self.assertIsNone(exc)
        self.assertEqual(rc, 0)
        mtd5_erases = [c for c in cmds if "flash_erase /dev/mtd5" in c]
        self.assertEqual(len(mtd5_erases), 2)
        self.assertTrue(any(c.startswith("flash_erase /dev/mtd4") for c in cmds))
        self.assertTrue(any("nv setenv sw_commit 0" in c for c in cmds))
        self.assertTrue(tn.closed)

    def test_dry_run_r1_zero_writes_no_reboot(self):
        rc, exc, tn, cmds, served, _, out = self._run_install(dry_run=True, capture_stdout=True)
        self.assertIsNone(exc)
        self.assertEqual(rc, 0)
        self.assertTrue(tn.closed)
        self.assertEqual(served, [])
        self.assertIn("[dry-run]", out)
        self.assertIn("/dev/mtd5", out)
        self.assertIn("/dev/mtd4", out)
        for forbidden in ("nc ", "md5sum ", "flash_erase ", "rm -f ", "nv setenv ", "reboot"):
            self.assertFalse(any(c.startswith(forbidden) for c in cmds), f"unexpected command: {forbidden}")
        self.assertFalse(any("reboot" in c for c in cmds))

    def test_dry_run_r0_zero_writes_no_reboot(self):
        rc, exc, tn, cmds, served, _, _ = self._run_install(cmdline="root=31:5", dry_run=True)
        self.assertIsNone(exc)
        self.assertEqual(rc, 0)
        self.assertTrue(tn.closed)
        self.assertEqual(served, [])
        self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
        self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
        self.assertFalse(any("reboot" in c for c in cmds))

    def test_tcp_worker_error_aborts_before_md5_and_erase(self):
        _, exc, tn, cmds, _, _, _ = self._run_install(
            tcp_port=45900,
            tcp_errors={45900: [OSError("connection reset")]},
        )
        self.assertIsInstance(exc, RuntimeError)
        self.assertIn("TCP transfer failed", str(exc))
        self.assertFalse(any(c.startswith("md5sum ") for c in cmds))
        self.assertFalse(any(c.startswith("flash_erase ") for c in cmds))
        self.assertFalse(any(c.startswith("nv setenv ") for c in cmds))
        self.assertTrue(tn.closed)

    def test_invalid_image_sizes_rejected_before_connect(self):
        for size in (0, inst.K0_SIZE, webui_tar.MAX_BIN_SIZE + 1):
            with self.subTest(size=size):
                bad_img = self.tmp / f"bad_{size}.bin"
                bad_img.write_bytes(b"\xaa" * size)
                _, exc, _, _, _, m_telnet, _ = self._run_install(image=bad_img)
                self.assertIsInstance(exc, ValueError)
                m_telnet.assert_not_called()

    def test_exact_max_image_size_accepted_with_no_padding_diff(self):
        max_img = self.tmp / "max.bin"
        max_raw = make_image_data(webui_tar.MAX_BIN_SIZE)
        max_img.write_bytes(max_raw)
        k0_md5, r0_md5, pad_md5 = image_hashes(max_raw)
        self.assertEqual(r0_md5, pad_md5)
        rc, exc, tn, _, served, _, _ = self._run_install(
            image=max_img,
            md5_responses={
                "/tmp/part_r0.bin": r0_md5,
                "/dev/mtd5": pad_md5,
                "/tmp/part_k0.bin": k0_md5,
                "/dev/mtd4": k0_md5,
            },
        )
        self.assertIsNone(exc)
        self.assertEqual(rc, 0)
        self.assertEqual(len(served), 2)
        self.assertEqual(served[0][2], inst.R0_SIZE)
        self.assertEqual(served[1][2], inst.K0_SIZE)
        self.assertTrue(tn.closed)

    def test_main_cli_dry_run_does_not_leak_password(self):
        tn = FakeTelnet(FAKE_HOST, 23, timeout=5.0)

        def fake_shell(sock, cmd, timeout=25.0):
            if cmd == "cat /proc/mtd":
                return STD_MTD
            if cmd == "nv getenv img0_kernel":
                return "img0_kernel=b4100000"
            if cmd == "nv getenv sw_valid1":
                return "sw_valid1=1"
            if cmd == "ls /bin/flash_erase /bin/nc /bin/md5sum /bin/nv":
                return STD_TOOLS
            if cmd == "cat /proc/cmdline":
                return "root=31:6"
            return ""

        out_buf = io.StringIO()
        err_buf = io.StringIO()
        with (
            mock.patch.dict(os.environ, {"ONT_PASSWORD": FAKE_PW}, clear=False),
            mock.patch.object(inst.collect, "Telnet", return_value=tn),
            mock.patch.object(inst.collect, "shell_run", side_effect=fake_shell),
            contextlib.redirect_stdout(out_buf),
            contextlib.redirect_stderr(err_buf),
        ):
            rc = inst.main([
                "install-telnet",
                FAKE_HOST,
                "--image", str(self.img_path),
                "--local-ip", FAKE_LOCAL,
                "--dry-run",
            ])
        self.assertEqual(rc, 0)
        self.assertEqual(tn.sent, ["admin", FAKE_PW, "enterlinuxshell"])
        self.assertNotIn(FAKE_PW, out_buf.getvalue())
        self.assertNotIn(FAKE_PW, err_buf.getvalue())
        self.assertTrue(tn.closed)

    def test_connect_shell_login_error_closes_telnet(self):
        tn = FakeTelnet(FAKE_HOST, 23, timeout=5.0, login_resp=b"Error! bad login")
        with mock.patch.object(inst.collect, "Telnet", return_value=tn):
            with self.assertRaises(RuntimeError) as ctx:
                inst._connect_shell(FAKE_HOST, 23, "admin", FAKE_PW, 5.0)
        self.assertIn("Telnet login failed", str(ctx.exception))
        self.assertTrue(tn.closed)

    def test_extract_md5_helper(self):
        digest = "ABCDEF0123456789abcdef0123456789"
        self.assertEqual(inst._extract_md5(f"{digest}  /tmp/part_r0.bin\n"), digest.lower())
        self.assertEqual(inst._extract_md5("no digest here deadbeef"), "")
        self.assertEqual(inst._extract_md5("a" * 33), "")

    def test_serve_bytes_loopback_transfers_exact_payload(self):
        # Probe an ephemeral port on loopback, then close it before calling _serve_bytes.
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        payload = b"gr6011-loopback-check-" * 1024
        th, err = inst._serve_bytes("127.0.0.1", port, payload, timeout=5.0)
        chunks = []
        with socket.create_connection(("127.0.0.1", port), timeout=5.0) as cli:
            while True:
                data = cli.recv(4096)
                if not data:
                    break
                chunks.append(data)
        th.join(timeout=5.0)
        self.assertEqual(err, [])
        self.assertEqual(b"".join(chunks), payload)


if __name__ == "__main__":
    unittest.main()
