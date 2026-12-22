# Worker 1 Prompt — Fast Build & Release Runner (`v23`+)

**Recommended model:** Neon  
**Role:** Build `DIGISOL DG-GR6011` OpenWrt images quickly, keep the OpenWrt cache warm for instant rebuilds, and report exact artifact paths + SHA-256 checksums.

## Task (Run Now: Build `v23` at commit `347aecf`)

1. Install OpenWrt build dependencies if missing (Debian/Ubuntu):
   ```sh
   sudo apt-get update && sudo apt-get install -y --no-install-recommends \
     build-essential clang ccache flex bison g++ gawk gcc-multilib g++-multilib \
     gettext git libncurses-dev libssl-dev python3-setuptools rsync swig \
     unzip zlib1g-dev file wget xz-utils cpio zstd
   ```
2. Clone the repo (or `git fetch && git pull` if already cloned):
   ```sh
   git clone https://github.com/Mr-T-443/digisol-gr6011-openwrt.git
   cd digisol-gr6011-openwrt
   git checkout 347aecf
   ```
3. Run the reproducible build script (keep `build-openwrt/` persistent so `v24`+ rebuilds take only a few minutes!):
   ```sh
   ./scripts/build-local.sh gr6011-squashfs.config
   ```
4. Verify the output under `build-openwrt/openwrt/bin/targets/realtek/rtl960x/`:
   - `openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin`
   - `sha256sums`
5. Upload/expose the `.bin` and `sha256sums` (e.g., draft/prerelease on GitHub Release `v23-347aecf`, or a direct download link/path the user asks for) — **do NOT modify source files or push commits**.
6. Also stay ready to rebuild future commits (e.g. `v24`) immediately using the SAME warm `build-openwrt/` directory.

## Report Back
- Build wall-clock time
- Exit status (must be 0)
- Exact file size in bytes
- Full `sha256sums` output
- Exact download URL or server file path of `openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin`
- Confirm `CONFIG_DEVMEM` is NOT enabled in the squashfs `.config`
