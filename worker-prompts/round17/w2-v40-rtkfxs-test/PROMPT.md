# Worker 2 (`w2-v40-rtkfxs-test`) — Prep Live `/dev/rtkfxs0` Handset Test & Verify `dxs_ops`/`pcm_ops`

**Isolation:** Work ONLY in `~/gr6011-workers/w2-v40-rtkfxs-test/repo/` (branch `feat/phase3-v40-rtkfxs-test` from `origin/feat/phase3-fxs-pcm @ 9ca320c`). Do NOT edit `~/routerv1`, do NOT touch `rtl9603d_dxs.c` or `dxs_proto.{h,c}`, do NOT compile OpenWrt, do NOT push to `master`/`feat/phase3-fxs-pcm`.

**Live `v39` (`9ca320c`) context:**
- `/dev/rtkfxs0` (`0600`, single-open, `pcm=1 dxs=1`) registered cleanly on boot!
- `rtkfxs_selftest --status` ran passively with zero DMA churn!
- `bbd_cal standby` **PASSED in `198 ms`** (`cal_done=1`, `dcdc_ok=1`, `sdd_opmode=0x02`)!
- `ACTIVE` (`sdd_opmode=0x03`) delivered live non-zero PCM RX samples (`0x00ff/0x0000` idle noise).

**Tasks:**
1. Audit `tools/rtkfxs_selftest.c` + `rtl9603d_rtkfxs.c` for the **very next live handset test** (once `1 kHz` loopback passes in `v40`):
   - Confirm `--status`, `--loopback`, `--tone dial` (India/BSNL `400 Hz`), `--tone busy`, `--tone congestion`, `--ring-test` (`<= 3000 ms` burst cap, refuses off-hook!), hook-detect (`ON_HOOK`/`OFF_HOOK`), and DTMF polling all work cleanly and report clear errors if `fw_dl`/`bbd_cal` wasn't run yet.
   - Add a quick read-only `--rx-probe` flag (optional, tiny helper) or verify `--loopback` prints `raw_peak`, `1kHz_pm`, and first 8 hex samples so handset/loop debugging is instant.
   - Confirm `rtl9603d_rtkfxs.c` does NOT crash or leak if `open()` -> `SET_LINEFEED(STANDBY)` -> `close()` is called cleanly (returns to `POWER_DOWN` or keeps safe state? Check!).
2. Verify `openwrt-port/package/baresip-mod-rtkfxs/` remains clean against `rtkfxs.h` (`cmp -s`, `test_baresip_rtkfxs`, `test_baresip_init.sh`).

**Owned files:** `rtl9603d_rtkfxs.c`, `tools/rtkfxs_selftest.c`, `tools/test_rtkfxs_chardev_logic.c`, `tools/test_rtkfxs_selftest.c`.
**Gates:** `lizard -C 10 -w`, `cppcheck` (`IS_ENABLED=0/1`), unused-static scan, `gcc`/`clang -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), privacy grep.

**Output:** Commit & push `feat/phase3-v40-rtkfxs-test`. Write report to `~/gr6011-workers/w2-v40-rtkfxs-test/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
