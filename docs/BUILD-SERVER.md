# Local / External Build Server Guide (DG-GR6011 OpenWrt)

GitHub Actions auto-build on push is disabled (manual `workflow_dispatch` only). Use any Debian/Ubuntu `x86_64` or `arm64` build host with ~`25 GiB` free disk space.

## 1. Install Build Dependencies (Debian / Ubuntu)
```sh
sudo apt-get update && sudo apt-get install -y --no-install-recommends \
  build-essential clang ccache flex bison g++ gawk gcc-multilib g++-multilib \
  gettext git libncurses-dev libssl-dev python3-setuptools rsync swig \
  unzip zlib1g-dev file wget xz-utils cpio zstd
```

## 2. Clone & Build (Pinned OpenWrt `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`)
```sh
git clone https://github.com/Mr-T-443/digisol-gr6011-openwrt.git
cd digisol-gr6011-openwrt
git checkout master   # or the feature branch you are testing
./scripts/build-local.sh gr6011-squashfs.config
```

To pass a custom persistent work directory (keeps `dl/`, `staging_dir/`, `build_dir/`, and `.ccache` warm across builds):
```sh
./scripts/build-local.sh gr6011-squashfs.config /path/to/warm-build-openwrt
```

For RAM-boot diagnostics (includes `CONFIG_KERNEL_DEVMEM=y` and BusyBox `devmem`):
```sh
./scripts/build-local.sh gr6011-initramfs.config /path/to/warm-build-openwrt
```

## 3. Outputs & Sanity Checks
From `<workdir>/openwrt/bin/targets/realtek/rtl960x/`:
- `openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin` (or `*-initramfs-kernel.bin`)
- `sha256sums`

Verify before flashing:
1. Image size fits inside the `14.5 MiB` `firmware` partition (`0x100000..0xf80000`).
2. `grep '^CONFIG_DEVMEM\|^CONFIG_KERNEL_DEVMEM' <workdir>/openwrt/.config` returns nothing for `gr6011-squashfs.config`.
3. `sha256sum -c sha256sums` passes on the copied `.bin`.
4. Never commit build artifacts, `.bin` images, or extracted vendor blobs to git.
