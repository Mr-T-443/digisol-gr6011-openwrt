# Worker 2 (Round 2): Static Pre-Build Audit of `v24` (`feat/v24-epon-oamd-dsa`)

> **Environment:** You are an **API-only LLM worker** with NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-epon-check/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Write full audit + fix list to `~/gr6011-workers/w2-epon-check/REPORT.md`. If you fix real bugs, push them to branch **`feat/v24-epon-oamd-dsa-fixes`** (branched from `origin/feat/v24-epon-oamd-dsa @ b2c498fc2d3ca0bbd3f8962fd0bfee489186722f`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- Target: `origin/feat/v24-epon-oamd-dsa @ b2c498fc2d3ca0bbd3f8962fd0bfee489186722f`.
- Separate friend's server will compile `v24` with `./scripts/build-local.sh gr6011-squashfs.config <BUILD_WORKDIR>` (OpenWrt `realtek/rtl960x`, Linux `6.18.68`, `mips_24kc_musl` BE).
- Live hardware runs `lan1` at `192.168.3.1/24` connected to your upstream router (`wan@eth0`). Losing `lan1` access on `v24` boot would force manual recovery upstairs.
- Live BSNL OLT uses **EPON CTC OAM (`OUI 11:11:11`)**, no `MAC_KEY`, cloned MAC `<CLONED_EPON_MAC>`, assigns LLID `<ASSIGNED_LLID>`.

## Your Tasks (Static Audit — NO OpenWrt Compile)
1. **OpenWrt Build-Blocker Audit on `b2c498f`:**
   - Check `openwrt-port/package/oamd/Makefile` (`PKG_NAME`, `PKG_VERSION`, `DEPENDS`, `Build/Compile`, `install`, `PKG_CONFIG_DEPENDS`, `libuci` linkage, `oamd.init` permissions/shebang/`USE_PROCD=1`).
   - Check `openwrt-port/package/oamd/src/Makefile` for cross-compile flags (`CC`, `CFLAGS`, `LDFLAGS`, `-luci`, `-Wall -Wextra`, musl compat headers, endianness on MIPS32r2 BE).
   - Check `openwrt-port/config/gr6011-squashfs.config` and `gr6011-initramfs.config` (`CONFIG_PACKAGE_oamd=y`, `CONFIG_DEVMEM` still unset in squashfs!).
   - Check `openwrt-port/phase1.patch` cleanliness and hunk headers against OpenWrt `b4e9ce1383970bbc50b59e082eefb453ff5f34e3` conventions.
2. **Safety & Boot-Regression Audit:**
   - Verify `oamd.init` does **NOT** enable the optical laser unless `uci get gr6011.pon.laser` is explicitly `'1'`.
   - Verify `PORT_PON=4` DSA bridge & `tag_rtl8_4ap.c` RX hook **cannot** drop/misroute `lan1` (`192.168.3.1/24`) packets, crash on NULL `skb->dev`, or panic when `pon0` is down/unregistered.
   - Verify `/dev/pon0epon` `ioctl` UAPI structs, `_Static_assert`s, locking, `copy_from_user`/`copy_to_user` bounds, and `epon_work` teardown (`cancel_work_sync` on remove).
   - Check `PBO_US_SIDVALID` (`0x1bf0218c`) & `DRN_CMD` (`0x1bf020f8`) usage: confirm no unbounded busy-wait loops and safe timeout handling.
3. **BSNL CTC OAM Readiness Check:**
   - Trace `oamd` startup → `/dev/pon0epon` → `epon_mac` → `LASR` magic → MPCP registration → CTC `OUI 11:11:11` discovery → `oamd -s` status output. Flag any mismatch with BSNL (`fec_us=0`, `fec_ds=0`, `"OLT provisions without authenticating: taken as accepted"`).
4. **Produce concise, prioritized fix list** (P0 = build/boot blocker, P1 = functional bug, P2 = cleanup). Fix any clear P0/P1 bugs on `feat/v24-epon-oamd-dsa-fixes` with minimal diffs, compile-check with host `gcc`/`clang` if available, and run `sh -n` on init scripts.
5. **Do NOT** commit dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`.
