#!/usr/bin/env bash
set -euo pipefail

# Standalone local/server build script for DIGISOL DG-GR6011 OpenWrt (realtek/rtl960x).
# Matches .github/workflows/build-openwrt.yml and .github/workflows/weekly-release.yml.
#
# Usage:
#   ./scripts/build-local.sh [gr6011-gui-rb-voip-nofxs.config|gr6011-gui-rb-aio-fxs.config|gr6011-gui-rb-bare.config|gr6011-gui-bridge.config|gr6011-headless-bridge-bare.config|gr6011-media-converter.config|gr6011-initramfs.config] [workdir]

CONFIG_FILE="${1:-gr6011-gui-rb-voip-nofxs.config}"
WORKDIR="${2:-$PWD/build-openwrt}"
OPENWRT_COMMIT="${OPENWRT_COMMIT:-b4e9ce1383970bbc50b59e082eefb453ff5f34e3}"
LUCI_ONU_REPO="https://github.com/Mr-T-443/luci-app-onu.git"
REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OW="${WORKDIR}/openwrt"

export CCACHE_DIR="${CCACHE_DIR:-$HOME/.cache/openwrt-ccache}"
export CCACHE_SLOPPINESS="time_macros,file_macro"
export CCACHE_NOHASHDIR="true"
mkdir -p "${CCACHE_DIR}" "${WORKDIR}"

sync_dir() {
  local src="$1" dst="$2"
  if command -v rsync >/dev/null 2>&1; then
    mkdir -p "${dst}"
    rsync -a --checksum --delete "${src}/" "${dst}/"
  else
    rm -rf "${dst}"
    mkdir -p "$(dirname "${dst}")"
    cp -a "${src}" "${dst}"
  fi
}

stage_luci_app_onu() {
  local src_repo="${WORKDIR}/luci-app-onu-src"
  if [ ! -d "${src_repo}/.git" ]; then
    git clone --depth 1 "${LUCI_ONU_REPO}" "${src_repo}"
  else
    git -C "${src_repo}" fetch --depth 1 origin HEAD
    git -C "${src_repo}" reset --hard FETCH_HEAD
  fi
  rm -rf "${OW}/package/luci-app-onu"
  mkdir -p "${OW}/package/luci-app-onu"
  cp -a "${src_repo}/openwrt" "${src_repo}/src" "${src_repo}/root" "${src_repo}/htdocs" \
    "${OW}/package/luci-app-onu/"
}

if [ ! -d "${OW}/.git" ]; then
  mkdir -p "${OW}"
  git -C "${OW}" init -q
  git -C "${OW}" remote add origin https://github.com/openwrt/openwrt.git
  git -C "${OW}" fetch --depth 1 origin "${OPENWRT_COMMIT}"
  git -C "${OW}" checkout -q FETCH_HEAD
else
  git -C "${OW}" checkout -f -q "${OPENWRT_COMMIT}"
  git -C "${OW}" clean -fd -q target/linux/realtek/
fi

cmp -s "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtl9603d_epon.h" \
  "${REPO_ROOT}/openwrt-port/package/oamd/src/rtl9603d_epon.h"
sync_dir "${REPO_ROOT}/openwrt-port/target/linux/realtek" "${OW}/target/linux/realtek"
sync_dir "${REPO_ROOT}/openwrt-port/package/oamd" "${OW}/package/oamd"

# Stage optional rtkfxs-selftest package (enable with CONFIG_PACKAGE_rtkfxs-selftest=y).
mkdir -p "${OW}/package/utils/rtkfxs-selftest/src"
sync_dir "${REPO_ROOT}/openwrt-port/package/utils/rtkfxs-selftest" "${OW}/package/utils/rtkfxs-selftest"
mkdir -p "${OW}/package/utils/rtkfxs-selftest/src"
if command -v rsync >/dev/null 2>&1; then
  rsync -a --checksum "${REPO_ROOT}/tools/rtkfxs_selftest.c" "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs_selftest.c"
  rsync -a --checksum "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h" "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs.h"
else
  cp -a "${REPO_ROOT}/tools/rtkfxs_selftest.c" "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs_selftest.c"
  cp -a "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h" "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs.h"
fi
cmp -s "${REPO_ROOT}/tools/rtkfxs_selftest.c" "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs_selftest.c"
cmp -s "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h" "${OW}/package/utils/rtkfxs-selftest/src/rtkfxs.h"

# Stage lightweight pon-track CLI (zero external libs).
sync_dir "${REPO_ROOT}/openwrt-port/package/utils/pon-track" "${OW}/package/utils/pon-track"
sync_dir "${REPO_ROOT}/openwrt-port/package/utils/gr6011-tidy" "${OW}/package/utils/gr6011-tidy"

# Stamp edition marker for 99-gr6011 and gr6011-setup.
EDITION="${CONFIG_FILE#gr6011-}"
EDITION="${EDITION%.config}"
rm -rf "${OW}/files"
mkdir -p "${OW}/files/etc"
echo "${EDITION}" > "${OW}/files/etc/gr6011-edition"

# Stage optional baresip-mod-rtkfxs package (opt-in; do not force =y in config).
sync_dir "${REPO_ROOT}/openwrt-port/package/baresip-mod-rtkfxs" "${OW}/package/baresip-mod-rtkfxs"
if command -v rsync >/dev/null 2>&1; then
  rsync -a --checksum "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h" "${OW}/package/baresip-mod-rtkfxs/src/rtkfxs.h"
else
  cp -a "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h" "${OW}/package/baresip-mod-rtkfxs/src/rtkfxs.h"
fi
cmp -s "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h" "${OW}/package/baresip-mod-rtkfxs/src/rtkfxs.h"
cmp -s "${REPO_ROOT}/openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h" "${OW}/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"

git -C "${OW}" apply "${REPO_ROOT}/openwrt-port/phase1.patch"

# Apply GR6011-only kernel slimming fragment on release editions (leaves initramfs/other boards intact).
if [ "${CONFIG_FILE}" != "gr6011-initramfs.config" ]; then
  if [ -f "${REPO_ROOT}/openwrt-port/config/gr6011-kernel-slim.frag" ]; then
    cat "${REPO_ROOT}/openwrt-port/config/gr6011-kernel-slim.frag" >> "${OW}/target/linux/realtek/rtl960x/config-6.18"
  fi
  # Drop unused SPI-NAND feature on GR6011 SPI-NOR releases (removes ubi-utils ~225 KiB unpacked).
  sed -i 's/^FEATURES+=nand /FEATURES+=/' "${OW}/target/linux/realtek/rtl960x/target.mk"
  # Right-size GMAC rings for 64 MiB DDR2 / 128 KiB L2 (~1.5-1.8 MiB pinned RX SKB savings; >3 ms @ 1 Gbps).
  RX_RING="${GR6011_GMAC_RX_RING:-256}"
  TX_RING="${GR6011_GMAC_TX_RING:-512}"
  sed -i     -e "s/^#define RX_RING_SIZE[[:space:]]\+1024/#define RX_RING_SIZE\t\t${RX_RING}/"     -e "s/^#define TX_RING_SIZE[[:space:]]\+2048/#define TX_RING_SIZE\t\t${TX_RING}/"     "${OW}/target/linux/realtek/files-6.18/drivers/net/ethernet/realtek/rtl960x_gmac.c"
fi

# For pon-only builds, cleanly disable kernel FXS drivers in config-6.18 after applying phase1.patch.
case "${CONFIG_FILE}" in
  *nofxs*|*rb-bare*|*bridge*|*media-converter*)
  sed -i \
    -e 's/^CONFIG_REALTEK_RTL9603D_PCM=y$/# CONFIG_REALTEK_RTL9603D_PCM is not set/' \
    -e 's/^CONFIG_REALTEK_RTL9603D_DXS=y$/# CONFIG_REALTEK_RTL9603D_DXS is not set/' \
    -e 's/^CONFIG_REALTEK_RTL9603D_RTKFXS=y$/# CONFIG_REALTEK_RTL9603D_RTKFXS is not set/' \
    "${OW}/target/linux/realtek/rtl960x/config-6.18"
  ;;
esac

if [ ! -f "${OW}/feeds/packages/utils/i2c-tools/Makefile" ]; then
  (cd "${OW}" && ./scripts/feeds update packages)
else
  (cd "${OW}" && ./scripts/feeds update -i)
fi
(cd "${OW}" && ./scripts/feeds install -p packages iperf3 i2c-tools)
grep -q '^CONFIG_PACKAGE_sqm-scripts=y' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}" && (cd "${OW}" && ./scripts/feeds install -p packages sqm-scripts) || true
grep -q '^CONFIG_PACKAGE_https-dns-proxy=y' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}" && (cd "${OW}" && ./scripts/feeds install -p packages https-dns-proxy) || true
grep -q '^CONFIG_PACKAGE_chrony=y' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}" && (cd "${OW}" && ./scripts/feeds install -p packages chrony) || true
if grep -q '^CONFIG_PACKAGE_mosquitto-nossl=y' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}"; then
  python3 "${REPO_ROOT}/openwrt-port/package/utils/mosquitto-min/enable-ws-mbedtls.py" \
    "${OW}/feeds/packages/net/mosquitto/Makefile"
  (cd "${OW}" && ./scripts/feeds update -i)
  (cd "${OW}" && ./scripts/feeds install -p packages mosquitto libwebsockets)
fi
python3 "${REPO_ROOT}/openwrt-port/package/utils/i2c-tools-min/strip-python.py" \
  "${OW}/feeds/packages/utils/i2c-tools/Makefile"

if grep -q '^CONFIG_PACKAGE_luci' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}"; then
  stage_luci_app_onu
  if [ ! -f "${OW}/feeds/luci/collections/luci-light/Makefile" ]; then
    (cd "${OW}" && ./scripts/feeds update luci)
  fi
  (cd "${OW}" && ./scripts/feeds install -p luci luci-light)
  grep -q '^CONFIG_PACKAGE_luci-app-sqm=y' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}" && (cd "${OW}" && ./scripts/feeds install -p luci luci-app-sqm) || true
  grep -q '^CONFIG_PACKAGE_luci-app-https-dns-proxy=y' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}" && (cd "${OW}" && ./scripts/feeds install -p luci luci-app-https-dns-proxy) || true
fi

if grep -q '^CONFIG_PACKAGE_baresip=y' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}"; then
  if [ ! -f "${OW}/feeds/telephony/net/baresip/Makefile" ]; then
    (cd "${OW}" && ./scripts/feeds update telephony)
  fi
  python3 "${REPO_ROOT}/openwrt-port/package/utils/re-min/strip-openssl.py" \
    "${OW}/feeds/telephony/libs/re/Makefile"
  (cd "${OW}" && ./scripts/feeds update -i)
  (cd "${OW}" && ./scripts/feeds install -p telephony baresip)
fi
if grep -q '^CONFIG_PACKAGE_siproxd=y' "${REPO_ROOT}/openwrt-port/config/${CONFIG_FILE}"; then
  if [ ! -f "${OW}/feeds/telephony/net/siproxd/Makefile" ]; then
    (cd "${OW}" && ./scripts/feeds update telephony)
  fi
  (cd "${OW}" && ./scripts/feeds update -i)
  (cd "${OW}" && ./scripts/feeds install -p telephony siproxd)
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
