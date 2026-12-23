# Worker 2 (`w2-ci-turbo`) — Cut OpenWrt CI Build Time (`13m` → `~3–4m`)

**Isolation:** Work ONLY in `~/gr6011-workers/w2-ci-turbo/repo/` (branch `chore/ci-turbo` from `origin/feat/phase3-fxs-pcm @ 5ef60c6`). Do NOT edit `~/routerv1`, do NOT touch any driver `.c`/`.h` files, do NOT compile OpenWrt, do NOT push to `master`/`feat/phase3-fxs-pcm`.

**PRIVACY RULE:** Public repo! Never mention private repos, self-hosted runners, internal hostnames, proxy IPs, or `/home/` paths.

**Owned files:**
- `.github/workflows/build-openwrt.yml`
- `openwrt-port/config/gr6011-squashfs.config`
- `scripts/build-local.sh`
- *(optional tiny C-only package if needed)* `openwrt-port/package/utils/i2c-tools-min/`

**Tasks (implement all 4 measured speedups):**
1. **Kill the hidden Python 3 + BlueZ + GLib2 + D-Bus + OpenSSL build caused by `i2c-tools`!**
   - OpenWrt's `feeds/packages/utils/i2c-tools/Makefile` sets `PKG_BUILD_DEPENDS:=python-setuptools/host` + `python3-smbus` (`+python3-light`), dragging in **373 MB Python3 + BlueZ + GLib2 + 215 MB OpenSSL** even though our image only ships `libi2c` + `i2c-tools`!
   - Replace cleanly with a minimal C-only `i2c-tools` Makefile override right after `feeds install` (or `openwrt-port/package/utils/i2c-tools-min`, OR drop `CONFIG_PACKAGE_i2c-tools=y` ONLY if BusyBox `i2cdetect` is verified enabled — safest is a tiny C-only Makefile override/package keeping `i2cdetect`/`i2cget`/`i2cset`/`i2cdump` intact!). Verify in both `build-openwrt.yml` and `build-local.sh`.
2. **Optimize `.github/workflows/build-openwrt.yml` caching (stay well under 10 GB repo limit!):**
   - Stop caching `openwrt/build_dir/toolchain-*` (`3.9 GB` uncompressed; `staging_dir/toolchain-*` is only `315 MB` and holds everything needed!).
   - Decouple `openwrt-tc-v3` and `openwrt-dl-v2` cache keys from `hashFiles('openwrt-port/config/**')` (key on `env.OPENWRT_COMMIT` so package toggles don't trigger 3 GB misses/re-uploads!).
   - Cache `openwrt/feeds/packages` keyed on `env.OPENWRT_COMMIT`.
   - Replace unconditional `1m34s` `rm -rf` disk cleanup with a conditional check (only prune if free space on `/` `< 25 GB`).
   - Update auto-prune prefixes to match (`openwrt-ccache-`, `openwrt-tc-v3-`, `openwrt-dl-v2-`, `openwrt-feeds-`, plus delete old `openwrt-tc-v2-`/`openwrt-dl-`).
3. **Disable unused kernel debug info:** Add `# CONFIG_KERNEL_DEBUG_INFO is not set` and `CONFIG_KERNEL_DEBUG_INFO_NONE=y` to `openwrt-port/config/gr6011-squashfs.config` (keep `CONFIG_DEVMEM` unset!).
4. **Update `scripts/build-local.sh`:** Use `rsync -a --checksum --delete` (fallback `cp -a`) so unchanged files keep old mtimes, export shared `CCACHE_DIR="${CCACHE_DIR:-$HOME/.cache/openwrt-ccache}"`, `CCACHE_SLOPPINESS=time_macros,file_macro`, `CCACHE_NOHASHDIR=true`.

**Checks:** `python3 -c 'import yaml; yaml.safe_load(open(".github/workflows/build-openwrt.yml"))'`, `bash -n scripts/build-local.sh`, confirm `CONFIG_PACKAGE_rtkfxs-selftest=y` preserved and `CONFIG_DEVMEM` unset, privacy grep.

**Output:** Commit & push `chore/ci-turbo`. Write report to `~/gr6011-workers/w2-ci-turbo/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
