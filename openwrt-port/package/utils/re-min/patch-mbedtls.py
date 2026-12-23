#!/usr/bin/env python3
"""Patch extracted baresip/re v4.9.0 source for clean OpenWrt MbedTLS 3.6 builds."""
import pathlib
import re
import sys

MISSING_TLS_STUBS = """
/* gr6011: missing re_tls.h stubs in re v4.9.0 src/tls/stub.c */
int tls_set_certificate_chain_pem(struct tls *tls, const char *chain,
\t\t\t\t  size_t len_chain)
{
\t(void)tls;
\t(void)chain;
\t(void)len_chain;
\treturn ENOSYS;
}

int tls_set_certificate_chain(struct tls *tls, const char *path)
{
\t(void)tls;
\t(void)path;
\treturn ENOSYS;
}

int tls_verify_client(struct tls_conn *tc)
{
\t(void)tc;
\treturn ENOSYS;
}

void tls_enable_verify_client(struct tls *tls, bool enable)
{
\t(void)tls;
\t(void)enable;
}

int tls_set_resumption(struct tls *tls, enum tls_resume_mode mode)
{
\t(void)tls;
\t(void)mode;
\treturn ENOSYS;
}
"""


def patch_re_config(rc: pathlib.Path) -> None:
    rcs = rc.read_text()
    # Default installed re-config.cmake to MbedTLS and never auto-probe staging OpenSSL.
    rcs = rcs.replace(
        'option(USE_MBEDTLS "Enable MbedTLS" OFF)',
        'option(USE_MBEDTLS "Enable MbedTLS" ON)',
    )
    rcs = rcs.replace(
        'option(USE_OPENSSL "Enable OpenSSL" ${OPENSSL_FOUND})',
        'option(USE_OPENSSL "Enable OpenSSL" OFF)',
    )
    old_find = (
        'if(USE_MBEDTLS)\n'
        '  find_package(MBEDTLS)\n'
        'else()\n'
        '  find_package(OpenSSL "1.1.1")\n'
        'endif()'
    )
    new_find = (
        'if(USE_MBEDTLS)\n'
        '  if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/FindMBEDTLS.cmake")\n'
        '    find_package(MBEDTLS)\n'
        '  endif()\n'
        'endif()'
    )
    if old_find in rcs:
        rcs = rcs.replace(old_find, new_find, 1)
    elif 'FindMBEDTLS.cmake' not in rcs:
        raise SystemExit(f"patch-mbedtls.py: expected find_package(MBEDTLS/OpenSSL) block missing in {rc}")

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


def patch_re_source(root: pathlib.Path) -> None:
    patch_re_config(root / "cmake" / "re-config.cmake")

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

    stub = root / "src" / "tls" / "stub.c"
    st = stub.read_text()
    if "gr6011: missing re_tls.h stubs" not in st:
        stub.write_text(st.rstrip() + "\n" + MISSING_TLS_STUBS)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: patch-mbedtls.py <re-source-dir>")
    patch_re_source(pathlib.Path(sys.argv[1]))
    print(f"patch-mbedtls.py: patched {sys.argv[1]}")
