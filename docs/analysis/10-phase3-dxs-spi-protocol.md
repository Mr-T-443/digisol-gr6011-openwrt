# Phase 3 `DUSLIC XS` (`PEF32001`) Hardware SPI Bus & Clean-Room Protocol Design

Clean-room analysis on branch `feat/phase3-dxs-spi` (branched from `origin/feat/phase3-fxs-pcm @ cebf39c`) for the **DIGISOL DG-GR6011** ONU (`RTL9601D` / `RTL9603CVD`, chip id `0x96032000`, `MIPS32 BE mips_24kc_musl`, OpenWrt `Linux 6.18.68`, `v27` live on BSNL FTTH EPON).

> **Safety & Legal Boundary:** Zero proprietary firmware bytes or coefficient payloads are reproduced here or committed to git. Structural offsets, magic tags, and lengths below describe container framing only; users must extract `fw_dxs-2.1.3.bin` (`20,168 B`) and `IBB12_R600.BIN` (`514 B`) from their own stock backup into `/lib/firmware/dxs/` for runtime `request_firmware()` loading.
>
> **Verification tags:** `[V-stock]` = directly verified from stock `Linux-4.4.140` (`uImage.kernel` @ `0x80010000`) or rootfs scripts; `[V-ref]` = standard MaxLinear `DUSLIC XS` / `PEF32001` (`617580`/`617585` manuals & `g2425g-openwrt` notes); `[O]` = confirm exact bit/opcode against `drv_tapi_dxs-1.0.0.0` headers or logic analyzer during Stage 2 bench bring-up.

---

## 1. Exact Stock `DUSLIC XS` Control Bus on `RTL9603CVD` `[V-stock]`

### 1.1 Dedicated VoIP Hardware SPI Controller (`0x18009000..0x1800901c`)
Disassembling `SLIC_init_dxs` (`0x803f8404..0x803f8940`), `voip/spi_regs` (`0x80422648..0x80422740`), `_init_rtl_spi_dev_type_hw4` (`0x80422918`), and the hardware SPI init/transfer routines (`0x804228a0`, `0x80421fb0..0x804220e4`) proves the `DUSLIC XS` does **NOT** share the SPI NOR flash controller (`0x18001200`, `FM25Q128A`) and does **NOT** use bit-banged GPIOs in production mode.

It uses Realtek's dedicated **VoIP Hardware SPI Master at `0x18009000..0x1800901c`** (KSEG1 `0xb8009000..0xb800901c`):

| Offset | Phys Addr | Name | Stock Init / Usage (`[V-stock]`) |
|---|---|---|---|
| `0x00` | `0x18009000` | `SPICNR` | Control / trigger / busy register. Single-byte transfer writes `0x10` (`BIT(4)` = start), then polls `SPICNR & 0x10` until clear (`0x80422024..0x80422034`). Cleared to `0` by `0x80420f00` reset helper. |
| `0x04` | `0x18009004` | `SPISTR` | Status register (read in `voip/spi_regs`; cleared in `0x80420f24`). |
| `0x08` | `0x18009008` | `SPICKDIV` | Clock divider. `0x804228b4` writes **`0x07000000`** (`div = 7` in `[31:24]`). On the `200 MHz` LX bus (`04-live-silicon-facts.md`), verify exact SCLK frequency (typically `12.5 MHz` or slower depending on internal prescaler) with a scope before running long transfers `[O]`. |
| `0x0c` | `0x1800900c` | `SPIRDR` / `SPITDR` | Shared MSB-aligned RX/TX data register (`[31:24]` holds the byte!). Transfer writes TX byte `byte << 24` (e.g. `0x06000000` at `0x8042201c`), polls `SPICNR & 0x10`, then reads `reg >> 24` (`0x8042203c..0x80422040`). |
| `0x10` | `0x18009010` | `SPITCR` | Transfer & CS control register. `0x804228a0` writes **`0x00201823`**. Bits `[31:26]` (`0xfc000000`) select active HW CS line (`0x80000000 >> spiCS_`, `0x80421fc4..0x80421fd8`). Bits `[23:20]` (`0x00f00000`) are updated to `0x00200000` (`BIT(21)`) before triggering (`0x80421ff8..0x80422018`). |
| `0x14` | `0x18009014` | `SPICDTCR0` | CS deassertion timing control 0 (`0x80420fb4`). |
| `0x18` | `0x18009018` | `SPICDTCR1` | CS deassertion timing control 1 (`0x80420fd8`). |
| `0x1c` | `0x1800901c` | `SPITCALR` | Timing calibration register. `0x804228bc` writes **`0x04040000`**. |

### 1.2 Chip-Select, Bus Parameters, Reset (`RST#`) & Interrupt (`INT#`)
- **CS mode (`type = 1`, HW CS0):** `SLIC_init_dxs` (`0x803f86f8`) calls `0x804228d8(dev, *(u32 *)0x809b9b54)`, which sets `dev->type = 1` (hardware CS via `SPITCR` `[31:26]`) rather than `hw4` GPIO CS (`0x80422918`) or the dead `0x8042274c` GPIO-35 EVB helper. Global `0x809b9b54` sits in `.bss` with zero `.text` writes → **`spiCS_ = 0` (`SPITCR` `BIT(31)`)**.
- **Byte order & framing:** MSB-first, 8-bit single-byte transfers (`byte << 24` into `SPITDR` / `SPIRDR >> 24`). Standard Realtek VoIP SPI runs with `CPOL=0, CPHA=0` or Mode 3 depending on `SPITCR` low bits (`0x00201823`); confirm exact `CPOL/CPHA` edge and SCLK rate on `IC3` pins during Stage 2 `[O]`.
- **Reset (`RST#`):** Confirmed `0x803f841c..0x803f8424` and `0x803f8668..0x803f8670` call `aipc_module_voip_slic_reset` (`0x801be940`), which pulses **global GPIO `5` (`gpio0-5`)** `HIGH -> 200 ms -> LOW -> 200 ms -> HIGH` (called twice back-to-back in `SLIC_init_dxs`).
- **Interrupt (`INT#`) vs Polling:** **`DUSLIC XS` runs in pure polling mode.** At `0x803f86d8..0x803f86dc`, `SLIC_init_dxs` stores **`-1` (`0xffffffff`)** into `nIrqNum` (`0x809b9ae4 + 12 * idx + 4`) before invoking `0x80415e14` (`DXS_ChipAccessInit` / TAPI init). No dedicated SLIC IRQ line exists; only `pcm0` (`GISR 17`) asserts an interrupt.
- **Note on `0x80420e50`:** Called at `0x803f843c` with `a0 = 0` — waits `~100 ms` then ORs `a0 << 28` into `PCMCHCNR` (`0x18008004`); for `a0 = 0` it acts purely as a post-reset stabilization delay.

### 1.3 Pin Conflict Verification (vs Live `v27`)
| Signal / Subsystem | Assignment on DG-GR6011 | Conflict with `DUSLIC XS` SPI/PCM? |
|---|---|---|
| `SPI NOR` (`FM25Q128A`) | `0x18001200` (`&spi0`) | **No** — completely separate controller (`0x18009000`) |
| `TX_DISABLE` | `gpio0-2` (owned by `&pon`, `v24`+) | **No** |
| `green:power` LED | `gpio1-3` (global `35`) | **No** (`0x8042274c` is dead unreferenced EVB code) |
| `btn,reset` | `gpio1-5` (global `37`) | **No** (distinct bank from `gpio0-5`) |
| `i2c_mst1` (`GN25L95`) | `IO_MODE_EN` `BIT(12)` (`0x1b023014`) | **No** (VoIP uses `[14:13] -> BIT(14)`, disjoint from `BIT(12)`) |
| `IO_GPIO_EN` | `0x1b00003c` (`realtek,rtl9603d-pinctrl`) | Required before claiming `gpio0-5` `RST#` |
| Dedicated VoIP SPI pins | Muxed internally when `IO_MODE_EN` `BIT(14)=1` | Confirm exact LQFP-128 pins via PCB continuity at Stage 0c `[O]` |

### 1.4 Stock Boot Sequence & `FXSPORT_FLAG` (`rootfs_tree/`) `[V-stock]`
1. `/etc/scripts/rc_dev_voip` creates `/dev/voip/*` (major `253`: `pcmtx0=64`, `pcmrx0=65`, `pcmtx1=73`, `pcmrx1=74`, `ipc=66`, `dtmfdet0=76`, `dtmfdet1=77`, `ivr8k=16`, `log_ioctl=40`, `mgr=1`).
2. `/etc/scripts/rcm_voip`:
   - Reads `PON_MODE`; **only if `PON_MODE=0`** calls `aipc_util -E 0x0` (which triggers `aipc_module_voip_clock(0)` writing `SDS_CFG=0x04` — **must NOT run under EPON/GPON!**).
   - Runs `/bin/voip_def_init`: `stat64()` checks `/image/fw_dxs-2.1.3.bin` and `/image/IBB12_R600.BIN`, calls `rtk_OnHookAction()` / `rtk_CompleteDeferInitialzation()`, logs `"All DSP Software Ready. VoIP Defer Init done."`, and launches `/bin/voip_gwdt /etc/app.gwdt &`.
3. `FXSPORT_FLAG`: Stock `etc/voip_init.xml` and `etc/voip_lan.xml` both carry `<Value Name="FXSPORT_FLAG" Value="0"/>` (userspace/UI gating flag; `SLIC_init_dxs` does not check it directly in the kernel init path).

---

## 2. Structural Firmware & BBD Container Formats (No Proprietary Bytes)

### 2.1 `fw_dxs-2.1.3.bin` (`20,168 B`, PRAM Patch — Optional for `identify`)
SHA-256 (user-verified locally from stock `mtd5`/`mtd6`): `779afa0255e079319ccb264acba714816505c7bcda60c73b967b0c2259dae824`.

| Offset Range | Size | Field / Meaning `[V-stock]` |
|---|---|---|
| `0x0000..0x0003` | `4 B` | Outer wrapper tag `0xd0000001` (big-endian `u32`). Bare MaxLinear images start directly at `"DXSF"` (`0x08`). |
| `0x0004..0x0007` | `4 B` | Payload length `0x00004e9c` (`20,124 B`; `44 + 20,124 = 20,168 B` total!). |
| `0x0008..0x000b` | `4 B` | Magic ASCII **`"DXSF"`** (`0x44585346`). |
| `0x000c..0x000f` | `4 B` | Firmware version BCD/bytes `0x02010300` (**`2.1.3.0`**). |
| `0x0010..0x0013` | `4 B` | Build timestamp / digest word (`u32`, BE). |
| `0x0014..0x0017` | `4 B` | Reserved / flags (`0x00000000`). |
| `0x0018..0x001b` | `4 B` | Section 1 size (`0x30c0` = `12,480 B`). |
| `0x001c..0x001f` | `4 B` | Section 1 duplicate/offset word (`0x30c0`). |
| `0x0020..0x0023` | `4 B` | Section 2 size (`0x0ed0` = `3,792 B`). |
| `0x0024..0x0027` | `4 B` | Combined code size (`0x3f90` = `0x30c0 + 0x0ed0` = `16,272 B`). |
| `0x0028..0x002b` | `4 B` | Section 3 / metadata size (`0x0f0c` = `3,852 B`; **`0x3f90 + 0x0f0c = 0x4e9c`** exact!). |
| `0x002c..0x4ebb` | `20,112 B` | Opaque MaxLinear PRAM patch sections (loaded via DXS download mailbox; never commit!). |
| `0x4ebc..0x4ebf` | `4 B` | Trailer marker **`"DXS2"`** (`0x44585332`). |
| `0x4ec0..0x4ec7` | `8 B` | Trailer length/id (`u32`) + vendor trailer checksum (`u32`, non-IEEE-CRC32; verify SHA-256 externally before loading). |

### 2.2 `IBB12_R600.BIN` (`514 B`, `IBB12` DC/DC + Line BBD — **Required** for Calibration)
SHA-256 (user-verified locally from stock `mtd5`/`mtd6`): `4069017d3ae0c516fc593598d73b98ee7ce71822535223be2d4a4cb5d066b63b`.

| Offset Range | Size | Field / Meaning `[V-stock]` |
|---|---|---|
| `0x0000..0x0007` | `8 B` | Realtek outer container prefix (`4 x u16` BE: `0x000a, 0x0001, 0x0000, 0x000c`). |
| `0x0008..0x000f` | `8 B` | Magic ASCII **`"!bbdDXS!"`** (`8 B` tag matching `g2425g-openwrt` `DXS_BBD_IBB12.bin`, where body starts at `0x00` and spans `498 B`). |
| `0x0010..0x01f1` | `482 B` | Encoded BBD block records (DC/DC `IBB12` topology, line impedance, gain, ring limits; opaque — never commit!). |
| `0x01f2..0x01f5` | `4 B` | End marker `0x55553333` (`"UU33"`). |
| `0x01f6..0x0201` | `12 B` | Trailer metadata (`u16` length/flags + zero padding). Note `8 + 498 + 8 = 514 B`. |

---

## 3. Clean-Room `DUSLIC XS` Operation & Mailbox Command Matrix

> **Honesty note:** Exact wire opcode bytes inside MaxLinear's proprietary mailbox protocol are **NOT** guessed here; bind the abstract `dxs_proto.h` command IDs to the dual GPL-2.0/BSD-2 `drv_tapi_dxs-1.0.0.0` register/mailbox definitions (from `Sirherobrine23/airoha_voip` / `617580` PR rev3.0) during Stage 2 integration.

| Operation | Phase | Access / Timeout / Safety Contract |
|---|---|---|
| **(a) Read-only Chip ID Probe (`REV` / `PROD_ID`)** | Stage 2 (`identify`) | Non-destructive SPI read-write echo test (`drv_dxs_access.c` checks wr==rd mismatch) + read HW/ROM version (`PEF32001` expects `HW=0x0c`, ROM FW `0x2000000`). **Zero voltage, zero firmware download.** |
| **(b) PRAM Firmware Download (`fw_dxs-2.1.3.bin`)** | Stage 3 | `request_firmware("dxs/fw_dxs-2.1.3.bin")`; verify `DXSF` magic, payload bounds (`<= 20,168 B` / section sum == `payload_len`), optional Realtek 8-byte wrapper skip. Stream chunked mailbox blocks, poll mailbox ready (no IRQ), then re-read FW version (expect `2.1.3.0`). |
| **(c) `IBB12` BBD Download + Calibration (`IBB12_R600.BIN`)** | Stage 3 | `request_firmware("dxs/IBB12_R600.BIN")`; verify `!bbdDXS!` magic (offset `0` or `8`), end marker `0x55553333`. Write BBD blocks, issue `DEV_START` + `IBB12` DC/DC calibration with **hard `5000 ms` timeout** (`FAULT` + `DISABLED` on timeout or fault bit!). |
| **(d) Linefeed Modes** | Stage 3–7 | Explicit enum only: `DISABLED` / `POWER_DOWN` (default safe state), `STANDBY` (idle on-hook battery), `ACTIVE` (off-hook speech), `RINGING` (AC ring burst — **rejected if off-hook**, **hard `<= 10000 ms` burst cap**!). |
| **(e) Hook / Flash / DTMF Detection** | Stage 5–6 | Polled mailbox events (no SLIC `INT#` line): `ON_HOOK`, `OFF_HOOK`, `HOOK_FLASH`, `DTMF` (`0-9`, `*`, `#`, `A-D`), and `FAULT` (thermal / DC-DC / overcurrent). |
| **(f) PCM Interface Config** | Stage 4 | Standard PCM (NOT ZSI/ISI): `FS = 8 kHz`, `DCL = 2.048` or `4.096 MHz` (verify Stage 4), 16-bit linear (matching `/dev/rtkfxs0` `160 B` 10 ms frames) or A-law (`PCMA`, India/BSNL) / μ-law (`PCMU`), configurable RX/TX timeslots (stock `PCMTSR=0x00020406` = 2-slot spacing) and edge polarity (`tx_rising`/`rx_falling`). |

---

## 4. Clean-Room Portable Module (`dxs_proto.h` / `dxs_proto.c`)
- Location: `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/dxs_proto.{h,c}`
- Unit test (mock SPI transactions, zero hardware access): `tools/test_dxs_proto.c`
- Runtime firmware directory: `/lib/firmware/dxs/` (user-extracted, SHA-256 verified, **never committed**).
- Key invariants enforced in code:
  1. `identify` runs strictly read-only with zero FW/BBD/DC-DC calls.
  2. Container parsers handle both Realtek-wrapped (offset `8`) and bare MaxLinear (offset `0`) headers with strict bounds and integer-overflow checks.
  3. `IBB12` calibration enforces hard **`5000 ms`** monotonic deadline (unsigned wraparound-safe elapsed arithmetic).
  4. Ringing rejects off-hook state and enforces hard **`10000 ms`** max burst cap (`dxs_proto_tick()` auto-drops to `STANDBY`).
  5. Pure C11 with injected `struct dxs_spi_ops` + `now_ms()` callbacks — compiles cleanly both in Linux kernel headers and on host `x86_64` / `MIPS32r2 BE` for automated fuzz/unit testing.


---

## 5. `IBB12_R600.BIN` Structural TLV Map (`514 B`, Zero Coefficient Bytes)

Verified structurally from live `v35` (`2058719`) and stock `dxs_bbd_BlockHandler` (`0x804172e0`). Each TLV record carries an **`8 B` big-endian header** (`u16 tag`, `u16 w1`, `u32 payload_len`), starting **`4 B` after `"!bbdDXS!"`** (offset `0x014` when Realtek's `8 B` wrapper sits at `0x000`).

| Offset | Tag | `w1` | Payload Length | Next Offset | Notes (No Proprietary Payload Bytes) |
|---|---|---:|---:|---:|---|
| `0x000` | *(wrapper)* | — | `8 B` | `0x008` | Realtek outer container prefix (`0x000a, 0x0001, 0x0000, 0x000c`) |
| `0x008` | `"!bbdDXS!"` | — | `8 B` | `0x010` | BBD magic ASCII tag |
| `0x010` | *(fmt hdr)* | — | `4 B` | `0x014` | 4-byte format header (explains why `v35` stopped at `off=16`) |
| `0x014` | `0x1001` | `0x0001` | `0x174` (`372 B`) | `0x190` | Coefficient block (`is_ext=0`, `0x80417130`) |
| `0x190` | `0x1020` | `0x0001` | `0x00a` (`10 B`) | `0x1a2` | Extended coefficient block (`is_ext=1`, `0x80417130`) |
| `0x1a2` | `0x1003` | `0x0002` | `0x014` (`20 B`) | `0x1be` | Line/chip configuration block (`0x804173ac`) |
| `0x1be` | `0x1005` | `0x0004` | `0x014` (`20 B`) | `0x1da` | DC/DC / basic hardware cfg block (`0x80417578`) |
| `0x1da` | `0x1009` | `0x0001` | `0x008` (`8 B`) | `0x1ea` | Extended parameter block (`0x80417928`) |
| `0x1ea` | `0x1008` | `0x0002` | `0x008` (`8 B`) | `0x1fa` | Ring/linefeed config block (`0x80417bb8`; payload starts `0x1f2`, end marker `0x55553333` follows) |

---

## 6. Verified `v36`–`v38` Stock Mailbox, BBD RMW & `pcm_off` Findings `[V-stock]`

- **Stock wire opcodes verified live in `v37` (`1b87183`):**
  - `SYS_CFG`: `06 00 e8 04 00 00 00 4c`
  - `PCM_IF`: `06 00 00 04 c7 01 00 00`
  - `PCM_CH`: `06 00 01 04 80 00 <rx> <tx>`
  - `PCM_LOOP`: `06 00 04 04 00 00 00 01`
  - Linefeed / opmode: `01 00 07 04 00 <opmode> 00 00` (`POWER_DOWN=0x00`, `RING=0x01`, `STANDBY=0x02`, `ACTIVE=0x03`, `CALIBRATE=0x06`)
  - SDD opmode calibration poll event: `09 00 24 04 ... 05` (with `sdd_opmode` byte at offset `6`)
  - Async `CAP0` (`09 00 e2 08 00 00 00 01 80 81 00 00`): decoded cleanly in `v37` as `cap0=0x00000001 cap1=0x80810000`, `hw_rev=0x0001` (replacing the wrong `v36` poll of `0x86000304`).
- **Stock BBD RMW & upload-order fixes in `v38` (`4c19249`):**
  - `0x1005` (`BASIC_CFG`): RMW via `0x81000414 -> 0x01000414` with exact stock nibble/bit merge (preserving reserved bits).
  - `0x1003` (`MAGIC` / line cfg): skips `out[20..21]=0x00,0x00` and maps `p[18..19] -> out[22..23]`.
  - `0x1008` / `0x1009`: RMW reads (`0x81000608` / `0x81000c08`) before write.
  - **Upload order vs file layout:** Although `IBB12_R600.BIN` stores `0x1009` at `0x1da` before `0x1008` at `0x1ea`, stock `0x805e23c8` uploads in order **`1001, 1020, 1003, 1005, 1008, 1009`**.
- **Debug helper & bus rule:**
  - `mbx_raw` (`0600` in `/sys/kernel/debug/rtl9603d-dxs/mbx_raw`, ring opcode `0x01` blocked) supports live mailbox inspection without rebuilds.
  - **`pcm_off` wedge rule (`v37`):** Disabling `pcm_off` triggers the `0xf1f1` SPI wedge (`bus_wedged=0` while `pcm_on` stays active; turning `pcm_on` back on shifted reads to `0x0000`). Keep `pcm_on` active throughout DXS bench testing.

### 6.1 Live `v38` (`c49e9ef`, GH Actions `51281208195`) Results & `IBB12` Anomaly
- **CI telemetry:** `93.11%` ccache hit rate, `3.73 GB` active cache, `tools`/`toolchain` skipped.
- **Pre-BBD `mbx_raw` reads (all succeeded, zero raw coeff payloads logged here):** `8600e60c` (`16 B`), `8600e704` (`8 B`, `0x7b`), `81000414` (`24 B`), `81000c08` (`12 B`), `81000608` (`12 B`), `81000514` (`24 B`).
- **Digital PCM write/readback verified:** `0600e804` (`SYS_CFG`), `06000004` (`PCM_IF`), `06000104` (`PCM_CH`), `06000404` (`PCM_LOOP`) all read back identically via `8600xxxx`; `1khz_nb_lin` stayed `raw_peak=0` in `POWER_DOWN`.
- **BBD hang isolated:** During `bbd_cal standby`, `TLV[0..2]` (`0x1001`/`0x1020`/`0x1003`) ran and hung the DSP mailbox before `TLV[3]` `0x1005` RMW (`0x81000414` timed out `-145`), leaving subsequent `r 8600e60c` timing out as well.
- **`IBB12_R600.BIN` structural anomaly:** `TLV[5]` `0x1008` payload starts at `0x1f2` (`len=8`), overlapping the `0x55553333` end-marker byte sequence.
- **`v39` prep note (`34e9fb8`):** `w2-v39-rtkfxs-prep` fixed built-in `=y` init-order attach and blocking `read()`/`write()` wait conditions in `rtl9603d_rtkfxs.c` and logged 3 `dxs_glue_*` gaps (`glue_load`, `glue_cal_start`, `glue_cal_poll`) for `v39`.

### 6.2 Live `v39` (`9ca320c`, GH Actions `51290930746`) Milestone — `bbd_cal standby` PASS (`198 ms`)
- **Build & device node:** Built in **`15m23s`** (down from `26m58s`) after adding `__KERNEL__` guards in `fxs_fsm.{h,c}` (`9ca320c`). `/dev/rtkfxs0` (`0600`, single-open, `pcm=1 dxs=1`) registered cleanly on first boot, and `rtkfxs_selftest --status` passed passively with zero DMA churn.
- **Root cause of `v38` hang isolated:** `fw_dl` left `0x8600e60c` unresponsive (`POST_FW_ALIVE=FAIL`). Skipping `fw_dl` and issuing only `w20 0000` + `w06 0084` made all 6 BBD TLVs (`1001`, `1020`, `1003`, `1005`, `1008`, `1009`) and RMW readbacks pass with `ALIVE_AFTER_*=OK`.
- **Live calibration success (`198 ms`):** `bbd_cal standby` completed with SDD opmode transitions `0x06 -> 0x00 -> 0x02` (`fw_state=cal-done`, `linefeed=standby`, `cal_done=1`, `dcdc_ok=1`, `dcdc_fault=0`, `fault_latched=0`, `bus_wedged=0`).
- **Next (`v40`):** `ACTIVE` (`sdd_opmode=0x03`) delivered live non-zero PCM RX samples (`raw_peak=255`, `0x00ff/0x0000` 1-LSB idle floor across `edge`/`xof`/`rof`/`ch` sweeps). `v40` targets the `fw_dl` mailbox hang and `1 kHz` loopback direction/framing.
