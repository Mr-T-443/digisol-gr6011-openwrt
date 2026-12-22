# Worker 1 (Round 14 — Phase 3 `v36`): Real 6-TLV `IBB12` Upload + `dxs_loop` `1 kHz pass=1`

> **Priority rule:** Make it **WORK FIRST** — simple, boring, exact stock bytes. ZERO premature optimization.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-dxs-v36/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Root cause + fix in `~/gr6011-workers/w1-dxs-v36/REPORT.md`. Push to branch **`feat/phase3-v36-dxs-real-bbd`** (branched from `origin/feat/phase3-fxs-pcm @ 2058719`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c`, `dxs_proto.{h,c}`, `tools/test_dxs_proto.c`, and `tools/test_rtl9603d_dxs_spi.c`.
> **Privacy & IP rule:** ZERO proprietary coefficient bytes in git, ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, or passwords.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Live `v35` (`2058719`) Results — EVERYTHING Returned `OK`!!
```text
echo_test=OK         (wr=0x0006 -> skip1_rd=0x0006 pass=1)
fw_dl=OK             (pram-loaded, fw_ver=0x02010300, fw_mode=2, fw_sec=3768, fw_chunks=942, boot_ready=1, sdd=0x05)
bbd_cal_safe=OK      (stop/raw at off=16, 0 TLVs parsed — see exact 0x14 layout below!)
pcm_cfg=OK           (ch0 ts=0 linear16 dcl=2048 kHz)
dxs_loop=OK          (digital PCM loop ON, line stays power_down)
1khz_nb_lin (2s):    win_tx=214 win_rx=214 tx_hz=100 rx_hz=100 raw_peak=0 rx_sample_hex=0000...
dxs_loop 0 / pcm_off -> later telemetry read reg10=0xf1f1 reg12=0xf1f1 reg24=0xf1f1 (note: check whether dxs_loop 0 or pcm_off caused it!)
```

## Exact Structural Layout of Local `IBB12_R600.BIN` (`514 B`, NO coeff bytes!)
```text
off=0x000  8-byte wrapper header
off=0x008  "!bbdDXS!" (8 B)
off=0x010  4-byte format header (why v35 stopped at off=16!)
off=0x014  tag=0x1001  w1=0x0001  len=0x174 (372 B)  -> next=0x190
off=0x190  tag=0x1020  w1=0x0001  len=0x00a (10 B)   -> next=0x1a2
off=0x1a2  tag=0x1003  w1=0x0002  len=0x014 (20 B)   -> next=0x1be
off=0x1be  tag=0x1005  w1=0x0004  len=0x014 (20 B)   -> next=0x1da
off=0x1da  tag=0x1009  w1=0x0001  len=0x008 (8 B)    -> next=0x1ea
off=0x1ea  tag=0x1008  w1=0x0002  len=0x008 (8 B)    -> next=0x1f2 (end marker 0x55553333)
```
Note: every TLV header is `8 B` (`be16 tag, be16 w1, be32 payload_len`), and `0x1ea + 8 + 8 = 0x1f2`? Check `0x1f2` exact offset in `dxs_bbd_BlockHandler` (`0x804172e0`)!

## Your Tasks
1. **Fix `IBB12_R600.BIN` TLV walker & implement real stock `dxs_bbd_BlockHandler` (`0x804172e0`) upload:**
   - Start TLV walk at `magic_off + 8 + 4` (`0x14` when magic is at `0x08`), handle `0x1001`, `0x1020`, `0x1003`, `0x1005`, `0x1009`, `0x1008` (log `tag`, `w1`, `len`, and stock mailbox command word sent for each — zero coeff bytes logged!).
   - Keep **`bbd_cal safe`** strictly `POWER_DOWN` (uploads BBD coefficients only, NO DC/DC / RJ11 energizing!) and add **`bbd_cal standby`** (explicit warning banner before DC/DC cal + `STANDBY`, strict `5000 ms` timeout → `POWER_DOWN` + fault latch!).
2. **Make `dxs_loop` return the real `1 kHz` sine (`raw_1khz_pm >= 995`, `pass=1`)!**
   - Compare stock `drv_dxs` `pcm_cfg` (`0x8041d788`) + `dxs_loop` (`0x8041e014..0x8041e208`) against `rtl9603d_pcm.c` (`PCMCR=0x3800`, `PCMTSR03=0x00020406`, `PCMCHCNR03=0x03000000`):
     - Check **exact** `PCM` master/slave clock direction (`DCL`/`FSC`), `rising/falling` edge bits, `linear16` bit, `rx_slot`/`tx_slot` byte order, and whether `PEF32001` requires `dxs_bbd` or `active`/`standby` or `ch_en` bit (`0x20`) on **both** TX & RX!
     - Allow `echo "1 <tx_slot> <rx_slot>" > dxs_loop` (optional args, default `0 0`) and `echo "2048 <edge>" > pcm_cfg` so live `v36` can sweep if needed in 1 command without rebuilding!
   - Also check why `telemetry` right after `dxs_loop 0` showed `0xf1f1` (did `dxs_loop 0` send a bad frame, or did `pcm_off` drop `ip_en_rst`?). Guard `telemetry` against gated `ip_en_rst`!
3. **Fix `read_caps()`** (log exact `09 00 e2 08 00 00 00 01 80 81 00 00` fields and don't timeout after `fw_dl`!).
4. **Compiler hygiene (avoid `-Werror` rebuilds!):**
   - Zero unused static functions, zero call-before-definition (`rtl9603d_dxs_drain_events` stays forward-declared!), zero duplicate `DEFINE_SHOW_ATTRIBUTE` / `*_open`.
   - Pass `lizard -C 10`, `cppcheck` (`IS_ENABLED=0` and `=1`), `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE `dxs_proto.c`, privacy scan.
5. Push **`feat/phase3-v36-dxs-real-bbd`** and write `~/gr6011-workers/w1-dxs-v36/REPORT.md`.
