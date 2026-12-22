#!/usr/bin/env bash
set -euo pipefail

# Standalone local/server build script for DIGISOL DG-GR6011 OpenWrt (realtek/rtl960x).
# Matches .github/workflows/build-openwrt.yml exactly.
#
# Usage:
#   ./scripts/build-local.sh [gr6011-squashfs.config|gr6011-initramfs.config] [workdir]

CONFIG_FILE="${1:-gr6011-squashfs.config}"
WORKDIR="${2:-$PWD/build-openwrt}"
OPENWRT_COMMIT="b4e9ce1383970bbc50b59e082eefb453ff5f34e3"
REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OW="${WORKDIR}/openwrt"

mkdir -p "${WORKDIR}"
if [ ! -d "${OW}/.git" ]; then
  mkdir -p "${OW}"
  git -C "${OW}" init -q
  git -C "${OW}" remote add origin https://github.com/openwrt/openwrt.git
  git -C "${OW}" fetch --depth 1 origin "${OPENWRT_COMMIT}"
  git -C "${OW}" checkout -q FETCH_HEAD
else
  # Reset tracked files cleanly before re-applying port files
  git -C "${OW}" checkout -f -q "${OPENWRT_COMMIT}"
  git -C "${OW}" clean -fd -q target/linux/realtek/
fi

cmp -s "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtl9603d_epon.h" \
  "${REPO_ROOT}/openwrt-port/package/oamd/src/rtl9603d_epon.h"
cp -r "${REPO_ROOT}/openwrt-port/target/linux/realtek/"* "${OW}/target/linux/realtek/"
rm -rf "${OW}/package/oamd"
cp -r "${REPO_ROOT}/openwrt-port/package/oamd" "${OW}/package/oamd"

# Stage optional rtkfxs-selftest package (enable with CONFIG_PACKAGE_rtkfxs-selftest=y).
rm -rf "${OW}/package/utils/rtkfxs-selftest"
mkdir -p "${OW}/package/utils/rtkfxs-selftest/src"
cp -r "${REPO_ROOT}/openwrt-port/package/utils/rtkfxs-selftest/"*   "${OW}/package/utils/rtkfxs-selftest/"
cp "${REPO_ROOT}/tools/rtkfxs_selftest.c"   "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs_selftest.c"
cp "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"   "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs.h"
cmp -s "${REPO_ROOT}/tools/rtkfxs_selftest.c"   "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs_selftest.c"
cmp -s "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"   "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs.h"

# Stage optional baresip-mod-rtkfxs package (opt-in; do not force =y in config).
rm -rf "${OW}/package/baresip-mod-rtkfxs"
cp -r "${REPO_ROOT}/openwrt-port/package/baresip-mod-rtkfxs" "${OW}/package/baresip-mod-rtkfxs"
cp "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"   "${OW}/package/baresip-mod-rtkfxs/src/rtkfxs.h"
cmp -s "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"   "${OW}/package/baresip-mod-rtkfxs/src/rtkfxs.h"
cmp -s "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"   "${OW}/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"

git -C "${OW}" apply "${REPO_ROOT}/openwrt-port/phase1.patch"

if [ ! -d "${OW}/feeds/packages" ]; then
  (cd "${OW}" && ./scripts/feeds update packages)
fi
(cd "${OW}" && ./scripts/feeds install -p packages iperf3 i2c-tools)

# Fetch telephony feed only when a baresip package is opted in.
if grep -q '^CONFIG_PACKAGE_baresip' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}"; then
  if [ ! -d "${OW}/feeds/telephony" ]; then
    (cd "${OW}" && ./scripts/feeds update telephony)
  fi
  (cd "${OW}" && ./scripts/feeds install -p telephony baresip)
fi

cp "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}" "${OW}/.config"
printf 'CONFIG_DEVEL=y\nCONFIG_CCACHE=y\n' >> "${OW}/.config"
make -C "${OW}" defconfig
make -C "${OW}" download -j"$(nproc)"
make -C "${OW}" -j"$(nproc)" || make -C "${OW}" -j1 V=s

OUT="${OW}/bin/targets/realtek/rtl960x"
echo "=== BUILD COMPLETE ==="
ls -lh "${OUT}"
cat "${OUT}/sha256sums"
