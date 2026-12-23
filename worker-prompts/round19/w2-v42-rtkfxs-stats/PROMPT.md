# Worker 2 (`w2-v42-rtkfxs-stats`) — Fix Idle Overrun Counters & Audit `baresip` Opt-In

**Isolation:** Work ONLY in `~/gr6011-workers/w2-v42-rtkfxs-stats/repo/` (branch `feat/phase3-v42-rtkfxs-stats` from `origin/feat/phase3-fxs-pcm @ c5d48f1`). Do NOT edit `~/routerv1`, do NOT touch `rtl9603d_dxs.c` or `dxs_proto.{h,c}`, do NOT compile OpenWrt, do NOT push to `master`/`feat/phase3-fxs-pcm`.

**Live `v41` (`c5d48f1`) observation:**
- `rtkfxs_selftest --status` showed `rx_overruns=1743 tx_underruns=206 dma_errors=4` right after debugfs `1khz_nb_lin` ran while `/dev/rtkfxs0` was closed!
- `rtkfxs_selftest --loopback` passed **`998/1000`**, and `--tone dial` played `400 Hz` cleanly (`200 frames, 2000 ms, DONE`).

**Tasks:**
1. **Fix `rtl9603d_rtkfxs.c` idle overrun/underrun/dma_error counting:**
   - Only increment `rx_overruns`/`tx_underruns` when `/dev/rtkfxs0` is actually open (`file_open == true` / active streaming) — don't pollute counters during debugfs `1khz_nb_lin` runs when nobody has `/dev/rtkfxs0` open!
   - Also check why `dma_errors=4` incremented (probably `-EAGAIN` or ring full while closed — fix or document accurately).
   - Reset per-session overrun/underrun counters cleanly on open (or expose clean behavior) without hiding real active errors.
2. **Audit `openwrt-port/package/baresip-mod-rtkfxs/` + `files/gr6011-voip-setup`:**
   - Confirm `baresip-mod-rtkfxs` builds cleanly against `rtkfxs.h` (`cmp -s`, `test_baresip_rtkfxs`, `test_baresip_init.sh`).
   - Write a short **exact config diff** in `REPORT.md` to opt in `CONFIG_PACKAGE_baresip-mod-rtkfxs=y` once the handset test passes, including expected RAM/flash footprint estimate for `51 MiB` usable RAM (`~23 MiB` free with EPON+PPPoE).

**Owned files:** `rtl9603d_rtkfxs.c`, `tools/test_rtkfxs_chardev_logic.c`, `tools/test_rtkfxs_selftest.c`.
**Gates:** `lizard -C 10 -w`, `cppcheck` (`IS_ENABLED=0/1`), unused-static scan, `gcc`/`clang -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), `test_baresip_init.sh`, privacy grep.

**Output:** Commit & push `feat/phase3-v42-rtkfxs-stats`. Write report to `~/gr6011-workers/w2-v42-rtkfxs-stats/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
