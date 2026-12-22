# Phase 3 FXS / VoIP Hardware Map (`RTL9603CVD` PCM + MaxLinear `DUSLIC XS`)

Clean-room analysis on branch `feat/phase3-fxs-pcm` (Round 1 `f517e9c`, Round 2 `1bd41a6` blockers resolved, Round 3 Kconfig/DTS draft + runbook) for the **DIGISOL DG-GR6011** ONU (`RTL9601D` / `RTL9603CVD`, chip id `0x96032000`, `MIPS32 BE mips_24kc_musl`, OpenWrt `Linux 6.18.68`, `64 MiB` DDR2 SiP).

> **Safety & Legal Boundary:** No vendor binary is committed to this repository. `fw_dxs-2.1.3.bin` (`20,168 B`, SHA-256 `779afa0255e079319ccb264acba714816505c7bcda60c73b967b0c2259dae824`) and `IBB12_R600.BIN` (`514 B`, SHA-256 `4069017d3ae0c516fc593598d73b98ee7ce71822535223be2d4a4cb5d066b63b`) must be extracted by the end user from their own stock firmware backup into `/lib/firmware/dxs/` and loaded at runtime via `request_firmware()`.
>
> **Verification tags:** `[V-stock]` = directly verified from stock `Linux-4.4.140` (`uImage.kernel` @ `0x80010000`, exported symbol table, `rtk_reg_t` tables, or `dumps/stock-240813/`); `[V-csv]` = from `research/realtek-registers/*-rtl9607c.csv` (sibling die — cross-checked against `RTL9603CVD` `rtk_reg_t`); `[O]` = open bench item requiring live-board confirmation before active writes.

---

> **Live status (`v28` / `a83a81c`):** `834-misc-add-rtl9603d-pcm.patch`, `CONFIG_REALTEK_RTL9603D_PCM=y`, and `pcm0: pcm@18008000` (`status = "okay"`, zero active writes at probe, `reset-gpios` still commented out) are live alongside Phase 2 EPON (`state up`, `dereg=0`). **Stage 0 & 2 passed live**; `v29` active PCM DMA and `0x18009000` DXS SPI probe are in progress. See also [`10-phase3-dxs-spi-protocol.md`](10-phase3-dxs-spi-protocol.md).

## 1. PCM Controller Register Map (`0x18008000..0x180080e0`)

All 57 32-bit offsets (`0x00..0xe0`, 53 directly logged by the stock `voip/pcm/regs` dump routine `0x803ea2b0..0x803eaf2c` + 4 stride-inferred slots: `CH3TXBSA`/`CH3RXBSA` and `CH7TXBSA`/`CH7RXBSA`) map KSEG1 `0xb80080xx` to physical `0x180080xx`. `[V-stock]`

The controller is organized as **four 4-channel banks** (16 PCM channels total: ch 0–3, 4–7, 8–11, 12–15) plus global control, interrupt routing, wideband timeslot, and buffer-ownership registers.

| Offset | Phys Addr | Name | Bank / Purpose | Verified Bit Layout / Semantics |
|---|---|---|---|---|
| `0x00` | `0x18008000` | `PCMCR` | Global control | `[V-stock]` Init sequence writes `0x1800` (`BIT(12) \| BIT(11)`), `0x0000`, `0x1800` (`0x803e73a4..0x803e742c`). Runtime helper toggles `BIT(13)` (`0x2000`, `0x803ea0b8` / `0x803ea118`). Exact naming of bits `11..13` needs live read confirmation `[O]`. |
| `0x04` | `0x18008004` | `PCMCHCNR` | Ch 0–3 enable/ctrl | `[V-stock]` 1 byte per channel, MSB-first: shift = `(3 - ch) * 8`. Bits `+0` (`bit 24` for ch0) and `+1` (`bit 25` for ch0) are per-channel TX/RX enables (`0x803e7478..0x803e766c`). Helper `0x80420ea4` also ORs `arg << 28` (`BIT(28)` for `arg=1`). |
| `0x08` | `0x18008008` | `PCMTSR` | Ch 0–3 timeslots | `[V-stock]` 1 byte per channel, MSB-first: shift = `(3 - ch) * 8`. Stock writes default `0x00020406` (`0x803e9930`: ch0=`0`, ch1=`2`, ch2=`4`, ch3=`6`, 2-slot spacing for 16-bit linear audio). |
| `0x0c` | `0x1800800c` | `PCMBSIZE` | Ch 0–3 DMA buf size | `[V-stock]` 1 byte per channel, MSB-first: shift = `(3 - ch) * 8`. Value written = `(bytes >> 2) - 1` (`0x803e7080..0x803e716c`), i.e., buffer size in 32-bit words minus 1. |
| `0x10` | `0x18008010` | `CH0TXBSA` | Ch 0 TX DMA base | `[V-stock]` Physical address (`virt & 0x1fffffff`, 29-bit mask, `0x803e8fa8`). |
| `0x14` | `0x18008014` | `CH1TXBSA` | Ch 1 TX DMA base | `[V-stock]` Physical address (`0x803ea3f4`). |
| `0x18` | `0x18008018` | `CH2TXBSA` | Ch 2 TX DMA base | `[V-stock]` Physical address (`0x803ea46c`). |
| `0x1c` | `0x1800801c` | `CH3TXBSA` | Ch 3 TX DMA base | Stride-inferred slot (omitted in 3-ch dump string). `[O]` |
| `0x20` | `0x18008020` | `CH0RXBSA` | Ch 0 RX DMA base | `[V-stock]` Physical address (`virt & 0x1fffffff`, `0x803e8fe0..0x803e8ff0`). |
| `0x24` | `0x18008024` | `CH1RXBSA` | Ch 1 RX DMA base | `[V-stock]` Physical address (`0x803ea430`). |
| `0x28` | `0x18008028` | `CH2RXBSA` | Ch 2 RX DMA base | `[V-stock]` Physical address (`0x803ea4a8`). |
| `0x2c` | `0x1800802c` | `CH3RXBSA` | Ch 3 RX DMA base | Stride-inferred slot (omitted in 3-ch dump string). `[O]` |
| `0x30` | `0x18008030` | `PCMIMR` | Ch 0–3 IRQ mask | `[V-stock]` MSB-first per channel byte (`bit = 29 - ch * 8` in `0x803e77f8`, plus sibling bits for TX/RX page OK / fault; dump logs `(order:%d)`). |
| `0x34` | `0x18008034` | `PCMISR` | Ch 0–3 IRQ status | `[V-stock]` **W1C** (read at `0x803e8740`, write back to clear at `0x803e8764`). MSB-first channel byte: `0xf0000000 >> (ch * 8)` (TX nibble) and `0x0f000000 >> (ch * 8)` (RX nibble); `0xff000000 >> (ch * 8)` clears the channel (`0x803e7694..0x803e7738`). |
| `0x38` | `0x18008038` | `PCMCHCNR47` | Ch 4–7 enable/ctrl | `[V-stock]` Same byte layout as `0x04`. |
| `0x3c` | `0x1800803c` | `PCMTSR47` | Ch 4–7 timeslots | `[V-stock]` Shift = `(7 - ch) * 8` (`0x803e9edc`). |
| `0x40` | `0x18008040` | `PCMBSIZE47` | Ch 4–7 DMA buf size | `[V-stock]` Same layout as `0x0c`. |
| `0x44`–`0x4c` | `0x18008044..4c` | `CH4..6TXBSA` | Ch 4–6 TX DMA base | `[V-stock]` (`0x50` reserved/inferred `CH7TXBSA`). |
| `0x54`–`0x5c` | `0x18008054..5c` | `CH4..6RXBSA` | Ch 4–6 RX DMA base | `[V-stock]` (`0x60` reserved/inferred `CH7RXBSA`). |
| `0x64` | `0x18008064` | `PCMIMR47` | Ch 4–7 IRQ mask | `[V-stock]` Same layout as `0x30`. |
| `0x68` | `0x18008068` | `PCMISR47` | Ch 4–7 IRQ status | `[V-stock]` W1C, same layout as `0x34`. |
| `0x6c`–`0x9c` | `0x1800806c..9c` | `*811` bank | Ch 8–11 full bank | `[V-stock]` `PCMCHCNR811` (`0x6c`), `PCMTSR811` (`0x70`), `PCMBSIZE811` (`0x74`), `CH8..11TXBSA` (`0x78..0x84`), `CH8..11RXBSA` (`0x88..0x94`), `PCMIMR811` (`0x98`), `PCMISR811` (`0x9c`). |
| `0xa0`–`0xd0` | `0x180080a0..d0` | `*1215` bank | Ch 12–15 full bank | `[V-stock]` `PCMCHCNR1215` (`0xa0`), `PCMTSR1215` (`0xa4`), `PCMBSIZE1215` (`0xa8`), `CH12..15TXBSA` (`0xac..0xb8`), `CH12..15RXBSA` (`0xbc..0xc8`), `PCMIMR1215` (`0xcc`), `PCMISR1215` (`0xd0`). |
| `0xd4` | `0x180080d4` | `PCMINTMAP` | Interrupt mapping | `[V-stock]` Dump offset `0x803eae4c`. Exact bit mapping `[O]`. |
| `0xd8` | `0x180080d8` | `PCMWTSR03` | Ch 0–3 wideband TS | `[V-stock]` Paired with `PCMTSR` (`0x08`) in `0x803e9e9c..0x803e9ea8`. |
| `0xdc` | `0x180080dc` | `PCMWTSR47` | Ch 4–7 wideband TS | `[V-stock]` Paired with `PCMTSR47` (`0x3c`) in `0x803e9ee4..0x803e9ef0`. |
| `0xe0` | `0x180080e0` | `PCMBUFOWCHK` | DMA ownership check | `[V-stock]` Dump offset `0x803eaf00`. Tracks ping-pong page ownership flags `[O]`. |

### Adjacent Block & Interrupt Facts
- **Secondary PCM/codec base reference:** Function `0x80420ed4..0x80420f14` clears `0xb8008000` (`PCMCR`) and also reads/clears `0xb8009000` (separate block, likely PCM1 / IIS / audio aux). Do not touch `0x18009000` until verified `[O]`.
- **DMA ring model:** Per channel, two-page ping-pong DMA buffers (`P0` and `P1`) backed by DMA-coherent memory (`dma_alloc_coherent()` on Linux 6.18 — never raw `virt & 0x1fffffff`), sized to a multiple of 4 bytes (10 ms = 80 samples x 2 bytes = `160 B` linear 16-bit @ 8 kHz, so `PCMBSIZE` = `(160 >> 2) - 1 = 39 = 0x27`). Because `rtl960x` GMAC DMA hit non-coherent cache collisions (`v8`), coherent DMA allocation is mandatory.
- **Interrupt line:** Stock `/proc/interrupts` (`dumps/stock-240813/root-hw-probe.txt`): `32: rtkgic 9 pcm0`, pinned to `CPU0` (leaves `CPU1` dedicated to `eth0` GISR `26`). Translates to **GISR `17`** (`<17>` under `&intc`).
- **Stock char device ABI:** Major `253` (`voip`): `pcmtx0` (64), `pcmrx0` (65), `pcmtx1` (73), `pcmrx1` (74), `ipc` (66), `dtmfdet0` (76), `dtmfdet1` (77), `ivr8k` (16), `log_ioctl` (40), `mgr` (1).
- **Audio bus mode:** Standard **PCM** (NOT ZSI/ISI — stock logs `"ZSI/ISI mode are not supported"` at `0x8062ff00`).

---

## 2. Round 2 Resolution of All 3 Hardware Blockers `[V-stock]`

### 2.1 Blocker A — RESOLVED: `0x801bea30` (`aipc_module_voip_clock`) & `0x1b000200` (`SDS_CFG`)
- **Identity:** Exported kernel symbol **`aipc_module_voip_clock(int mode)`** (`0x806599d0` -> `0x801bea30`).
- **Exact register definition:** DG-GR6011's compiled `rtk_reg_t` @ `0x806a6bc8` (4 fields @ `0x806b6cb8`) matches `RTL9607C` `SDS_CFG` (`0x1b000270`) bit-for-bit, shifted to **`0x1b000200`** on `RTL9603CVD`:
  - `[31:7]` reserved (25b)
  - `[6]` `CFG_SDS_SG_LIMT` (1b)
  - `[5]` `CFG_COMBO_SDS_EN` (1b)
  - `[4:0]` `CFG_SDS_MODE` (5b) — per `RTL9607C` register doc `[V-csv]`: `0x1f` = Off, `0x16` = 2500BASEX, `0x12` = HSGMII, **`0x0c` = EPON**, **`0x08` = GPON**, `0x07` = Fiber Auto, `0x05` = Fiber 100M, **`0x04` = Fiber 1G**, `0x02` = SGMII 1G.
- **Exact write performed by `0x801bea30(a0)`:**
  - If `a0 != 0`: **returns immediately** (`bne a0, zero, 0x801beaa0`) — does NOT touch `0x1b000200` or `0x1b000270`.
  - If `a0 == 0` (triggered via AIPC cmd `35` / `0x23` when `0xb008be58 == 0`, or cmd `41` / `0x29`; matches `/etc/scripts/rcm_voip`: `if [ "$ponmode" == "PON_MODE=0" ]; then aipc_util -E 0x0; fi`):
    - On `RTL9603CVD` (`0x96030003`): clears `CFG_SDS_MODE` (`& ~0x1f`) and writes **`0x04` (`Fiber 1G`)** to `0x1b000200`.
    - On `RTL9607C` (`0x96070001`): clears `CFG_SDS_MODE` (`& ~0x1f`) and writes **`0x04` (`Fiber 1G`)** to `0x1b000270`.
- **Conflict verdict & mitigation:** **Yes — calling `aipc_module_voip_clock(0)` directly conflicts with EPON (`0x0c`) and GPON (`0x08`).** It overwrites `CFG_SDS_MODE` with `0x04` (`Fiber 1G`), which would break the BSNL EPON / GPON optical link. In OpenWrt Phase 3, **never write `0x1b000200` from `rtl9603d_pcm.c`.** When PON is active (`0x0c`/`0x08`), the SerDes/PON clock is already running (so `aipc_module_voip_clock` is skipped). `rtl9603d_pcm.c` reads `0x1b000200` strictly **read-only** via `switch_regmap` and exposes `sds_cfg` / `sds_mode` in debugfs.

### 2.2 Blocker B — RESOLVED: GPIO `35` (`0x8042274c`) vs Global GPIO `5` (`0x801be940` = `gpio0-5`)
- **GPIO `35` (`0x8042274c`) is DEAD, unreferenced EVB code:**
  - Verified **0 direct `j`/`jal` callers, 0 `lui`/`addiu` refs, and 0 data/symbol table pointers** across the entire `9,393,280`-byte stock `uImage.kernel`.
  - It sits beside generic SPI/GPIO CS helpers (`0x80422810`, `0x80422844`, strings `hw4.spiCS_`, `hw4.gpioCS_`, `Error csmode=%d`).
  - On DG-GR6011 (`HG-R14010G`), global GPIO **`35` (`gpio1-3`) is `LED_PWR_G` (`green:power`, active-low, default `on`)** in both stock `dtb.dts` and active OpenWrt DTS. **Never pulse or claim GPIO `35`.**
- **Global GPIO `5` (`gpio0-5`, `0x801be940`) is the REAL DUSLIC XS reset:**
  - Exported kernel symbol **`aipc_module_voip_slic_reset`** (`0x806599e0` -> `0x801be940`), actively called in **5 places**: `0x801be848` (AIPC cmd `26` / `0x1a`, right after `aipc_module_voip_set_pcm_fs`) and **4 calls inside `SLIC_init_dxs`** (`0x803f841c`, `0x803f8424`, `0x803f8668`, `0x803f8670`, confirmed by `'SLIC_init_dxs'` string @ `0x803f84dc` and `jal 0x80420e50` @ `0x803f843c`).
  - Sequence: `gpio_direction_output(5, 0)` (only if flag byte `0x8091f1e4 == 0`), then `HIGH -> 200 ms -> LOW -> 200 ms -> HIGH` via `gpio_to_desc(5)` + `gpiod_set_raw_value` (called twice back-to-back in `SLIC_init_dxs`!).
- **`gpio0-5` availability on DG-GR6011 (verified offline):**

| Bank / Pin | Global GPIO | DG-GR6011 / Template Usage | Conflict with `gpio0-5`? |
|---|---|---|---|
| `gpio0-0, 1` | `0, 1` | `i2c_mst1` (`GN25L95` BOSA) candidate | No |
| `gpio0-2, 4` | `2, 4` | **`gpio0-2` live-owned by `&pon` (`tx-disable-gpios`, HIGH = laser OFF, `v24`/`84f36cc`)**; `gpio0-4` unused Europa candidate | No (never repurpose `gpio0-2`) |
| **`gpio0-5`** | **`5`** | **Stock `aipc_module_voip_slic_reset` (`SLIC_init_dxs`)** — free in stock `dtb.dts` & active OpenWrt DTS | **Free (target reset pin)** |
| `gpio0-10, 12, 21` | `10, 12, 21` | `pled4` (PON cand.), `pled5` (`LAN` `LED_TYPE_UTP3`), `pled14` (LOS cand.) | No |
| `gpio1-2, 3, 5, 7, 8` | `34, 35, 37, 39, 40` | `btn,wifi`, `green:power` (`35`!), `btn,reset` (`37`, distinct bank), `green:internet`/`pcie1_rst`, `pcie0_rst` | No |
| `gpio1-9, 10` | `41, 42` | `uart0` console | No |

*(Generic scripts `disableSlic.sh` / `disableSlic_vb.sh` reference GPIOs `28`/`38` — unconfirmed SDK leftovers. Keep `reset-gpios` commented out in DTS until live `/sys/kernel/debug/gpio` + PCB continuity confirms `IC3` `RST#` routes to `gpio0-5`.)*

### 2.3 Blocker C — RESOLVED: `IO_MODE_EN` (`0x1b023014`) on `RTL9603CVD` (`0x96030003`)
- **Compiled `rtk_reg_t` layout proof (`0x806a5a10`, 17 fields @ `0x806b8388`):**
  Stock DG-GR6011's own `RTL9603CVD` kernel defines a **different 17-field layout** than `RTL9607C`'s 22-field CSV:

| Bit Range | `RTL9607C` CSV (22 fields) `[V-csv]` | `RTL9603CVD` `rtk_reg_t` (17 fields) `[V-stock]` | Notes |
|---|---|---|---|
| `[18:17]` | `[18]` `DYING_EN`, `[17]` `SLIC_PCM_EN` | **`[18:17]`** (2-bit field `0x0048`) | **Do NOT use `RTL9607C` `BIT(17)`!** |
| `[16]` | `SLIC_ZSI_EN` | `[16]` (1-bit field `0x0049`) | `0x801beb1c` sets this ONLY on `0x96070001` |
| `[15]` | `SLIC_ISI_EN` | `[15]` (1-bit field `0x004a`) | Left untouched on `0x96030003` |
| **`[14]`** | `[14:13]` `I2C_EN` (2b) | **`[14]` (1-bit field `0x004b`)** | **Set to `1` (`0x4000`) by `aipc_module_voip_set_pcm_fs` on `0x96030003`!** |
| **`[13]`** | (part of `I2C_EN`) | **`[13]` (1-bit field `0x004c`)** | **Cleared to `0` (`~0x6000`) by `aipc_module_voip_set_pcm_fs` on `0x96030003`!** |
| **`[12:11]`** | `[12]` `I2C_SLV_EN`, `[11]` `EXT_MDX_M_EN` | **`[12:11]` (2-bit field `0x004d`)** | **Live-verified `i2c_mst1` (`GN25L95` BOSA) uses `BIT(12)` (`0x1000`)!** |
| `[7:6]` | `[7]` `MDX_S_EN`, `[6]` `SPI_EN` | `[7]` (1b), `[6]` (1b) | Both `1` (`0x000000c0`) at U-Boot baseline |

- **Exact `aipc_module_voip_set_pcm_fs` (`0x801beac8`, exported @ `0x806599d8`) dispatch:**
  - `RTL9607C` (`0x96070001`): calls `0x801beaa8` (sets flag `0x8091f1e4 = 1`, `gpio_dir(5, out)`), then RMW `0x1b023014 = (val & ~0x00038000) | 0x00010000` (clears `[17:15]`, sets `BIT(16)`).
  - **`RTL9603CVD` (`0x96030003`):** RMW **`0x1b023014 = (val & ~0x00006000) | 0x00004000`** — clears `[14:13]`, sets **`BIT(14)`**, leaves **`[17:15]`** and **`[12:11]`** untouched!
- **`BIT(12)` (`i2c_mst1` / `GN25L95`) safety check:**
  - U-Boot baseline (`dumps/stock-240813/uboot-info.txt`): `0x1b023014 = 0x000000c0`.
  - After OpenWrt `831-i2c` enables `i2c_mst1` (`BIT(12)`): `0x000010c0`.
  - After Phase 3 RMW `regmap_update_bits(rm, 0x23014, GENMASK(14, 13), BIT(14))`: **`0x000050c0`** (`BIT(14) | BIT(12) | BIT(7) | BIT(6)`).
  - **Completely disjoint from `BIT(12)`.** Still enforce strict `regmap_update_bits()` (never raw `writel`) and re-run `i2cdetect -y -r 0` (`50: UU`, 0 phantoms) during Phase 3 bench bring-up.
- **Clock/IP enable (`0x18000600`, `0x801beb5c`):** Sets `BIT(26)` (`0x04000000`), then `0x1805` (`BIT(12)|BIT(11)|BIT(2)|BIT(0)`), ~100 ms delay. U-Boot read `0xf000ffff` (`BIT(26)=0`, `0x1805` already `1`). Verify live under OpenWrt before enabling PCM clock gating `[O]`.

### 2.4 Remaining Bench-Only Items (Require Live Board / Handset)
1. Confirm live `IO_MODE_EN` (`0x1b023014`), `SDS_CFG` (`0x1b000200`), `0x18000600`, and `0x18008000..0x180080e0` via read-only `rtl9603d_pcm.ko` (no bus hang when reading `0x18008000` with `0x18000600` at boot default).
2. PCB continuity on `M12.210005` for `IC3` (`SLD3`/`RNTSA-09`, `DUSLIC XS` / `PEF32001`): `RST#` -> `gpio0-5`?, SPI `CS`/`SCK`/`MOSI`/`MISO` (confirm true `CS` pin — NOT `gpio1-3`!), `PCM` `DCL`/`FS`/`TX`/`RX`, and `DCDC` (`IBB12` vs `CIBB12`).
3. Exact `PCMCR` bits `11..13`, `PCMCHCNR` TX vs RX bit polarity, `PCMINTMAP`, `PCMBUFOWCHK`, DCL frequency (`2.048` vs `4.096 MHz`), clock edges, bit offset, and MIPS32 BE `rx_byteswap` requirement.
4. `FXSPORT_FLAG=0` in stock `config_hs.xml` (verify `IC3` responds once reset is released regardless of MIB flag).
5. Front-panel `Phone` LED GPIO (unmapped).

---

## 3. Open-Source Research & License Matrix

| Project / Source | Scope | License | Status / Applicability |
|---|---|---|---|
| **`Sirherobrine23/airoha_voip`** (referenced locally via `g2425g-openwrt/notes/research/fxs.md`) | MaxLinear standalone **`drv_tapi_dxs-1.0.0.0`** (TAPI v4 + `PEF32001`/`PEF32002`), SoC PCM/serial wrappers, `chan_en75xx` | `drv_tapi_dxs`: **dual GPL-2.0 / BSD-2**; wrappers: SPDX **GPL-2.0**; blobs: **proprietary (do NOT vendor)** | **Primary reusable SLIC driver base** — validated on `PEF32001` (`IBB12`) on OpenWrt `Linux 6.18` (MIPS). Replace only SoC PCM/SPI glue with clean-room `RTL9603CVD` code. |
| **`dtechterminal/g2425g-openwrt`** (local host reference) | OpenWrt `6.18` MIPS packaging for `PEF32001` (`IBB12`): `drv_tapi_dxs`, `en75xx-looptest`, `g2425g-dxs-extract` (SHA-256 checked user extractor), `asterisk-chan-en75xx` | **GPL-2.0** | **Direct blueprint** for firmware extraction safety, default-off gating, `test_loop` slot/byte-order discovery, and safe handset bring-up. |
| **OpenWrt `ltq-tapi` (`3.13.0`) / `ltq-vmmc` / `chan_lantiq`** | Legacy Lantiq VMMC DSP stack | GPL-2.0 / BSD | **Not usable for `DUSLIC XS`:** TAPI v3 only (incompatible with `drv_dxs` TAPI v4 LL string check), expects on-chip VMMC RTP DSP. |
| **Realtek `rtk_voip-sdk` mirrors** (e.g., `jameshilliard/WECB-VZ-GPL`) | Legacy `RTL819x`/`RTL867x` PCM register reference | GPL-2.0 (mixed vendor drops) | Conceptual reference only; write clean-room Linux 6.18 code using `dma_alloc_coherent()` and `devm_*`. |
| **MaxLinear manuals** (`617580` DXS API PR rev3.0, `617585` DXS UM SD rev2.2) | Official `PEF32001`/`DXS101` API, mailbox, BBD, PCM timing docs | Documentation only | Authoritative reference for `nDCLFreq`, `nSlopeTX/RX`, `nOffsetTX/RX`, and `IBB12` calibration. |

---

## 4. Bus Wiring, Firmware Loading & VoIP Architecture Plan

### 4.1 Bus Wiring & Clock Parameters (Phase 3 Design)
- **Audio bus:** Standard **PCM** highway (4-wire: `DCL`, `FS`, `PCM_TX`, `PCM_RX`), **NOT** ZSI/ISI (`IO_MODE_EN` `[14:13] -> BIT(14)` via `regmap_update_bits`).
- **Frame & sample rate:** `FS = 8 kHz` (`125 us` frame), `DCL = 2.048 MHz` or `4.096 MHz` (verify stock clock/edges at Stage 0/3; sibling `PEF32001` `IBB12` boards use `4.096 MHz`, TX rising / RX falling, 16-bit linear NB, 10 ms = `80` samples = `160 B` DMA page, `PCMBSIZE = 0x27`, `PCMTSR = 0x00020406`).
- **Control bus:** `DUSLIC XS` SPI/serial (`CS`, `SCLK`, `MOSI`, `MISO`) — confirm on `M12.210005` PCB whether routed to dedicated SPI pins or bit-banged GPIOs (use Linux `spi-gpio` or HW SPI controller; **do NOT use `gpio1-3` / global `35`**).
- **Reset:** `gpio0-5` (`active-low`, `HIGH -> 200 ms -> LOW -> 200 ms -> HIGH`) only after confirming PCB continuity and pull-up state.
- **IRQ:** `pcm0` = **GISR `17`** pinned to **`CPU0`** (`smp_affinity = 1`), leaving `CPU1` dedicated to `eth0` (GISR `26`).
- **Runtime firmware path (NEVER committed to git):**
  1. End user extracts both blobs from their own stock `mtd5`/`mtd6` backup squashfs (`rootfs_tree/image/`) using a small host/on-box extractor verifying exact SHA-256 checksums:
     - `/lib/firmware/dxs/fw_dxs-2.1.3.bin` (`20,168 B`, optional PRAM patch; chip falls back to internal ROM for `identify` mode)
     - `/lib/firmware/dxs/IBB12_R600.BIN` (`514 B`, **required** for `IBB12` DC/DC line supply calibration)
  2. Kernel driver loads both strictly at runtime via `request_firmware("dxs/fw_dxs-2.1.3.bin", ...)` and `request_firmware("dxs/IBB12_R600.BIN", ...)`.
  3. Add `/lib/firmware/dxs/` to `/lib/upgrade/keep.d/` so extracted files persist across `sysupgrade` without ever entering any git commit or published image.
  4. **Default-off safety:** Module does not `AUTOLOAD`, DT node stays disabled unless explicitly enabled, and UCI flag defaults to `enabled='0'` (mirroring `gr6011.pon.laser='0'`).

### 4.2 Linux 6.18 / OpenWrt Userspace VoIP Stack Comparison

| Stack Option | Footprint (64 MiB DDR2) | Complexity / Risk | Verdict |
|---|---|---|---|
| **Kernel `rtl9603d_pcm` + `drv_tapi_dxs` (`/dev/rtkfxs0` char dev) + `baresip`** | **Very low** (~1–2 MiB RSS, tiny package) | **Lowest risk** for single-FXS ONU | **Recommended default for single-FXS home use.** Reuses proven `drv_tapi_dxs` for DC-DC/BBD/hook/ring/DTMF/CID, exposes a simple char dev (160 B 10 ms 16-bit PCM `read`/`write` + minimal `ioctl`/`poll` for hook/ring/DTMF), and runs lightweight C `baresip` (SIP + RTP + G.711 u-law/A-law) with plenty of headroom alongside EPON + PPPoE + LuCI. |
| **Same kernel stack (`/dev/rtkfxs0`) + Asterisk 22/24 LTS (`chan_pjsip` + minimal `chan_rtkfxs`, `=m`)** | Medium (~1.7–2.5 MiB flash, higher RSS) | Low (reuses `chan_en75xx` pattern; **use `chan_pjsip`**, `chan_sip` removed in Asterisk 21) | **Best optional upgrade** if dialplans, IVR, or multiple SIP accounts/trunks are wanted. Same `/dev/rtkfxs0` ABI serves both `baresip` and Asterisk! |
| **Standalone `pjproject` (`pjsua`) C daemon over `/dev/rtkfxs0`** | Very low | Medium (custom C daemon maintenance) | Good fallback if `baresip` lacks a needed SIP quirk. |
| **ALSA `snd-pcm` + `chan_alsa`** | Low | Medium (lacks native hook/ring/DC-DC signaling, needs sideband char dev anyway) | Useful only if wanting `aplay`/`arecord` bench checks; `/dev/rtkfxs0` is simpler. |
| **Custom userspace DXS SPI/mailbox loader (`spidev`)** | Low | **High** (still requires kernel PCM DMA driver + duplicates `drv_tapi_dxs` BBD/calibration/ring-trip state machines) | **Skip** — higher risk of mis-driving DC/DC converter (`Q2`/`FZT955`) and no maintenance advantage over dual GPL-2.0/BSD-2 `drv_tapi_dxs`. |
| **DAHDI (`dahdi-linux-complete`)** | Heavy | High (out-of-tree 6.18 MIPS32 BE porting burden, no DXS driver) | **Skip.** |

> **Recommended architecture:** Build a single boring, tiny **`/dev/rtkfxs0` misc char dev ABI** on top of `rtl9603d_pcm` (DMA-coherent ch0, GISR 17 on CPU0) + `drv_tapi_dxs` (`request_firmware` from `/lib/firmware/dxs/`), with **`baresip` as primary lightweight SIP client** and optional `=m` **Asterisk (`chan_pjsip` + `chan_rtkfxs`)** for full PBX features.

---

## 5. Skeleton Driver (`rtl9603d_pcm.c`), Build Wiring & DTS Stub

Skeleton driver location (strictly **read-only at probe and remove** — zero MMIO writes, zero `regmap_update_bits`/`regmap_write`, zero GPIO toggles, zero IRQ enable, zero DMA allocation, disabled by default):
- `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c`
- Exposes `/sys/kernel/debug/rtl9603d-pcm/{regs,status}`:
  - `regs`: boot snapshot + live readback of all 57 registers (`0x00..0xe0`).
  - `status`: read-only `IO_MODE_EN` (`0x23014`, showing `BIT(12)`, `BIT(14)`, `BIT(13)`, `BIT(16)`, `BIT(17)`) and read-only `SDS_CFG` (`0x000200`, decoding `CFG_SDS_MODE` `0x1f`/`0x04`/`0x08`/`0x0c` so any future conflict with PON is immediately visible without touching the register).

### Standalone Build Hook Patch (`openwrt-port/phase3-fxs.patch`)
- Provided as standalone patch **`openwrt-port/phase3-fxs.patch`** (do NOT edit `openwrt-port/phase1.patch`).
- Adds `CONFIG_REALTEK_RTL9603D_PCM` (`tristate`, **`default n`**, `depends on (MACH_REALTEK_RTL || COMPILE_TEST) && OF && HAS_IOMEM`, `select MFD_SYSCON`) to `drivers/misc/Kconfig` and `obj-$(CONFIG_REALTEK_RTL9603D_PCM) += rtl9603d_pcm.o` to `drivers/misc/Makefile`.
- Drop into `target/linux/realtek/patches-6.18/834-misc-add-rtl9603d-pcm.patch` when activating Phase 3, and add `# CONFIG_REALTEK_RTL9603D_PCM is not set` to `target/linux/realtek/rtl960x/config-6.18` (kernel symbols belong in `config-6.18`, NOT `gr6011-squashfs.config`; default builds remain untouched).
- Note on `IO_GPIO_EN` (`v24`/`84f36cc`): `RTL9603CVD` places `IO_GPIO_EN` at switch offset **`0x1b00003c`** (not `0x38`), so `realtek,rtl9603d-pinctrl` is required before using `gpio0-5` as a Linux GPIO.

### Future DTS Stub Snippet (do NOT edit active `rtl9607_digisol_dg-gr6011.dts` yet)
```dts
/*
 * Phase 3 stub (place at root level next to pon@1b700000).
 * Keep status = "disabled" until Stage 0 read-only audit passes, and leave
 * reset-gpios commented out until PCB continuity confirms IC3 RST# -> gpio0-5.
 * Never use gpio1-3 (global 35 = green:power) or gpio0-2 (TX_DISABLE).
 */
pcm0: pcm@18008000 {
	compatible = "realtek,rtl9603d-pcm";
	reg = <0x18008000 0x100>;
	interrupt-parent = <&intc>;
	interrupts = <17>;
	realtek,switch = <&switch0>;
	/* reset-gpios = <&gpio0 5 GPIO_ACTIVE_LOW>; */
	status = "disabled";
};
```

> **Copy-paste bring-up runbook:** See [`09-phase3-dxs-bringup-plan.md`](09-phase3-dxs-bringup-plan.md) for Stage 0 -> Stage 7 commands, local firmware extraction, safety limits, and `baresip` SIP call verification.

---

## 6. Minimal Safe Phase 3 Bring-Up Test Plan (After Phase 2 EPON Is Live)

Run sequentially; stop immediately on any bus hang, `i2c-0` phantom, PON drop, DC-DC fault, or thermal anomaly.

1. **Stage 0 — Read-only silicon & PCB audit (zero writes, no handset):**
   - Load read-only `rtl9603d_pcm.ko`; dump `/sys/kernel/debug/rtl9603d-pcm/{regs,status}` (confirm no bus hang, record `IO_MODE_EN`, `SDS_CFG`, `0x18008000..0x180080e0`).
   - Confirm `i2c-0` (`50: UU`, 0 phantoms) and PON (`epon_status`) remain untouched.
   - Verify PCB continuity for `IC3` (`RST#` -> `gpio0-5`?, SPI `CS`/`SCK`/`MOSI`/`MISO`, PCM `DCL`/`FS`/`TX`/`RX`).
2. **Stage 1 — `IO_MODE_EN` RMW + `identify` mode (no firmware, no DC/DC voltage):**
   - Apply `regmap_update_bits(rm, 0x23014, GENMASK(14, 13), BIT(14))` — **confirm `BIT(12)` stays `1`** and `SDS_CFG` (`0x1b000200`) stays `0x0c` (EPON) / `0x08` (GPON)!
   - Re-verify `i2cdetect -y -r 0` (`50: UU`, 0 phantoms) and PON RX lock.
   - Release `gpio0-5` (if held low), probe `drv_tapi_dxs` in `identify` mode; expect DXS access pass + ROM version readout.
3. **Stage 2 — Runtime firmware + `IBB12` calibration (open RJ11, no handset):**
   - Verify SHA-256 of user-extracted `/lib/firmware/dxs/{fw_dxs-2.1.3.bin,IBB12_R600.BIN}`.
   - Load PRAM patch -> `DEV_START` -> `IBB12_R600.BIN` -> calibrate; confirm `linefeed = STANDBY`, `hook = on-hook`, `faults = 0x0`.
4. **Stage 3 — PCM loopback (no handset required):**
   - Allocate DMA-coherent ping-pong ch0 buffers (`160 B` = 10 ms @ 8 kHz 16-bit linear, `PCMBSIZE = 0x27`), pin GISR `17` to `CPU0`.
   - Verify steady `100 Hz` IRQ cadence, `0` overruns/underruns.
   - Close DXS 8 kHz digital loop (`test_loop`), send 1 kHz sine (`peak = 8192`), sweep byte order (`as-is` vs `rx_byteswap=1`) and timeslots (`0/0`, `2/2`, `4/4`, `4/3`). Pass: `>= 0.995` energy share at 1 kHz, exact peak, `0` DMA errors.
5. **Stage 4 — Hook detect (handset connected):**
   - Lift handset -> confirm `off-hook` event; replace -> confirm `on-hook`; verify hook-flash timing.
6. **Stage 5 — Dial tone & DTMF (handset connected):**
   - Generate India/BSNL **`400 Hz` continuous dial tone** (and `400 Hz` `0.4/0.2/0.4/2.0 s` ringback) via TX DMA or DXS tone generator; verify clean audio and DTMF decode (`0-9`, `*`, `#`).
7. **Stage 6 — Ring & ring-trip (handset connected):**
   - Ring at `25 Hz` (stock XML default `RING_VOLTAGE_FREQ=70`, cadence e.g. `1 s ON / 2 s OFF` or stock `2 s ON / 4 s OFF`); confirm audible ring without DC-DC brownout/fault, then lift mid-ring to confirm instant ring-trip and cutover.
8. **Stage 7 — SIP call soak (LAN first, then BSNL):**
   - Test 2-way voice via `baresip` (or optional Asterisk `chan_pjsip` + `chan_rtkfxs`) over LAN; verify zero regression in `eth0` throughput on `CPU1` (`645/468 Mbps` baseline) and EPON uptime, and monitor `IC3`/`IC4` thermals.
