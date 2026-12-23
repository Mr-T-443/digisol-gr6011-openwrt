#!/usr/bin/env python3
"""Disable OpenSSL in OpenWrt feeds/telephony/libs/re/Makefile for lean UDP SIP builds.

libre 4.9.0 supports -DUSE_OPENSSL=OFF cleanly (uses built-in hmac.c and TLS/AES stubs),
avoiding libcrypto.so.3 (~3.6 MiB) + libssl.so.3 (~0.9 MiB) on 16 MiB SPI-NOR devices.
"""
import pathlib
import re
import sys

if len(sys.argv) != 2:
    raise SystemExit("usage: strip-openssl.py <path-to-re-Makefile>")

mk = pathlib.Path(sys.argv[1])
if not mk.is_file():
    raise SystemExit(f"missing Makefile: {mk}")

src = mk.read_text()
orig = src

res = re.sub(r'DEPENDS:=\+libopenssl\s+\+zlib', 'DEPENDS:=+zlib', src)
res = re.sub(r'DEPENDS:=\+zlib\s+\+libopenssl', 'DEPENDS:=+zlib', res)
res = re.sub(r'DEPENDS:=\+libopenssl\b', 'DEPENDS:=', res)

cmake_extra = (
    "\nCMAKE_OPTIONS += -DUSE_OPENSSL=OFF -DUSE_MBEDTLS=OFF "
    "-DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON "
    "-DUSE_BFCP=OFF -DUSE_RTMP=OFF -DUSE_PCP=OFF\n"
)
if "-DUSE_OPENSSL=OFF" not in res:
    marker = "include $(INCLUDE_DIR)/cmake.mk\n"
    if marker not in res:
        raise SystemExit(f"unexpected re Makefile format (missing cmake.mk include): {mk}")
    res = res.replace(marker, marker + cmake_extra, 1)

if res != orig:
    mk.write_text(res)
print(f"strip-openssl.py: updated {mk} ({len(orig)} -> {len(res)} B)")
