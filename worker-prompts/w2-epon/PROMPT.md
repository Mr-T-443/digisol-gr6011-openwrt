# Worker 2 (`w2-epon`) — `v24` EPON `oamd` + `PORT_PON=4` Data Plane

**Model:** Helium  
**Your ONLY workspace folder:** `~/gr6011-workers/w2-epon/` (create it; NEVER touch any other worker folder or `~/routerv1`)

## Full Project Context (Read Carefully — Do Not Ask)
- **Project:** OpenWrt port for **DIGISOL DG-GR6011** ONU (`RTL9603CVD` / `RTL9601D-VD`, chip id `0x96032000`, **MIPS32 big-endian `mips_24kc_musl`**, dual-VPE SMP, 64 MiB DDR2, 16 MiB SPI NOR).
- **Repo:** `https://github.com/Mr-T-443/digisol-gr6011-openwrt.git`
- **Base commit:** **`347aecf`** (`v23` on `master`). **Create branch `feat/v24-epon-oamd-dsa` off `347aecf`. NEVER push to `master`.**
- **Pinned OpenWrt:** `b4e9ce1383970bbc50b59e082eefb453ff5f34e3` (`Linux 6.18.68`).
- **Live-verified hardware facts (`v22`, `bc7ee16` on real BSNL FTTH EPON fiber):**
  - 6-port switch core: `port 3` = LAN (`lan1`), **`port 4` = PON**, **`port 5` = CPU (`GMAC0`)**.
  - Optical RX: **`5.0 uW` (`-23.01 dBm`)**, `RX_LOS = 0`, `GN25L95` cold-boot loader works (`mtd3:rtkbosa_k.bin`, `PERSIST_OFF` `0xc7=0x03`).
  - EPON RX LOCK: **`rx_state = 0x00000111`** (`signal_detect=1`, `rx_sync=1`), `sync_time=0x20`, `laser_time=0x8a0`, `err2=0x45`, **`disc=137->146->186`** (2 Hz live BSNL discovery GATEs!), `fec_corr=0`, `fec_uncorr=0`, `crc8=0`, **`reg_req=6`**.
  - BSNL OLT uses **CTC OAM (`OUI 11:11:11`)**, `"the OLT provisions without authenticating: taken as accepted"`, `LLID <ASSIGNED_LLID>`, `fec_us=0`, `fec_ds=0`.
  - **`MAC_KEY` is NOT needed on OpenWrt** — cloning `epon_mac` from `/etc/config/gr6011` (UCI) is sufficient. Never hardcode any MAC address.
- **Laser safety rule:** NEVER enable the optical laser automatically at boot unless explicit UCI option `gr6011.pon.laser='1'` is set.
- **Where to work (NO COMPILE!):** You are an API worker — you do **NOT** have a build server. Do **NOT** clone OpenWrt or run `make` / `build-local.sh`! A separate build server will compile your pushed branch later. Work strictly inside `~/gr6011-workers/w2-epon/`.
- **Hardware rule:** Do **NOT** touch any live router, `upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, or relay.
- **Public repo rule:** NEVER commit `rtkbosa_k.bin`, dumps, passwords, tokens, or `odi-oss` full clone.
- **Output rule:** Write ALL findings, register tables, diffs, and build output into **`~/gr6011-workers/w2-epon/REPORT.md`** AND **`docs/analysis/07-v24-epon-oamd-design.md`** on your branch. Keep your chat reply **MAX 3 lines**. Do NOT dump logs/code in chat.

## Setup
```sh
mkdir -p ~/gr6011-workers/w2-epon
cd ~/gr6011-workers/w2-epon
git clone https://github.com/Mr-T-443/digisol-gr6011-openwrt.git repo
cd repo
git checkout -b feat/v24-epon-oamd-dsa 347aecf

# Read-only reference (do NOT commit into repo!)
mkdir -p ~/gr6011-workers/w2-epon/ref/odi-pr578
cd ~/gr6011-workers/w2-epon/ref/odi-pr578
git init -q && git remote add origin https://github.com/AndreZiviani/odi-oss.git
git fetch --depth 1 origin d37abe14e9552c0c5cc342cc0b50edb5156bda0c && git checkout -q FETCH_HEAD
```

## Exact Deliverables (branch `feat/v24-epon-oamd-dsa`)
1. **`oamd` OpenWrt package** (under `openwrt-port/` or `package/oamd/` integrated in `build-local.sh`):
   - Reuse pure C11 protocol files from `ref/odi-pr578/src/epon/` (`pdu.c`, `disc.c`, `link.c`, `oui/*`).
   - Write a clean, simple `drv.c` talking to our kernel via a minimal transport (e.g. `AF_PACKET` on `pon0` or misc char dev `/dev/pon0epon` or genl). Document wire format.
   - Read `epon_mac` and `laser` from `/etc/config/gr6011` via UCI (no hardcoded MAC).
2. **Kernel EPON OAM/LLID support in `rtl9603d_pon.c` / `rtl9603d-pon-regs.h`:**
   - LLID0 registration/deregistration watcher (`0x03603c`, `0x036020` `EPON_INTR`).
   - Upstream/downstream flow enable/disable on registration using verified `RTL9603CVD` `PBO` offsets (`docs/analysis/05-phase2-pon-map.md`).
   - OAM (`0x8809`, subtype `0x03`) RX/TX frame handoff to `oamd`.
3. **`PORT_PON=4` transparent switch bridge in `rtl960x_dsa.c` / `phase1.patch`:**
   - Connect `port 4` (`PON`) ↔ `port 3` (`lan1`) / `port 5` (`CPU`) with OAM (`0x8809`) & MPCP (`0x8808`) trapped to CPU.
   - Must NOT break existing `lan1` GbE (`192.168.3.1/24`) when PON is down.
4. **Docs:** `docs/analysis/07-v24-epon-oamd-design.md` listing every register offset & whether verified vs needing live silicon test.
5. **Commit & push** branch `feat/v24-epon-oamd-dsa` (do NOT merge to `master`).

## Chat Reply Format (STRICT — max 3 lines)
```
STATUS: DONE (or BLOCKED: <short reason>)
BRANCH: feat/v24-epon-oamd-dsa @ <commit-sha> (compile: <pass/fail/not-run>)
REPORT: ~/gr6011-workers/w2-epon/REPORT.md
```
