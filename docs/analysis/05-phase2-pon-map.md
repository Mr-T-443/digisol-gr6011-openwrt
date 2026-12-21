# Phase 2: RTL9603CVD PON & GN25L95 Register Compatibility Map

Verified against stock `Linux-4.4.140` (`rtk_reg_t` table @ `0x806a5860..0x806adab0`, 1391 entries) and `open-dfp-34x-2c`'s Linux 6.18 driver (`drivers/net/pon/rtl9602c/rtl9602c-pon-regs.h`, `drivers/net/pon/gn25l95.c`).

## 1. Key Findings

- **GPON MAC (`0x700000–0x706c00`): 63 / 63 (100%) exact match!**
  - Every `RTL9602C_*` `#define` in the `0x700000–0x706fff` range exists at the **exact same offset** in `RTL9603CVD`'s `rtk_reg_t` (`0` missed!).
  - Full `RTL9603CVD` block counts: `0x700000` (9), `0x701000` (59), `0x702000` (3), `0x703000` (12), `0x704000` (17), `0x705000` (34), `0x706000` (18) = **152 registers**.
- **EPON MAC (`0x036000–0x0361b4`):** 69 registers present in `RTL9603CVD`.
- **PBO / Packet Buffer (`0xf00000–0xf15000`):**
  - `RTL9603CVD` has `0xf00000` (29), `0xf02000` (83), `0xf04000` (11), `0xf05000` (7), `0xf0a000` (39), `0xf0c000` (11), `0xf0d000` (7), plus extra `0xf12000–0xf15000` (57).
  - Offsets shifted relative to `RTL9602C` (only `RTL9602C_PKTBUF_US_FIFO_CFG = 0xf020f0` matches verbatim); the remaining 12 `RTL9602C_PONSCH_*` / `PKTBUF_THR_*` / `OMCI_OMCC_CFG` offsets need a clean remapping from `rtk_reg_t` during Phase 2.
  - Stock PBO DMA reserved RAM: `0x02f00000` (1 MiB DL), `0x03f00000` (1 MiB UL).
- **SerDes / Analog Block:** Moved from `0x022000` (`RTL9602C`) to `0x040000` (`RTL9603CVD`, 286 regs). Stock U-Boot env notes `sgmii_init=mw bb000084 00000044`, `fx1000_init=mw bb000084 00000048`.
- **Laser Driver / BOSA (`GN25L95`):**
  - Stock `config_hs.xml` reports `BOSA_VENDOR_NAME=Semtech`, `BOSA_PART_NUMBER=GN25L95`, `PON_MODE=2`.
  - `/var/config/rtkbosa_k.bin` is 1024 bytes of zeros — calibration lives inside the `GN25L95` internal EEPROM (`0x50` A0h / `0x51` A2h).
  - `open-dfp-34x-2c/linux/drivers/net/pon/gn25l95.c` (GPL-2.0, Linux 6.18) supports `GN25L95` with zero writes at probe, SFF-8472 `hwmon` DDM, `tx_disable` GPIO, and `pon_optics`.
  - **LIVE HARDWARE VERIFIED (OpenWrt v7 via `devmem`):**
    - Bus: `i2c_mst1` (`reg = <0xb4 0x4>`, `I2C_CONFIG = 0x23008`, `IND_ADR = 0xbc`, `IND_CMD = 0xc4`, `IND_RD = 0xcc`) with **`IO_MODE_EN` (`0x23014`) `BIT(12)` (`0x1000`)** — NOT `BIT(13)`.
    - ACK scan found **`0x50` (A0h) and `0x51` (A2h)** (`0x77` NACKs cleanly with `cmd=0x08`).
    - Live **A2h DDM** (`0x51[0x60..0x6f]`, verified twice identically): **`Temp = 31.27 °C` (`0x1f44`), `Vcc = 3.245 V` (`0x7ec0`), `Bias = 0.000 mA`, `Tx = 0.0 uW`, `Rx = 0.0 uW`, `Status = 0x80` (`TX_DISABLE` asserted — laser safely OFF)**, page select byte `0x7f = 0x02`.
    - v8 switches `&i2c_mst1` to `reg = <0xb4 0x4>` and sets `IO_MODE_EN` `BIT(12)` in `rtl9603d_i2c_init()` for native Linux `i2c-0` access.

## 2. Next Steps (Phase 2 Bring-Up)

1. Verify native Linux `i2c-0` (`i2cdetect -y -r 0` → `0x50`, `0x51`; `i2cdump -y 0 0x51 b`) in OpenWrt v8.
2. Confirm GR6011's actual `TX_DISABLE` and `LOS` GPIOs (never drive `TX_DISABLE` low without fiber/attenuator check).
3. Map the 12 shifted `RTL9603CVD` `0xf02xxx`/`0xf0axxx` PBO/PONMAC registers + `0x040000` PON SerDes init from stock `gr6011-vmlinux.bin`.
4. Port `gn25l95.c` + `pon_core` + `rtl9602c-gpon` (with `RTL9603CVD` PBO/SerDes delta) and add `reserved-memory` for PBO DMA.
5. Research clean-room EPON MAC/MPCP/OAM on `0x036000` (69 regs) using `odi-oss` / `rtl9602c-openwrt`.
