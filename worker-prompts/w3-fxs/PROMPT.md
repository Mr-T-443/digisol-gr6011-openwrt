# Worker 3 (`w3-fxs`) — Phase 3 FXS / VoIP Prep (`DUSLIC XS` + `RTL9603CVD` PCM)

**Model:** Helium  
**Your ONLY workspace folder:** `~/gr6011-workers/w3-fxs/` (create it; NEVER touch any other worker folder or `~/routerv1`)

## Full Project Context (Read Carefully — Do Not Ask)
- **Project:** OpenWrt port for **DIGISOL DG-GR6011** ONU (`RTL9603CVD` / `RTL9601D-VD`, chip id `0x96032000`, **MIPS32 big-endian `mips_24kc_musl`**, `Linux 6.18.68`).
- **Repo:** `https://github.com/Mr-T-443/digisol-gr6011-openwrt.git`
- **Base commit:** **`347aecf`** (`master`). **Create branch `feat/phase3-fxs-pcm` off `347aecf`. NEVER push to `master`.**
- **Do NOT modify:** any PON/EPON file (`drivers/net/pon/*`), `phase1.patch`, or the active board DTS.
- **Known hardware facts (`docs/analysis/06-phase2d-epon-and-phase3-fxs.md`):**
  - SLIC IC: **MaxLinear / Intel `DUSLIC XS`** (`SLD3` / `RNTSA-09`), stock driver `drv_dxs_linux` v1.3.1.0 (`SLIC_init_dxs`, `DXS_ChipAccessInit`).
  - Firmware: `image/fw_dxs-2.1.3.bin` (`20 KiB` — **NEVER commit to git!** Use `request_firmware()`).
  - Bus/Mode: **Standard PCM** (NOT ZSI/ISI — stock logs `"ZSI/ISI mode are not supported"`).
  - GISR IRQ: `pcm0` = **GISR `17`**.
  - Verified MMIO span: **`0x18008000..0x180080e0`** (`0x8000..0x8008, 0x800c, 0x8010..0x8018, 0x8020..0x8028, 0x8030..0x803c, 0x8040..0x804c, 0x8054..0x806c, 0x8070..0x809c, 0x80a0..0x80e0`).
  - Stock char devs: `/dev/voip/pcmtx0`, `pcmrx0`, `pcmtx1`, `pcmrx1` (major 253).
  - Pinmux note: verify `IO_MODE_EN` (`0x1b023014`) `SLIC_PCM_EN` bit on `RTL9603CVD` (do NOT assume `RTL9607C` bit 17!).
- **Where to work (NO COMPILE!):** You are an API worker — you do **NOT** have a build server. Do **NOT** clone OpenWrt or run `make` / `build-local.sh`! Work strictly inside `~/gr6011-workers/w3-fxs/`.
- **Hardware rule:** Do **NOT** touch any live router, `upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, or relay.
- **Public repo rule:** NEVER commit `fw_dxs-2.1.3.bin`, flash dumps, credentials, or tokens.
- **Output rule:** Write ALL detailed findings to **`~/gr6011-workers/w3-fxs/REPORT.md`** AND **`docs/analysis/08-phase3-fxs-pcm-map.md`** on your branch. Keep your chat reply **MAX 3 lines**. Do NOT dump walls of text in chat.

## Setup
```sh
mkdir -p ~/gr6011-workers/w3-fxs
cd ~/gr6011-workers/w3-fxs
git clone https://github.com/Mr-T-443/digisol-gr6011-openwrt.git repo
cd repo
git checkout -b feat/phase3-fxs-pcm 347aecf
```

## Exact Deliverables (branch `feat/phase3-fxs-pcm`)
1. Research public open-source Realtek `RTL867x`/`RTL960x` PCM + `DUSLIC XS` drivers & licenses (GPL-2.0 compatible).
2. Write **`docs/analysis/08-phase3-fxs-pcm-map.md`**:
   - Exact `0x18008000..0x180080e0` PCM register map (DMA rings, clock/FS/slot config, IRQ status/mask).
   - `IO_MODE_EN` / `SLIC_PCM_EN`, SPI chip-select & reset GPIO open questions to verify on live board.
   - Clean-room userspace VoIP recommendation (simplest maintainable path: Asterisk/PJSIP/chan/misc char dev).
   - Minimal Phase 3 bring-up test plan (PCM loopback → hook detect → dial tone → ring).
3. Draft read-only-at-probe skeleton driver `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c` (do NOT enable in default config or edit `phase1.patch`).
4. **Commit & push** branch `feat/phase3-fxs-pcm` (do NOT merge to `master`).

## Chat Reply Format (STRICT — max 3 lines)
```
STATUS: DONE (or BLOCKED: <short reason>)
BRANCH: feat/phase3-fxs-pcm @ <commit-sha>
REPORT: ~/gr6011-workers/w3-fxs/REPORT.md
```
