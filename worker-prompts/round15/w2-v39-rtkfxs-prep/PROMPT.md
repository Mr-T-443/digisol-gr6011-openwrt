# Worker 2 (`w2-v39-rtkfxs-prep`) — Prep `v39` `CONFIG_REALTEK_RTL9603D_RTKFXS=y` Enable & Safety Audit

**Isolation:** Work ONLY in `~/gr6011-workers/w2-v39-rtkfxs-prep/repo/` (clone/checkout `origin/feat/phase3-fxs-pcm` @ `c49e9ef` into new branch `feat/phase3-v39-rtkfxs-prep`). Do NOT edit `~/routerv1`, do NOT push to `master` or `feat/phase3-fxs-pcm`, do NOT compile OpenWrt, do NOT touch live hardware.

**Goal (ready-to-merge branch for immediately after `v38` passes `bbd_cal standby` + `dxs_loop`):**
1. Audit the end-to-end binding between `rtl9603d_dxs.c` (`dxs_ops`), `rtl9603d_pcm.c` (`pcm_ops`), `rtl9603d_rtkfxs.c` (`/dev/rtkfxs0`, `836-misc-add-rtl9603d-rtkfxs.patch`), `tools/rtkfxs_selftest.c`, and `openwrt-port/package/baresip-mod-rtkfxs/` for ANY compile blocker (`-Werror`, unused static fn, missing `#ifdef`, format warning, symbol mismatch, Kconfig dependency) when `CONFIG_REALTEK_RTL9603D_RTKFXS=y` and `CONFIG_PACKAGE_rtkfxs-selftest=y`.
   - Specifically verify `v37`/`v38` changes in `rtl9603d_dxs.c` didn't break `dxs_ops` callbacks (`ring_start`/`ring_stop`/`lf_set`, `<= 10 s` ring cap, `5 s` cal timeout, `POWER_DOWN` fault latch, zero probe writes).
2. Enable in config/patch on your branch:
   - `openwrt-port/phase1.patch`: flip `# CONFIG_REALTEK_RTL9603D_RTKFXS is not set` -> `CONFIG_REALTEK_RTL9603D_RTKFXS=y`.
   - `openwrt-port/config/gr6011-squashfs.config`: add `CONFIG_PACKAGE_rtkfxs-selftest=y` (leave `baresip-mod-rtkfxs` opt-in / documented).
   - Fix ONLY genuine compile/safety bugs found in `rtl9603d_rtkfxs.c` or `rtkfxs_selftest.c` (do NOT touch `rtl9603d_dxs.c` or `dxs_proto.{h,c}` unless there is a hard `RTKFXS=y` compile error — note anything else in `REPORT.md`).
3. Verify `openwrt-port/phase1.patch` applies cleanly on pinned OpenWrt/Linux 6.18 headers if present locally (otherwise `git apply --check` / hunk syntax check).
4. **Gates:** `lizard -C 10 -w`, `cppcheck` (`IS_ENABLED=0` and `1`), `gcc` & `clang` `-std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan) for `test_rtkfxs_chardev_logic`, `test_rtkfxs_selftest`, `test_fxs_fsm`, unused-static scan, and privacy grep. Keep code simple & boring (make it work first, no premature optimization).

**Output:** Commit & push `feat/phase3-v39-rtkfxs-prep`. Write concise report (including exact `RTKFXS=y` checklist & any `dxs_ops` gaps) to `~/gr6011-workers/w2-v39-rtkfxs-prep/REPORT.md`.

**Reply rule:** Respond in **MAX 3 short lines**: `STATUS`, `BRANCH` + SHA, `REPORT` path.
