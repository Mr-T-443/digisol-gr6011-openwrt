# Worker 1 (Round 13 — Phase 3 `v35`): Real Stock `IBB12` BBD + DC/DC Cal + `pcm_cfg` + `dxs_loop` + `dxs_ops` Bind

> **Priority rule:** Make it **WORK FIRST** — simple, boring, exact stock bytes. ZERO premature optimization.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-dxs-v35/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Root cause + fix in `~/gr6011-workers/w1-dxs-v35/REPORT.md`. Push to branch **`feat/phase3-v35-dxs-bbd-cal`** (branched from `origin/feat/phase3-fxs-pcm @ add0b3c`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c`, `dxs_proto.{h,c}`, `tools/test_dxs_proto.c`, and `tools/test_rtl9603d_dxs_spi.c`.
> **Privacy & IP rule:** ZERO proprietary firmware bytes in git, ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, or passwords.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## MASSIVE Live `v34` (`add0b3c`) Breakthrough — `fw_dl=OK` IN 57 ms!!
```text
[   55.620945] DXS echo_test (perbyte): wr=0x0006 skip1_rd=0x0006 pass=1
[   56.860661] DXS step fw_reg06_84:   rc=0 r18=0c10->0010 r24=0012->0010
[   56.870779] DXS ev(boot-ready code=0x00 len=4)=09 00 e0 00
[   56.879532] DXS ev(sdd code=0x05 len=8)=09 00 24 04 00 00 00 05
[   56.900327] DXS mbx_step resp(16 B)=86 00 e6 0c 1d 58 ad 8c 02 00 00 00 56 a7 75 de
[   56.911701] DXS step fw_mode_rd:    rc=0 r18=0010->0010 r24=0012->0012
[   56.921765] DXS step fw_reg20_dl:   rc=0 r18=0010->0010 r24=0012->0012
[   56.979241] DXS step fw_reg20_run:  rc=0 r18=0608->0608 r24=0012->0012
[   56.989660] DXS step fw_reg08_0a:   rc=0 r18=0610->0610 r24=0012->0012
[   56.999779] DXS ev(unknown code=0x08 len=12)=09 00 e2 08 00 00 00 01 80 81 00 00
[   57.519932] DXS fw_dl ok but cap readback failed (POWER_DOWN)
fw_dl=OK
fw_state=pram-loaded fw_size=20168 fw_ver=0x02010300 fw_mode=2 fw_sec=3768 fw_chunks=942
reg10=0x0001 reg12=0x0100 reg24=0x0012
--- bbd_cal safe ---
bbd_cal_safe=FAIL (code=6 step=wait_inbox_timeout, fail_tx=be 18 fail_rx=00 00 00 00 00 00 00 00 00 00)
bbd_size=514 bbd_chunks=18
```
*(Also on an earlier run, stale tail bytes `00 00 00 01 01` triggered a false-positive `ev(fault code=0x01 len=5)`!)*

## Your Tasks (Exact Stock `drv_dxs` Disassembly!)
1. **Replace provisional `bbd_cal` / `BBD_CHUNK` / `CAL_CTRL` with exact stock `drv_dxs` protocol:**
   - All 18 chunks of `IBB12_R600.BIN` were sent using the provisional `ecmd=0x06` header, after which `reg 0x18` returned `0x0000` (inbox free = 0, outbox = 0) and timed out after 5 s (`code=6`).
   - Disassemble stock `drv_dxs` BBD download (`IBB12_R600.BIN` parser/tag sender, e.g., `!bbdDXS!` TLV blocks!) and DC/DC calibration trigger + polling (`reg 0x10`/`0x12`/mailbox status).
   - Keep `bbd_cal safe` strictly `POWER_DOWN` (NO RJ11 voltage!) and `bbd_cal standby` opt-in with warning; strict `5000 ms` timeout → `POWER_DOWN` + fault latch.
2. **Verify exact stock `pcm_cfg` (`0x0a`/`0x08`/timeslot/16-bit linear), `lf_state` (`power_down`, `standby`, `active` — block ring `-EPERM`), and `dxs_loop` (`TX->RX` digital loop inside `PEF32001`)** so right after `fw_dl` (+ `bbd_cal safe`), **`1khz_nb_lin` hits `pass=1, raw_1khz_pm >= 995`!**
3. **Fix `read_caps()` & eliminate false-positive `ev(fault)`:**
   - Notice `09 00 e2 08 00 00 00 01 80 81 00 00` arrived right after `fw_reg20_run` (before `CAP0`!) — decode it and fix `read_caps()` to pull real `CAP0`/`CAP1` + `prod_id`/`hw_rev`/`mbx_fw_ver` cleanly.
   - Tighten `dxs_mbx_decode_event()` so stray/tail bytes (`00 00 00 01 01`) NEVER trigger a false-positive `DXS_EV_FAULT`!
   - Also keep `rtl9603d_dxs_drain_events` forward-declared (fixed in `add0b3c` so OpenWrt MIPS32 compiles with `-Werror`!).
4. **Add guarded `struct rtl9603d_dxs_ops` registration (`#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)`):**
   - Register in `probe()` (still **ZERO** active HW writes at `probe()`!), unregister in `remove()`, implementing `identify`, `load_fw_and_bbd`, `cal_start`, `cal_poll`, `set_linefeed`, `set_ring` (still returns `-EPERM` until ring is live-enabled), and `poll_event`.
5. **Verification:** Expand `tools/test_dxs_proto.c` & `tools/test_rtl9603d_dxs_spi.c` (real BBD block framing, `09 00 e2 08 00 00 00 01 80 81 00 00`, reject `00 00 00 01 01` false fault, `fw_dl` `fw_mode=2`, `dxs_loop`, `RTKFXS=0`/`1`). Pass `lizard -C 10`, `cppcheck`, `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE `dxs_proto.c`, zero duplicate `DEFINE_SHOW_ATTRIBUTE` / call-before-def, privacy scan.
6. Push **`feat/phase3-v35-dxs-bbd-cal`** and write `~/gr6011-workers/w1-dxs-v35/REPORT.md`.
