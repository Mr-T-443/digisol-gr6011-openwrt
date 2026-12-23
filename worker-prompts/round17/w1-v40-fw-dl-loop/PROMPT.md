# Worker 1 (`w1-v40-fw-dl-loop`) — Fix `fw_dl` Hang, `dxs_glue` Skip & `1 kHz` PCM Loopback

**Isolation:** Work ONLY in `~/gr6011-workers/w1-v40-fw-dl-loop/repo/` (branch `feat/phase3-v40-fw-dl-loop` from `origin/feat/phase3-fxs-pcm @ 9ca320c`). Do NOT edit `~/routerv1`, do NOT compile OpenWrt, do NOT push to `master`/`feat/phase3-fxs-pcm`.

**HUGE live `v39` (`9ca320c`) breakthrough evidence:**
1. **`fw_dl` broke the DSP mailbox:** Right after `echo 1 > fw_dl` (`fw_dl ok: mode=2 sec=3768 B chunks=942`), `mbx_raw r 8600e60c` **immediately timed out** (`POST_FW_ALIVE=FAIL`).
2. **Skipping `fw_dl` (just `w20 0000` + `w06 0084` + `sleep 1`) worked 100.00%:**
   - ALL 6 BBD TLVs (`1001`, `1020`, `1003`, `1005`, `1008`, `1009`) + RMW readbacks (`81000414`, `81000608`, `81000c08`) PASSED, `ALIVE_AFTER_*=OK` for every single one!
   - **`bbd_cal standby` PASSED in `198 ms` on live silicon!**
     - `ev(sdd)=09 00 24 04 3c d7 06 05` (`opmode=0x06`, `cal_in_prog=1`)
     - `ev(sdd)=09 00 24 04 3d 80 00 05` (`opmode=0x00`)
     - `ev(sdd)=09 00 24 04 3d 94 02 05` (`opmode=0x02`, `cal_in_prog=0`)
     - `fw_state=cal-done`, `linefeed=standby`, `cal_done=1`, `dcdc_ok=1`, `dcdc_fault=0`, `fault_latched=0`, `bus_wedged=0`!
3. **In `ACTIVE` (`sdd_opmode=0x03`), PCM RX delivered `raw_peak=255` (`0x00ff / 0x0000` alternating) across ALL `edge`/`xof`/`rof`/`ch` (`80`..`d0`) combos!** That is 1-LSB idle noise from the SLIC (`ACTIVE`), NOT our 1 kHz TX sine wave!

**Tasks (inspect stock `drv_dxs-1.3.0.11` in `~/routerv1/firmware/240813/uImage.kernel`, NEVER commit/print raw vendor bytes/disasm dumps):**
1. **Why `fw_dl` killed `0x8600e60c`:** Check stock `fw_dl` sequence (`0x20`/`0x06`/`0x08`/`0x0a`, chunk order, end-of-download check, and `fw_mode=2` meaning — wait: does `fw_mode=2` mean PRAM patch is **already running** or skipped?). Also check `0x8600e60c` right after `fw_reg20_dl` vs `fw_reg20_run` vs `fw_reg08_0a`. Fix `fw_dl` (and skip download safely if `fw_mode == 2` and `fw_ver` matches or when `fw_dl` isn't needed!).
2. **Why `1 kHz` TX didn't loop back in `ACTIVE`:** Check stock `IFX_TAPI_PCM_LOOP_SET` / `0x06000404` (`0x8041e078`/`0x8041e1d0`) — exact byte layout (`byte[4..7]`), which bit enables **PCM TX->RX** loopback vs **ALALOG/DSP** loopback, AND check stock `PCM_CH` (`0x06000104`) enable/coding bits (why did `0x80`/`0x88`/`0xa0`/`0xd0` ALL return `0x00ff/0x0000` — is `PCMCR` `active_cr=0x000018a0` missing TX enable or using the wrong `PCMTSR03=0x00020406` byte lane/endianness?!).
   - Also check `dxs_loop` vs `PCM` `tx_buf`/`rx_buf` `dma_map`/bit-order!
3. **Update `rtl9603d_dxs_glue_fw_step()`** so `/dev/rtkfxs0` uses the proven working path (`w20 0000` + `w06 0084` + `6-TLV bbd_cal` -> `STANDBY`, skipping broken `fw_dl` unless fixed/verified!).
4. Keep code simple & boring (make it work first!).

**Owned files:** `dxs_proto.{h,c}`, `rtl9603d_dxs.c`, `tools/test_dxs_proto.c`, `tools/test_rtl9603d_dxs_spi.c`.
**Gates:** `lizard -C 10 -w`, `cppcheck` (`IS_ENABLED=0/1`), unused-static scan, `gcc`/`clang -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE freestanding `dxs_proto.c`, privacy grep.

**Output:** Commit & push `feat/phase3-v40-fw-dl-loop`. Write concise findings + exact fix in `~/gr6011-workers/w1-v40-fw-dl-loop/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
