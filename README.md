# DIGISOL DG-GR6011 OpenWrt Port

From-scratch OpenWrt (`Linux 6.18.68`, `realtek/rtl960x`) port for the **DIGISOL DG-GR6011** ONU (rebranded VSOL HG322G, `HW_PRIVATE_HWVER=HG-R14010G`, `HW_HWVER=V1.3`, PCB `M12.210005`, SoC silkscreen `RTL9601D`, chip id `0x96032000` / `RTL9603CVD`).

## Status
- **Phase 1 — DONE & PERSISTENT ON FLASH (`v15`/`v18`):**
  - Cold-booting straight from `0xb4100000` (zero TFTP) with dynamic `firmware` (`0x100000..0xf80000`, `14.5 MiB`) and writable JFFS2 `/overlay` (`8.8–8.9 MiB` free). `boot`/`env`/`env2`/`config`/`opt3` kept read-only.
  - **128 KiB L2 cache** enabled (`Config2 80001307 -> 80000347`).
  - **Dual-VPE MIPS MT SMP** (`CPU0` + `CPU1`, `697.95 BogoMIPS` each) via custom dual-bank `irq-rtl9603d-gisr.c` (`0x18003000`/`0x18003040`, `.irq_set_affinity`, `STATUSF_IP2` on `CPU1`).
  - **Ethernet (`lan1`, switch port 3 / PHY 3):** factory MAC `00:17:7c:cd:56:ea` auto-read from stock `mtd3:config_hs.xml`; peak `iperf3` **`645 Mbps` RX (4s) / `613 Mbps` RX (1s) / `468 Mbps` TX (4s) / `591 Mbps` Bidir**, `0/0/0/0` drops/errors, `0` `non-realtek`, steady `40.0 °C`.
- **Phase 2a–2c — LIVE (laser strictly OFF, no fiber attached):**
  - Native zero-phantom `i2c-0` (`mst1`, `IO_MODE_EN` `BIT(12)`, 5/5 scans `50: UU UU`, 0/560 phantoms).
  - Native Semtech `GN25L95` driver (`hwmon0`, SFF-8472 DDM, debugfs `a2`/`tables`/`eeblocks`).
  - `reserved-memory` PBO DMA windows (`0x02f00000` US, `0x03f00000` DS, 1 MiB each).
  - Real `RTL9603CVD` `SDS_CFG` (`0x1b000200 = 0x08`) wakes GPON MAC out of `0xca0eca0f` (`rst_done=1`, `rev=0x11110320`, `selftest=0x00000007`, `onu_ctrl=0x0000ff01` `O1_INITIAL`, `ds_los=0x00000100`).
  - Both PBO US & DS engines reach `INIT_DONE = 1` (`0x1bf02108 = 1`, `0x1bf0a0d8 = 1`).
  - Full `open-dfp-34x-2c` PON class live: `/sys/class/pon/pon0`, `/dev/pon0omci0` (`253:0`), `gem`, `pon` generic netlink family, plus read-only `/sys/kernel/debug/rtl9603d-pon/{status,epon}`.
  - **Remaining (fiber-gated):** `rtkbosa_k.bin` cold-boot loader in `gn25l95`, `TX_DISABLE_OPTIC` opt-in, full `O1→O5` activation + DSA port 4 offload, and clean-room EPON (`0x036000..0x0361b4`, `67/69` exact match).
- **Phase 3 (mapped, handset-gated):** MaxLinear DUSLIC XS (`0x18008000..0x180080e0`, standard PCM, GISR `17`, stock `fw_dxs-2.1.3.bin`).

## Verified Hardware Summary
- **SoC:** `RTL9601D` / `RTL9603CVD` (`0x96032000`, dual-VPE MIPS interAptiv V2.0 @ 1050 MHz, integrated 64 MiB DDR2 SiP @ 525 MHz)
- **Flash:** 16 MiB SPI NOR — `FM25Q128A` (`FMSH/A14018`, 4 KiB erase)
- **Bootloader:** Preloader Bismarck3.5 + U-Boot 2011.12.NA (`9603CVD# `, load addr `0x81000000`, XIP `0xb4000000`)
- **LAN:** Single RJ45 GbE — switch port 3, internal PHY 3 (`lan1` in OpenWrt)
- **BOSA / Laser Driver:** Semtech `GN25L95` (`TX_DISABLE` wired to SoC `TX_DISABLE_OPTIC` pad `WSDS_ANA_00` bit 13 / `WSDS_DIG_18` bit 11)
- **FXS / SLIC:** MaxLinear DUSLIC XS (`SLD3` / `RNTSA-09`, PCM IRQ 17)

> **Safety:** Always preserve the full 16 MiB SPI NOR backup (`boot`, `env`, `env2`, `config`, `opt3`). Never deassert `TX_DISABLE_OPTIC` without optical fiber or an attenuator attached.

## Docs
- [CHANGELOG-AND-NEXT-STEPS.md](docs/CHANGELOG-AND-NEXT-STEPS.md) — Full `v1`→`v19` changelog, recovery guide & prioritized next steps
- [04-live-silicon-facts.md](docs/analysis/04-live-silicon-facts.md) — Silicon facts, switch map, benchmarks (v6→v15)
- [05-phase2-pon-map.md](docs/analysis/05-phase2-pon-map.md) — GPON/PBO/SerDes register audit & live v16/v18 bring-up
- [06-phase2d-epon-and-phase3-fxs.md](docs/analysis/06-phase2d-epon-and-phase3-fxs.md) — EPON `0x036000` map, `rtkbosa_k.bin` loader sequence, and Phase 3 DUSLIC XS notes

## Building
Push changes under `openwrt-port/` (builds `initramfs`) or dispatch **Build OpenWrt (DG-GR6011)** with `config_file=gr6011-squashfs.config` in GitHub Actions (pinned to OpenWrt `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`).
