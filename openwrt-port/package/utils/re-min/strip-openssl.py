#!/usr/bin/env python3
"""Switch OpenWrt feeds/telephony/libs/re (and baresip) from OpenSSL to libmbedtls.

Avoids compiling/linking libcrypto.so.3 (~3.6 MiB) + libssl.so.3 (~0.9 MiB) on
16 MiB SPI-NOR devices while keeping HMAC-SHA1/HMAC-SHA256/MD5/SHA1/SHA256 via
OpenWrt's already-installed libmbedcrypto.
"""
import pathlib
import re
import shutil
import sys


def patch_baresip_makefile(baresip_mk: pathlib.Path) -> None:
    if not baresip_mk.is_file():
        return
    bsrc = baresip_mk.read_text()
    borig = bsrc
    # Guarantee APK deps cover RE_LIBS when re-config.cmake links mbedcrypto/zlib/atomic.
    bsrc = re.sub(
        r'^(\s*DEPENDS:=)\+libre\s*$',
        r'\1+libre +libmbedtls +zlib +libatomic',
        bsrc,
        flags=re.M,
    )
    cmake_extra = (
        "\nCMAKE_OPTIONS += -DUSE_MBEDTLS=ON -DUSE_OPENSSL=OFF "
        "-DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON\n"
    )
    if "-DUSE_MBEDTLS=ON" not in bsrc:
        marker = "include $(INCLUDE_DIR)/cmake.mk\n"
        if marker not in bsrc:
            raise SystemExit(f"unexpected baresip Makefile format (missing cmake.mk): {baresip_mk}")
        bsrc = bsrc.replace(marker, marker + cmake_extra, 1)
    if bsrc != borig:
        baresip_mk.write_text(bsrc)
        print(f"strip-openssl.py: updated {baresip_mk} ({len(borig)} -> {len(bsrc)} B)")


if len(sys.argv) != 2:
    raise SystemExit("usage: strip-openssl.py <path-to-re-Makefile>")

mk = pathlib.Path(sys.argv[1])
if not mk.is_file():
    raise SystemExit(f"missing Makefile: {mk}")

patcher_src = pathlib.Path(__file__).resolve().with_name("patch-mbedtls.py")
if not patcher_src.is_file():
    raise SystemExit(f"missing companion script: {patcher_src}")

src = mk.read_text()
orig = src

res = re.sub(r'DEPENDS:=\+libopenssl\s+\+zlib', 'DEPENDS:=+libmbedtls +zlib +libatomic', src)
res = re.sub(r'DEPENDS:=\+zlib\s+\+libopenssl', 'DEPENDS:=+libmbedtls +zlib +libatomic', res)
res = re.sub(r'DEPENDS:=\+libopenssl\b', 'DEPENDS:=+libmbedtls +libatomic', res)
if '+libatomic' not in res:
    res = re.sub(r'(DEPENDS:=\+libmbedtls[^\n]*)', r'\1 +libatomic', res, count=1)

cmake_extra = (
    "\nCMAKE_OPTIONS += -DUSE_MBEDTLS=ON -DUSE_OPENSSL=OFF "
    "-DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON "
    "-DUSE_BFCP=OFF -DUSE_RTMP=OFF -DUSE_PCP=OFF\n"
)
if "-DUSE_MBEDTLS=ON" not in res:
    marker = "include $(INCLUDE_DIR)/cmake.mk\n"
    if marker not in res:
        raise SystemExit(f"unexpected re Makefile format (missing cmake.mk include): {mk}")
    res = res.replace(marker, marker + cmake_extra, 1)

patcher_dst = mk.parent / "patch-mbedtls.py"
shutil.copy2(patcher_src, patcher_dst)
patcher_dst.chmod(0o755)

if "define Build/Prepare" not in res:
    hook = (
        "\ndefine Build/Prepare\n"
        "\t$(call Build/Prepare/Default)\n"
        "\tpython3 $(CURDIR)/patch-mbedtls.py $(PKG_BUILD_DIR)\n"
        "endef\n"
    )
    eval_marker = "$(eval $(call BuildPackage,libre))"
    if eval_marker not in res:
        raise SystemExit(f"unexpected re Makefile format (missing BuildPackage eval): {mk}")
    res = res.replace(eval_marker, hook + "\n" + eval_marker, 1)

if res != orig:
    mk.write_text(res)
print(f"strip-openssl.py: updated {mk} ({len(orig)} -> {len(res)} B)")

# Also patch sibling feeds/telephony/net/baresip/Makefile so find_package(re) stays OpenSSL-free.
patch_baresip_makefile(mk.parent.parent.parent / "net" / "baresip" / "Makefile")
