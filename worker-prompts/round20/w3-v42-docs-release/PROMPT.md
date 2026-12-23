# Worker 3 (`w3-v42-docs-release`) — Record `v42` Live Results & Two-Edition Release Docs

**Isolation:** Work ONLY in `~/gr6011-workers/w3-v42-docs-release/repo/` (branch `feat/v42-release-docs` from `origin/feat/phase3-fxs-pcm @ 5fce301`). Do NOT edit `~/routerv1`, do NOT push to `master`/`feat/phase3-fxs-pcm`, do NOT compile OpenWrt.

**PRIVACY RULE (STRICT):** Public repo! Never mention private repos, self-hosted runners, internal hostnames, proxy IPs, `/home/` paths, full MACs, public IPs, or proprietary bytes.

**Owned files:**
- `docs/PHASE3-LIVE-BENCH.md`
- `docs/CHANGELOG-AND-NEXT-STEPS.md`
- `docs/RELEASES.md` *(new)*
- `README.md` *(concise Editions + Weekly Auto-Build section + link to `docs/RELEASES.md`)*

**Task:**
1. Record live **`v42` (`5fce301`)** results:
   - GitHub Actions `51314758695` built in **`5m28s`** (5× speedup from `26m58s`!).
   - `rtkfxs_selftest --status` synced live DXS telemetry (`state=IDLE (3) fw_loaded=1 linefeed=STANDBY (1) hook=on-hook fault=NONE (0) fw_ver=0x02010300`), **`rx_overruns=0 tx_underruns=0 dma_errors=0`**.
   - Hook/SDD live logs (`DXS hook FLASH`, `ON_HOOK`, `SDD 0x11`).
   - **`2500 ms` capped `25 Hz` `ring_test`** auto-stopped cleanly back to `STANDBY`; 2012 analog phone base displayed **`LINE IN USE`** live on screen (loaded loopback `829/1000` vs `998/1000` unloaded).
   - Pending final verification: live VoIP credentials SIP call test + `laser=1` Phase 2+3 coexistence check -> **then optimization phase**!
2. Create **`docs/RELEASES.md`** covering:
   - **Edition 1 — Full (`gr6011-full-fxs.config`):** PON (`oamd`) + FXS (`/dev/rtkfxs0`, `rtkfxs-selftest`) + lean LuCI (`luci-light` + `luci-app-onu` dual native/SFP support). Optional `baresip` + `baresip-mod-rtkfxs` opt-in snippet (FXS or VoIP-only).
   - **Edition 2 — PON-Only (`gr6011-pon-only.config`):** PON (`oamd`) + lean LuCI (`luci-light` + `luci-app-onu`), no FXS drivers/packages; guidance for Zoiper/Linphone (or lean SIP clients) over LAN/WAN.
   - **Weekly Monday Auto-Build (`weekly-release.yml`):** automatic Monday GitHub Release builds for both editions, `sha256sums` verification, and verbose `V=s` failure log artifact retrieval.
   - **Roadmap note:** Optimization pass (`docs/OPTIMIZATION-BACKLOG.md`) begins strictly after both stable editions + coexistence test pass.
3. Add a crisp 10-line **Release Editions & Weekly Builds** section to `README.md` linking to `docs/RELEASES.md` and `https://github.com/Mr-T-443/luci-app-onu`.

**Checks:** Internal link check, privacy grep, commit & push `feat/v42-release-docs`. Write report to `~/gr6011-workers/w3-v42-docs-release/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
