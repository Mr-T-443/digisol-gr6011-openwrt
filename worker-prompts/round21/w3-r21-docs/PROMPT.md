# Worker 3 (`w3-r21-docs`) — Record `full-fxs` / `pon-only` Builds & Live LuCI Results

**Isolation:** Work ONLY in `~/gr6011-workers/w3-r21-docs/repo/` (branch `feat/r21-release-live-docs` from `origin/feat/phase3-fxs-pcm @ 15eb3a4`). Do NOT edit `~/routerv1`, do NOT push to `master`/`feat/phase3-fxs-pcm`, do NOT compile OpenWrt.

**PRIVACY RULE (STRICT):** Public repo! Never mention private repos, self-hosted runners, internal hostnames, proxy IPs, `/home/` paths, full MACs, public IPs, or proprietary bytes.

**Owned files:** `docs/RELEASES.md`, `docs/PHASE3-LIVE-BENCH.md`, `docs/CHANGELOG-AND-NEXT-STEPS.md`.

**Task:** Record verified Round 20 build & live results:
- Both lean release editions built green on first attempt:
  - `gr6011-full-fxs-squashfs-sysupgrade.bin`: `6.2M` (`51322530087`)
  - `gr6011-pon-only-squashfs-sysupgrade.bin`: `6.2M` (`51322537116`, `17m15s` first LuCI build)
- Live `full-fxs` boot on GR6011: `50.8 MiB` total RAM, **`17.2 MiB` free** + `11.1 MiB` buff/cache (`uhttpd` + `rpcd` + `luci-light` + `luci-app-onu` + FXS all running).
- `ubus call luci.onu status` returned `"backend": "native", "online": true` with `gn25l95` DDM (`28.1 °C`, `3.245 V`, `rx=5 uW`), `pon0 up`, and live FXS card (`BBD_CAL=PASS`, `IDLE`, `STANDBY`, `on-hook`, `fw_ver=0x02010300`, `0/0/0` errors).
- Track Round 21 `luci-app-onu` native UI overhaul (hide SFP Cages in native mode, match SFP dark KPI/table layout, fix greedy FXS regex) -> next: final `laser=1` coexistence test -> `master` merge -> optimization pass (`docs/OPTIMIZATION-BACKLOG.md`).

**Checks:** Link check, privacy grep, commit & push `feat/r21-release-live-docs`. Write report to `~/gr6011-workers/w3-r21-docs/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
