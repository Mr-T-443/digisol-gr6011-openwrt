# External Build Server Instructions (DG-GR6011 OpenWrt)

GitHub Actions auto-build on push is now disabled (manual `workflow_dispatch` only).

## Exact Build Steps (Linux x86_64/arm64 server)

```sh
git clone https://github.com/Mr-T-443/digisol-gr6011-openwrt.git
cd digisol-gr6011-openwrt
git checkout master   # current commit: see repo HEAD (v23+)
./scripts/build-local.sh gr6011-squashfs.config
```

### Required Build Dependencies (Debian/Ubuntu)
```sh
sudo apt-get update && sudo apt-get install -y --no-install-recommends \
  build-essential clang ccache flex bison g++ gawk gcc-multilib g++-multilib \
  gettext git libncurses-dev libssl-dev python3-setuptools rsync swig \
  unzip zlib1g-dev file wget xz-utils cpio zstd
```

### Artifacts to Return
From `build-openwrt/openwrt/bin/targets/realtek/rtl960x/`:
- `openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin`
- `sha256sums`

*(Subsequent rebuilds reuse `build-openwrt/openwrt/{dl,staging_dir,build_dir,.ccache}` and finish in a few minutes!)*
