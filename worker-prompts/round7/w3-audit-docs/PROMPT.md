# Worker 3 (Round 7): Full Public-Repo Privacy/History Audit + Complete Documentation & Optimization Backlog

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-audit-docs/`. Never touch `~/routerv1`, other worker folders, or live hardware (`<upstream-router>`, `192.168.3.1`, `<upstream-ip>`, `/dev/ttyUSB*`, relay).
> **Output:** Write full audit + exact findings + `git filter-repo` replacement plan to `~/gr6011-workers/w3-audit-docs/REPORT.md`. Push sanitized source/docs changes to branch **`chore/public-repo-scrub-and-docs`** (branched from `origin/feat/phase3-fxs-pcm @ 8b1327f`). **Never** push to `master` and **never** run `git push --force`.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Context
- **Phase 1 (Boot, SMP, L2, GbE `645/468/591 Mbps`, persistent flash): 100% DONE.**
- **Phase 2 (Native BSNL FTTH EPON, CTC `0x30`, `LLID`, `PBO_US`, `GN25L95`, VLAN `202` PPPoE, `101 Mbps`, 2.5h soak `0` deregs / `0` FEC / `ERR: 0`): 100% DONE.**
- **Phase 3 (FXS / `DUSLIC XS`): Stage 0 & 2 passed live on `v28` (`a83a81c`); `v29` (`w1-pcm-fix` + `w2-dxs-hwspi`) in progress.**
- Goal: Make the **entire public repo (`github.com/Mr-T-443/digisol-gr6011-openwrt`) 100% clean, generic, reproducible, and reusable** for ANY owner of a DIGISOL DG-GR6011 (or compatible `RTL9603CVD`/`RTL9601D-VD` hardware) — zero device-specific identifiers, creds, blobs, or stale docs!

## Your Tasks
1. **Exhaustive Privacy & Sensitivity Audit (Working Tree + ALL Git Branches + Full Git History):**
   - Scan every tracked file & every commit across `origin/master`, `origin/feat/phase3-fxs-pcm`, and all other remote branches for:
     - Hardcoded passwords / credentials / WiFi keys / SIP creds / PPPoE usernames / GitHub tokens / private keys.
     - Device-specific MAC addresses (e.g. any real `<vendor-oui>:...` or OLT port MACs — distinguish public vendor OUIs / broadcast / multicast / docs examples from real device MACs!).
     - Serial numbers, GPON SNs, LOIDs, PON IDs, `LLID` assignments specific to one OLT, `MAC_KEY`s, public IPs (`182.*`, `218.*`, etc.), ISP BRAS names, local hostnames/usernames/paths.
     - Binary artifacts, tarballs (already spotted: `tools/squashfs-tools.tar.gz` in commit `5f92140`), calibration blobs (`rtkbosa_k.bin`, `fw_dxs*`, `IBB12*`), dumps, photos.
     - Any hardcoded device-specific defaults in `openwrt-port/` code or scripts (confirm every device-specific value is dynamically read from `mtd3:config_hs.xml` or UCI!).
   - Write an exact **redaction & `git-filter-repo` manifest** in `REPORT.md` (file + commit + replacement string, plus exact dry-run-safe command the coordinator/user can approve and run to rewrite history). Do **NOT** execute history rewrite or force-push yourself.
2. **Sanitize HEAD on branch `chore/public-repo-scrub-and-docs`:**
   - Replace real device-specific MACs, public IPs, BRAS names, and device-specific captures in `README.md`, `docs/**`, `worker-prompts/**`, and `tools/**` with clear generic placeholders (`<FACTORY_LAN_MAC>`, `<CLONED_EPON_MAC>`, `<CLONED_WAN_MAC>`, `<OLT_MAC>`, `<ISP_BRAS>`, `<PUBLIC_IP>`).
   - Remove `tools/squashfs-tools.tar.gz` from HEAD (`git rm`) if still tracked.
   - Check `openwrt-port/` code/scripts/configs to ensure zero hardcoded device-specific data and zero `CONFIG_DEVMEM=y` in squashfs.
3. **Complete, Up-to-Date Generic Documentation Overhaul (replace stale text, no outdated claims!):**
   - Rewrite/update `README.md` + clean focused guides (reuse existing `docs/` structure, avoid bloat/duplication):
     - **Building from scratch** (both `scripts/build-local.sh` and `workflow_dispatch` CI, pinned OpenWrt commit, warm `ccache`).
     - **Installation & first boot** (UART/TFTP RAM-boot first, then persistent flash, SHA-256 readback, JFFS2 first-boot wait).
     - **Configuration** (generic UCI for EPON/GPON mode, optional `epon_mac`/`wan_mac` cloning, explicit `laser='1'` opt-in, VLAN PPPoE, `lan1` isolation, `192.168.3.1/24` default).
     - **Hardware compatibility & revision identification** (`RTL9603CVD`/`RTL9601D-VD` `0x96032000`, `FM25Q128A`, `GN25L95`, `PEF32001`/`IBB12`, `IO_GPIO_EN=0x3c`, `gpio0-2`, `IO_MODE_EN` `BIT(12)`/`BIT(14)`, `0x18009000` VoIP SPI, how to verify chip ID before flashing!).
     - **Backup, recovery & rollback** (stock `mtd0..mtd8` backup, returning to stock, U-Boot TFTP recovery, SOIC-8 clip fallback).
     - **Troubleshooting & known limitations** (port-binding MAC on PPPoE, `laser='0'` safety default, `devmem` omitted in squashfs, Phase 3 FXS status).
     - **Feature support & development status** (accurate table through `v28`: Phase 1 DONE, Phase 2 DONE + 2.5h soak verified, Phase 3 Stage 0 & 2 passed, Stage 3+ in progress).
   - **Add `docs/OPTIMIZATION-BACKLOG.md`:** measurable profiling & optimization plan (boot time / JFFS2, CPU / dual-VPE IRQ steering / GRO/RPS, RAM budget on `64 MiB`, flash footprint, packet latency / flow offloading, `oamd` & `baresip` RSS, power saving, kernel config pruning) with exact benchmark commands and before/after table template.
4. **Verify:** Check `git grep` on your branch confirms zero leftover real MACs/IPs/tokens/tarballs, all markdown internal links resolve, all `sh -n` scripts pass (if touched).
5. **Do NOT** modify `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c` (`w1`) or add `rtl9603d_dxs.c` (`w2`). Keep edits clean, boring, and modular.
