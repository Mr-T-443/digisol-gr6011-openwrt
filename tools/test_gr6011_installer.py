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

    @staticmethod
    def _patch_fwu_source(tar_path: pathlib.Path, sandbox: pathlib.Path,
                          fail_mtd5_md5: bool, fail_mtd4_md5: bool) -> str:
        bin_dir, dev_dir = sandbox / "bin", sandbox / "dev"
        proc_dir, var_dir, tmp_dir = sandbox / "proc", sandbox / "var", sandbox / "tmp"
        with tarfile.open(tar_path, "r") as tf:
            fwu_src = tf.extractfile("fwu.sh").read().decode("ascii")
        repls = (
            ("/tmp/gr6011_install.log", str(tmp_dir / "gr6011_install.log")),
            ("/tmp/fwu_owrt", str(tmp_dir / "fwu_owrt")),
            ("/var/firmware_upgrade_status", str(var_dir / "firmware_upgrade_status")),
            ("/proc/cmdline", str(proc_dir / "cmdline")),
            ("/proc/mtd", str(proc_dir / "mtd")),
            ("/proc/meminfo", str(proc_dir / "meminfo")),
            ("/bin/flash_erase", str(bin_dir / "flash_erase")),
            ("/bin/md5sum", shutil.which("md5sum")),
            ("/bin/nv", str(bin_dir / "nv")),
            ("/bin/tar", shutil.which("tar")),
            ('[ -c "$d" ]', '[ -e "$d" ]'),
            ("/dev/mtd4", str(dev_dir / "mtd4")),
            ("/dev/mtd5", str(dev_dir / "mtd5")),
            (
                'cp "$src" "$dev" >>"$LOG" 2>&1',
                f'cp "$src" "$dev" >>"$LOG" 2>&1 && if [ "$dev" = "{dev_dir}/mtd5" ]; then python3 -c "import pathlib; p=pathlib.Path(\'{dev_dir}/mtd5\'); b=p.read_bytes(); p.write_bytes(b+b\'\\xff\'*({mod.R0_SIZE}-len(b)))"; fi',
            ),
        )
        for old, new in repls:
            fwu_src = fwu_src.replace(old, new)
        if fail_mtd5_md5 or fail_mtd4_md5:
            fwu_src = fwu_src.replace('got="$(md5sum "$dev"', f'got="$("{bin_dir}/md5sum" "$dev"')
        return fwu_src

    @staticmethod
    def _write_exec(bin_dir: pathlib.Path, name: str, body: str) -> None:
        p = bin_dir / name
        p.write_text("#!/bin/sh\n" + body)
        p.chmod(p.stat().st_mode | stat.S_IXUSR)

    def _setup_sandbox_bins(self, sandbox: pathlib.Path, env_map: dict,
                            dmesg_out: str, fail_mtd5_md5: bool, fail_mtd4_md5: bool,
                            fail_nv_setenv_keys) -> None:
        bin_dir, dev_dir = sandbox / "bin", sandbox / "dev"
        env_log, mtd_log = sandbox / "nv_calls.log", sandbox / "mtd_calls.log"
        env_file, dmesg_file = sandbox / "nv_state.txt", sandbox / "dmesg.txt"
        env_file.write_text("".join(f"{k}={v}\n" for k, v in env_map.items()))
        dmesg_file.write_text(dmesg_out)
        self._write_exec(bin_dir, "dmesg", f'cat "{dmesg_file}"\n')
        self._write_exec(bin_dir, "flash_erase", f'echo "erase $*" >> "{mtd_log}"\n')
        cases = "\n".join(
            f'    {k}) echo "setenv_fail $2=$3" >> "{env_log}"; exit 1 ;;'
            for k in sorted(fail_nv_setenv_keys or ())
        )
        fail_case = f'  case "$2" in\n{cases}\n  esac\n' if cases else ""
        self._write_exec(bin_dir, "nv", f'''if [ "$1" = "getenv" ]; then
  grep "^$2=" "{env_file}" || true
elif [ "$1" = "setenv" ]; then
{fail_case}  echo "setenv $2=$3" >> "{env_log}"
fi
''')
        bad_targets = [str(dev_dir / n) for flag, n in ((fail_mtd5_md5, "mtd5"), (fail_mtd4_md5, "mtd4")) if flag]
        if bad_targets:
            real_md5 = shutil.which("md5sum")
            checks = "\n".join(
                f'if [ "$1" = "{t}" ]; then echo "00000000000000000000000000000000  $1"; exit 0; fi'
                for t in bad_targets
            )
            self._write_exec(bin_dir, "md5sum", f'{checks}\nexec "{real_md5}" "$@"\n')

    @staticmethod
    def _read_sandbox_state(sandbox: pathlib.Path) -> dict:
        def _opt_read(path: pathlib.Path) -> str:
            return path.read_text() if path.exists() else ""

        tmp_dir, var_dir = sandbox / "tmp", sandbox / "var"
        return {
            "log": _opt_read(tmp_dir / "gr6011_install.log"),
            "status": _opt_read(var_dir / "firmware_upgrade_status").strip(),
            "nv_calls": _opt_read(sandbox / "nv_calls.log"),
            "mtd_calls": _opt_read(sandbox / "mtd_calls.log"),
        }

    def _run_fwu(self, tar_path: pathlib.Path, *, cmdline: str, mtd: str,
                 env_map: dict, avail_kb: int = 24000,
                 meminfo: str = None,
                 dmesg_out: str = "chip Id 0x00009603, 0x96032000\n",
                 fail_mtd5_md5: bool = False, fail_mtd4_md5: bool = False,
                 fail_nv_setenv_keys=None):
        """Execute extracted fwu.sh against mocked /bin, /proc, /dev, /tmp paths."""
        sandbox = self.tmp / "sb"
        shutil.rmtree(sandbox, ignore_errors=True)
        for name in ("bin", "dev", "proc", "var", "tmp"):
            (sandbox / name).mkdir(parents=True)
        proc_dir, dev_dir = sandbox / "proc", sandbox / "dev"
        (proc_dir / "cmdline").write_text(cmdline)
        (proc_dir / "mtd").write_text(mtd)
        (proc_dir / "meminfo").write_text(
            meminfo if meminfo is not None else f"MemTotal: 52820 kB\nMemAvailable: {avail_kb} kB\n"
        )
        (dev_dir / "mtd4").write_bytes(b"\xff" * 64)
        (dev_dir / "mtd5").write_bytes(b"\xff" * 64)
        self._setup_sandbox_bins(sandbox, env_map, dmesg_out, fail_mtd5_md5, fail_mtd4_md5, fail_nv_setenv_keys)
        fwu_path = sandbox / "fwu.sh"
        fwu_path.write_text(self._patch_fwu_source(tar_path, sandbox, fail_mtd5_md5, fail_mtd4_md5))
        fwu_path.chmod(0o755)
        env = dict(os.environ)
        env["PATH"] = f"{sandbox / 'bin'}:{env['PATH']}"
        res = subprocess.run(["sh", str(fwu_path), "0", str(tar_path)],
                             capture_output=True, text=True, env=env)
        return res, self._read_sandbox_state(sandbox)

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

    def test_abort_on_bad_chip_id(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)
        for bad_dmesg in ("", "chip Id 0x00009607, 0x96070000\n", "chip Id 0x960320001\n"):
            with self.subTest(dmesg=bad_dmesg.strip()):
                res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                        env_map=self._std_env(), dmesg_out=bad_dmesg)
                self.assertNotEqual(res.returncode, 0)
                self.assertEqual(st["status"], "1")
                self.assertIn("0x96032000", st["log"])
                self.assertEqual(st["mtd_calls"], "")
                self.assertEqual(st["nv_calls"], "")

    def test_chip_id_case_insensitive_match(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)
        res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                env_map=self._std_env(),
                                dmesg_out="boot: chip Id 0x00009603, 0X96032000\n")
        self.assertEqual(res.returncode, 0, st["log"])
        self.assertEqual(st["status"], "0")

    def test_memfree_fallback_and_env_superstrings(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)

        res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                env_map=self._std_env(),
                                meminfo="MemTotal: 52820 kB\nMemFree: 12288 kB\n")
        self.assertEqual(res.returncode, 0, st["log"])

        res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                env_map=self._std_env(),
                                meminfo="MemTotal: 52820 kB\nMemFree: 4096 kB\n")
        self.assertNotEqual(res.returncode, 0)
        self.assertEqual(st["mtd_calls"], "")

        for bad_env in (
            {"img0_kernel": "b41000001", "sw_valid1": "1"},
            {"img0_kernel": "b4100000", "sw_valid1": "10"},
        ):
            with self.subTest(env=bad_env):
                res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                        env_map=bad_env)
                self.assertNotEqual(res.returncode, 0)
                self.assertEqual(st["mtd_calls"], "")

    def test_post_mtd4_nv_setenv_failure_aborts(self):
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        tar = self.tmp / "inst.tar"
        mod.build_install_tar(img, tar, mod.DEFAULT_FWU_VER)
        for key in ("sw_commit", "sw_active", "sw_tryactive"):
            with self.subTest(key=key):
                res, st = self._run_fwu(tar, cmdline="root=31:6", mtd=self._std_mtd(),
                                        env_map=self._std_env(), fail_nv_setenv_keys={key})
                self.assertNotEqual(res.returncode, 0)
                self.assertEqual(st["status"], "1")
                self.assertIn(f"ABORT: nv setenv {key}", st["log"])
                self.assertIn(f"setenv_fail {key}=", st["nv_calls"])

    def test_busybox_compat_no_forbidden_applets(self):
        import re
        forbidden = re.compile(r"\b(tee|head|which|dd|sha256sum)\b")
        img = self.tmp / "owrt.bin"
        make_fake_bin(img, mod.K0_SIZE + 100000)
        inst_tar = self.tmp / "inst.tar"
        probe_tar = self.tmp / "probe.tar"
        mod.build_install_tar(img, inst_tar, mod.DEFAULT_FWU_VER)
        mod.build_probe_tar(probe_tar, mod.DEFAULT_FWU_VER)
        for label, tar_path in (("install", inst_tar), ("probe", probe_tar)):
            with tarfile.open(tar_path, "r") as tf:
                src = tf.extractfile("fwu.sh").read().decode("ascii")
            for lineno, line in enumerate(src.splitlines(), 1):
                stripped = line.lstrip()
                if stripped.startswith("#"):
                    continue
                m = forbidden.search(line)
                self.assertIsNone(
                    m, f"{label} fwu.sh line {lineno} uses unsupported BusyBox applet: {line!r}"
                )


if __name__ == "__main__":
    unittest.main()
