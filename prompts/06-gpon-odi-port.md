# Task: Concrete port design — `AndreZiviani/odi-oss` GPON MAC + `omcid` onto OpenWrt `realtek/rtl960x` for RTL9607C (Phase 2)

Working directory: `/home/shuhaib/routerv1`.

## Context
- Goal: native, clean-room, upstream-friendly GPON support on DIGISOL DG-GR6011 (VSOL HG322G), SoC Realtek **RTL9607C** (RTL9602C sibling), OpenWrt main `realtek/rtl960x` subtarget (kernel 6.18) at `/home/shuhaib/routerv1/build/openwrt` (**READ-ONLY for you**).
- Must read:
  - `docs/research/01-pon-sota.md` — prior research recommending adapting `AndreZiviani/odi-oss` (GPL-2.0-or-later, Linux 6.18, RTL9602C GPON-only, ~9.6k LOC, data-driven `omcid` 99 MEs/941 attrs) onto OpenWrt's RTL960x switch regmap; vendor GPL drops are behavioral reference only (proprietary headers).
  - `docs/research/02-boot-bringup.md` and `docs/analysis/01-stock-firmware-240813.md` — stock PON stack, SerDes/lane init sequence, GPIOs, `pondetect`, BOSA/`rtkbosa`.
  - `research/odi-oss/` (cloned repo at commit `728c68d`), `research/uf-wifi-openwrt/` (RTL9607C rev A read-only GPON monitor, Linux 6.18.68; `openwrt/gpon/rtl9607c_gpon.c`, `reset_writer.c`, `BENCH.md`), `research/realtek-registers/` (`reglist-rtl9607c.csv`, `regfieldlist-rtl9607c.csv`, `tablelist-rtl9607c.csv`).
  - OpenWrt target driver code: `build/openwrt/target/linux/realtek/files-6.18/drivers/net/dsa/rtl960x/`, `files-6.18/drivers/net/ethernet/realtek/rtl960x_gmac.c`, `target/linux/realtek/patches-6.18/`, `target/linux/realtek/dts/rtl960x.dtsi` (switch `regmap` at `0x1b000000`, GIC shared IRQ 15, switch IRQ mask bits: 10 = GPON, 11 = EPON).
  - `research/realtek-user-sources/rtkbosa/` (GPL-2.0 userspace optical calibration tool) for Phase 2 optical bring-up.
- You may clone more repos into `research/` if needed (e.g. `jameywine/realtek-registers` diffs, `Anime4000/RTL960x` docs) and use `/tmp`. Do NOT modify `build/openwrt/`.

## Questions to answer / design deliverable
1. **Architecture & integration point**: How should a clean-room GPON MAC driver live in OpenWrt `realtek/rtl960x`? Compare options:
   (a) a `drivers/net/pon/rtl960x_gpon.c` platform driver in `files-6.18/` accessing the switch regmap via syscon/phandle (`switch0` node) or its own MMIO regmap at `0x1b000000`; 
   (b) mainline Linux `drivers/net/pon/`? Check what exists in Linux 6.18 upstream (pon/GTP? `drivers/net/wwan`? `net/psample`? none likely) and whether `odi-oss` uses a misc device / `netdev` / `omcid` protocol (netlink? ioctl? char dev?). Describe its actual uapi (headers shared with `omcid`), how `omcid` talks to the kernel, and how it maps GEM ports/T-CONTs into RTL960x DSA switch queues (32 T-CONTs, 128 queues on 9607C vs 17/65 on 9602C).
2. **Register compatibility RTL9602C → RTL9607C**: diff `odi-oss` register addresses/fields vs `research/realtek-registers/reglist-rtl9607c.csv` (all 66 GPON MAC offsets 0x700000–0x706fff matched; list any 9602C-only assumptions, differing reset/IRQ/clock bits, PON lane selector `0x270` [0x1f off → 0x08 GPON], `force125`, `GPON_RESET` 0x70000c bit0 / RST_DONE bit8, `GPON_VERSION=0x11110320`). Note any register width/endianness issues (RTL960x is MIPS BE; regmap `__raw`/LE? check how DSA driver does regmap and what `odi-oss` uses).
3. **IRQ / interrupt handling**: `odi-oss` IRQ setup vs OpenWrt RTL960x (shared GIC IRQ 15, switch IMS/IMR bits 10 GPON / 11 EPON, ACK semantics, threaded IRQ). Check `rtl960x_dsa.c` for how it requests/acks the switch IRQ and how to extend it cleanly (e.g., irq_chip or shared handler in a PON driver) without breaking DSA.
4. **SerDes / lane / optical init sequence** (bench-safe, fiber disconnected): exact sequence to bring up the GPON lane from OpenWrt (lane selector `0x270`, analog lock poll, `force125` release, GPON core reset/poll RST_DONE, `GPON_VERSION` check, `ponmisc` equivalents, Tx disable GPIO mapping for RTL9607C boards). Flag anything that stock `sdkinit.bin`/`gpon_init.bin` does that we must replicate vs avoid replaying RTL9602C blobs.
5. **Userspace `omcid`**: build system (CMake? Makefile? external deps?), config files expected (`/etc/omci/...`, XMLs?), how to package it in OpenWrt (Makefile, `omcid` init script, PLOAM/registration/MIB interaction, persistence of OMCI MIB state, GPON SN/password/LOID from config). How does `omcid` currently set up GEM ports / T-CONTs / queues — what needs adding for 32 T-CONTs / 128 queues / DSA queue mapping and VLAN flows (omci→switch)? What minimal subset is needed for Phase-2 goal "link up, register, get IP, pass traffic"?
6. **Phased milestones & tests**:
   - Stage 0 (bench, no fiber): GPON core probe, version read, lane lock/reset sequence; `RTK#`/dmesg evidence expected.
   - Stage 1: GPON MAC init + PLOAM up (O5) with a test OLT or real OLT; verify `GPON_VERSION=0x11110320`, lane lock, RST_DONE, ONU state O1→O5.
   - Stage 2: GEM/T-CONT + DSA switch fabric (tc-cont mapping, GEM→queue→port, VLAN), DHCP/data through `lan1`; OMCI baseline.
   - Stage 3: EPON support (separate native EPON MAC — outline only; EPON is a different MAC block, check what register windows/evidence exist).
   - Concrete test commands and pass/fail criteria, plus safety (Tx laser off until configured; fiber disconnected for Stage 0).
7. **Risks, license, upstream strategy**: GPL-2.0-or-later compatibility, clean-room vs vendor code, maintainability (avoid copying vendor blobs), and list of files to add (with proposed paths) as a skeleton diff plan.

## Constraints
- Write ONLY to `/home/shuhaib/routerv1/docs/research/04-gpon-odi-port.md` (create it). Temp files in `/tmp`; clones in `research/` only.
- Do NOT modify `build/openwrt/`, `firmware/`, `docs/` other than the deliverable, do NOT touch `/dev/ttyUSB0`, do NOT connect to the device, do NOT spawn tmux sessions.
- Cite exact file paths/lines/registers; distinguish `[verified]` from `[inferred]`.

## Deliverable
`/home/shuhaib/routerv1/docs/research/04-gpon-odi-port.md`: thorough engineering design + milestone plan + file-level skeleton. Print a short summary when done.

