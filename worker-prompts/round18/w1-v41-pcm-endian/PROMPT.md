# Worker 1 (`w1-v41-pcm-endian`) — Fix `byteswap_rec=1` & Wire `/dev/rtkfxs0` `cb=80` + `400 Hz` Handset Path

**Isolation:** Work ONLY in `~/gr6011-workers/w1-v41-pcm-endian/repo/` (branch `feat/phase3-v41-pcm-endian` from `origin/feat/phase3-fxs-pcm @ 5ef60c6`). Do NOT edit `~/routerv1`, do NOT compile OpenWrt, do NOT push to `master`/`feat/phase3-fxs-pcm`.

**Live `v40` (`5ef60c6`) milestone evidence:**
- **`/dev/rtkfxs0` (`0600`, `pcm=1 dxs=1`)**, `fw_dl` auto-skipped ROM `mode=2` (`POST_FW_ALIVE=OK`), **`bbd_cal standby` PASSED in `190 ms`** (`cal_done=1`, `dcdc_ok=1`, `sdd_opmode=0x02`).
- **REAL LIVE `1 kHz` AUDIO `pass=1` (`998/1000` purity!)**:
  - `ACTIVE`, `PCM_IF=06000004 c7010000`, `PCM_CH=06000104 80000000` (`cb=80`, `tx=0, rx=0`), `LOOP=0` (`06000404 00000000`):
  - `active_tsr=0x00020406 active_cr=0x000038aa active_chcnr=0x03000000`
  - `pass=1 byteswap_rec=1 raw_peak=250 raw_1khz_pm=367 swap_peak=5120 swap_1khz_pm=998`
  - `rx_sample_hex=0012 0011 0006 00f6 00ec 00ee 00f9 0009`
- Compare with `s=0001` (`tx=1, rx=0`): `swap_peak=17664` (RX caught low byte on slot 1!). `rx=01` (`s=0100`/`0101`): all `0x0000`.
- Minor cosmetic regression in `v40`: `mbx_cap0=0x0000007b hw_rev=0x007b mbx_cap1=0x00000000` (came from `DEV_CAP_RD` `0x8600e704` instead of `CAP0` `0x00000001`/`0x80810000`).

**Tasks (keep simple & boring — make it work first!):**
1. **Fix `byteswap_rec=1` (1-byte lane/endian shift) cleanly** in `rtl9603d_pcm.c` (or opt-in `pcm_byteswap` / stock `PCMCR` endian bit if present — verify `rtl9603d_pcm.c` & stock `drv_pcm` / `0x18008000`!). Goal: normal `read()`/`write()` on `/dev/rtkfxs0` and `1khz_nb_lin` produce clean native-endian `s16` (`raw_1khz_pm >= 995`, `byteswap_rec=0`, NOT `0x0012`). Check whether `PCM_CH` `cb=80` (A-law/8-bit vs linear 16-bit) + `PCMCR` `BIT(13)` explains why only 1 byte carried the sine (`0x00f9..0x0012`).
2. **Default `rtl9603d_dxs.c` `pcm_cfg` & `glue_fw_step()` to the proven working `v40` path** (`PCM_IF=c701`, `PCM_CH=80`, `tx=0, rx=0`, `LOOP=0` for normal voice) so `/dev/rtkfxs0` `LF_ACTIVE` talks directly to the handset without manual debugfs pokes!
   - Also keep `mbx_cap0`/`mbx_cap1` populated cleanly when `fw_dl` skips PRAM upload (don't overwrite valid `0x00000001`/`0x80810000` with `0x7b`!).
   - Keep `ring_start` / `LF_RINGING` safely capped (`<= 10000 ms`, reject off-hook, `5000 ms` cal timeout).

**Owned files:** `rtl9603d_pcm.c`, `rtl9603d_dxs.c`, `dxs_proto.{h,c}`, `tools/test_rtl9603d_pcm_isr.c`, `tools/test_rtl9603d_dxs_spi.c`, `tools/test_dxs_proto.c`.
**Gates:** `lizard -C 10 -w`, `cppcheck` (`IS_ENABLED=0/1`), unused-static scan, `gcc`/`clang -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE freestanding `dxs_proto.c`, privacy grep.

**Output:** Commit & push `feat/phase3-v41-pcm-endian`. Write report to `~/gr6011-workers/w1-v41-pcm-endian/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
