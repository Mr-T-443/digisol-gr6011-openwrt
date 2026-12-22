# Phase 2d (EPON) & Phase 3 (FXS / DUSLIC XS) Hardware Map

Verified empirically from stock `Linux-4.4.140` (`uImage.kernel`, `rtk_reg_t` @ `0x806a585c..0x806adab0`), `rootfs_tree/image/fw_dxs-2.1.3.bin`, `rootfs_tree/bin/rtkbosa`, and `research/realtek-registers/reglist-rtl9607c.csv`.

## 1. Phase 2d — EPON MAC (`0x1b036000..0x1b0361b4`)

- **Register equivalence:** **`67 / 69` (97.1%)** exact offset match vs `RTL9607C` CSV; only `0x361b0` and `0x361b4` are extra 1-field registers.
- **Live baseline value:** `0x1b036000 = 0x00150000` (readable via `switch_regmap`, exposed read-only in `/sys/kernel/debug/rtl9603d-pon/epon` starting in `v19`).
- **Key EPON registers (`RTL9607C` CSV, exact match on `RTL9603CVD`):**
  - `0x36000` `EPON_FEC_CONFIG`
  - `0x3600c` / `0x36010` `EPON_RGSTR1` / `EPON_RGSTR2`
  - `0x36020` `EPON_INTR`
  - `0x36024` `SYNC_TIME`
  - `0x36028` `LASER_ON_OFF_TIME`
  - `0x3602c` / `0x36030` `MIN_GRANT_START` / `MAX_GRANT_START`
  - `0x3603c` `LLID_TABLE`
  - `0x3609c` `EPON_MPCP_CTR`
  - `0x360a0` `EPON_TX_CTRL`
  - `0x360a4`–`0x360ec` `EPON_DECRYP_*` / `EPON_SCB_DECRYP_*`
  - `0x360f4` `EPON_LOCAL_TIME`, `0x360f8` `EPON_REG_ACK`
  - `0x36108` / `0x3610c` `EPON_TBL_ACCESS_STS` / `RD_DATA`
  - `0x36124` `EPON_FEC_RST`
- **Stock config note:** `config_hs.xml` has `PON_MODE=2` (EPON); auto-detect uses `pondetect` checking GPON vs EPON lock.

## 2. Phase 2 — `GN25L95` Cold-Boot `rtkbosa_k.bin` Loader Sequence

From `bin/rtkbosa` (`Semtech_GN25L95_GN25L98_GN28L95_Initialization_From_MCU` @ `0x00404434`, `sz=1632`):
1. `0x51[0x7f] = 0x04` → write `128 B` (`0x80..0xff`) from `rtkbosa_k.bin[0x280..0x2ff]` (LUT table 4).
2. `0x51[0x7f] = 0x05` → write `128 B` (`0x80..0xff`) from `rtkbosa_k.bin[0x300..0x37f]` (LUT table 5).
3. `0x51[0x7f] = 0x06` → write `128 B` (`0x80..0xff`) from `rtkbosa_k.bin[0x380..0x3ff]` (LUT table 6).
4. `0x51[0x7f] = 0x02` → write `Table 2` (`0x80..0xd1` and `0xe8..0xff`) from `rtkbosa_k.bin[0x200..0x27f]` (incl. `0xc7 = 0x03` `PERSIST_OFF`).
5. Write `0x51[0x00..0x4f]` (`0x50 B`), `0x6f`, `0x72`, `0x78`, `0x79`, and `Table 1[0xf8..0xfd]` (`0xffc0`).
6. Unlock `0x51[0x7b..0x7e] = 0xff`, select `Table 2`, set `0xbb`/`0xb1`/`0xb7`, set `0xc4 = 0x7f`.
- **Keep `rtkbosa_k.bin` out of git** — load read-only from stock `mtd3:config/rtkbosa_k.bin` (like `ELAN_MAC_ADDR` from `config_hs.xml`) once fiber is connected.

## 3. Phase 3 — FXS / VoIP (MaxLinear DUSLIC XS)

- **SLIC IC:** MaxLinear `DUSLIC XS` (`SLD3` / `RNTSA-09`), driver `drv_dxs_linux` v1.3.1.0, `SLIC_init_dxs`, `DXS_ChipAccessInit`.
- **Firmware:** `image/fw_dxs-2.1.3.bin` (`20 KiB`, kept out of git — extract from stock `mtd5` or `mtd6` when implementing Phase 3).
- **Bus / Mode:** **Standard PCM** (NOT ZSI/ISI — stock logs `"ZSI/ISI mode are not supported"`).
- **GISR IRQ:** `pcm0` = **GISR 17** (`rtkgic 9`, Linux IRQ 32 in stock).
- **MMIO register span:** **`0x18008000..0x180080e0`** (verified offsets: `0x8000..0x8008, 0x800c, 0x8010..0x8018, 0x8020..0x8028, 0x8030..0x803c, 0x8040..0x804c, 0x8054..0x806c, 0x8070..0x809c, 0x80a0..0x80e0`).
- **Stock char devs:** `/dev/voip/pcmtx0`, `pcmrx0`, `pcmtx1`, `pcmrx1` (major 253).
- **Note:** `FXSPORT_FLAG=0` in live unit's `config_hs.xml`.

## 4. Remaining Hardware-Gated Items (Need Fiber / FXS Handset)

1. Optical fiber + OLT/attenuator connected: test `gn25l95` `rtkbosa_k.bin` cold-boot init, verify `RX_POWER` / `LOS=0`, enable `TX_DISABLE_OPTIC` opt-in, bring up full `rtl9602c-gpon` activation (`O1 → O5`) + `rtl960x_dsa.c` port 4 (`PON`) + `omcid`/`pond`.
2. EPON OLT connected: implement clean-room MPCP/OAM on `0x036000..0x0361b4` (`67 / 69` exact match).
3. FXS RJ11 phone connected: write clean-room PCM driver (`0x18008000`, GISR `17`) + DUSLIC XS loader (`fw_dxs-2.1.3.bin`).
