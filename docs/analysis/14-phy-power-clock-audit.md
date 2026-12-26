# RTL9603CVD Unused Internal PHYs (`0..2`) & SoC Clock / Power-Down Audit

> **Scope:** Read-only static audit for **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, chip ID `0x96032000`, dual-VPE MIPS interAptiv @ `1050 MHz`, `64 MiB` DDR2 SiP, `16 MiB` SPI NOR, OpenWrt `Linux 6.18.68`, `mips_24kc_musl` BE).
> **Base commit:** `master@6a08e5a` (branch `perf/unused-phy-pdown`).
> **Hardware safety:** Zero live hardware, UART, SSH, or register writes were executed for this audit. All unverified clock-gate bits are explicitly marked **UNVERIFIED** — never guessed.

---

## 1. Protected Resources (NEVER Modify)

| Resource | Physical / Logical ID | Reason Protected | Primary Evidence |
|---|---|---|---|
| **`lan1` Ethernet port** | Switch port **`3`**, internal PHYAD **`3`** | Only wired RJ45 GbE port on DG-GR6011; sole management/LAN uplink | `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts:295-298,331`; `docs/analysis/04-live-silicon-facts.md:18,66` |
| **Hard laser gate** | `gpio0-2` (`tx-disable-gpios`, `GPIO_ACTIVE_HIGH`) + `WSDS_ANA_00` `BIT(13)` | Safety interlock for `Semtech GN25L95` optical transmitter (`HIGH` = laser OFF) | `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts:64-65`; `docs/analysis/05-phase2-pon-map.md:82,91-92` |
| **Switch core global power / reset** | `switch0` (`0x1b000000`), CPU port `5` (`gmac0`), PON port `4` (`pon0`) | Disabling or resetting `switch0` drops `lan1`, `pon0`, and CPU tag framing | `openwrt-port/phase1.patch:105-136`; `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts:313-342` |
| **Packet buffer clock gate** | `SYSCTL_BLOCK_EN` (`0x1800063c`) `BIT(5)` (`PKTBUF`) | Live `v12` value `0x065C07F0`; reading PBO `0x1bf00000` with `BIT(5)=0` hangs the bus | `docs/analysis/05-phase2-pon-map.md:70,81` |
| **I2C master 1 (`GN25L95` DDM)** | `IO_MODE_EN` (`0x1b023014`) `BIT(12)` | Required for `gn25l95` DDM (`0x50`/`0x51`) and cold-boot calibration | `docs/analysis/04-live-silicon-facts.md:148-152`; `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts:344-369` |

---

## 2. Verified vs Unverified Register Map

Switch core base is `0x1b000000` (KSEG1 `0xbb000000`); SoC sysctl base is `0x18000000` (KSEG1 `0xb8000000`).

### 2.1 Switch Core, PHY Wrapper, Pinmux & Optical Registers

| Phys Addr (Offset) | Name | Value / Bits | Status | Evidence |
|---|---|---|---|---|
| `0x1b0000ec` (`+0x0ec`) | `WRAP_GPHY_MISC` | `RTL960X_PHY_PATCH_DONE` (live `0x1`); enables SoC MDIO/PHY access | **VERIFIED** | `openwrt-port/phase1.patch:108,283-288`; `docs/analysis/04-live-silicon-facts.md:104` |
| `0x1b000198 + 4*p` (`+0x198`) | `FORCE_P_ABLTY(p)` | 6 ports (`0..5`); `p=5 -> 0x1ac` | **VERIFIED** | `openwrt-port/phase1.patch:109`; `docs/analysis/04-live-silicon-facts.md:105` |
| `0x1b0001dc + 4*p` (`+0x1dc`) | `ABLTY_FORCE_MODE(p)` | 6 ports (`0..5`); `p=5 -> 0x1f0` (`0xffff`) | **VERIFIED** | `openwrt-port/phase1.patch:110`; `docs/analysis/04-live-silicon-facts.md:106` |
| `0x1b02303c` (`+0x2303c`) | `CPU_TAG_INSERT_CTRL` | `BIT(0)` (live `0x1`) | **VERIFIED** | `openwrt-port/phase1.patch:111`; `docs/analysis/04-live-silicon-facts.md:107` |
| `0x1b023040` (`+0x23040`) | `CPU_TAG_AWARE_CTRL` | `BIT(0)` (live `0x1`) | **VERIFIED** | `openwrt-port/phase1.patch:112`; `docs/analysis/04-live-silicon-facts.md:108` |
| `0x1b027000 + 4*(p/2)` (`+0x27000`) | `PORT_ISOLATION(p)` | Packed: 2 ports/word, 12-bit mask, shift `12*(p%2)` | **VERIFIED** | `openwrt-port/phase1.patch:113-114,189-225`; `docs/analysis/04-live-silicon-facts.md:110` |
| `0x1b01713c + 4*p` (`+0x1713c`) | `MSTI_CTRL(p)` | 4 MSTIs × 2b/port (live `0xff`) | **VERIFIED** | `openwrt-port/phase1.patch:115`; `docs/analysis/04-live-silicon-facts.md:111` |
| `0x1b01100c + 4*p` (`+0x1100c`) | `ACCEPT_MAX_LEN(p)` | 14-bit max frame length/port | **VERIFIED** | `openwrt-port/phase1.patch:116`; `docs/analysis/04-live-silicon-facts.md:112` |
| `0x1b00003c` (`+0x03c`) | `IO_GPIO_EN_BANK0` | `gpio0` pins `0..31` (`gpio0-2` = `TX_DISABLE`) | **VERIFIED** | `openwrt-port/phase1.patch:998`; `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts:308-311` |
| `0x1b000040` / `0x1b000044` | `IO_GPIO_EN_BANK1/2` | `gpio1` (`32..63`), `gpio2` (`64..95`) | **VERIFIED** | `openwrt-port/phase1.patch:1012-1020` (`reg_offset = pin / 32 * 4`) |
| `0x1b000200` (`+0x200`) | `SDS_CFG` | `[4:0]`: `0x1f`=OFF, `0x0c`=EPON, `0x08`=GPON, `0x04`=1G fiber | **VERIFIED** | `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c:68-73` |
| `0x1b023014` (`+0x23014`) | `IO_MODE_EN` | `BIT(12)` = `i2c_mst1` (`GN25L95`); `[14:13] -> BIT(14)` = VoIP/SLIC on `0x96030003` (U-Boot `0x000000c0`) | **VERIFIED** | `docs/analysis/08-phase3-fxs-pcm-map.md:99-116`; `docs/analysis/04-live-silicon-facts.md:45,152` |
| `0x1b040000` | `WSDS_ANA_00` | `BIT(13)` `TX_DISABLE_OPTIC` (live `0x00002008` w/ laser OFF) | **VERIFIED** | `docs/analysis/05-phase2-pon-map.md:82,91` |
| `0x1b040038` | `WSDS_DIG_02` | `BIT(10)` `REG_EN_PDOWN_BEN` (live `0x00000D00`) | **VERIFIED** | `docs/analysis/05-phase2-pon-map.md:84`; `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c:1162` |
| `0x1b040090` | `WSDS_DIG_18` | `BEN_OE`, `TX_DISABLE_OPTIC_OE` (live `0x00000000`) | **VERIFIED** | `docs/analysis/05-phase2-pon-map.md:85` |

### 2.2 SoC Clock / IP-Enable / Reset Registers

| Phys Addr | Name | Observed Baseline | Verified Bits | Unverified / Unknown Bits | Evidence |
|---|---|---|---|---|---|
| `0x18000600` | `ip_en_rst` (`RTL9603D_IP_EN_RST_PHYS`) | U-Boot: `0xf000ffff` | Stock VoIP/PCM enable sequence sets `BIT(26) \| 0x00001805` (`BIT(26)`, `BIT(12)`, `BIT(11)`, `BIT(2)`, `BIT(0)`). `BIT(26)=0` at U-Boot baseline. | **UNVERIFIED:** Exact bit assignments for **USB**, **PCIe0/1**, **isolated PCM** (without VoIP-SPI or shared blocks), and all remaining bits in `0xf000ffff`. Stock `USB_disable.sh` writes `0xb8000600` & `0xb800063c` without bit documentation in this repo. | `docs/analysis/04-live-silicon-facts.md:47`; `docs/analysis/08-phase3-fxs-pcm-map.md:117`; `docs/analysis/03-hardware-map-static.md:285`; `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c:60-65`; `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c:54-56` |
| `0x18000604` | *(adjacent sysctl word)* | U-Boot: `0x0034a104` | None documented | **UNVERIFIED:** Full word undocumented in repo. Do not modify. | `docs/analysis/04-live-silicon-facts.md:47` |
| `0x1800063c` | `SYSCTL_BLOCK_EN` (`ip_en_rst1`) | U-Boot & live `v12`: `0x065c07f0` | **`BIT(5)` (`PKTBUF`) = `1` MUST stay enabled** (bus hang if `0` when probing PBO `0x1bf00000`). | **UNVERIFIED:** Exact bit assignments for USB, PCIe, NAND/ECC, UART1, PCM/VoIP, or unused GPHYs in `0x065c07f0`. Do not clear blindly. | `docs/analysis/04-live-silicon-facts.md:48`; `docs/analysis/05-phase2-pon-map.md:70,81`; `docs/analysis/03-hardware-map-static.md:285` |
| `0x18000640` | *(adjacent sysctl word)* | U-Boot: `0x00000000` | None documented | **UNVERIFIED:** Full word undocumented in repo. Do not modify. | `docs/analysis/04-live-silicon-facts.md:48` |
| `0x18000504` | *(PCIe HW reset reg)* | Not live-probed on OpenWrt | Stock kernel `0x801a4f68` uses `BIT(24)` (PCIe0) and `BIT(21)` (PCIe1) (`[V-stock]`). | **UNVERIFIED on OpenWrt / `RTL9603CVD`:** Whether holding these bits asserted saves power or affects any shared reset/bus logic. | `docs/analysis/03-hardware-map-static.md:286` |
| `0x18000380` / `0x18000388` | *(CMU regs)* | Not live-probed on OpenWrt | Referenced by stock `etc/scripts/CMU_8.sh`. | **UNVERIFIED:** Bit layout not documented in repo. Do not modify. | `docs/analysis/03-hardware-map-static.md:284` |
| `0x18008000..0x180080e0` | `pcm0` controller | Stock/OpenWrt verified | Standard PCM DMA controller, GISR IRQ `17`. | **Caveat:** Clearing `PCMCR` (`pcm_off`) triggered the `0xf1f1` VoIP-SPI wedge on `v37` (`pcm_idle` keeps `PCMCR` clocked with `0` IRQs/s). | `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c:56-57`; `docs/analysis/10-phase3-dxs-spi-protocol.md:148` |
| `0x18009000..0x1800901c` | `dxs0` VoIP HW SPI | Stock/OpenWrt verified | Dedicated HW SPI master (`SPICNR`..`SPITCALR`); separate from SPI NOR (`0x18001200`). | Independent clock-gate bit (separate from `0x18000600` `0x1805 \| BIT(26)`) is **UNVERIFIED**. | `docs/analysis/10-phase3-dxs-spi-protocol.md:16-30`; `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c:54-56` |

### 2.3 Internal GPHY MDIO Clause 22 Registers (IEEE 802.3 Standard)

| MDIO Reg | Name | Relevant Bits | Status | Notes |
|---|---|---|---|---|
| `0` | `MII_BMCR` | `BIT(15)` `0x8000` = `BMCR_RESET` (DO NOT set)<br>`BIT(12)` `0x1000` = `BMCR_ANENABLE`<br>`BIT(11)` `0x0800` = **`BMCR_PDOWN`**<br>`BIT(9)` `0x0200` = `BMCR_ANRESTART` | **VERIFIED** (IEEE 802.3 standard) | Live accessibility of internal PHYADs **`0..2`** on `RTL9603CVD` is **UNVERIFIED** (stock `diag` returned `"port is out of range!"` for ports `0..2`, whereas port `3` returned `BMSR = 0x79A9`; `docs/analysis/04-live-silicon-facts.md:18`). |
| `1` | `MII_BMSR` | `BIT(2)` `0x0004` = `BMSR_LSTATUS` | **VERIFIED** | Read-only link status sanity check (PHY `3` reads `0x79A9` with link up). |
| `2` / `3` | `MII_PHYSID1/2` | 32-bit OUI/model | **VERIFIED** | Returns `0x0000` or `0xffff` if PHYAD is fused off, unclocked, or absent on MDIO bus. |
| Indirect `0x60a412..0x63a412` | Realtek vendor GPHY page reg | Used by stock `set_lan_ge_to_fe.sh` & `low_power.sh` | **UNVERIFIED** (generic 4-port SDK stub) | Documented in `docs/analysis/03-hardware-map-static.md:212`. Do **not** assume layout matches `RTL9603CVD` without live silicon readback. |

> **Why PHYs `0..2` must be probed before any write:** `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts:295-298` only registers `PHY_C22(3, 3)` under `&mdio_ctrl`, and `openwrt-port/phase1.patch:286-288` sets `RTL960X_PHY_PATCH_DONE` in `WRAP_GPHY_MISC` (`0x1b0000ec`) before probing PHYs. Because stock `diag` rejected ports `0..2`, it is currently **unknown** whether internal PHYs `0..2` are:
> 1. Powered up and idle (drawing analog/bias/AFE current — candidate for `BMCR_PDOWN`),
> 2. Already powered down by preloader/U-Boot (`BMCR & 0x0800 != 0`), or
> 3. Fused off / unmapped on the `RTL9601D-VD` LQFP-128 die (reading `0x0000` or `0xffff`).

---

## 3. Safe `BMCR_PDOWN` Sequence (PHYs `0..2` ONLY)

This sequence is **read-only audited here**; `tools/gr6011_phy_audit.sh` implements strictly the read-only `status` and `--dry-run` / `--plan` stages and **never writes MDIO or registers**. If a future bench build adds controlled execution with UART recovery attached, it **must** enforce every step below:

### 3.1 Hard Pre-Conditions & Guards
1. **Target allowlist:** `PHYAD` strictly in `{0, 1, 2}`.
   - **Hard reject:** `PHYAD == 3` (`lan1`), port `4` (`pon0`), port `5` (CPU/`gmac0`), `tx-disable` / `gpio0-2` / laser controls, and `switch0` global power/reset.
2. **Active link / traffic safety snapshot (before touching anything):**
   - Confirm `lan1` (`PHY 3`) carrier = `1`, expected speed/duplex (`1000`/`Full` or bench cable speed), zero error/drop spikes.
   - Confirm `pon0` operstate/carrier (if on fiber) and `tx-disable` state unchanged.
   - Record baseline `thermal_zone0` temperature (`/sys/class/thermal/thermal_zone0/temp`).
3. **Read-only discovery via `tools/gr6011_phy_audit.sh --plan`:**
   - Read `MII_PHYSID1` (`reg 2`), `MII_PHYSID2` (`reg 3`), `MII_BMSR` (`reg 1`), and `MII_BMCR` (`reg 0`) for each PHY in `0 1 2`.
   - If `PHYSID1/2` or `BMCR` reads `0x0000` or `0xffff` (or read fails): **`SKIP`** (absent/fused/inaccessible; never write!).
   - If `(orig_bmcr & 0x0800) != 0`: **`ALREADY_PDOWN`** (no-op; never write!).
   - If `(orig_bmsr & 0x0004) != 0`: **`ABORT`** — unexpected active link on an unused port!

### 3.2 Read-Modify-Write Procedure (One PHY at a Time)
For each eligible PHY `p` in `0`, then `1`, then `2` (never batch all 3 blindly on the first test):
1. Save exact original register value `orig_bmcr[p]`.
2. Compute **`new_bmcr = (orig_bmcr[p] | 0x0800) & 0xffff`** (`BMCR_PDOWN = BIT(11)`).
   - Never clear other bits (e.g., preserve `BMCR_ANENABLE` `0x1000`, speed/duplex bits).
   - Never set `BMCR_RESET` (`0x8000`).
3. Write `new_bmcr` to Clause 22 `MII_BMCR` (`reg 0`) of PHY `p`.
4. Read back `MII_BMCR` (`reg 0`) of PHY `p` and verify **`(rb & 0x0800) == 0x0800`** and **`(rb & ~0x0800) == (orig_bmcr[p] & ~0x0800)`**.
5. **Post-step PHY `3` (`lan1`) safety check:**
   - Verify `lan1` carrier remains `1`, link speed unchanged, ping/`iperf3` clean with `0` drops and `ERR: 0` in `/proc/interrupts`.
   - Verify `pon0` state and `oamd` (`OPERATIONAL`, `0` deregs) unchanged (detects any shared analog/bias rail coupling).
   - If any anomaly occurs, **immediately execute Section 6 (Rollback)** and stop testing further PHYs.
6. Repeat A/B thermal + wall-meter measurement after stabilization (e.g., 5–10 min idle).

### 3.3 Example `BMCR_PDOWN` Bit Math
| Original `BMCR` | `BMCR \| 0x0800` (Power-Down) | Meaning |
|---|---|---|
| `0x1140` | `0x1940` | Common GbE default: `ANENABLE` (`0x1000`) + `FULLDPLX` (`0x0100`) + `SPEED1000` (`0x0040`) preserved; `PDOWN` (`0x0800`) set |
| `0x3100` | `0x3900` | Common FE default: `SPEED100` (`0x2000`) + `ANENABLE` (`0x1000`) + `FULLDPLX` (`0x0100`) preserved; `PDOWN` (`0x0800`) set |
| `0x0000` | `0x0800` | Only valid if `PHYSID1/2` proves PHY is present (not fused/unmapped) |
| `0x1940` | `0x1940` (no-op) | Already powered down (`BIT(11)` already set) |

---

## 4. Unused SoC Blocks Audit

> Note on parent DTSI: `rtl9607_digisol_dg-gr6011.dts:5` includes `"rtl9607c-vb.dtsi"`, which resides in the pinned upstream OpenWrt build tree (outside this repo). Entries below mark parent-DTSI defaults explicitly rather than guessing uninspected nodes.

| SoC Block | DTS Status (`rtl9607_digisol_dg-gr6011.dts`) | Kernel / Config Status | Clock / Reset Bits | Safe Action |
|---|---|---|---|---|
| **Internal GPHYs `0..2`** | Not in `&mdio_ctrl` (only `PHY_C22(3, 3)` at line `297`); `rtl9603d_switch_info.num_ports = 6` (`phase1.patch:106`) | Switch DSA driver handles `port@3`, `port@4`, `port@5`; PHYs `0..2` untouched | Clause 22 `BMCR_PDOWN` (`BIT(11)` `0x0800`, **standard**); live PHYAD `0..2` access **UNVERIFIED** | Run `tools/gr6011_phy_audit.sh --plan` on bench build; probe `PHYSID1/2`/`BMCR` first, then A/B `BMCR_PDOWN` one PHY at a time |
| **PCIe0 / PCIe1 & PHYs** | **Deleted:** `/delete-node/ &pcie0; &pcie1; &pcie0_phy; &pcie1_phy;` (lines `16-19`) | `config-6.18` enables `CONFIG_PHY_RTK_PCIEPHY=y` (`phase1.patch:963`); **disabled** on GR6011 release builds via `gr6011-kernel-slim.frag:7-9` (`PCI`, `PCIE_REALTEK`, `PHY_RTK_PCIEPHY` not set) | Stock `0x18000504` `BIT(24)`/`BIT(21)` (`[V-stock]`); `0x18000600`/`0x1800063c` bits **UNVERIFIED** | Keep deleted/unset. Note `gpio1-7` (`led_internet`) overlaps unused `pcie1` reset (`dts:135`). Do **not** touch `0x18000600`/`0x1800063c` bits until register docs or isolated bench test confirms mapping |
| **USB host / PHY** | Not declared in board DTS (no USB port on PCB; parent `rtl9607c-vb.dtsi` not in this repo) | No USB packages/options enabled in `gr6011-media-converter.config` or `phase1.patch` | Stock `USB_disable.sh` writes `0xb8000600` & `0xb800063c`, **exact bits UNVERIFIED** in this repo | Confirm via live `initramfs` read of `0x18000600`/`0x1800063c` and verify USB PHY bit definitions before any clock-gate write |
| **PCM (`pcm0` @ `0x18008000`)** | `status = "okay"` in board DTS (lines `70-79`) | `config-6.18`: `CONFIG_REALTEK_RTL9603D_PCM=y` (`phase1.patch:972`); **disabled** on `hl-mc` (`gr6011-media-converter.config:57`). On FXS builds, `pcm_idle` keeps `PCMCR` clocked with `0` IRQs/s (`OPTIMIZATION-BACKLOG.md:145,151`) | `0x18000600` `BIT(26) \| 0x00001805` shared with VoIP-SPI (**VERIFIED** stock enable mask); isolated PCM-only gate bit **UNVERIFIED** | On `hl-mc`, consider `status = "disabled"` overlay/DTS cleanup in a separate change if desired; do **not** clear `0x18000600` `0x1805` blindly (shared with `dxs0` / possibly other blocks) |
| **VoIP HW SPI (`dxs0` @ `0x18009000`)** | `status = "okay"` in board DTS (lines `82-88`) | `config-6.18`: `CONFIG_REALTEK_RTL9603D_DXS=y`, `RTKFXS=y` (`phase1.patch:973-974`); **disabled** on `hl-mc` (`gr6011-media-converter.config:56,58`) | Shares `0x18000600` `BIT(26) \| 0x00001805` check (`rtl9603d_dxs.c:54-56`); independent gate bit **UNVERIFIED** | Same as `pcm0`: driver already performs zero MMIO writes at probe and is compiled out on `hl-mc`. Do **not** toggle `0x18000600` without isolated verification |
| **SPI-NAND / ECC (`&snand`, `&ecc0`)** | `status = "disabled"` (lines `230-238`) | `config-6.18`: `CONFIG_MTD_SPI_NAND=y` (`phase1.patch:956`); **disabled** in `gr6011-kernel-slim.frag:10-16` (`MTD_SPI_NAND`, `SPI_REALTEK_SNAND`, `MTD_NAND_CORE`, `MTD_NAND_ECC*`, `UBI`, `UBIFS`) | Clock-gate bits in `0x18000600`/`0x1800063c` **UNVERIFIED** | Already disabled in DTS and stripped from release kernel |
| **UART1 (`&uart1`)** | Interrupt remapped to `<50>` (lines `189-192`); inherits disabled status from `rtl9607c-vb.dtsi` (not present in repo) | Unused (console is `uart0` / `serial0:115200n8`, lines `26-29,179-182`) | Clock-gate bit **UNVERIFIED** | Leave unused; optionally verify `status = "disabled"` in build-tree DTB (`dtc -I dtb -O dts`) |
| **GMAC1 / GMAC2 (`&gmac1`, `&gmac2`)** | Interrupts remapped to `<27>`, `<28>` (lines `218-226`); no switch port bound (only `port@5` -> `&gmac0`, line `322`) | Unused on 6-port `RTL9603CVD` (`lan1` + `pon0` share `gmac0`) | Clock-gate bits **UNVERIFIED** | Leave unbound; do not disturb `gmac0` (`0x18012000`) |
| **MIPS CPC / GIC (`&cpc`, `&gic`)** | **Deleted** (lines `14-15`) | Absent in silicon (`RTL9603CVD` uses GISR/GIMR at `0x18003000`/`0x18003040`, `docs/analysis/04-live-silicon-facts.md:74-75`) | N/A (not present on die) | Already deleted |

> **Important reminder:** Deleting a DTS node or unsetting a kernel driver stops Linux from probing/initializing the peripheral, which saves RAM/flash and prevents spurious IRQ/DMA traffic, **but does NOT prove that silicon clock gates or analog PHYs are powered off.**

---

## 5. Estimated Power & Thermal Savings (VERIFIED vs ESTIMATED)

No inline AC wall-meter wattage measurement exists yet in this repository (`PWR-01`, `docs/OPTIMIZATION-BACKLOG.md:79`). Do **not** treat estimated figures below as measured silicon results.

| Item | Basis | Power Delta | Die Temp (`thermal_zone0`) Delta | Status |
|---|---|---:|---:|---|
| **Current idle baseline (`lan1` 1G + EPON + `gn25l95`)** | Live `v15`–`v32` & Pass 2 (`docs/analysis/04-live-silicon-facts.md:139`, `docs/OPTIMIZATION-BACKLOG.md:25,183`) | Unmeasured (no wall meter) | **`40.0 °C`** (`40000` m°C) | **VERIFIED** (temp only; wattage **unmeasured**) |
| **Internal GPHYs `0..2` `BMCR_PDOWN`** | If powered up & idle today (typical 10/100/1000BASE-T analog front-end power-down per port is `~0.05–0.20 W`, total `~0.15–0.60 W` if all 3 active; **`0 W`** if already fused off or powered down by bootloader) | `0.00` to `~0.60 W` (unmeasured) | `0` to `~1–3 °C` lower (unmeasured) | **ESTIMATED** |
| **USB / PCIe0 / PCIe1 analog & clock gating** | Only if left powered by preloader/U-Boot and confirmed via vendor register docs (`0x18000600`/`0x1800063c`) | Unquantified (cannot estimate without knowing reset/boot state) | Unquantified | **UNVERIFIED** |
| **PCM / VoIP-SPI gating (`hl-mc` only)** | Already compiled out on `hl-mc`; `pcm_idle` already cuts IRQ rate `200 -> 0 IRQ/s` on FXS builds (`docs/OPTIMIZATION-BACKLOG.md:145,151`) | Negligible digital delta (`0` DMA/IRQ); analog SLIC power depends on `DUSLIC XS` `POWER_DOWN` state | Unmeasured | **ESTIMATED** |

> **Measurement requirement for any future keep/revert decision:** Capture (a) inline DC/AC wall wattage over 60 s average, (b) `/sys/class/thermal/thermal_zone0/temp` after 10 min steady idle, (c) ambient room temp, and (d) `lan1` `iperf3` + `pon0` `oamd` + `ERR: 0` verification.

---

## 6. Exact Rollback Steps

If powering down any PHY in `0..2` causes unexpected behavior (e.g., `lan1` link drop, speed downgrade, packet loss, `pon0`/OAM flap, or increased `ERR` count):

1. **Restore exact saved `BMCR` per affected PHY `p` in `{0, 1, 2}`** (do **not** touch PHY `3`):
   - Clear `BMCR_PDOWN` (`BIT(11)` = `0x0800`): `restore_bmcr = (cur_bmcr & ~0x0800) & 0xffff` (or write saved `orig_bmcr[p]` directly).
   - If `orig_bmcr[p]` originally had `BMCR_ANENABLE` (`BIT(12)` = `0x1000`) set and auto-negotiation needs re-triggering, write `restore_bmcr | 0x1200` (`BMCR_ANENABLE | BMCR_ANRESTART`). Note `BMCR_ANRESTART` (`BIT(9)`) is self-clearing.
2. **Readback verify PHY `p`:**
   - Read `MII_BMCR` (`reg 0`): confirm `(rb & 0x0800) == 0` and `(rb & ~0x0200) == (orig_bmcr[p] & ~0x0200)`.
3. **Verify protected interfaces unaffected:**
   - `lan1` (PHY `3`): confirm `/sys/class/net/lan1/carrier` = `1`, expected speed (`1000`), zero new `rx_dropped`/`tx_dropped`/`rx_errors`, clean ping/`iperf3`.
   - `pon0` (port `4`): confirm operstate/carrier, `oamd -s` `OPERATIONAL`, `0` new deregs, `ERR: 0` in `/proc/interrupts`.
   - `tx-disable`: confirm laser/DDM state unchanged (`gr6011-pon-check` / `hwmon0`).
4. **Hard fallback:** Cold power-cycle the DG-GR6011. MDIO `BMCR` state is volatile (not persisted to SPI NOR), so a cold power-cycle restores preloader/U-Boot defaults completely.

---

## 7. Companion Read-Only Audit Tool & Unit Tests

- **Tool:** `tools/gr6011_phy_audit.sh` (strict POSIX `sh`, mode `0755`, **100% read-only** — zero MDIO/register/sysfs writes).
  - `tools/gr6011_phy_audit.sh status` — summarizes `lan1` (PHY 3, protected), `pon0`, `eth0`, `thermal_zone0`, `debugfs/gpio` `tx-disable` line, and sysfs MDIO entries.
  - `tools/gr6011_phy_audit.sh status --devmem` — reads strictly verified 32-bit hex addresses via 1-arg `DEVMEM_CMD` (read-only allowlist).
  - `tools/gr6011_phy_audit.sh --plan [--phy 0,1,2] [--mdio-read]` — prints the read-modify-write `BMCR_PDOWN` (`0x0800`) plan and rollback value for PHYs `0..2` only, skipping `0x0000`/`0xffff` and reporting `ALREADY_PDOWN` no-ops.
  - Hard-rejects PHY `3`, `lan1`, `4`/`pon0`, `5`/`gmac0`, `tx-disable`/`laser`/`gpio0-2`, `switch0`, path traversal, and any write/reset flags or subcommands.
- **Tests:** `tools/test_gr6011_phy_audit.sh` (strict POSIX `sh`, mode `0755`, self-contained mock tests with `mktemp -d` cleanup).
