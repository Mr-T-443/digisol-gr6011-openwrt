# Worker 1 (`w1-v42-ring-dtmf`) — Capped `<= 2.5 s` Ring Burst, Hook/DTMF Logs & `cap0`/Status Fix

**Isolation:** Work ONLY in `~/gr6011-workers/w1-v42-ring-dtmf/repo/` (branch `feat/phase3-v42-ring-dtmf` from `origin/feat/phase3-fxs-pcm @ c5d48f1`). Do NOT edit `~/routerv1`, do NOT compile OpenWrt, do NOT push to `master`/`feat/phase3-fxs-pcm`.

**Live `v41` (`c5d48f1`) evidence (REAL 2012 analog phone base plugged in!):**
- **`rtkfxs_selftest --loopback` via `/dev/rtkfxs0`: `PASS` (`998/1000`, `raw_peak=5120`, `byteswap_rec=0`)!**
- **`hook_events: 0 -> 2 -> 15`** (live hook/button presses detected!), `reg10=0x0801`, `dcdc_ok=1`, `fault_latched=0`, `last_sdd=0x11`, `sdd_opmode=0x03`, `dtmf_events=0`.
- **`rtkfxs_selftest --tone dial`: `tone=dial freq_hz=400 ms=2000 frames=200 peak_amp=4096 status=DONE`!**
- Minor cosmetic regression: `mbx_cap0=0x00000000 mbx_cap1=0x00000000 hw_rev=0x0000 mbx_fw_ver=0x00000000` after `fw_dl` auto-skip.

**Tasks (simple & boring, safety first!):**
1. **Fix `mbx_cap0`/`cap1`/`hw_rev`/`mbx_fw_ver` zeroing** on `fw_dl` auto-skip (preserve decoded values from `fw_mode_rd`/`DEV_CAP_RD` or async `CAP0` without overwriting valid fields with `0`).
2. **Log hook/DTMF/SDD `0x11` clearly:** Print concise `dev_info` when `hook` toggles (`ON_HOOK`/`OFF_HOOK`/`FLASH`), when `dtmf` arrives, and decode/log `last_sdd=0x11` safely (check `dxs_proto` / stock `drv_dxs` event handler `0x80414674..0x804148cc`).
3. **Wire `rtkfxs_selftest --status` real telemetry:** Confirm why `rtkfxs_selftest --status` showed `state=DISABLED (0) fw_loaded=0 linefeed=DISABLED (0) hook=unknown` even after `bbd_cal standby` (sync `dxs` telemetry -> `rtkfxs` `GET_STATUS` ioctl cleanly!).
4. **Add safely capped `25 Hz` AC ringing burst** (`DXS_OPMODE_RING=0x01`, `01 00 07 04 00 01 00 00`):
   - Triggered ONLY by explicit debugfs `echo ring_test > lf_state` (or `dxs_ops->set_ring(true)`).
   - **Hard safety guards (non-negotiable):**
     - Requires `cal_done == 1`, `fault_latched == 0`, AND **`hook == ON_HOOK`** (reject `-EBUSY` if off-hook!).
     - Hard-capped **`<= 2500 ms`** monotonic burst timer (auto-drops to `STANDBY` — never leaves AC ringing stuck on!).
     - Logs a clear `WARNING` before energizing AC ring voltage.
     - Instant ring-trip to `STANDBY`/`ACTIVE` on `OFF_HOOK`.
     - Zero active writes at `probe()`, `5000 ms` cal timeout & `POWER_DOWN` fault latch intact.

**Owned files:** `dxs_proto.{h,c}`, `rtl9603d_dxs.c`, `tools/test_dxs_proto.c`, `tools/test_rtl9603d_dxs_spi.c`.
**Gates:** `lizard -C 10 -w`, `cppcheck` (`IS_ENABLED=0/1`), unused-static scan, `gcc`/`clang -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE freestanding `dxs_proto.c`, privacy grep.

**Output:** Commit & push `feat/phase3-v42-ring-dtmf`. Write report to `~/gr6011-workers/w1-v42-ring-dtmf/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
