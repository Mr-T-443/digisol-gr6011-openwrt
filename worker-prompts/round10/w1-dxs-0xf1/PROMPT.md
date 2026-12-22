# Worker 1 (Round 10 — Phase 3 `v32`): Fix `DUSLIC XS` `0xf1f1` Wedge on `fw_dl` + Add `mbx_probe` & `dxs_loop`

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-dxs-0xf1/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Root cause + fix in `~/gr6011-workers/w1-dxs-0xf1/REPORT.md`. Push to branch **`feat/phase3-v32-dxs-0xf1`** (branched from `origin/feat/phase3-fxs-pcm @ 694fb7a`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c`, `dxs_proto.{h,c}`, `tools/test_dxs_proto.c`, and `tools/test_rtl9603d_dxs_spi.c` (do NOT touch `rtl9603d_pcm.c`, `rtkfxs.*`, or `scripts/`).
> **Privacy & IP rule:** ZERO proprietary firmware bytes in git, ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, or passwords.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Live `v31` (`694fb7a`) Evidence — Exact `0xf1f1` Wedge!
1. Before `fw_dl`, `echo_test` passed cleanly (`wr=0x0006 -> skip1_rd=0x0006 pass=1`, `0x18=0x0610`, `0x24=0x0012`).
2. Running `echo 1 > /sys/kernel/debug/rtl9603d-dxs/fw_dl` timed out at **exact `5.021 s`**, triggered `POWER_DOWN` + fault latch (`code=3`), and **wedged ALL SPI reads to `0xf1`**:
```text
[  128.908820] rtl9603d-dxs 18009000.dxs: DXS echo_test (perbyte): wr=0x0006 skip1_rd=0x0006 pass=1
[  133.929947] rtl9603d-dxs 18009000.dxs: DXS fault (code=3): forced POWER_DOWN and latched
fw_chunks=0 bbd_chunks=0 last_fault=3
0x0c SPIDATA 0xf1f10000
0x04 SPISTR  0xc0000000
identify -> ALL 6 regs (0x06, 0x10, 0x12, 0x18, 0x24, 0x48):
  framed & per_byte rx=f1 f1 f1 f1 f1 f1 f1 f1 f1 f1 raw=f1f1/f1f1 skip1=f1f1/f1f1
echo_test after recover -> skip1_rd=0xf1f1 pass=0
```
3. **Soft reboot of the GR6011 recovered `IC3` 100% cleanly** (`echo_rd=0x0006 pass=1`, `0x18=0x0610`, `0x24=0x0012`), proving zero hardware damage — it's purely a soft SPI/mailbox protocol bug in `rtl9603d_dxs_run_fw_dl()`!

## Your Tasks
1. **Find the exact root cause in stock `drv_dxs` (`0x80413600..0x80416500`):**
   - Check why `send_mbx(init_frame)` (`tx=[0x7e, 0x14, 0x01, 0x00, 0x07, 0x04, 0, 0, 0, 0]`) or the first `FW_CHUNK` (`tx` len `34 B` in a single CS assertion!) caused `DUSLIC XS` to reply `0xf1` continuously!
   - Verify from stock disassembly:
     - Exact SPI write framing for `DXS_REG_MBX_DATA` (`0x14`): command byte (`0x7e`? or different?), `SPITCALR`/`SPICNR` CS handling for multi-byte transfers (`> 8` bytes?), byte/word endianness, and exact chunk size sent per CS toggle.
     - Exact **bootloader / PRAM download sequence** for `fw_dxs-2.1.3.bin` (`0x01000704` payload, whether `fw_dxs` sections 1/2/3 go through `0x14` mailbox or a separate bootloader register/mode!).
     - What `0xf1` means in `DUSLIC XS` SPI state machine (floating/error/clock-phase/CS glitch/invalid cmd?).
     - Notice in `v31` `fw_chunks=0` only because `*chunks_out = chunks` is written at the end — track `d->fw_chunks_sent` live on every chunk and log `fail_step`, `last_tx_hex`, and `last_rx_hex` so live `v32` pinpoints the exact byte if anything still fails!
2. **Add `mbx_probe` (safe, low-voltage, single-shot read-only mailbox test):**
   - Write `1` (or `cap0`/`drain`) to `/sys/kernel/debug/rtl9603d-dxs/mbx_probe`:
     - First snapshots `0x06`, `0x10`, `0x12`, `0x18`, `0x24`, `0x48` (read-only).
     - Optionally drains existing `0x18` outbox (`0x0610` = `12 B`!) and logs exact hex bytes (so we see what the chip's boot event says!).
     - Sends **only** the verified read-only `CAP0` (`0x86000204`) / `CAP1` (`0x86000304`) mailbox command and dumps the raw response hex + before/after `0x18`/`0x24`.
     - Aborts immediately if any read returns `0xf1f1` or `0xffff` (no 5 s spin!).
3. **Fix `fw_dl` (and `bbd_cal`/`pcm_cfg` if sharing `send_mbx`)** based on exact stock disassembly. Keep `bbd_cal safe` (`POWER_DOWN`), `lf_state` ring blocked (`-EPERM`), strict `5000 ms` cal timeout, zero active writes at `probe()`, and all non-clobber guards (`IO_MODE_EN BIT(12)`, `SDS_CFG`, forbidden GPIOs).
4. **Add `dxs_loop` (optional, strictly digital internal PCM loopback inside `PEF32001`):**
   - Only if verified from stock `drv_dxs` disassembly! Allows `rtl9603d_pcm` `1khz_nb_lin` to achieve `pass=1, raw_1khz_pm >= 995` offline (no RJ11 voltage!).
5. **Verification:**
   - Expand `tools/test_dxs_proto.c` and `tools/test_rtl9603d_dxs_spi.c` (verify `0xf1f1` immediate abort, `mbx_probe` drain+cap0 hex decode, exact fixed `0x14` write framing).
   - Pass `lizard -C 10`, `cppcheck`, `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE freestanding compile of `dxs_proto.c`, and privacy scan.
   - No duplicate `DEFINE_SHOW_ATTRIBUTE` / `*_open`.
6. Push **`feat/phase3-v32-dxs-0xf1`** and write `~/gr6011-workers/w1-dxs-0xf1/REPORT.md`.
