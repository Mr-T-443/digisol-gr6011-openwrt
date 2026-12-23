# Worker 3 (`w3-v38-live-docs`) — Record `v38` Live Results & `IBB12` Findings in Public Docs

**Isolation:** Work ONLY in `~/gr6011-workers/w3-v38-live-docs/repo/` (branch `feat/phase3-v38-live-docs` from `origin/feat/phase3-v38-docs @ 13291c9`). Do NOT edit `~/routerv1`, do NOT push to `master`/`feat/phase3-fxs-pcm`, do NOT compile OpenWrt.

**PRIVACY RULE (STRICT):** Public repo! **NEVER** mention private backup repo names, self-hosted runner details, proxy IPs, internal hostnames, usernames, passwords, `/home/` paths, full MACs, public IPs, or proprietary firmware/coeff bytes!

**Owned files:**
- `docs/PHASE3-LIVE-BENCH.md`
- `docs/CHANGELOG-AND-NEXT-STEPS.md`
- `docs/analysis/10-phase3-dxs-spi-protocol.md`

**Task:** Append verified live `v38` (`c49e9ef`, built via GitHub Actions `51281208195`, `93.11%` ccache hit rate, `3.73 GB` active cache, `tools`/`toolchain` skipped!) bench results (keep it concise, zero raw coeff dumps):
- `bbd_cal standby` hung the DSP mailbox during `TLV[0..2]` (`0x1001`/`0x1020`/`0x1003`) before `TLV[3]` `0x1005` RMW (`0x81000414` `-145`), and `r 8600e60c` also timed out afterward.
- `mbx_raw` **works 100%** before `bbd_cal`: `8600e60c`, `8600e704` (`0x7b`), `81000414`, `81000c08`, `81000608`, `81000514` all returned live DSP defaults (do NOT copy raw vendor coeff arrays — document lengths/opcodes/status only!).
- Digital `PCM_IF`/`PCM_CH`/`PCM_LOOP`/`SYS_CFG` writes (`0600e804`, `06000004`, `06000104`, `06000404`) all read back identically; `1khz_nb_lin` stayed `raw_peak=0` in `POWER_DOWN`.
- Structural anomaly flagged in `IBB12_R600.BIN`: `TLV[5]` `0x1008` payload offset `0x1f2` overlaps the `0x55553333` end marker.
- `w2-v39-rtkfxs-prep` (`34e9fb8`) found & fixed built-in `=y` init-order and blocking `read()`/`write()` wait bugs in `rtl9603d_rtkfxs.c` and logged 3 `dxs_glue_*` gaps for `v39`.

**Checks:** Internal link check, privacy grep, commit & push `feat/phase3-v38-live-docs`. Write report to `~/gr6011-workers/w3-v38-live-docs/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
