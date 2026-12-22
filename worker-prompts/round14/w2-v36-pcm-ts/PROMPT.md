# Worker 2 (Round 14 — Phase 3 `v36`): Add Bounded `PCMTSR03` / `PCMCR` Debug Overrides to Help Close `dxs_loop` `1 kHz pass=1`

> **Priority rule:** Make it **WORK FIRST** — tiny, boring, surgical change. ZERO premature optimization.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-v36-pcm-ts/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w2-v36-pcm-ts/REPORT.md`. Push to branch **`feat/phase3-v36-pcm-ts`** (branched from `origin/feat/phase3-fxs-pcm @ 2058719`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c` and `tools/test_rtl9603d_pcm_isr.c`. Do NOT touch `rtl9603d_dxs.c`, `dxs_proto.*`, or `docs/`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, passwords, or blobs.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Context
Live `v35` (`2058719`) ran `fw_dl=OK` + `pcm_cfg 2048=OK` + `dxs_loop 1=OK` cleanly, and `1khz_nb_lin` ran exact `100/100 Hz` (`tx_ua=0 rx_ua=0`) with `rx_sample_hex=0000...`!
Also check one critical clue from `v35`: right after `dxs_loop 0` + `pcm_off`, `dxs/telemetry` read **`reg10=0xf1f1 reg12=0xf1f1 reg24=0xf1f1`** — verify whether `pcm_off` turns off `ip_en_rst` (`0x18000600`)! (If `pcm_off` gates `ip_en_rst`, then `dxs` sees `0xf1f1` on the gated VoIP SPI bus!)

## Your Tasks
1. **Verify `pcm_off` vs `ip_en_rst`:** check `rtl9603d_pcm_stop()` in `rtl9603d_pcm.c` — does it clear `ip_en_rst`? Document exact behavior (never change safe teardown semantics unnecessarily; just add a `ip_en_rst` check line to `status`!).
2. **Add tiny opt-in `ts <8hex>` command on `enable` debugfs (root-only, only when `pcm_on` is active or applied on next `pcm_on`):**
   - Strictly writes `RTL9603D_PCM_TSR03` (default `0x00020406`) so live `v36` can test `0x00000000` / `0x00020406` / byte-order against `DUSLIC XS` `dxs_loop` in 1 command without rebuilding!
   - Also print `active_tsr=0x%08x active_cr=0x%08x active_chcnr=0x%08x` inside `status` (already present as `active_fmt`, verify exact live values printed!).
   - Keep zero active writes at `probe()`, keep all non-clobber guards (`IO_MODE_EN BIT(12)`, `SDS_CFG`, forbidden GPIOs).
3. **Verify:** extend `tools/test_rtl9603d_pcm_isr.c` for `ts` override parsing/bounds; pass `lizard -C 10`, `cppcheck` (`IS_ENABLED=0/1`), `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), zero unused static funcs, zero call-before-def, privacy scan.
4. Push **`feat/phase3-v36-pcm-ts`** and write `~/gr6011-workers/w2-v36-pcm-ts/REPORT.md`.
