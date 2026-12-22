# Worker 1 (Round 6 — Phase 3 `v29`): Fix `v28` PCM IRQ Storm (`rx_ok=8683`, `tx_ok=0`, `rx_ua=8682`)

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-pcm-fix/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Full root cause + fix in `~/gr6011-workers/w1-pcm-fix/REPORT.md`. Push to branch **`feat/phase3-v29-pcm-fix`** (branched from `origin/feat/phase3-fxs-pcm @ a83a81c`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Live `v28` (`a83a81c`) Evidence — Huge Win + Clear Bug!
- **Stage 0 & Stage 2 PASSED 100%:**
  - Probe zero writes: `ip_en_rst_boot=0xf000ffff` (`bit26=0`, `mmio_readable=0` — zero bus hang!)
  - `echo iomode > enable`: `io_mode_en: 0x000010d0 -> 0x000050d0` (`i2c_mst1_bit12=1` preserved, `50: UU UU`, `SDS_CFG=0x0c`, `oamd` stayed `state up` + `LLID <ASSIGNED_LLID>` + `dereg=0`!)
  - `echo pcm_on > enable`: `ip_en_rst_live=0xf400ffff` (`bit26=1`, `mmio_readable=1`!)
- **Stage 3 (`pcm_on` + `1khz` loopback for 2 s) exposed a clear DMA/ISR bug:**
```text
irq_cnt=17242 tx_ok=0/0 rx_ok=8639/0 tx_ua=0 rx_ua=8638
loopback_frames=559 pass=0 byteswap_rec=0
raw_peak=0 raw_1khz_pm=0 swap_peak=0 swap_1khz_pm=0
 17:      17293          0 rtl9603d-gisr  17  pcm0
ERR:          1
```
- **After `pcm_off`:**
```text
0x00 PCMCR      0x00000000  |  0x10 CH0TXBSA   0x02836000
0x04 PCMCHCNR03 0x00000000  |  0x20 CH0RXBSA   0x027c4000
0x08 PCMTSR03   0x00000000  |  0x30 PCMIMR03   0x00000000
0x0c PCMBSIZE03 0x00000000  |  0x34 PCMISR03   0x08000000   <-- BIT(27) RX P0 OK stuck!
```
- Note **`tx_ok=0/0`, `tx_ua=0`, `rx_ok=8639/0`, `rx_ua=8638`** (~4.3 kHz each, `2 * 8639 ≈ 17278 ≈ irq_cnt=17242`!!).

## Your Tasks
1. **Disassemble stock `RTL9603CVD` PCM init, TX/RX enable, page-own/release, and ISR (`0x803e7000..0x803ea000`)** in `/tmp/gr6011_stock_kernel.bin`:
   - Why did **`PCMISR03` stay `0x08000000`** (`BIT(27)` RX P0 OK) while **`tx_ok=0` and `tx_ua=0`**?
   - Check `PCMCHCNR03` (`0x18008004` — TX/RX enable bits + **page OWN bits?**), `CH0TXBSA` / `CH0RXBSA` (`0x18008010`/`0x20` — wait: **`OWN` bits `BIT(0)`/`BIT(1)` at `BSA` or separate `PCM_OWN` / `0x180080a0..0xe0` regs?!**), `PCMCR` (`0x18008000` — `PCMEN`, `CLK_DIV`, `FS`, `LOOPBACK`!! — **does `PCMCR` have an internal digital loopback bit for Stage 3 verification even while `DUSLIC XS` is held in reset?!**).
   - Check **`PCMISR03` W1C vs read-clear** and **why `irq_cnt` hit 17,242 in 2 seconds** (expected `200` IRQs @ 10 ms/frame!).
   - Check **`0x1800809c..0x180080e0`** (the rest of the 57-register map — `regs_show` got cut at `0x98`, also capture/print `live` regs snapshot right BEFORE `pcm_off` turns them off!).
2. **Fix `rtl9603d_pcm.c` on `feat/phase3-v29-pcm-fix`:**
   - Program exact stock `PCMCR`, `PCMCHCNR03`, page `OWN` bits, `PCMIMR03`, and `PCMISR03` ack/re-arm sequence (add `internal_loopback` if `PCMCR` has one!).
   - Keep `last_active_regs` snapshot captured while DMA is running (shown in `regs` or `status`), plus `u32` format casts so `-Werror=format=` passes cleanly on 32-bit MIPS32r2 BE!
   - Keep ALL non-clobber guards (`BIT(12)`, read-only `SDS_CFG`, forbidden GPIOs, zero writes at probe, clean `remove()`).
3. **Verify:** `lizard -C 10`, `cppcheck`, `gcc`/`clang -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (WITHOUT `-Wno-format`!) + ASan/UBSan unit tests (including proving `tx_ok` and `rx_ok` both advance at 100 Hz, NOT 8.6 kHz, and `PCMISR03` clears cleanly!).
4. **Do NOT** commit blobs, dumps, secrets, `releases/`, `photos/`, or `research*/`. Never modify `master`.
