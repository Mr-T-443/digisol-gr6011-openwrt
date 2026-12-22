# Worker 2 (Round 12 — Phase 3 `v34`): Stage `baresip-mod-rtkfxs` in `build-local.sh` + Update `BSNL-FXS-BARESIP.md`

> **Priority rule:** Make it **WORK FIRST** — simple, boring, clean. ZERO premature optimization.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-baresip-pkg/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w2-baresip-pkg/REPORT.md`. Push to branch **`feat/phase3-v34-baresip-pkg`** (branched from `origin/feat/phase3-fxs-pcm @ 8493112`). Never push to `master`.
> **File ownership:** ONLY `scripts/build-local.sh`, `openwrt-port/package/baresip-mod-rtkfxs/Makefile` (only if needed for staging/include path), and `docs/BSNL-FXS-BARESIP.md`. Do NOT touch any `.c`, `.h`, `.patch`, or `openwrt-port/config/*`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, SIP creds, passwords, hostnames, usernames, or blobs.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Your Tasks
1. **Stage `baresip-mod-rtkfxs` in `scripts/build-local.sh`:**
   - Mirror the exact `oamd` + `rtkfxs-selftest` staging pattern: copy `openwrt-port/package/baresip-mod-rtkfxs` to `${OW}/package/baresip-mod-rtkfxs` and verify `rtkfxs.h` matches via `cmp -s` (do NOT force `CONFIG_PACKAGE_baresip-mod-rtkfxs=y` in `gr6011-squashfs.config` yet — keep it opt-in so `v34` stays lean!).
   - Also check `openwrt-port/package/baresip-mod-rtkfxs/Makefile` `Build/Prepare` / `Build/Compile` paths so an OpenWrt build with `telephony` feed enabled builds cleanly on the first try!
2. **Update `docs/BSNL-FXS-BARESIP.md`:**
   - Document exact `baresip-mod-rtkfxs` usage (single-line dial digits + `#`, lift to answer, hang up to end, bounded 10 s ring burst, `/dev/rtkfxs0` `0600` root access requirement), plus a simple offline local LAN SIP test (no BSNL laser needed!) and the final live BSNL SIP placeholder config (zero real credentials!).
3. **Verify:** `bash -n scripts/build-local.sh`, dry-check staged `cmp -s` paths & Makefile syntax, privacy scan, markdown link check.
4. Push **`feat/phase3-v34-baresip-pkg`** and write `~/gr6011-workers/w2-baresip-pkg/REPORT.md`.
