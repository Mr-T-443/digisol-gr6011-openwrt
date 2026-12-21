# Research task: open-source PON (GPON + EPON) state of the art for Realtek RTL9607C (as of December 2026)

You are helping with an OpenWrt port to a DIGISOL DG-GR6011 ONU (a rebranded VSOL HG322G). Target SoC is Realtek RTL9607C (MIPS interAptiv, big-endian, 2 cores/4 threads, ~700-1150 MHz), 128 MB RAM, 16 MB SPI NOR flash, 1x GE LAN, 1x FXS, XPON (GPON + EPON dual mode).

Stock firmware is a Realtek "Luna" SDK build: Linux 4.4.140, loaded modules include `omcidrv.ko`, `pf_rt_fc.ko`, `epon_drv.ko`, `epon_mpcp.ko`, `epon_polling.ko`, userspace `omci_app`, `eponoamd`. The unpacked stock firmware (rootfs tree, DTB, kernel payload) is at `/home/shuhaib/routerv1/firmware/240813/` on this machine (read-only for you: do NOT modify anything outside `/home/shuhaib/routerv1/docs/research/`, `/home/shuhaib/routerv1/research/` and `/tmp`).

OpenWrt main already has a `realtek/rtl960x` subtarget for RTL9607C/RTL8198D with working GMAC + DSA switch, but NO PON support.

## What I need you to find out (web research + reading local files)

1. **Every known open-source / GPL / leaked RTL9607C Linux PON driver source.** 
   - e.g. `jameywine/GPL-for-GP3000` (Linux 5.10 vendor GPL source, "Formosa" SDK), any other Realtek GPL drops for RTL9607C/RTL8198D devices (BT-PON, Alphion, Eltex, TCL, Rotek, VSOL, Digisol...), Realtek SDK names seen in the wild ("Luna SDK", "Formosa", "rtl86900 SDK", "rtl9607c" BSP).
   - What exactly is inside: PON MAC driver files, PLOAM/OMCI/EPON MACP/OAM code, switch/GEM/T-CONT/flow tables, register headers (`rtl86900`, `rtl9607c`...). Quote concrete repo paths and commit hashes.
   - License terms (GPL-2.0? any restrictions?) and whether any of it is usable as reference or as a porting base for OpenWrt (GPL-2.0 is compatible with OpenWrt kernel patches).

2. **Current open-source PON stacks that could be reused or ported:**
   - `AndreZiviani/odi-oss` (RTL9602C / Lexra RLX5281 GPON+EPON stack, Linux 6.18, open omcid, PLOAM, FSM, switch CF/GEM tables) — status, license, how RTL9602C MAC compares to RTL9607C (same IP block? different?).
   - Any mainline Linux PON drivers (drivers/net/pon, net/pon?), `net: pcs`, `phylink` PON work, OpenWrt's PON efforts (EcoNet EN7528 GPON in g2425g-openwrt, Zyxel/EcoNet patches, `lantiq` pon, `mtk_eth` PON, `airoha` PON) and whether any generic PON framework exists.
   - Any 2025/2026 forum threads, GitHub repos, PRs, gists, blog posts, Chinese-language sources (CSDN, 恩山, right.com.cn, gitee, zhihu, coolapk etc.) about RTL9607C PON/OMCI/EPON open source or OpenWrt PON support.
   - Status of OpenWrt forum thread "Support for RTL9607C / RTL8198D Realtek SoC" regarding PON (posts after #60 — there are 140+ posts; the local dump `/home/shuhaib/routerv1/docs/forum-240741.txt` only has partial content, check it and the live thread).

3. **Register-level / reverse-engineering documentation** for RTL9607C PON and switch:
   - `svanheule.net/realtek`, jameywine's docs/site, ProMix0 repos, hack-gpon.org, Anime4000/RTL960x, the odi-oss docs, any leaked datasheets/register manuals.
   - How the RTL9607C PON block is addressed (base addresses, register windows, IRQs), how the vendor Linux 4.4 kernel wires it (we have kernel strings in `/home/shuhaib/routerv1/firmware/240813/uImage.kernel` — a raw MIPS kernel payload you may inspect read-only with `strings`, `grep`, etc.).
   - Differences between RTL9607C rev A and rev B, and between RTL9607C and RTL8198D PON blocks.

4. **Realistic paths to a native, upstream-friendly GPON + EPON stack on OpenWrt 6.18 for this SoC** — evaluate options with effort/risk/reward, and give a concrete recommended architecture:
   - (a) port vendor GPL PON MAC driver(s) to 6.18 as OpenWrt target patches;
   - (b) adapt odi-oss driver code;
   - (c) write clean-room driver from register docs;
   - and what to use for control plane (PLOAM/OMCI/EPON OAM): vendor userspace (binary blob `omci_app`/`eponoamd` from stock) vs odi-oss omcid/oamd vs custom.
   - Note any hardware init sequences ("sdkinit.bin"/"gpon_init.bin"-like replay blobs) that may be needed (BOSA/laser calibration, SerDes, RX/TX calibration).

## Deliverable

Write a thorough, well-structured Markdown document to `/home/shuhaib/routerv1/docs/research/01-pon-sota.md`:
- Executive summary with the recommended path and top 5 facts.
- Sections per topic above with exact URLs, repo names + file paths + commit hashes, dates, and short quotes/snippets as evidence.
- Clearly mark `[verified]` vs `[unverified/rumor]`.
- A "what I could not find / open questions" section.
- A list of the most promising local/remote source trees worth cloning next (URL + size estimate if known).

You may clone repos into `/home/shuhaib/routerv1/research/` to inspect them (keep total size reasonable, use `--depth 1`), and use `curl`/web search freely. Do not touch any other files or tmux sessions.

When finished, reply with a concise summary (<= 30 lines) and the path of the document.

