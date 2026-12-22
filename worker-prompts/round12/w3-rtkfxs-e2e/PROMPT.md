# Worker 3 (Round 12 — Phase 3 `v34`): Complete `rtl9603d_rtkfxs.c` Normal-Audio Path & Full `core ↔ glue` E2E Test

> **Priority rule:** Make it **WORK FIRST** — simple, boring, clean. ZERO premature optimization.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-rtkfxs-e2e/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w3-rtkfxs-e2e/REPORT.md`. Push to branch **`feat/phase3-v34-rtkfxs-glue`** (branched from `origin/feat/phase3-fxs-pcm @ 8493112`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_rtkfxs.c`, `tools/test_rtkfxs_chardev_logic.c`, and NEW `tools/test_rtkfxs_baresip_e2e.c` (do NOT touch `rtl9603d_dxs.c`, `dxs_proto.*`, `rtl9603d_pcm.c`, `baresip-mod-rtkfxs/*`, or `scripts/`).
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, SIP creds, passwords, hostnames, usernames, or blobs.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Context
Worker 4 (`baresip-mod-rtkfxs`, merged at `8493112`) flagged one integration item before live handset calls:
> *"The base driver still needs DXS callback registration and normal PCM DMA startup."*

(`w1` owns `rtl9603d_dxs.c` right now, so leave `rtl9603d_dxs.c` untouched — focus cleanly on `rtl9603d_rtkfxs.c` + E2E test against `rtkfxs_core.c`!)

## Your Tasks
1. **Review & fix `rtl9603d_rtkfxs.c` normal (non-loopback) PCM audio startup/teardown:**
   - Ensure `open()` / `RTKFXS_IOC_SET_LINEFEED(ACTIVE)` starts `pcm_ops->start(ctx, false)` cleanly (if not already running), `RTKFXS_IOC_SET_LINEFEED(STANDBY/DISABLED)` / `release()` stops DMA cleanly (`pcm_ops->stop(ctx)`), and `read()`/`write()` `160 B` frames pass cleanly through `rx_dequeue`/`tx_enqueue`!
   - Ensure `RTKFXS_IOC_SET_RING` refuses ringing when off-hook and enforces `<= 10000 ms`, `RTKFXS_IOC_SELF_TEST` returns `energy_share_pm` via `_IOWR`, and all lock ordering (`ioctl_mutex -> dxs->lock -> pcm->lock -> fsm_lock -> dma_lock -> wq.lock`) stays clean.
   - Keep `CONFIG_REALTEK_RTL9603D_RTKFXS` `default n` (no change to `phase1.patch`).
2. **Write `tools/test_rtkfxs_baresip_e2e.c`:**
   - Link the **real** `openwrt-port/package/baresip-mod-rtkfxs/src/rtkfxs_core.c` directly against `rtl9603d_rtkfxs.c` (with tiny mock `pcm_ops` + `dxs_ops`) + `fxs_fsm.c`!
   - Verify end-to-end: `open()` → `get_status()` → `set_linefeed(ACTIVE)` starts normal DMA (`int_loopback=false`) → `20 ms` (`160` sample) RX/TX roundtrip bit-exact → incoming `set_ring(400/200, 3000 ms)` → `OFF_HOOK` mid-ring trips immediately to `CONNECTED` → `DTMF` events decoded → `close()` stops ringing + DMA + sets `LF_DISABLED`!
3. **Verify:**
   - Pass `lizard -C 10`, `cppcheck`, `gcc`/`clang -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan) for `test_rtkfxs_chardev_logic.c` and `test_rtkfxs_baresip_e2e.c`.
   - Zero duplicate `DEFINE_SHOW_ATTRIBUTE` / `*_open`; privacy scan clean.
4. Push **`feat/phase3-v34-rtkfxs-glue`** and write `~/gr6011-workers/w3-rtkfxs-e2e/REPORT.md`.
