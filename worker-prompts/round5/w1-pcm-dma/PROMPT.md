# Worker 1 (Round 5 — Phase 3): `rtl9603d_pcm` Active Opt-In PCM DMA + `IO_MODE_EN` RMW + `gpio0-5` Reset

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-pcm-dma/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Full report in `~/gr6011-workers/w1-pcm-dma/REPORT.md`. Push changes to branch **`feat/phase3-pcm-dma`** (branched from `origin/feat/phase3-fxs-pcm @ cebf39c`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- **Phase 1 & Phase 2 are 100% DONE** (`v27` live on BSNL FTTH EPON, `state up`, `oam_complete=1`, `ctc_version 0x30`, `LLID <ASSIGNED_LLID>`, `101 Mbps` real internet, `ERR: 0`).
- **Phase 3 target:** MaxLinear **`DUSLIC XS` (`PEF32001`, `IBB12`, standard PCM, GISR `17`)** on DIGISOL DG-GR6011.
- Base branch `origin/feat/phase3-fxs-pcm @ cebf39c` has:
  - Read-only `rtl9603d_pcm.c` (`lizard` max CCN 7, `cppcheck` clean).
  - `openwrt-port/phase3-fxs.patch` (`default n` Kconfig/Makefile hook).
  - `docs/analysis/08-phase3-fxs-pcm-map.md` & `docs/analysis/09-phase3-dxs-bringup-plan.md`.
- Live `v27` verified baseline: `io_mode_en = 0x000010d0`, `sds_cfg = 0x0000000c`, `io_gpio_en0 = 0x00000004` (`gpio0-2` owned by `&pon`!), `gpio1-3` = `green:power`, `gpio1-5` = `btn,reset`, `gpio0-5` = unclaimed.

## Hard Non-Clobber Guards (MUST Enforce in Code!)
1. **Zero active writes at `probe()`!** Only read-only `status` + `regs` + `0x18000600` (`ip_en_rst`) at probe; keep `CONFIG_REALTEK_RTL9603D_PCM=m` (default `n` in normal images).
2. **`IO_MODE_EN` (`0x1b023014`):** ONLY `regmap_update_bits(rm, 0x23014, GENMASK(14, 13), BIT(14))` — MUST preserve `BIT(12)` (`i2c_mst1` for `GN25L95`!) and bits `[17:15]`. Read back and assert `BIT(12)` unchanged.
3. **`SDS_CFG` (`0x1b000200`):** NEVER write! (Read-only check only.)
4. **`gpio1-3` (`35`), `gpio0-2` (`2`), `gpio1-5` (`37`):** NEVER claim or drive! Reset GPIO (`gpio0-5` optional DT `reset-gpios`) stays commented out in production DTS and only toggled via explicit debugfs write after Stage 0 continuity check.

## Your Tasks
1. **Read `0x18000600` (`ip_en_rst`) safely** in `rtl9603d_pcm.c` (`status` debugfs) **before** reading `0x18008000..0x180080e0` so a gated PCM block can never hang the bus. Check exact stock `ip_en_rst` PCM enable bit in `/tmp/gr6011_stock_kernel.bin` (if accessible).
2. **Add explicit opt-in debugfs controls (all OFF at probe):**
   - `enable` (`"iomode"` = `IO_MODE_EN` RMW `GENMASK(14, 13) -> BIT(14)` with `BIT(12)` check; `"reset"` = `gpio0-5` optional `reset-gpios` pulse `HIGH -> 200ms -> LOW -> 200ms -> HIGH`; `"pcm_on"` / `"pcm_off"` = enable/disable PCM ch0 coherent DMA ping-pong, `160 B` = 10 ms 8 kHz 16-bit linear, GISR `17` pinned to `CPU0`).
   - `loopback` (`"1khz"` = injects a 1 kHz sine wave into TX ch0 and reports RX energy/byteswap/framing stats for Stage 3 verification before touching any handset!).
   - Clean teardown on `remove()` (disable PCM DMA, free IRQ, free coherent DMA, restore `IO_MODE_EN` bits `[14:13]` only if we changed them).
3. **Keep CC ≤ 10 per function**, `-Wframe-larger-than=256`, clean `gcc`/`clang -Werror`, `lizard`, `cppcheck`, and unit-test every guard (`BIT(12)` preserved, `SDS_CFG` untouched, zero writes at probe, clean rollback on failure).
4. **Do NOT** commit blobs, dumps, secrets, `releases/`, `photos/`, or `research*/`. Never modify `master` or `phase1.patch`.
