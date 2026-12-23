# Worker 1 (`w1-v39-dxs-fix`) — Fix `v38` BBD Hang, `0x1008` `5555` Marker & `dxs_glue_*` Gaps

**Isolation:** Work ONLY in `~/gr6011-workers/w1-v39-dxs-fix/repo/` (branch `feat/phase3-v39-dxs-fix` from `origin/feat/phase3-fxs-pcm @ b25b75c`). Do NOT edit `~/routerv1`, do NOT push to `master`/`feat/phase3-fxs-pcm`, do NOT compile OpenWrt, do NOT touch live hardware.

**Exact live `v38` (`c49e9ef`) evidence (NO guessing — use this!):**
1. **`mbx_raw` WORKS 100% before `bbd_cal` (`laser=0`, `pcm_on` active, `fw_dl=OK`):**
   - `RD 8600e60c (16 B)` -> `86 00 e6 0c 1d 58 ad 8c 02 00 00 00 56 a7 75 de`
   - `RD 8600e704 (8 B)` -> `86 00 e7 04 00 00 00 7b`
   - `RD 81000414 (24 B)` -> `81 00 04 14 0c c0 c9 00 f7 00 00 00 40 00 0a 3d 0c cc 00 00 23 8e 19 99`
   - `RD 81000c08 (12 B)` -> `81 00 0c 08 c7 00 0a a3 cc cd 28 ff`
   - `RD 81000608 (12 B)` -> `81 00 06 08 58 e4 13 33 00 17 28 28`
   - `RD 81000514 (24 B)` -> `81 00 05 14 04 00 03 33 38 ad 03 d7 0a ab 33 33 2e e0 37 de 00 00 4a 3d`
2. **Digital PCM cmds wrote & read back identically** (yet `1khz_nb_lin` stayed `raw_peak=0` in `POWER_DOWN`):
   - `WR 0600e8040000004c`, `06000004c7010000`, `0600010480000000` (and `88000000`), `0600040400000001` -> all read back exact via `8600xxxx`.
3. **During `bbd_cal standby`:**
   - `TLV[0]` `0x1001` (`372 B`, 16 pkts), `TLV[1]` `0x1020` (`10 B`, 1 pkt), `TLV[2]` `0x1003` (`20 B`, `0x01000514`) ran, THEN **`TLV[3]` `0x1005` RMW read `0x81000414` timed out (`-145`)**, AND after that **even `r 8600e60c` timed out!** So **`0x1001`, `0x1020`, or `0x1003` hung the DSP mailbox!**
4. **Structural bug spotted in `IBB12_R600.BIN` (local only at `~/routerv1/firmware/240813/rootfs_tree/image/IBB12_R600.BIN` — NEVER commit/print coeff bytes!):**
   - `0x1008` (`val_off=0x1f2`, `len=8`) begins with `0x5555` (`end marker 0x55553333`!). Check stock `drv_dxs` TLV parser offset/len/end-marker handling!
   - Also check `0x1001` (`16 pkts`, `bytes_used=370/372`) & `0x1020` (`1 pkt`, `bytes_used=8/10`) against stock `0x80417130` (`dxs_bbd_coeff_next`) AND check whether `dxs_bbd_build_1001` / `1020` / `1003` has a wrong bitfield, header byte, or chunk size!
   - Also note `mbx_raw` returned `-EINVAL` on frames `> 16 B` (8 B frames passed); bump `mbx_raw` write limit to `<= 32 B` (still blocking ring opcode `0x01`!) so live bisection works.
5. **Also fix the 3 `rtl9603d_dxs_glue_*` gaps from `~/gr6011-workers/w2-v39-rtkfxs-prep/REPORT.md`:**
   - `rtl9603d_dxs_glue_load()` (`rtl9603d_dxs.c:2750`): use `dxs_select_fw_section()` + `fw_prep` / `SYS_CFG` / `read_caps`.
   - `rtl9603d_dxs_glue_cal_start()` (`rtl9603d_dxs.c:2784`): issue `dcdc_softstart` (if applicable) + `DXS_OPMODE_CALIBRATE`.
   - `rtl9603d_dxs_glue_cal_poll()` (`rtl9603d_dxs.c:2795`): call `drain_events()` so live SDD `0x05` completion updates `cal_done`.
   - Check `enum dxs_event_type` vs `enum rtkfxs_event_type` mismatch (`6..8`).
6. **Add a `bbd_cal` `max_tlv` / `skip_tag` debugfs option (or `bbd_test <n>`):** lets us upload only the first `N` TLVs (`0..5`) on hardware without recompiling!

**Owned files:** `dxs_proto.{h,c}`, `rtl9603d_dxs.c`, `tools/test_dxs_proto.c`, `tools/test_rtl9603d_dxs_spi.c`.
**Gates:** `lizard -C 10 -w`, `cppcheck` (`IS_ENABLED=0/1`), unused-static scan, `gcc`/`clang -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE freestanding `dxs_proto.c`, privacy grep (zero coeff bytes!).

**Output:** Commit & push `feat/phase3-v39-dxs-fix`. Report root cause + exact fix to `~/gr6011-workers/w1-v39-dxs-fix/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
