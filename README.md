# DIGISOL DG-GR6011 OpenWrt Port

From-scratch OpenWrt port for the **DIGISOL DG-GR6011** ONU (rebranded VSOL HG322G, `HW_PRIVATE_HWVER=HG-R14010G`, `HW_HWVER=V1.3`, Realtek RTL9607C/RTL9603CVD SoC).

## Phases
- **Phase 1 (in progress):** Bootable OpenWrt (`realtek/rtl960x`, Linux 6.18) with working Ethernet, SPI NOR flash, LEDs, and reset button.
- **Phase 2:** Native PON support (GPON + EPON) with Semtech `GN25L95` BOSA.
- **Phase 3:** Native FXS port + VoIP support (DUSLIC XS).

## Live-Silicon Verified Hardware Summary
See [docs/analysis/04-live-silicon-facts.md](docs/analysis/04-live-silicon-facts.md).

- **SoC:** Realtek RTL9603CVD / RTL9607C (dual-VPE MIPS interAptiv V2.0 @ 1050 MHz)
- **RAM:** **64 MiB DDR2 @ 525 MHz** (`0x4000000`)
- **Flash:** 16 MiB SPI NOR — Fudan Microelectronics `FMSH/A14018` (`FM25Q128`, 4 KiB erase)
- **Bootloader:** Preloader Bismarck3.5 + U-Boot 2011.12.NA (`9603CVD# `, load addr `0x81000000`, XIP flash `0xb4000000`)
- **LAN:** Single RJ45 port — switch port 3, internal PHY 3 (`lan1` in OpenWrt)
- **BOSA:** Semtech `GN25L95` (no proprietary Realtek `europa` driver needed)
- **Layout:** `boot` (160K), `env` (8K), `env2` (8K), `config` (848K JFFS2), `k0` (2560K), `r0` (6M), `r1` (6M), `opt3` (512K)

> **Safety:** Always back up the full 16 MiB SPI NOR flash and factory calibration before writing flash, and disconnect optical fiber before booting OpenWrt while optical TX control is unverified.

## Repository Layout
- `openwrt-port/` — Clean, reproducible OpenWrt port overlay (DTS, `phase1.patch`, config fragments)
- `.github/workflows/build-openwrt.yml` — Automated GitHub Actions build pinned to OpenWrt commit `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`
- `docs/` — Research, reverse engineering notes, and live-silicon facts
- `tools/` — Serial/telnet helper scripts

*(Stock dumps, firmware blobs, third-party research clones, and local build trees are gitignored and never committed.)*

## Building
Push changes under `openwrt-port/` or manually trigger **Build OpenWrt (DG-GR6011)** in GitHub Actions to download the compiled `initramfs-kernel.bin` artifact.
