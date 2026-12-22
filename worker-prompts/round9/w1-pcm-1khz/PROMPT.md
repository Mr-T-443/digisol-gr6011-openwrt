# Worker 1 (Round 9 — Phase 3 `v31`): Fix `v30` `1khz_int` (`tx_ok = 2× rx_ok`, constant `0xea80`)

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-pcm-1khz/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Root cause + fix in `~/gr6011-workers/w1-pcm-1khz/REPORT.md`. Push to branch **`feat/phase3-v31-pcm-1khz`** (branched from `origin/feat/phase3-fxs-pcm @ 9801c8c`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c` and `tools/test_rtl9603d_pcm_isr.c` (do NOT touch `rtl9603d_dxs.c`, `dxs_proto.*`, `rtkfxs.h`, or `fxs_fsm.*`).
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, passwords, or blobs in any committed file.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Live `v30` (`9801c8c`) Evidence
`IO_MODE_EN` RMW worked cleanly (`0x000000c0 -> 0x000050d0`, `BIT(12)=1`, `slic_9603d_bit14=1`, `SDS_CFG=0x0c`), `pcm_off` cleared `PCMISR03` cleanly (`isr_after_stop=0x00000000`), and `tx_ua`/`rx_ua` dropped to `1`/`0`!

However, all three loopback A/B tests failed to recover the `1 kHz` sine:

```text
--- TEST 1khz_int (2s) ---
irq_cnt=640 tx_ok=214/214 rx_ok=107/107 tx_ua=1 rx_ua=0
tx_bsa_active=0x027b2003 rx_bsa_active=0x02756003 isr_after_stop=0x00000000
loopback_frames=12 pass=0 byteswap_rec=0
raw_peak=5504 raw_1khz_pm=0 swap_peak=32534 swap_1khz_pm=0
rx_sample_hex=ea80 ea80 ea80 ea80 ea80 ea80 ea80 ea80

--- TEST 1khz_cr_lb (2s) ---
irq_cnt=1283 tx_ok=429/428 rx_ok=214/214 tx_ua=1 rx_ua=0
loopback_frames=12 pass=0 byteswap_rec=0
raw_peak=0 raw_1khz_pm=0 swap_peak=0 swap_1khz_pm=0
rx_sample_hex=0000 0000 0000 0000 0000 0000 0000 0000

--- TEST 1khz_both_lb (2s) ---
irq_cnt=1930 tx_ok=644/644 rx_ok=322/322 tx_ua=1 rx_ua=0
loopback_frames=12 pass=0 byteswap_rec=0
raw_peak=0 raw_1khz_pm=0 swap_peak=0 swap_1khz_pm=0
rx_sample_hex=0000 0000 0000 0000 0000 0000 0000 0000
```

## Two Huge Clues to Solve
1. **Exact `tx_ok = 2 × rx_ok` ratio!**
   - Over 2 seconds: `tx_ok=214/214` (428 TX pages ≈ **200 Hz**, 5 ms/page) while `rx_ok=107/107` (214 RX pages ≈ **100 Hz**, 10 ms/page)! Notice the deltas in the 2nd and 3rd 2-second runs are also exact 2:1 (`+215/+214` TX vs `+107/+107` RX, `+215/+216` TX vs `+108/+108` RX).
   - Check why TX advances **twice as fast** as RX (or triggers `TX_OK` twice per page while `RX_OK` triggers once):
     - Does `PCMCHCNR03` `BIT(27)` (16-bit linear) apply differently to TX vs RX, or is there a separate TX/RX linear/companding/wideband bit?
     - Check `PCMBSIZE03` (`0x27000000` = `40 × 4 B = 160 B`), `PCMTSR03` (`0x00020406`), `PCMCR` (`0x1800`, bits `[15:0]` clock/FS rate, `BIT(13)` loopback, `BIT(12:11)`), and stock `0x803e7000..0x803ea200` (especially `0x803e9110`, `0x803ea0b8`, `0x803ea184`, and `0x803e9450` start sequence).
     - Check whether `rtl9603d_pcm_isr` itself double-counts or mis-rearms `CH0TXBSA` vs `CH0RXBSA` (e.g., `TX` clearing/rearming `OWN` bits or `TX_P0_OK`/`TX_P1_OK` both firing when `tx_buf` is configured, OR `PCMBSIZE03` unit difference).
2. **Constant `rx_sample_hex=ea80 ea80 ea80...` in `1khz_int` vs `0000` in `1khz_cr_lb`/`1khz_both_lb`!**
   - `0xea80` (`-5504`) repeated 8 times in `1khz_int` (when `PCMCHCNR03 BIT(26)` is set) is NOT our sine wave — check whether `BIT(26)` loops back a single stale word/FIFO sample, loops back *after* a mux/companding stage, or whether RX DMA is reading **a fixed offset / un-synced cache line / wrong endianness / non-looped TX sample** (`0xea80` is `0x80ea` byte-swapped).
   - Also check `1khz_int` TX buffer setup (`rtl9603d_pcm_refill_tx_page`, `dma_wmb()` / coherent ordering on MIPS BE) and why `1khz_both_lb` gives `0000` instead of `ea80` (meaning `PCMCR BIT(13)` breaks or overrides `PCMCHCNR03 BIT(26)`, OR routes external/pad loopback!).
   - Disassemble the exact stock register writes for `internal_loopback` and `linear 16-bit` mode — don't guess!

## Deliverables
1. Root-cause fix in `rtl9603d_pcm.c` so `tx_ok ≈ rx_ok ≈ 100/100` in 2 s and `1khz_int` (and/or the verified stock internal loopback mode) achieves `raw_1khz_pm >= 995` (`pass=1`).
2. Add lightweight debug diagnostics only where needed (e.g., dump first 8 TX words alongside `rx_sample_hex`, print `tx_ok_p0/p1` & `rx_ok_p0/p1` rate, snapshot active `PCMCR`/`PCMCHCNR03`/`PCMTSR03`/`PCMBSIZE03` inside the loopback test). Keep zero active writes at probe() and preserve all non-clobber guards (`IO_MODE_EN BIT(12)`, `SDS_CFG` read-only, forbidden GPIOs `gpio0-2`, `gpio1-3`, `gpio1-5`, `ip_en_rst` gate check).
3. Update `tools/test_rtl9603d_pcm_isr.c` to model and assert the exact TX=RX rate and loopback data path.
4. Keep CC ≤ 10 per function (`lizard -C 10`), zero warnings under `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` + ASan/UBSan + `cppcheck`. Remember `printk`/format specifiers on MIPS32 BE (`u32` vs `unsigned long`).
5. Push **`feat/phase3-v31-pcm-1khz`** and write `~/gr6011-workers/w1-pcm-1khz/REPORT.md`.
