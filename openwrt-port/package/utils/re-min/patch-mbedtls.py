#!/usr/bin/env python3
"""Patch extracted baresip/re v4.9.0 source for clean OpenWrt MbedTLS 3.6 builds."""
import pathlib
import re
import sys


def patch_re_source(root: pathlib.Path) -> None:
    rc = root / "cmake" / "re-config.cmake"
    rcs = rc.read_text()
    if "list(APPEND RE_LIBS mbedcrypto)" not in rcs:
        # Must append AFTER `set(RE_LIBS ...)` and the `if(USE_OPENSSL) ... endif()` block.
        target = "if(USE_OPENSSL)\n  list(APPEND RE_LIBS OpenSSL::SSL OpenSSL::Crypto)\nendif()"
        if target not in rcs:
            raise SystemExit(f"patch-mbedtls.py: expected USE_OPENSSL RE_LIBS block missing in {rc}")
        rcs = rcs.replace(
            target,
            target + "\n\nif(USE_MBEDTLS)\n  list(APPEND RE_LIBS mbedcrypto)\nendif()",
            1,
        )
        rc.write_text(rcs)

    cm = root / "CMakeLists.txt"
    cms = cm.read_text()
    if "MBEDTLS_INCLUDE_DIRS" not in cms:
        old_inc = "${OPENSSL_INCLUDE_DIR} ${ZLIB_INCLUDE_DIRS}"
        if old_inc not in cms:
            raise SystemExit(f"patch-mbedtls.py: expected include dirs missing in {cm}")
        cms = cms.replace(old_inc, "${OPENSSL_INCLUDE_DIR} ${MBEDTLS_INCLUDE_DIRS} ${ZLIB_INCLUDE_DIRS}", 1)
        cm.write_text(cms)

    for rel in ("src/hmac/hmac_sha1.c", "src/md5/wrap.c", "src/sha/wrap.c"):
        p = root / rel
        t = p.read_text()
        t = t.replace("#include <mbedtls/error.h>\n", "")
        t = re.sub(
            r'DEBUG_WARNING\("(mbedtls_[^:]+): %s\\n",\s*mbedtls_high_level_strerr\(err\)\)',
            r'DEBUG_WARNING("\1: %d\\n", err)',
            t,
        )
        p.write_text(t)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: patch-mbedtls.py <re-source-dir>")
    patch_re_source(pathlib.Path(sys.argv[1]))
    print(f"patch-mbedtls.py: patched {sys.argv[1]}")
