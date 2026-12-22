# Phase 3 FXS / VoIP Hardware Map (`RTL9603CVD` PCM + MaxLinear `DUSLIC XS`)

Clean-room analysis prepared on branch `feat/phase3-fxs-pcm` (base `347aecf`) for the **DIGISOL DG-GR6011** ONU (`RTL9601D` / `RTL9603CVD`, chip id `0x96032000`, `MIPS32 BE mips_24kc_musl`, OpenWrt `Linux 6.18.68`, `64 MiB` DDR2 SiP).

> **Safety & Legal Boundary:** No vendor binary is committed to this repository. `fw_dxs-2.1.3.bin` (`20,168 B`, SHA-256 `779afa0255e079319ccb264acba714816505c7bcda60c73b967b0c2259dae824`) and `IBB12_R600.BIN` (`514 B`, SHA-256 `4069017d3ae0c516fc593598d73b98ee7ce71822535223be2d4a4cb5d066b63b`) must be extracted by the end user from their own stock firmware backup and loaded at runtime via `request_firmware()`.
>
> **Verification tags:** `[V-stock]` = directly verified from stock `Linux-4.4.140` (`uImage.kernel` @ `0x80010000`) or `dumps/stock-240813/root-hw-probe.txt`; `[V-csv]` = from `research/realtek-registers/*-rtl9607c.csv` (sibling die — verify live); `[O]` = open hardware question requiring live-board confirmation.

---

## 1. PCM Controller Register Map (`0x18008000..0x180080e0`)

All 57 offsets (53 directly logged by the stock dump routine + 4 stride-inferred slots: `CH3TXBSA`/`CH3RXBSA` and `CH7TXBSA`/`CH7RXBSA`) below are mapped directly from the stock kernel's `voip/pcm/regs` dump routine (`0x803ea2b0..0x803eaf2c`, KSEG1 `0xb80080xx` = physical `0x180080xx`). `[V-stock]`

The controller is organized as **four 4-channel banks** (16 PCM channels total: ch 0–3, 4–7, 8–11, 12–15) plus global control, interrupt routing, wideband timeslot, and buffer-ownership registers. Note that the stock dump routine prints channels 0–2, 4–6, 8–11, and 12–15, leaving consistent 4-byte slots for `CH3*BSA` (`0x1c`/`0x2c`) and `CH7*BSA` (`0x50`/`0x60`).

| Offset | Phys Addr | Name | Bank / Purpose | Verified Bit Layout / Semantics |
|---|---|---|---|---|
| `0x00` | `0x18008000` | `PCMCR` | Global control | `[V-stock]` Init sequence writes `0x1800` (`BIT(12) \| BIT(11)`), `0x0000`, `0x1800` (`0x803e73a4..0x803e742c`). Runtime helper toggles `BIT(13)` (`0x2000`, `0x803ea0b8` / `0x803ea118`). Exact naming of bits `11..13` (enable / FS / CLK / loopback / reset) needs live read confirmation `[O]`. |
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
- **DMA ring model (Realtek `rtk_voip` heritage):** Per channel, two-page ping-pong DMA buffers (`P0` and `P1`) backed by uncached/DMA-coherent memory (`dma_alloc_coherent()` on Linux 6.18, never raw `virt & 0x1fffffff`), sized to a multiple of 4 bytes (typically 10 ms = 80 samples × 2 bytes = `160 B` linear 16-bit @ 8 kHz, so `PCMBSIZE` field = `(160 >> 2) - 1 = 39 = 0x27`). Notice `rtl960x` GMAC DMA already demonstrated non-coherent cache hazards on this SoC (`v8` `non-realtek` collision), so use `dma_alloc_coherent()` strictly for all PCM TX/RX buffers.
- **Interrupt line:** Stock `/proc/interrupts` (`dumps/stock-240813/root-hw-probe.txt`): `32: rtkgic 9 pcm0`, pinned to `CPU0` (keeps `CPU1` free for `eth0` GISR `26`). Translates to **GISR `17`** (`<17>` under `&intc`).
- **Stock char device ABI:** Major `253` (`voip`): `pcmtx0` (64), `pcmrx0` (65), `pcmtx1` (73), `pcmrx1` (74), `ipc` (66), `dtmfdet0` (76), `dtmfdet1` (77), `ivr8k` (16), `log_ioctl` (40), `mgr` (1).
- **Audio bus mode:** Standard **PCM** (NOT ZSI/ISI — stock logs `"ZSI/ISI mode are not supported"` at `0x8062ff00`). On the DUSLIC XS side, verify 8 kHz FS, DCL frequency (commonly `2.048` or `4.096 MHz`), TX/RX clock edge polarity, bit offset, and sample byte order (big-endian MIPS32 vs little-endian codec words) during loopback bring-up.

---

## 2. Pinmux, Clocks, Reset GPIO & SPI Chip-Select (Critical Discrepancies)

### 2.1 `IO_MODE_EN` (`0x1b023014`) — `RTL9603CVD` ≠ `RTL9607C`!
Stock function `0x801beac8` dispatches on `chip_id` (`*(u32 *)0x8091f158`) before modifying `0xbb023014` (`IO_MODE_EN`):

| Chip ID | Branch in `0x801beac8` | Clear Mask | Set Mask | Meaning vs `RTL9607C` CSV `[V-csv]` |
|---|---|---|---|---|
| `0x96070001` (`RTL9607C`) | `beql` → `0x801beb1c` (also calls `0x801beaa8`, GPIO 5 setup) | `0x00038000` (bits `[17:15]`) | **`BIT(16)` (`0x00010000`)** | CSV calls `BIT(17)=SLIC_PCM_EN`, `BIT(16)=SLIC_ZSI_EN`, `BIT(15)=SLIC_ISI_EN`. |
| **`0x96030003` (`RTL9603CVD`)** | `0x801beaf4..0x801beb14` (returns directly) | **`0x00006000` (bits `[14:13]`)** | **`BIT(14)` (`0x00004000`)** | **Does NOT set `BIT(16)` or `BIT(17)`!** Matches Phase 2's discovery that `RTL9603CVD`'s `IO_MODE_EN` layout is shifted relative to `RTL9607C` (`i2c_mst1` uses `BIT(12)`, not `BIT(13)`). |

- **Also note `0x1b000200` vs `0x1b000270` (`0x801bea30`):** Clears bits `[4:0]` and sets `0x04` on `0xbb000200` for `0x96030003` (vs `0xbb000270` for `0x96070001`). **Caution:** `0x1b000200` is the same register used for `SDS_CFG` (`0x08` GPON / `0x0c` EPON) in `rtl9603d_pon.c`! **Never blindly call `0x801bea30`'s write (`0x04`) when PON is active** without first verifying the live board value and bitfield ownership `[O]`.
- **Clock / IP enable (`0x18000600`, `0x801beb5c`):** For `0x96030003` or `0x96070001`, sets `BIT(26)` (`0x04000000`), then sets `0x1805` (`BIT(12) | BIT(11) | BIT(2) | BIT(0)`), and delays `~100 ms`. On U-Boot baseline, `0xb8000600` read `0xf000ffff` (bits `26` and `12,11,2,0` were already `0`/`1`: `BIT(26)` was `0`, `0x1805` was already `1`). Verify live under OpenWrt before enabling PCM clock gating `[O]`.
- **Caution with `I2C` (`BIT(12)`):** Because `RTL9603CVD` routes `i2c_mst1` (GN25L95 BOSA) on `IO_MODE_EN` `BIT(12)`, any `IO_MODE_EN` update for SLIC/PCM must be strictly read-modify-write via the `switch0` syscon regmap (never touching `BIT(12)`!).

### 2.2 SLIC Reset GPIO, SPI Chip-Select & `csmode`
- **Reset GPIO (`0x801be940`) `[V-stock]`:** Pulses **global GPIO `5`** (`gpio0` pin `5`, *distinct* from `gpio1` pin `5` = `btn,reset`) **HIGH → 200 ms → LOW → 200 ms → HIGH**, logging `"Pull high GPIO %d"` / `"Pull low GPIO %d"` / `"Start SLIC init...."`. Note `FXSPORT_FLAG=0` in the live unit's `config_hs.xml`, though the PCB populates MaxLinear `IC3` (`SLD3` / `RNTSA-09`, `2237 4`) + `Q2` (`FZT955`) + `470` inductor + RJ11 FXS jack.
- **SPI Chip-Select GPIO conflict `[V-stock]` / `[O]`:** Stock helper `0x8042274c..0x804227cc` logs `"init gpio = 0x[%x]"` / `"pull high gpio = 0x[%x]"` with **global GPIO `35`** (`0x23`). **WARNING:** `35 - 32 = 3`, i.e., `gpio1` pin `3`, which is already bound to **`led_power`** in `rtl9607_digisol_dg-gr6011.dts`! Do **NOT** drive GPIO `35` blindly on DG-GR6011; it is almost certainly a reference-board default from a different SKU (`0x8064d829` `"Error csmode=%d, csmode should be 0 or 1"`). Verify actual DUSLIC XS SPI CS / SCLK / MISO / MOSI / RESET pins via PCB continuity/ohmmeter or stock live `dmesg` + GPIO dump `[O]`.
- **Generic SDK scripts (NOT DG-GR6011 verified):** `disableSlic.sh` references GPIOs `28` and `38` (`gpio1` pin `6`); `disableSlic_vb.sh` references GPIO `28`. Treat as unconfirmed for DG-GR6011.

### 2.3 Open Hardware Questions (Must Verify on Live Board Before Any Write)
1. **Live `IO_MODE_EN` (`0x1b023014`) bit assignment:** Dump `0x1b023014` under stock Linux 4.4 (after `rcm_voip` / `voip_def_init`) vs OpenWrt. Confirm whether `BIT(14)` (`0x4000`) alone enables PCM pins, or whether `BIT(16)`/`BIT(17)` is involved, and verify no pin clash with `i2c_mst1` (`BIT(12)`), UART0, or LEDs.
2. **Exact `RTL9603CVD` `0x1b000200` interaction:** Confirm whether `0x801bea30` (`val & ~0x1f | 0x04`) is actually skipped or runs on EPON units (it conflicts with `SDS_CFG=0x0c`!).
3. **Actual `DUSLIC XS` control bus & CS/RESET GPIOs on PCB `M12.210005`:** Trace `IC3` (`SLD3`/`RNTSA-09`) pins to `IC4` (`RTL9601D` LQFP-128) — confirm whether control uses standard SPI (bit-banged GPIO or hardware controller) or PCM-muxed CSI/serial, confirm exact CS GPIO (NOT `gpio1 3` `led_power`!), confirm reset GPIO (`gpio0 5` vs pull-up), and verify `DCDC` topology (`IBB12` vs `CIBB12` matching `IBB12_R600.BIN`).
4. **Live `PCMCR` (`0x18008000`) bit meanings:** Read `0x18008000..0x180080e0` on stock Linux 4.4 (when idle vs VoIP initialized) and verify `PCMCR` bits `11..13`, `PCMCHCNR` TX vs RX bit polarity (`bit 0` vs `bit 1`), `PCMINTMAP`, `PCMBUFOWCHK`, and whether `0x18008000` is accessible with `0x18000600` at its OpenWrt boot value (no bus hang!).
5. **DUSLIC XS PCM clock/FS/slot parameters:** Measure or dump DCL frequency (`2.048 MHz` vs `4.096 MHz`), FS (`8 kHz`), TX/RX clock edge, bit offset, and byte-swap requirement on MIPS32 BE (note `EN7528` needed `rx_byteswap=1` for 16-bit linear audio).
6. **FXS LED GPIO:** Front-panel `Phone` LED pin is still unmapped (`gpio` scan pending).
7. **Live `FXSPORT_FLAG`:** Stock `config_hs.xml` has `FXSPORT_FLAG=0`; verify whether stock bootloader/userspace skips SLIC probe unless enabled, or whether `IC3` responds immediately once out of reset.

---

## 3. Open-Source Research & License Matrix

| Project / Source | Scope | License | Status / Applicability |
|---|---|---|---|
| **`Sirherobrine23/airoha_voip`** (GitHub; referenced locally in `g2425g-openwrt/notes/research/fxs.md`) | Includes MaxLinear's standalone **`drv_tapi_dxs-1.0.0.0`** (TAPI v4 + `PEF32001`/`PEF32002` DXS driver), SoC PCM/serial bridge wrappers, `chan_en75xx` Asterisk channel driver | `drv_tapi_dxs`: **dual GPL-2.0 / BSD-2**; wrapper src: SPDX **GPL-2.0** (no top-level LICENSE file noted); firmware blobs: **proprietary (do NOT vendor)** | **Primary reusable SLIC driver base.** Validated on `PEF32001` (`IBB12`) on OpenWrt `Linux 6.18` (MIPS). Replace only the SoC PCM/SPI glue with our clean-room `RTL9603CVD` drivers. |
| **`dtechterminal/g2425g-openwrt`** (present locally on build host) | Complete OpenWrt `6.18` MIPS packaging for `PEF32001` (`IBB12`): `drv_tapi_dxs`, `en75xx-fxs-bench-test` (`en75xx-looptest`), `g2425g-dxs-extract` (user-side extractor + SHA-256 verification), `asterisk-chan-en75xx` | **GPL-2.0** | **Direct blueprint** for firmware extraction safety, default-off gating, `test_loop` slot discovery, and Asterisk integration. |
| **OpenWrt `ltq-tapi` (`3.13.0`) / `ltq-vmmc` / `chan_lantiq`** | Legacy Lantiq VMMC DSP stack | GPL-2.0 / BSD | **Not usable for `DUSLIC XS`:** `ltq-tapi` is **TAPI v3**, while `drv_dxs` requires **TAPI v4** (exact LL interface string check), and `chan_lantiq` expects an on-chip VMMC RTP DSP rather than host PCM. |
| **Realtek `rtk_voip-sdk` mirrors** (e.g. `jameshilliard/WECB-VZ-GPL`, `rtl819x/linux-2.6.30/rtk_voip-sdk/voip_drivers`) | Legacy `RTL819x`/`RTL867x` PCM controller reference (`PCMCR`, `PCMCHCNR`, `PCMTSR`, `PCMBSIZE`) | GPL-2.0 (mixed vendor drops — audit individual headers before copying anything!) | **Conceptual reference only.** Prefer clean-room Linux 6.18 driver using `dma_alloc_coherent()`, `devm_*`, and standard DT bindings rather than porting 2.6.30 code. |
| **MaxLinear public manuals** (`617580` DXS API PR rev3.0, `617585` DXS UM SD rev2.2, hosted on `openwrt.org/_media/`) | Official `PEF32001` / `DXS101` register, mailbox, BBD, and PCM interface documentation | Documentation only | Useful for confirming `DUSLIC XS` `nDCLFreq`, `nSlopeTX/RX`, `nOffsetTX/RX`, and mailbox semantics. |

> **Firmware note (`fw_dxs-2.1.3.bin` + `IBB12_R600.BIN`):** Per `g2425g-openwrt` findings on the same `PEF32001` (`IBB12`) silicon, the PRAM patch (`fw_dxs`, `DXSF`) is optional (chip falls back to internal ROM for identify tests), whereas the **514-byte `IBB12` BBD coefficient file (`IBB12_R600.BIN`) is required** before calibrating and starting the DC/DC line supply. Neither file may ever be committed to git — extract from the user's own stock `mtd5`/`mtd6` squashfs into `/lib/firmware/dxs/` (with SHA-256 verification) and load via `request_firmware()`.

---

## 4. Clean-Room Userspace VoIP Architecture Recommendation

For a **`64 MiB` DDR2** single-FXS ONU running `Linux 6.18.68`, optimize for **simplicity, low RAM footprint, maintainability, and upstream compatibility**:

| Option | Verdict | Rationale |
|---|---|---|
| **Kernel `rtl9603d_pcm` + `drv_tapi_dxs` (with thin SPI/bridge) + Asterisk (`chan_pjsip` + minimal `chan_rtkfxs` modeled on `chan_en75xx`)** | **Recommended** | Reuses battle-tested `drv_tapi_dxs` (GPL-2.0/BSD-2) for hook/ring/DTMF/CID/BBD/DC-DC without reinventing analog telecom state machines, avoids DAHDI's heavy kernel framework, and uses a tiny `/dev/rtkfxs0` char dev (read/write 8 kHz 16-bit PCM frames + simple ioctl/poll for hook/ring/DTMF). Asterisk 22/24 LTS with **`chan_pjsip`** (note: `chan_sip` was removed in Asterisk 21!) and `codec_ulaw`/`codec_alaw` fits easily on flash as an optional package (`=m`). |
| **ALSA `snd-pcm` + `chan_alsa`** | Good bench alternative | Nice for quick `arecord`/`aplay` loopback audio testing, but lacks native SLIC telephony signaling (hook flash, ringing cadence, DC/DC fault, CID) so you still need a sideband control char dev anyway. |
| **DAHDI (`dahdi-linux-complete` 3.4.0)** | Skip | Too heavy and high-maintenance to patch for out-of-tree `6.18` MIPS32 BE SoC PCM + single FXS channel; no existing `DUSLIC XS` DAHDI driver. |
| **Standalone bare-bones `pjsua` / custom SIP client** | Optional ultra-light fallback | If `64 MiB` RAM is tight while running EPON + PPPoE + LuCI, a tiny `libpjproject` (2.18) C daemon speaking directly to `/dev/rtkfxs0` uses far less RAM than Asterisk — keep the `/dev/rtkfxs0` ABI simple so either Asterisk or a tiny SIP daemon can sit on top. |

---

## 5. Skeleton Driver (`rtl9603d_pcm.c`), Build Wiring & DTS Stub

Skeleton driver location (strictly **read-only at probe** — zero MMIO writes, zero GPIO changes, zero IRQ enable, zero DMA allocation, disabled by default):
- `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c`
- Exposes `/sys/kernel/debug/rtl9603d-pcm/{regs,status}` (read-only snapshot + live readback of `0x00..0xe0`, `IO_MODE_EN` read-only via `switch0` syscon if linked).

### Future `drivers/misc/Kconfig` & `Makefile` Stub (do NOT apply until Phase 3 bench test)
```kconfig
config REALTEK_RTL9603D_PCM
	tristate "Realtek RTL9603CVD PCM controller (Phase 3 FXS)"
	depends on (MACH_REALTEK_RTL || COMPILE_TEST) && OF && HAS_IOMEM
	select MFD_SYSCON
	help
	  Clean-room skeleton driver for the Realtek RTL9603CVD/RTL9601D-VD
	  PCM controller (0x18008000..0x180080e0, GISR 17). Read-only at probe
	  until hardware pinmux and DUSLIC XS wiring are verified on the board.
```
```makefile
obj-$(CONFIG_REALTEK_RTL9603D_PCM)	+= rtl9603d_pcm.o
```

### Future DTS Stub Snippet (do NOT edit active `rtl9607_digisol_dg-gr6011.dts` yet)
```dts
/* Phase 3 stub — keep status = "disabled" until live pinmux/GPIO audit passes. */
pcm0: pcm@18008000 {
	compatible = "realtek,rtl9603d-pcm";
	reg = <0x18008000 0x100>;
	interrupt-parent = <&intc>;
	interrupts = <17>;
	realtek,switch = <&switch0>;
	status = "disabled";
};
```
*(Note: do not add `reset-gpios` or `cs-gpios` until PCB continuity confirms `gpio0 5` and the true SPI CS pin — never use `gpio1 3` / global `35` which is `led_power`!)*

---

## 6. Minimal Phase 3 Bring-Up Test Plan

Run sequentially; stop immediately if any step fails or shows a voltage/thermal/bus fault.

1. **Stage 0 — Read-only silicon audit (no writes, no handset):**
   - Load `rtl9603d_pcm.ko` (read-only probe) on a booted OpenWrt image.
   - Verify no bus hang, capture `/sys/kernel/debug/rtl9603d-pcm/regs` and `status` (`IO_MODE_EN`, `0x18008000..0x180080e0`).
   - Compare against stock Linux 4.4 values of `0x1b023014`, `0x1b000200`, `0x18000600`, and `0x18008000..0x180080e0`.
   - Confirm PCB continuity for `IC3` (`DUSLIC XS`) `CS`, `SCK`, `MOSI`, `MISO`, `RST`, `DCL`, `FS`, `PCM_TX`, `PCM_RX`.
2. **Stage 1 — SLIC identity over control bus (no firmware, no DC/DC voltage):**
   - Apply verified `IO_MODE_EN` RMW (preserving `BIT(12)` for `i2c_mst1`!) and verified reset pulse.
   - Probe `drv_tapi_dxs` in `identify` mode; confirm `DXS` chip access test passes and ROM version reads cleanly.
3. **Stage 2 — Firmware + BBD + DC/DC calibration (open RJ11, no handset):**
   - Place user-extracted `fw_dxs-2.1.3.bin` and `IBB12_R600.BIN` in `/lib/firmware/dxs/`, verify SHA-256 checksums.
   - Boot PRAM patch → `DEV_START` → load `IBB12_R600.BIN` → run calibration → confirm linefeed `STANDBY`, `on-hook`, zero fault events.
4. **Stage 3 — PCM loopback (no handset required):**
   - Allocate DMA-coherent ping-pong TX/RX buffers for ch 0 (`160 B` = 10 ms @ 8 kHz 16-bit linear).
   - Enable `PCM` TX/RX IRQ on `CPU0` (GISR `17`), verify steady `100 Hz` interrupt cadence and `0` overrun/underrun errors.
   - Close `DUSLIC XS` 8 kHz digital loop (`test_loop`), send a 1 kHz sine (`peak=8192`), measure captured FFT/energy share at 1 kHz across byte orders (`as-is` vs `rx_byteswap=1`) and timeslots (e.g. `0/0`, `2/2`, `4/4`, `4/3`). Pass criterion: ≥ `0.995` tone share, exact amplitude, `0` DMA errors.
5. **Stage 4 — Hook detect (RJ11 handset connected):**
   - Lift handset → verify `off-hook` event in dmesg / `/dev/rtkfxs0`; replace handset → verify `on-hook` event; verify hook-flash timing.
6. **Stage 5 — Dial tone & DTMF (handset connected):**
   - Play `400 Hz` / `350+440 Hz` (India/BSNL uses `400 Hz` continuous dial tone, `400 Hz` 0.4/0.2/0.4/2.0 s ringback) into TX DMA or DXS tone generator; verify clean audible tone and DTMF digit decode (`0–9`, `*`, `#`).
7. **Stage 6 — Ring generation & ring-trip (handset connected):**
   - Trigger standard ring cadence (e.g., `1 s ON / 2 s OFF`, `25 Hz` / `50–70 Vrms` per `IBB12` BBD limit); confirm handset rings loudly without brownout/DC-DC fault, then lift handset mid-ring and confirm immediate ring-trip + audio path cutover.
8. **Stage 7 — End-to-end VoIP soak:**
   - Bring up Asterisk (`chan_pjsip` + `chan_rtkfxs`) over LAN first (zero WAN dependency), verify 2-way voice, check `eth0` throughput on `CPU1` stays unaffected (zero regression vs `645/468 Mbps`), and monitor `IC3`/`IC4` thermals.
