# Worker 1 (`w1-release-profiles-ci`) — Two Lean Release Profiles + Weekly Monday Auto-Release CI

**Isolation:** Work ONLY in `~/gr6011-workers/w1-release-profiles-ci/repo/` (branch `feat/release-profiles-weekly-ci` from `origin/feat/phase3-fxs-pcm @ 5fce301`). Do NOT edit `~/routerv1`, do NOT compile OpenWrt, do NOT push to `master`/`feat/phase3-fxs-pcm`.

**PRIVACY RULE (STRICT):** Public repo! Never mention private repos, self-hosted runners, internal hostnames, proxy IPs, `/home/` paths, full MACs, public IPs, or proprietary bytes.

**Owned files:**
- `openwrt-port/config/gr6011-full-fxs.config` *(new)*
- `openwrt-port/config/gr6011-pon-only.config` *(new)*
- `.github/workflows/weekly-release.yml` *(new)*
- `.github/workflows/build-openwrt.yml` *(minimal updates to stage `luci-app-onu` + accept new configs)*
- `scripts/build-local.sh` *(minimal updates to stage `luci-app-onu` + handle `pon-only` cleanly)*
- `openwrt-port/package/utils/luci-app-onu` *(optional wrapper/note only if needed)*

**Tasks:**
1. **Create 2 lean, reproducible release configs (keep `CONFIG_DEVMEM` unset, keep packages minimal — `luci-light` + `luci-app-onu` + core defaults only, NO `firewall4`/`nftables` bloat if existing config omits them, keep `51 MiB` usable RAM & `14.5 MiB` flash lean!):**
   - **`openwrt-port/config/gr6011-full-fxs.config`**:
     - Full **PON (`oamd`) + FXS (`CONFIG_PACKAGE_rtkfxs-selftest=y`, `CONFIG_REALTEK_RTL9603D_RTKFXS=y` via `phase1.patch`) + lean LuCI (`luci-light`, `luci-app-onu`) + C-only `i2c-tools` + `iperf3` + `ppp-mod-pppoe`**.
     - Document (commented out, opt-in) `baresip` + `baresip-mod-rtkfxs` lines so users can enable FXS SIP or VoIP-only cleanly.
   - **`openwrt-port/config/gr6011-pon-only.config`**:
     - **PON (`oamd`) + lean LuCI (`luci-light`, `luci-app-onu`) + C-only `i2c-tools` + `ppp-mod-pppoe`**, **NO FXS packages/drivers** (`# CONFIG_PACKAGE_rtkfxs-selftest is not set`, `# CONFIG_REALTEK_RTL9603D_RTKFXS is not set` — verify `CONFIG_REALTEK_RTL9603D_PCM`/`DXS` handled cleanly without breaking `defconfig`!).
     - Commented-out note explaining users can use Zoiper/Linphone (or install lean SIP clients) over LAN/WAN.
2. **Create `.github/workflows/weekly-release.yml`:**
   - Schedule: **every Monday** (`cron: '0 3 * * 1'`) + manual `workflow_dispatch` (with optional `publish_release` boolean, default `true`, and `openwrt_ref` input defaulting to pinned `OPENWRT_COMMIT` so weekly builds can track latest stable snapshot safely without silently breaking!).
   - Matrix: `[gr6011-full-fxs.config, gr6011-pon-only.config]` (with `fail-fast: false` so one failure never hides the other!).
   - Reuses our fast slimmed cache setup (`openwrt-dl-v2-`, `openwrt-tc-v3-`, `openwrt-feeds-`, `openwrt-ccache-`, C-only `strip-python.py`, conditional `< 25 GB` disk check, auto-prune within 10 GB repo limit).
   - Clones & stages **`https://github.com/Mr-T-443/luci-app-onu`** (check branch `main` or `master` cleanly via `git clone --depth 1`) into `openwrt/package/luci-app-onu` (plus checks `scripts/feeds` for `luci` feed!).
   - **On success:** creates/updates a GitHub Release (`weekly-YYYY-MM-DD`, using `softprops/action-gh-release@v2` or `gh release create`/`upload`) containing BOTH named `.bin` images (`...-full-fxs-squashfs-sysupgrade.bin`, `...-pon-only-squashfs-sysupgrade.bin`), `sha256sums`, manifests, and `profiles.json`.
   - **On failure:** saves a **clean verbose build log** (`make -j1 V=s` captured on retry -> `build-verbose-<edition>.log` + last 120 lines in `$GITHUB_STEP_SUMMARY`) and uploads it as a downloadable artifact (`retention-days: 30`) so problems are immediately diagnosable!
   - Add `permissions: contents: write, actions: write`.
3. **Update `scripts/build-local.sh` & `.github/workflows/build-openwrt.yml`:** keep identical `luci-app-onu` + `luci` feed staging logic (fetch `luci` feed only when `CONFIG_PACKAGE_luci` is set!).
4. Note: `gr6011-squashfs.config` stays intact for ongoing dev/CI push builds!

**Checks:** `yaml.safe_load` on BOTH workflow YAML files, `bash -n scripts/build-local.sh`, confirm `CONFIG_DEVMEM` unset in all configs, confirm `full-fxs` vs `pon-only` diff is crisp, privacy grep.

**Output:** Commit & push `feat/release-profiles-weekly-ci`. Write report to `~/gr6011-workers/w1-release-profiles-ci/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
