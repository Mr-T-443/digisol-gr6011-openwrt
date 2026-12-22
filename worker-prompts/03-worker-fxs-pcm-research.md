# Worker 3 Prompt — Phase 3 FXS / VoIP Prep (`DUSLIC XS` + `RTL9603CVD` PCM)

**Recommended model:** Helium  
**Role:** Parallel prep for Phase 3 (FXS port + VoIP) so it's ready right after EPON internet goes live. Do NOT modify EPON code or `master`.

## Known Hardware Facts (`docs/analysis/06-phase2d-epon-and-phase3-fxs.md`)
- SoC: `RTL9603CVD` (`0x96032000`), OpenWrt `Linux 6.18.68` (MIPS32 BE).
- SLIC IC: **MaxLinear / Intel `DUSLIC XS`** (`SLD3` / `RNTSA-09`).
- Stock driver: `drv_dxs_linux` v1.3.1.0, `SLIC_init_dxs`, `DXS_ChipAccessInit`.
- Stock firmware: `image/fw_dxs-2.1.3.bin` (`20 KiB` — **NEVER commit to git!** Load via `request_firmware` from user-extracted copy).
- Bus/Mode: **Standard PCM** (NOT ZSI/ISI — stock explicitly logs `"ZSI/ISI mode are not supported"`).
- GISR IRQ: `pcm0` = **GISR `17`**.
- MMIO span: **`0x18008000..0x180080e0`** (verified offsets: `0x8000..0x8008, 0x800c, 0x8010..0x8018, 0x8020..0x8028, 0x8030..0x803c, 0x8040..0x804c, 0x8054..0x806c, 0x8070..0x809c, 0x80a0..0x80e0`).
- `IO_MODE_EN` (`0x1b023014`) note: verify `SLIC_PCM_EN` bit on `RTL9603CVD` (do NOT assume `RTL9607C` bit 17 without checking!).
- Stock char devs: `/dev/voip/pcmtx0`, `pcmrx0`, `pcmtx1`, `pcmrx1` (major 253).

## Deliverables (on branch `feat/phase3-fxs-pcm` ONLY — do NOT push to `master`!)
1. Research public open-source Realtek `RTL867x`/`RTL960x` PCM + `DUSLIC XS` (SPI/PCM, `drv_dxs`, `ifx`/`lantiq` `duslic`) references and licenses (GPL-2.0 compatible).
2. Produce **`docs/analysis/08-phase3-fxs-pcm-map.md`**:
   - Exact `0x18008000..0x180080e0` PCM register map (DMA rings, clock/FS/slot config, IRQ status/mask).
   - Pinmux (`IO_MODE_EN` / `SLIC_PCM_EN`), SPI chip-select & reset GPIO for `DUSLIC XS` on `DG-GR6011`.
   - Clean-room userspace architecture (ALSA/DAHDI/PJSIP/Asterisk options — simplest, most maintainable path).
3. Draft a **clean-room, read-only-at-probe** skeleton driver `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c` (disabled in default config until hardware test!) + DTS stub snippet in docs (do NOT edit the active DTS yet).
4. **Do NOT touch** any existing file in `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/` or `phase1.patch`.

## Report Back
- Branch `feat/phase3-fxs-pcm` pushed + commit SHA
- Summary of register map findings & open hardware questions (exact pins/GPIOs to verify on live board)
- Recommended minimal Phase 3 bring-up test plan (loopback → hook detect → dial tone → ring)
