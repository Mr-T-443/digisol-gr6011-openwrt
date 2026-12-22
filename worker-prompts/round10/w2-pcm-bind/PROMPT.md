# Worker 2 (Round 10 — Phase 3 `v32`): Bind `rtl9603d_pcm` to `rtl9603d_rtkfxs` + Per-Run Loopback Rates

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-pcm-bind/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w2-pcm-bind/REPORT.md`. Push to branch **`feat/phase3-v32-pcm-bind`** (branched from `origin/feat/phase3-fxs-pcm @ 694fb7a`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c` and `tools/test_rtl9603d_pcm_isr.c` (do NOT touch `rtl9603d_dxs.c`, `dxs_proto.*`, `rtl9603d_rtkfxs.*`, or `scripts/`).
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, passwords, or blobs.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Live `v31` (`694fb7a`) Milestone — PCM Controller 100% Proven on Silicon!
```text
1khz_nb_lin (2s): tx_ok=108/108 rx_ok=108/108 tx_ua=0 rx_ua=0 run_ms=2160 tx_hz=100 rx_hz=100 rx_sample_hex=0000...
1khz_alaw   (2s): tx_ok=215/214 rx_ok=215/214 tx_ua=0 rx_ua=0 run_ms=4290 tx_hz=100 rx_hz=100 rx_sample_hex=ea80...
1khz_ulaw   (2s): tx_ok=322/321 rx_ok=322/321 tx_ua=0 rx_ua=0 run_ms=6430 tx_hz=100 rx_hz=100 rx_sample_hex=8284...
1khz_wb     (2s): tx_ok=536/535 rx_ok=429/428 tx_ua=0 rx_ua=0 run_ms=8570 tx_hz=124 rx_hz=100 rx_sample_hex=0000...
imr_stock   (1s): tx_ok=593/592 rx_ok=486/485 tx_ua=0 rx_ua=0 run_ms=9710 tx_hz=122 rx_hz=100
pcm_off:          isr_after_stop=0x00000000
```
Exact 1:1 `100/100 Hz`, `0` UA, `alaw2lin(0x00)==0xea80`, `ulaw2lin(0x00)==0x8284`, `WB BIT(27)` doubles TX (`+214` vs `+107`), `imr_stock` (`0x3f000000`) works cleanly, and `isr_after_stop=0x00000000`!

## Your Tasks
1. **Per-run rate/counter reset on preset change:**
   - In `v31`, `run_ms`, `tx_ok`, `rx_ok`, `tx_hz`, `rx_hz` accumulated across back-to-back presets (so `1khz_wb` showed average `tx_hz=124` instead of exact `200`, and `imr_stock` showed `122`).
   - Add per-window delta tracking (`win_start_ms`, `win_tx_pages`, `win_rx_pages`) reset on every `loopback` preset start and `imr_stock`/`imr_all` change so `tx_hz`/`rx_hz` show exact **current-run** rates while preserving lifetime `irq_cnt`/`tx_ok`/`rx_ok`!
   - Also keep `tx_sample_hex` and `rx_sample_hex` accurate on every mode.
2. **Wire `rtl9603d_pcm.c` cleanly to `drivers/misc/rtl9603d_rtkfxs.h` (`struct rtl9603d_pcm_ops`):**
   - Guard registration with `#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)` so `v32` compiles and links cleanly whether `RTKFXS` is `n`, `m`, or `y`!
   - Implement `start`, `stop`, `tx_enqueue` (non-blocking ring), `rx_dequeue` (non-blocking ring), `set_fmt`, `loopback_1khz`, and `get_counters` per `docs/analysis/11-phase3-integration-contract.md`.
   - Call `rtl9603d_rtkfxs_notify_pcm_rx()` / `notify_pcm_tx()` **outside** `pcm->dma_lock` (Level 5 -> Level 6 strictly, never hold `dma_lock` across wake-up!).
   - Register in `probe()` (still **ZERO** active HW writes at `probe()`!) and unregister cleanly in `remove()`.
   - Preserve ALL non-clobber guards (`ip_en_rst`, `IO_MODE_EN BIT(12)`, read-only `SDS_CFG`, forbidden GPIOs `gpio0-2`, `gpio1-3`, `gpio1-5`).
3. **Host verification & tests:**
   - Extend `tools/test_rtl9603d_pcm_isr.c` to test per-window `tx_hz`/`rx_hz` reset (`100/100`, then `200/100` for WB, then `100/100` for `imr_stock`) AND `rtl9603d_pcm_ops` ring enqueue/dequeue/underrun/overrun behavior.
   - Pass `lizard -C 10`, `cppcheck`, `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), and privacy scan.
   - Verify zero duplicate `DEFINE_SHOW_ATTRIBUTE` / `*_open` and safe `(u32)` casts for MIPS32 BE.
4. Push **`feat/phase3-v32-pcm-bind`** and write `~/gr6011-workers/w2-pcm-bind/REPORT.md`.
