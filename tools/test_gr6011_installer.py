#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host adversarial mock tests for gr6011_make_webui_tar.py and emitted fwu.sh."""
import hashlib
import os
import pathlib
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO / "tools"))
import gr6011_make_webui_tar as mod  # noqa: E402


def make_fake_bin(path: pathlib.Path, size: int) -> bytes:
    data = os.urandom(size)
    path.write_bytes(data)
    return data


class InstallerTarTests(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp(prefix="gr6011_inst_"))

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def _run_fwu(self, tar_path: pathlib.Path, *, cmdline: str, mtd: str,
                 env_map: dict, avail_kb: int = 24000,
                 fail_mtd5_md5: bool = False, fail_mtd4_md5: bool = False):
        """Execute extracted fwu.sh against mocked /bin, /proc, /dev, /tmp paths."""
        sandbox = self.tmp / "sb"
        if sandbox.exists():
            shutil.rmtree(sandbox)
        bin_dir = sandbox / "bin"
        dev_dir = sandbox / "dev"
        proc_dir = sandbox / "proc"
        var_dir = sandbox / "var"
        tmp_dir = sandbox / "tmp"
        for d in (bin_dir, dev_dir, proc_dir, var_dir, tmp_dir):
            d.mkdir(parents=True)

        (proc_dir / "cmdline").write_text(cmdline)
        (proc_dir / "mtd").write_text(mtd)
        (proc_dir / "meminfo").write_text(f"MemTotal: 52820 kB\nMemAvailable: {avail_kb} kB\n")
        (dev_dir / "mtd4").write_bytes(b"\xff" * 64)
        (dev_dir / "mtd5").write_bytes(b"\xff" * 64)

        env_log = sandbox / "nv_calls.log"
        mtd_log = sandbox / "mtd_calls.log"
        env_file = sandbox / "nv_state.txt"
        env_file.write_text("".join(f"{k}={v}\n" for k, v in env_map.items()))

        def write_exec(name: str, body: str):
            p = bin_dir / name
            p.write_text("#!/bin/sh\n" + body)
            p.chmod(p.stat().st_mode | stat.S_IXUSR)

        write_exec("flash_erase", f'echo "erase $*" >> "{mtd_log}"\n')
        write_exec("nv", f'''if [ "$1" = "getenv" ]; then
  grep "^$2=" "{env_file}" || true
elif [ "$1" = "setenv" ]; then
  echo "setenv $2=$3" >> "{env_log}"
fi
''')
        # Rewrite paths in extracted fwu.sh so it runs strictly inside sandbox.
        with tarfile.open(tar_path, "r") as tf:
            fwu_src = tf.extractfile("fwu.sh").read().decode("ascii")
        fwu_patched = (
            fwu_src
            .replace("/tmp/gr6011_install.log", str(tmp_dir / "gr6011_install.log"))
            .replace("/tmp/fwu_owrt", str(tmp_dir / "fwu_owrt"))
            .replace("/var/firmware_upgrade_status", str(var_dir / "firmware_upgrade_status"))
            .replace("/proc/cmdline", str(proc_dir / "cmdline"))
            .replace("/proc/mtd", str(proc_dir / "mtd"))
            .replace("/proc/meminfo", str(proc_dir / "meminfo"))
            .replace("/bin/flash_erase", str(bin_dir / "flash_erase"))
            .replace("/bin/md5sum", shutil.which("md5sum"))
            .replace("/bin/nv", str(bin_dir / "nv"))
            .replace("/bin/tar", shutil.which("tar"))
            .replace("[ -c \"$d\" ]", "[ -e \"$d\" ]")
            .replace("/dev/mtd4", str(dev_dir / "mtd4"))
            .replace("/dev/mtd5", str(dev_dir / "mtd5"))
        )
        # Pad mtd5 fake file to 6 MiB on cp so readback matches real NOR 0xff pad!
        fwu_patched = fwu_patched.replace(
            'cp "$src" "$dev" >>"$LOG" 2>&1',
            f'cp "$src" "$dev" >>"$LOG" 2>&1 && if [ "$dev" = "{dev_dir}/mtd5" ]; then python3 -c "import pathlib; p=pathlib.Path(\'{dev_dir}/mtd5\'); b=p.read_bytes(); p.write_bytes(b+b\'\\xff\'*({mod.R0_SIZE}-len(b)))"; fi'
        )
        # Intercept md5sum only when asked to simulate flash readback corruption.
        real_md5 = shutil.which("md5sum")
        if fail_mtd5_md5 or fail_mtd4_md5:
            bad_targets = []
            if fail_mtd5_md5:
                bad_targets.append(str(dev_dir / "mtd5"))
            if fail_mtd4_md5:
                bad_targets.append(str(dev_dir / "mtd4"))
            lines = ['if true; then']
            for t in bad_targets:
                lines.append(f'  if [ "$1" = "{t}" ]; then echo "00000000000000000000000000000000  $1"; exit 0; fi')
            lines.append(f'  exec "{real_md5}" "$@"')
            lines.append('fi')
            write_exec("md5sum", "\n".join(lines) + "\n")
            fwu_patched = fwu_patched.replace("got=\"$(md5sum \"$dev\"", f"got=\"$(\"{bin_dir}/md5sum\" \"$dev\"")

        fwu_path = sandbox / "fwu.sh"
        fwu_path.write_text(fwu_patched)
        fwu_path.chmod(0o755)
        env = dict(os.environ)
        env["PATH"] = f"{bin_dir}:{env['PATH']}"
        res = subprocess.run(["sh", str(fwu_path), "0", str(tar_path)],
                             capture_output=True, text=True, env=env)
        return res, {
            "log": (tmp_dir / "gr6011_install.log").read_text() if (tmp_dir / "gr6011_install.log").exists() else "",
            "status": (var_dir / "firmware_upgrade_status").read_text().strip() if (var_dir / "firmware_upgrade_status").exists() else "",
            "nv_calls": env_log.read_text() if env_log.exists() else "",
            "mtd_calls": mtd_log.read_text() if mtd_log.exists() else "",
        }

    def _std_mtd(self):
        return (
            'dev:    size   erasesize  name\n'
            'mtd4: 00280000 00001000 "k0"\n'
            'mtd5: 00600000 00001000 "r0"\n'
            'mtd6: 00600000 00001000 "r1"\n'
        )

    def _std_env(self):
        return {"img0_kernel": "b4100000", "sw_valid1": "1"}

    def test_size_boundaries(self):
        too_small = self.tmp / "small.bin"
        make_fake_bin(too_small, mod.K0_SIZE)
        with self.assertRaises(ValueError):
            mod.build_install_tar(too_small, self.tmp / "a.tar", mod.DEFAULT_FWU_VER)

        too_big = self.tmp / "big.bin"
        make_fake_bin(too_big, mod.MAX_BIN_SIZE + 1)
        with self.assertRaises(ValueError):
            mod.build_install_tar(too_big, self.tmp / "b.tar", mod.DEFAULT_FWU_VER)

        exact_max = self.tmp / "max.bin"
        make_fake_bin(exact_max, mod.MAX_BIN_SIZE)
        info = mod.build_install_tar(exact_max, self.tmp / "c.tar", mod.DEFAULT_FWU_VER)
        self.assertEqual(info["k0_size"], mod.K0_SIZE)
        self.assertEqual(info["r0_size"], mod.R0_SIZE)

    def test_probe_tar_valid(self):
        out = self.tmp / "probe.tar"
        mod.build_probe_tar(out, mod.DEFAULT_FWU_VER)
        with tarfile.open(out, "r") as tf:
            names = tf.getnames()
            self.assertEqual(names, ["fwu.sh", "md5.txt", "fwu_ver"])
            fwu = tf.extractfile("fwu.sh").read()
            md5 = tf.extractfile("md5.txt").read().decode()
            self.assertIn(hashlib.md5(fwu).hexdigest(), md5)

    def test_install_happy_path_r1(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 1234567)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)
        res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(), env_map=self._std_env())
        self.assertEqual(res.returncode, 0, st["log"])
        self.assertEqual(st["status"], "0")
        self.assertIn("mtd5", st["mtd_calls"])
        self.assertIn("mtd4", st["mtd_calls"])
        self.assertLess(st["mtd_calls"].index("mtd5"), st["mtd_calls"].index("mtd4"))
        self.assertIn("sw_tryactive=2", st["nv_calls"])

    def test_r0_pivots_without_erasing(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)
        res, st = self._run_fwu(tar, cmdline="root=31:5", mtd=self._std_mtd(), env_map=self._std_env())
        self.assertEqual(res.returncode, 0, st["log"])
        self.assertEqual(st["mtd_calls"], "")
        self.assertIn("sw_commit=1", st["nv_calls"])
        self.assertIn("sw_active=1", st["nv_calls"])
        self.assertIn("sw_tryactive=2", st["nv_calls"])

    def test_abort_on_bad_mtd_env_or_low_ram(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)

        # Wrong mtd4 size
        res, st = self._run_fwu(tar, cmdline="root=31:6",
                                mtd=self._std_mtd().replace("00280000", "00200000"),
                                env_map=self._std_env())
        self.assertNotEqual(res.returncode, 0)
        self.assertEqual(st["mtd_calls"], "")

        # Wrong img0_kernel
        res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                env_map={"img0_kernel": "b4200000", "sw_valid1": "1"})
        self.assertNotEqual(res.returncode, 0)
        self.assertEqual(st["mtd_calls"], "")

        # Low RAM
        res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                env_map=self._std_env(), avail_kb=4096)
        self.assertNotEqual(res.returncode, 0)
        self.assertEqual(st["mtd_calls"], "")

    def test_abort_before_mtd4_when_mtd5_md5_fails(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)
        res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                env_map=self._std_env(), fail_mtd5_md5=True)
        self.assertNotEqual(res.returncode, 0)
        self.assertEqual(st["status"], "1")
        self.assertIn("mtd5", st["mtd_calls"])
        self.assertNotIn("mtd4", st["mtd_calls"])
        self.assertEqual(st["nv_calls"], "")

    def test_refuse_reboot_when_mtd4_md5_fails(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)
        res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                env_map=self._std_env(), fail_mtd4_md5=True)
        self.assertNotEqual(res.returncode, 0)
        self.assertEqual(st["status"], "1")
        self.assertEqual(st["mtd_calls"].count("mtd4"), 3)
        self.assertEqual(st["nv_calls"], "")


if __name__ == "__main__":
    unittest.main()
