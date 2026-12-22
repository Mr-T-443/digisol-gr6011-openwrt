# DIGISOL DG-GR6011: Live-Silicon Verified Hardware Facts

> **Captured:** 2026-12-21 via UART (`/dev/ttyUSB0`, 115200 8N1) on the live unit (stock `V1.0.00-240813`, `HW_PRIVATE_HWVER=HG-R14010G`, `HW_HWVER=V1.3`).
> **Purpose:** Single source of truth for empirically verified hardware facts. Overrides pre-hardware assumptions in [02-boot-bringup.md](file:///home/shuhaib/routerv1/docs/research/02-boot-bringup.md) (notably **64 MiB RAM**, **U-Boot 2011.12.NA**, **`FMSH A14018` NOR flash**, **single LAN port = switch port 3 / PHY 3**, and **`Semtech GN25L95` BOSA**).

---

## 1. Corrections to Pre-Hardware Assumptions

| Item | Pre-hardware assumption (`02-boot-bringup.md`) | Live-silicon truth | Evidence |
|---|---|---|---|
| **DRAM size** | 128 MiB (`0x8000000`) | **64 MiB DDR2 @ 525 MHz (`0x4000000`)** | Preloader `AK: DRAM size=0x4000000`; U-Boot `bdinfo` `memsize = 0x04000000`; Linux 4.4 `MemTotal: 52932 kB` |
| **Bootloader** | U-Boot 2020.01 (`RTK# `) | **U-Boot 2011.12.NA** (`Jan 09 2023 - 11:16:22`), prompt **`9603CVD# `** | [uboot-info.txt](file:///home/shuhaib/routerv1/dumps/stock-240813/uboot-info.txt), [uboot-bootlog.txt](file:///home/shuhaib/routerv1/dumps/stock-240813/uboot-bootlog.txt) |
| **U-Boot load addr** | `0x83000000` | **Use `0x81000000`** (U-Boot decompresses to `0x83c00000`, 60 MiB into 64 MiB RAM) | Preloader `Decompressing U-Boot (0x83c00000 <- 0x9fc143d0)` |
| **U-Boot flash window** | `0x94000000` | **`0xb4000000`** (`img0_kernel=b4100000`) | U-Boot `bdinfo` + `printenv` |
| **U-Boot `ping`** | Available | **Not compiled in** (`Unknown command 'ping'`) | U-Boot `help` |
| **SPI NOR chip** | Unknown JEDEC | **Fudan Microelectronics `FMSH/A14018`** (FM25Q128, 16 MiB, 4 KiB erase) | Preloader/U-Boot probe; note Linux 6.18 has no `fmsh.c`, relies on SFDP |
| **Single LAN port** | TBD | **Switch port 3, internal PHY 3** (`VS_PORT_REMAPPING=03,00,...`) | `diag port get phy-reg port 3 page 0 reg 1` -> `0x79A9` (ports 0..2 out of range) |
| **BOSA / Laser driver** | Possible RTL8290B/C | **Semtech `GN25L95`** (no Realtek `europa` driver needed) | `flash get BOSA_VENDOR_NAME` / `BOSA_PART_NUMBER` |
| **Env format** | Redundant 8K | **Confirmed `u-boot,env-redundant-count`**: 4-byte BE CRC32 over `[5:]`, 1-byte counter at `[4]` (`env`=0x02, `env2`=0x01) | Verified on `mtd1.bin` (`0x92631f38`) and `mtd2.bin` (`0x75d63524`) |
| **`config_hs.xml`** | Plaintext (like `config_default_hs.xml`) | **XOR-encoded with `tecomtec`** on live unit (`ELAN_MAC_ADDR=00177ccd56ea`) | Verified in `var_config.tar.gz:config/config_hs.xml` |

---

## 2. Clocks, Memory & Registers (Preloader + U-Boot)

- **Preloader:** `Preloader Bismarck3.5 RV:26f573b8 BD:23010911 TK:msdk-4.8.5-mips-EB-4.4-u0.9.33-m32ut-180206`
- **Clocks:** `CPU:1050MHz, LX:200MHz, MEM:525MHz, SPIF:25MHz, SRAM:250MHz`
  - `CPU: PLL_DIV:19+2, DIVN2:0; CMU MODE:0, DIV:0`
  - `LXB: DIV:0+5`
  - `N|F: PLL_DIV:0+4, CNTLR_DIV:(4+1)*2`
- **CPU:** Dual-VPE `MIPS interAptiv V2.0` (`697.95` BogoMIPS per VPE in Linux 4.4)
- **DRAM calibration:** `DCR=0x11221003`, `DTR[0:2]=0x77544726, 0x606051c, 0x3a17000`, `tRFC[2]=0x108(nS), tREF=1950(nS)`
  - OpenWrt's `realtek_get_system_memory()` computes `((0x11221003>>28)&3)+((>>24)&3)+((>>20)&0xf)+((>>16)&0xf)+20 = 1+1+2+2+20 = 26` -> `64 MiB`.
- **Key registers dumped in U-Boot (`9603CVD# `):**
  - `0xb8001200` (`SFCR`..`SFDR`): `9fc00344 bbe14800 c8000c10 ff000000`
  - `0xbb000000`: `00003fa0 00400024 00000000 00010a18`
  - `0xbb023010`: `00000000 000000c0 0000000e 00180000`
  - `0xbb000270`: `00000000 00000000`
  - `0xb8000600` (`ip_en_rst`): `f000ffff 0034a104`
  - `0xb800063c` (`ip_en_rst1`): `065c07f0 00000000`
- **Factory MAC:** `ELAN_MAC_ADDR = 00:17:7c:cd:56:ea` (U-Boot env has placeholder `ethaddr=00:E0:4C:86:70:01`).

---

## 3. Exact Verified Flash Layout & Backup Checksums

Backup directory: `/home/shuhaib/routerv1/dumps/stock-240813/` ([MANIFEST.txt](file:///home/shuhaib/routerv1/dumps/stock-240813/MANIFEST.txt), all `ok_sz=True`, `ok_md5=True`).

| MTD | Offset | Size | Name | Contents | SHA-256 |
|---|---|---|---|---|---|
| `mtd0` | `0x000000` | `0x028000` (160K) | `boot` | Bismarck3.5 + U-Boot 2011.12.NA | `9bce11ce3eebe708349ecfa864e9c8a243dcedf0e23a6772346d7600f0a8ae27` |
| `mtd1` | `0x028000` | `0x002000` (8K) | `env` | Redundant U-Boot env (cnt=`0x02`, CRC32 `0x92631f38`) | `71322556df60b872d8465e893ea1531a9de2feb373b6a66c389c69e3dfcb44e4` |
| `mtd2` | `0x02a000` | `0x002000` (8K) | `env2` | Redundant U-Boot env (cnt=`0x01`, CRC32 `0x75d63524`) | `af608d76149b4c00c69a6855b5d5525a7f7661edf84d561ceeccbeccf294a869` |
| `mtd3` | `0x02c000` | `0x0d4000` (848K) | `config` | JFFS2 `/var/config` (`config.xml`, `config_hs.xml`, `rtkbosa_k.bin`) | `3bc431dbc53faf37f55eb10551e91095569f3001f735dc0f0f5e1315574a0c5d` |
| `mtd4` | `0x100000` | `0x280000` (2560K) | `k0` | Single shared kernel uImage (`Linux-4.4.140`, 2,268,651 B) | `22234399b97a8b09597878cf68e9bac1c28be348e1f542b1e7ddbe2ac06e279c` |
| `mtd5` | `0x380000` | `0x600000` (6M) | `r0` | SquashFS LE rootfs (`V1.0.00-240813`) | `72eab58a1c62e192a6d2e37d6dfeafca1ce778a107ec30de74a923ef64a3e636` |
| `mtd6` | `0x980000` | `0x600000` (6M) | `r1` | SquashFS LE rootfs (`V1.1.00-250121`) | `57bec46e25f73f7fcf67be350bfad94b12da4a147e563f06636118f4fe5fa030` |
| `mtd7` | `0xf80000` | `0x080000` (512K) | `opt3` | SquashFS LE `/custconf` | `cf89e183c3e0733922e6134e8cd6b0983c2b4ef7abe8a2e4b774776d7bff675a` |
| Full | `0x000000` | `0x1000000` (16M) | — | `gr6011-full-16m.bin` | `5e302662681f0dfe085df8a743baa58df98c7ba427389c8231140fcfcde5ff6f` |

---

## 4. Peripherals, IRQs & PON/VoIP Status

- **Single LAN port:** Switch port 3, internal PHY 3 (`lan1` in OpenWrt). Hardware LED `pled5` = `&gpio0 12` (`LED_TYPE_UTP3`).
- **GPIO LEDs:** `power` = `&gpio1 3` (active-low, default on), `internet` = `&gpio1 7` (active-low, default off; overlaps unused `pcie1` reset).
- **Buttons:** `reset` = `&gpio1 5` (active-low, `KEY_RESTART`, stock IRQ 109), `btn,wifi` = `&gpio1 2` (template leftover, stock IRQ 106).
- **PON (Phase 2):** `BOSA_VENDOR_NAME=Semtech`, `BOSA_PART_NUMBER=GN25L95`, `PON_MODE=2` (EPON), `WAN_PHY_PORT=5`, `PON_LED_SPEC=0`, `PORT_REMAPPING=00,01,02,03,08,...`. Calibration backed up in `var_config.tar.gz:config/rtkbosa_k.bin` (1024 B).
- **PBO DMA reserved RAM (stock Linux 4.4):** `0x02f00000` (1 MiB, DL) and `0x03f00000` (1 MiB, UL).
- **FXS/VoIP (Phase 3):** Built-in DUSLIC XS (`drv_dxs_linux`), GIC/rtkgic IRQ 9 / GISR 17 (`pcm0`), `FXSPORT_FLAG=0` in current config.
- **Chip ID & Interrupt Controller (verified 2026-12-22):**
  - OpenWrt `realtek_prom_init`: **`Realtek RTL9603D subtype 18 rev A (6608) SoC with 64 MB`**, `CPU0 revision is: 0001a020 (MIPS interAptiv)`.
  - Stock Linux 4.4: `chip Id 0x00009603, 0x96032000`, `MIPS CPS SMP unable to proceed without a CM`, **`GIC isn't present!`**, **128 KB L2 cache** (`CONFIG2: 80001307 -> 80000347`).
  - Uses 64-source Realtek **GISR/GIMR** controller at `0x18003000` (VPE0) / `0x18003040` (VPE1): `GIMR0=+0x00`, `GIMR1=+0x04`, `GISR0=+0x08`, `GISR1=+0x0c`, `IRR0..6=+0x10..+0x28`, bank-1 cascade = `BIT(12)` (verified: `timer0` sets `GISR1=0x800` and `GISR0=0x1000`, `GIMR0=0x1000` suffices).
  - **Live-verified `IRR` routing (2026-12-22 via U-Boot uncached CP0 probe):** 1-indexed relative to `IP2` (`HW0`): `RS=1` -> `IP2` (`0x0400`), `RS=2` -> `IP3` (`0x0800`), `RS=3` -> `IP4` (`0x1000`), `RS=4` -> `IP5` (`0x2000`), `RS=5` -> `IP6` (`0x4000`), `RS=6` -> `IP7` (`0x8000`). **`RS=7` resets/faults the CPU.** (Do NOT use `0x22222222` — that routes to `IP3`, not `IP2`!)
  - **Baseline CP0 regs (U-Boot):** `Status=0x00400004`, `Cause=0x3000004c`, `Config=0x80248483`, `Config1=0xfee3519e`, `Config2=0x80001307`, `Config3=0x82003e2c`, `IntCtl=0xfee3519e`, `EBase=0x80000000`, `PRId=0x0001a020`.
  - `gisr_translate_d2c` mappings: `timer0..5`=`43..48`, `pcm0`=`17`, `apl_sw`=`8`, `gpio2`=`32`, `gpio0`=`42`, `gpio1`=`41`, `uart0`=`49`, `uart1`=`50`, `wdt`=`39,40`, `snand`=`5`, `gmac0`=`26`, `pcie1`=`16`.

---

## 5. Verified PCB Markings (`/home/shuhaib/routerv1/photos/`)

- **PCB silkscreen:** `M12.210005`, barcode sticker `331002390`
- **Main SoC (`IC4`):** **`Realtek RTL9601D`** (`M5C80E1 GM2304`, LQFP-128, **integrated 64 MiB DDR2 SiP** — no external DRAM IC on board). Shares the `RTL9603CVD`/`RTL9607C` die/register family (preloader/U-Boot project `9601dvd_spi_nor_16M_single`, prompt `9603CVD# `, stock kernel `rtk,9607c`).
- **SPI NOR Flash (`IC1`):** **`FM25Q128A`** (`2238TEG`, Fudan Microelectronics, SOIC-8, 16 MiB) — accessible right next to UART header `XS3` for SOIC-8 clip recovery.
- **BOSA (`XS1`) & Laser Driver (`IC2`):** `GRGS203 B137521` (SC/UPC) + **`GN25L95`** (`25L95 2325 46433`, Semtech).
- **FXS / SLIC (`IC3`):** **MaxLinear `MxL`** (`SLD3` / `SL03`, `RNTSA-09`, `2237 4` — photo upside down; DUSLIC XS family matching stock `drv_dxs_linux`).
- **Power:** `IC7` `AF1117N 1V5 2310` (1.5V LDO), `L1` `4R7` (3.3V buck), `L2` `2R2` (1.1V buck), `Q2` `FZT955` + `470` inductor (SLIC ringing/supply).
- **Front LEDs (top edge, L→R):** `PHONE`, `LAN`, `WAN`, `LOS`, `PON`, `POWER` (`LED4`, green).
- **Ports (bottom edge, L→R):** SC/UPC fiber (blue), 1× GbE RJ45 (yellow), 1× FXS RJ11 (grey), Reset button `K1`, DC barrel jack `XS2` (12V).
- **UART (`XS3`, left edge):** 4-pin (`VCC` marked with triangle, `TXD`, `RXD`, `GND`).

---

## 6. Verified RTL9603CVD Switch Core Register Map (`0x96032000`)

Cross-verified from stock `Linux-4.4.140` (`rtk_reg_t` table @ `0x806a5860..0x806adab0`, `rtk_table_t` @ `0x806b8820..0x806b88b8`), `GPL-for-GP3000` U-Boot `mach-rtl9603cvd/eth/re8670poll.c`, and live OpenWrt v4 regmap/MIB counters (TFTP `gr6011-initramfs-v4.bin` = 5,245,406 B matched CPU port 5 TX MIB `0x32280 + 0x0c = 0xdf5` = 3,573 pkts × 1,468 B).

| Item | RTL9607C (11-port) | RTL9603CVD / RTL9601D (6-port) | Verification |
|---|---|---|---|
| Switch ports | `0..10` | **`0..5`** (`0..3` GPHY, `4` PON, **`5` CPU/GMAC0**) | `rtk_reg_t` `port=5..0` |
| Default CPU port | `9` (`BIT(9)`) | **`5` (`BIT(5)`)** | Live MIB `0x32280` (TX) / `0x32880` (RX) |
| `WRAP_GPHY_MISC` | `0x114` | **`0x0ec`** | `re8670poll.c` `MACReg(0xEC, 0x1)`; live `0x1` |
| `FORCE_P_ABLTY(p)` | `0x1cc + 4*p` | **`0x198 + 4*p`** (`p=5 -> 0x1ac`) | `rtk_reg_t` idx 196; `re8670poll.c` `MACReg(0x1ac, 0x96)` |
| `ABLTY_FORCE_MODE(p)` | `0x238 + 4*p` | **`0x1dc + 4*p`** (`p=5 -> 0x1f0`) | `rtk_reg_t` idx 203; `re8670poll.c` `MACReg(0x1f0, 0xffff)` |
| `CPU_TAG_INSERT_CTRL` | `0x230f4` | **`0x2303c`** (`BIT(0)`) | `rtk_reg_t` idx 223; live `0x1` |
| `CPU_TAG_AWARE_CTRL` | `0x230f8` | **`0x23040`** (`BIT(0)`) | `rtk_reg_t` idx 224; live `0x1` |
| `GMAC_CPUTAGCR` (`+0x48`) | `0` (SW `tag_rtl8_4ap`) | Stock writes **`0x9022ff04`** (`EN_RX=1`, `TSIZE=2`, **`FMT=8` ApolloPro**, `RSIZE=2`, `PROTO=0xff/0x04`) | Disasm `0x8033e8c0` |
| `PORT_ISOLATION(p)` | `0x27000 + 4*p` (11b) | **`0x27000 + 4*(p/2)`**, shift `12*(p%2)`, 12b mask | `rtk_reg_t` idx 515 (`bit=12, port=5..0`) |
| `MSTI_CTRL(p)` | `0x1704c + 4*p` | **`0x1713c + 4*p`** (4 MSTIs × 2b) | `rtk_reg_t` idx 514; live `01713c..017150` all `0xff` |
| `ACCEPT_MAX_LEN(p)` | `0x11028 + 4*p` | **`0x1100c + 4*p`** (14b) | `rtk_reg_t` idx 225 |
| `LUT_LRN_LIMITNO(p)` | `0x17008 + 4*(p/2)` | Same (`12b`, 2 ports/word) | `rtk_reg_t` idx 473 |
| `LUT_LEARN_OVER_CTRL` | `0x1c010` | Same (`2b/port`) | `rtk_reg_t` idx 470 |
| `UNKNOWN_{BCAST,MCAST,UCAST}_FLOOD` | `0x1c028 / 2c / 30` | Same (`6b` mask `0x3f`) | `rtk_reg_t` idx 485/486/487; live all `0x3f` |
| `VLAN_INGRESS` / `VLAN_CTRL` | `0x13004` / `0x13008` | Same | `rtk_reg_t` idx 497/499 |
| `VLAN_PB_VID(p)` / `VLAN_EGR_TAG(p)` | `0x1300c + 4*(p/2)` / `0x2a000 + 4*p` | Same | `rtk_reg_t` idx 500/498 |
| `VLAN` table word 0 | `mbr[10:0]`, `untag[21:11]`, `fid[23:22]`, `svlan[24]`, `ivl[25]`, `ext[30:26]` | **`mbr[5:0]`, `untag[11:6]`, `fid[13:12]`, `svlan[14]`, `ivl[15]`, `ext[20:16]`** | `rtk_table_t` @ `0x806b909c` |
| `L2_UC` table word 2 | `spa[5:2]`, `age[8:6]`, `sa_blk[9]`, `da_blk[10]`, `arp[11]`, `ext[14:12]`, `valid[15]` | **`spa[4:2]`, `age[7:5]`, `sa_blk[8]`, `da_blk[9]`, `arp[10]`, `ext[13:11]`, `valid[14]`** | `rtk_table_t` @ `0x806b9114` |
| `TBL_ACCESS` (`otto_table`) | `0x12000/04/08/1c` | Same (identical bitfields) | `rtk_reg_t` idx 735/736/737/738 |
| MIB base / RX offset / stride | `0x32000` / `+0x600` / `0x80` | Same (`port 0..6`) | `rtk_reg_t` idx 569/570 + live TFTP |


---

## 7. Verified OpenWrt v6/v7 Benchmarks, I2C Pinmux & L2 Cache Routine

### `iperf3` Throughput (1000 Mbps full-duplex `br-lan`)
| Test | v6 (no L2, UP) | v10 (+ `RX_INT_12`) | v14 (+ L2, UP) | **v15 SMP (`eth0` CPU0)** | **v15 SMP (`eth0` CPU1)** |
|---|---|---|---|---|---|
| Host → GR6011 (1-stream) | 389 Mbps | 418 Mbps | 461 Mbps (flash `482`) | **`613 Mbps` (611 rx, 0 retr)** | 570 Mbps (0 retr) |
| GR6011 → Host (1-stream) | 304 Mbps | 317 Mbps | 387 Mbps (flash `377`) | 380 Mbps (0 retr) | **`407 Mbps` (0 retr)** |
| Host → GR6011 (4-stream) | 401 Mbps | 420 Mbps | 459 Mbps | 481 Mbps (0 retr) | **`645 Mbps` (631 rx)** |
| GR6011 → Host (4-stream) | 302 Mbps | 316 Mbps | 385 Mbps | **`468 Mbps` (0 retr)** | 446 Mbps (0 retr) |
| Bidir (1+1) | 352 Mbps | 376 Mbps | 429 Mbps (flash `432`) | `533 Mbps` (`251+282`) | **`591 Mbps` (`447+144`)** |
| Interrupt batching | 5.84 pkts/IRQ | 7.19 pkts/IRQ | 7.18 pkts/IRQ | dual-VPE SMP | **`355k` IRQs, `0` drops** |

> **Non-coherent DMA lesson (v8 → v9):** Switching `rtl960x_gmac_rx()` from `netdev_alloc_skb()` to `napi_alloc_skb()` caused 66× `non-realtek ethertype 0x04cc` corruptions and stalled `iperf3` because shared page fragments collide on non-coherent MIPS DMA cachelines. Reverting to `netdev_alloc_skb()` in v9 restored **0** `non-realtek` messages and **0** drops/errors across 1.25M+ packets (1.4+ GB).

- **v15 dual-VPE MIPS MT SMP (LIVE VERIFIED 2026-12-22, `0f84a00`):** `irq-rtl9603d-gisr.c` manages both VPE0 (`0x18003000`) and VPE1 (`0x18003040`) banks with `.irq_set_affinity` and `cpuhp` enabling `STATUSF_IP2` on `CPU1`. Both VPEs report `697.95 BogoMIPS`, symmetric `timer@3200` ticks (`IRQ 43` on `CPU0`, `IRQ 44` on `CPU1`), `crng init done` in `6.0 s`, live `eth0` IRQ migration (`echo 2 > /proc/irq/26/smp_affinity`), **`+57.6%` to `+67.9%` throughput vs v6**, `0/0/0/0` `eth0` drops/errors, `0` `non-realtek`, `ERR: 1` flat across 355k+ IRQs, steady `40.0 °C`.
- **Reliability:** 1.45+ GB soak across v6/v7 + 1.4+ GB on v9 + v10/v12 + v14 + v15 SMP stress (`0` drops/errors, `0` `non-realtek`, `40.0 °C`).
- **Factory MAC:** `eth0`, `lan1`, `br-lan` auto-configured to `00:17:7c:cd:56:ea` from `mtd3:config_hs.xml` (XOR `tecomtec`).
- **SPI NOR / JFFS2:** All 8 MTDs use `erasesize = 0x1000` (4 KiB); `mtd3` mounts read-only cleanly with all 12 files.
- **v14 dynamic flash layout (COLD-BOOT VERIFIED 2026-12-22):** `mtd4` = `firmware` (`compatible = "denx,uimage"`, `0x100000..0xf80000`, `14.5 MiB`), split into `mtd5 kernel` (`0x350000`), `mtd6 rootfs` (`0xb30000`), `mtd7 rootfs_data` (`0x959000`, `9.3 MiB` JFFS2, `8.9 MiB` free), with `boot`/`env`/`env2`/`config`/`opt3` kept read-only. Verified SHA-256 readback (`ef822b43...3a0def`), cold boot via `relay.py off 4` (no TFTP, `II: power-on reset; info: 0000`), and overlay/UCI persistence (`192.168.3.1/24`, MAC `00:17:7c:cd:56:ea`, `0.437 ms` RTT) across a second reboot.

### Verified `RTL9603CVD` I2C Master 1 & `IO_MODE_EN`
- `mst0`: `IND_WD=0xb0, IND_ADR=0xb8, IND_CMD=0xc0, IND_RD=0xc8, I2C_CONFIG=0x23004`.
- **`mst1` (`GN25L95` BOSA):** `IND_WD=0xb4, IND_ADR=0xbc, IND_CMD=0xc4, IND_RD=0xcc, I2C_CONFIG=0x23008` (`+0x22f54` from `IND_WD`).
- `I2C_IND_CMD` bits: `bit 3 = SLV_NACK` (**read-to-clear!** verified live: `R1=0x08 R2=0x00 R3=0x00`), `bit 2 = BUSY` (may still read `0` immediately after `TRIG` — wait 500 us before first poll; verified `10/10` deterministic NACK on `0x77`), `bit 1 = RW_EN` (`0=read, 1=write`), `bit 0 = CMD_EN`.
- **`IO_MODE_EN` (`0x1b023014`):** `BIT(12)` (`0x1000`) enables `mst1` (NOT `BIT(13)` as labeled in `pinctrl-rtl9607c.c`). Verified live with `0x50`/`0x51` ACK and `0x77` NACK (`cmd=0x08`).

### Stock 128 KiB L2 Cache Enable Routine (`0x80011514..0x80011554`, 17 instructions)
- Clears `CP0 Config2` bit 12 (`L2_BYPASS`: `0x80001307 -> 0x80000347`), zeros `TagLo` (sel 0) and `STagLo` (sel 4), invalidates/stores tags with `cache 0x8` (I-cache) and `cache 0xb` (`Index_Store_Tag_SD`) over 128 KiB in 32-byte steps, followed by `sync` + `jr.hb ra`.
- **LIVE VERIFIED in v13 & v14 (`833-mips-rtl9603d-enable-l2-cache.patch`):** `rtl9603d: L2 cache enabled (Config2 80001307 -> 80000347)`, `MIPS secondary cache 128kB, 8-way, linesize 32 bytes`. Boosted `iperf3` TCP throughput by **+10.3% to +27.5%** (`461 / 387 / 459 / 385 / 429 Mbps`).
