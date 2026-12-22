# Worker 2 (Round 5 — Phase 3): Reverse-Engineer Stock `DUSLIC XS` SPI Control Bus & Design Clean-Room Loader

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-dxs-spi/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Full findings + design in `~/gr6011-workers/w2-dxs-spi/REPORT.md`. Push docs + clean-room C module/headers to branch **`feat/phase3-dxs-spi`** (branched from `origin/feat/phase3-fxs-pcm @ cebf39c`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- Phase 1 & Phase 2 are 100% DONE (`v27` live on BSNL FTTH EPON, `101 Mbps`, `ERR: 0`).
- Target FXS chip: MaxLinear **`DUSLIC XS` (`PEF32001`, `IBB12`)** (`drv_dxs_linux` v1.3.1.0, fw `/image/fw_dxs-2.1.3.bin` `20,168 B`, DC/DC coef `/image/IBB12_R600.BIN` `514 B`).
- Stock firmware reference (read-only local inspection if present — **NEVER commit any binary/blob!**):
  - `/tmp/gr6011_stock_kernel.bin` (load base `0x80010000`)
  - `firmware/240813/rootfs_tree/` (stock rootfs scripts + kernel modules + `/image/`)
- Live `v27` facts: `gpio0-2` owned by `&pon` (`TX_DISABLE`), `gpio1-3` = `green:power`, `gpio1-5` = `btn,reset`, `IO_GPIO_EN` = **`0x1b00003c`**, `IO_MODE_EN` `BIT(12)` = `i2c_mst1` (`GN25L95`).

## Your Tasks
1. **Map the exact stock `DUSLIC XS` SPI / control bus on `RTL9603CVD` (DG-GR6011):**
   - Disassemble `SLIC_init_dxs` (`0x803f841c..0x803f8700`) and the SPI read/write primitives it calls (`0x80420e50`, etc.) in `/tmp/gr6011_stock_kernel.bin`.
   - Identify: exact SPI peripheral (hardware SPI master `0x18001200` vs bit-bang GPIOs!), `CS#`, `SCLK`, `MOSI`, `MISO`, SPI mode (`CPOL/CPHA`), clock rate, byte ordering, and whether ANY pin conflicts with `gpio0-2`, `gpio1-3`, `gpio1-5`, `i2c_mst1`, or `SPI NOR` (`FM25Q128A`!).
   - Verify whether **`gpio0-5`** is indeed `RST#` and whether the `DUSLIC XS` uses an IRQ line (`INT#`) or polling!
   - Check `/etc/scripts/rcm_voip` (or equivalent in `firmware/240813/rootfs_tree/`) for exact boot sequence & parameters passed to `drv_dxs_linux` / `IBB12_R600.BIN` / `fw_dxs-2.1.3.bin` / `FXSPORT_FLAG`!
2. **Write `docs/analysis/10-phase3-dxs-spi-protocol.md`:**
   - Complete register/command table for: (a) read-only chip ID probe (`REV`/`PROD_ID`), (b) PRAM firmware download (`fw_dxs-2.1.3.bin` format — header/CRC/chunks, no proprietary bytes pasted!), (c) `IBB12_R600.BIN` DC/DC calibration format (chunk/register layout, no proprietary bytes pasted!), (d) linefeed modes (`POWER_DOWN`, `ACTIVE`, `RINGING`), (e) hook/flash/DTMF detection, (f) PCM timeslot/clock/A-law/μ-law/linear config!
3. **Draft a clean-room userspace or kernel `dxs_proto.c`/`.h`** (strictly zero proprietary firmware bytes, `request_firmware()` path `/lib/firmware/dxs/`, read-only `identify` first, `5 s` DC/DC cal timeout, max `10 s` ring burst guard!), compile-checked with host `gcc`/`clang -Werror` + unit test using mock SPI transactions.
4. **Do NOT** commit `fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`, dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`.
