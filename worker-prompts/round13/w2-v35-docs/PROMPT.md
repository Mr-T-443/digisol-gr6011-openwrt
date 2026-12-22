# Worker 2 (Round 13 — Phase 3 `v35`): Update Live Bench & Changelog Docs (`v32`–`v34`, `fw_dl=OK`!)

> **Priority rule:** Keep it concise, accurate, boring. Zero secrets.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-v35-docs/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w2-v35-docs/REPORT.md`. Push to branch **`feat/phase3-v35-docs`** (branched from `origin/feat/phase3-fxs-pcm @ add0b3c`). Never push to `master`.
> **File ownership:** ONLY `docs/PHASE3-LIVE-BENCH.md` and `docs/CHANGELOG-AND-NEXT-STEPS.md`. Do NOT touch any `.c`, `.h`, `.patch`, `Makefile`, or `scripts/`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, SIP creds, passwords, hostnames, usernames, or firmware blobs.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Verified Live Silicon Facts (`v32`–`v34`, all tested offline with `laser=0`)
- **`v32` (`83f57d4`):** PCM per-window exact (`NB 100/100 Hz`, `WB 200/100 Hz`, `NB 100/100 Hz`, `0` UA, `isr_after_stop=0`). `DUSLIC XS` `mbx_probe drain` read real `12 B` boot events (`09 00 e0 00` + `09 00 24 04 00 00 00 05`, `r18: 0610 -> 0010`).
- **`v33` (`4178f9b`):** Live bidirectional mailbox replies confirmed (`ch0`/`ch1` -> `r18: 0010 -> 0610`, `cap0` -> `r18: 060c -> 0c10`, reply header `09 00 e2 08`). `fw_reg06_84` dropped `r24: 0012 -> 0001`.
- **`v34` (`add0b3c`):**
  - **Software recovery proven:** `w20 0000` + `w06 0084` restored `IC3` from `r24=0001 -> 0012` without power unplug!
  - **`fw_dl=OK` in `57 ms`!!** `fw_state=pram-loaded`, `fw_ver=0x02010300`, `fw_mode=2`, `fw_sec=3768 B`, `fw_chunks=942` (`4 B` raw PRAM), `fw_mode_rd resp(16 B)=86 00 e6 0c 1d 58 ad 8c 02 00 00 00 56 a7 75 de`, `boot_ready=1`, `sdd_events=1 (0x05)`, `reg10=0x0001 reg12=0x0100 reg24=0x0012`.
  - Next blocker isolated: `bbd_cal safe` streamed 18 chunks (`514 B`), then `reg 0x18` returned `0x0000` and `5 s` timeout latched `fault-power-down` (`code=6`, safe!).

## Tasks
1. Update `docs/PHASE3-LIVE-BENCH.md` with exact `v32`–`v34` verified results, the `w20 0000` + `w06 0084` recovery step, and remaining checklist (`bbd_cal safe` -> `pcm_cfg` -> `dxs_loop` `1 kHz pass=1` -> `CONFIG_REALTEK_RTL9603D_RTKFXS=y` -> handset + `baresip`).
2. Append concise `v32`, `v33`, and `v34` rows to `docs/CHANGELOG-AND-NEXT-STEPS.md` (preserve history).
3. Verify privacy scan (0 leaks) and markdown internal links (0 broken).
4. Push **`feat/phase3-v35-docs`** and write `~/gr6011-workers/w2-v35-docs/REPORT.md`.
