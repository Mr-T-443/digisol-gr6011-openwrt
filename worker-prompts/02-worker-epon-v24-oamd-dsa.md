# Worker 2 Prompt — `v24` EPON `oamd` + `PORT_PON=4` Data Plane

**Recommended model:** Helium  
**Role:** Prepare the `v24` EPON registration, CTC OAM daemon (`oamd`), and switch data-plane bridge (`PORT_PON=4` ↔ `lan1`) so the DG-GR6011 can authenticate on BSNL FTTH EPON and pass PPPoE traffic.

## Hardware Facts Already Live-Verified on `v22` (`bc7ee16`)
- SoC: `RTL9603CVD` / `RTL9601D-VD` (chip id `0x96032000`), OpenWrt `b4e9ce1383970bbc50b59e082eefb453ff5f34e3` (`Linux 6.18.68`, `mipsel`? NO: **MIPS32 big-endian `mips_24kc_musl`**, dual-VPE SMP).
- 6-port switch core: `port 3` = LAN (`lan1`), **`port 4` = PON**, **`port 5` = CPU (GMAC0)**.
- `v22` live-verified on real BSNL EPON fiber:
  - `rx power = 5.0 uW` (`-23.01 dBm`), `RX_LOS = 0`
  - `rx_state = 0x00000111` (`signal_detect = 1`, `rx_sync = 1`)
  - `sync_time = 0x00000020`, `laser_time = 0x000008a0`, `err2 = 0x00000045`
  - `disc = 137 -> 146 -> 186` (2 Hz live BSNL discovery GATEs!)
  - `fec_corr = 0`, `fec_uncorr = 0`, `crc8 = 0`, `reg_req = 6`
- Live BSNL OLT facts (from working `odi-oss` PR #578 SFP stick):
  - `MAC_KEY` is **NOT** required on OpenWrt — cloning `EPON_MAC_ADDR` directly is enough.
  - BSNL OLT uses **CTC OAM (`OUI 11:11:11`)**, `"the OLT provisions without authenticating: taken as accepted"`, `LLID 0x0033`, `fec_us=0`, `fec_ds=0`.
- `v23` (`347aecf`) already fixes `WSDS_DIG_18` (`0x040090`) `CFG_FRC_TX_DISABLE_OPTIC` for `TX_DISABLE`.

## References to Clone Locally (read-only, do NOT commit into repo!)
- `https://github.com/Mr-T-443/digisol-gr6011-openwrt` (start branch `feat/v24-epon-oamd-dsa` off `347aecf`)
- `https://github.com/AndreZiviani/odi-oss` commit **`d37abe14e9552c0c5cc342cc0b50edb5156bda0c`** (PR #578):
  - `src/epon/` (pure freestanding C11 `oamd`: `pdu.c`, `disc.c`, `link.c`, `oui/ctc.c`, etc.)
  - `kernel/extra/drivers/net/ethernet/odi/odi_epon.c`, `odi_epon_hw.c`, `odi_epon_hw.h`
  - `docs/EPON.md`

## Deliverables (on branch `feat/v24-epon-oamd-dsa` ONLY — do NOT push to `master`!)
1. **Minimal `oamd` OpenWrt package** (or static MIPS32 BE binary built cleanly via OpenWrt toolchain):
   - Keep `src/epon/` protocol files untouched (`pdu.c`, `disc.c`, `link.c`, `oui/*`).
   - Replace `drv.c` with a tiny, boring, clean transport matching our `rtl9603d_pon.c` kernel driver (either `AF_PACKET` on `pon0` / netdev OR a tiny `/dev/pon0epon` misc char dev / generic netlink). Document the exact wire format.
   - Do **not** include any hardcoded MAC address; read `epon_mac` from `/etc/config/gr6011` (UCI).
2. **Minimal kernel additions to `rtl9603d_pon.c` + `rtl9603d-pon-regs.h`:**
   - LLID table polling/IRQ watcher (`0x03603c` words 0..2, `0x036020` `EPON_INTR`).
   - Upstream/downstream flow enable/disable on LLID0 registration/deregistration (verify `RTL9603CVD` `PBO` offsets `+0x04/+0x08/-0x68` against `docs/analysis/05-phase2-pon-map.md`!).
   - Clean opt-in laser enable + CDR reset loop (never enable laser automatically at boot without explicit UCI flag `gr6011.pon.laser='1'`).
   - Expose OAM frames (`EtherType 0x8809`, subtype `0x03`) RX/TX to `oamd` (and trap them cleanly in `rtl960x_dsa.c` / switch core).
3. **`PORT_PON=4` transparent switch bridge (`rtl960x_dsa.c` / `phase1.patch`):**
   - Document and wire the exact `RTL9603CVD` switch regs connecting `port 4` (`PON`) ↔ `port 3` (`lan1`) / `port 5` (`CPU`) while trapping `0x8809` OAM & MPCP (`0x8808`) to CPU.
   - Never break existing `lan1` GbE (`192.168.3.1/24`) if PON is down.
4. **Compile-verify** against `b4e9ce1383970bbc50b59e082eefb453ff5f34e3` (reuse Worker 1's `build-openwrt/` only read-only or use a separate workdir!).
5. Write a concise summary `docs/analysis/07-v24-epon-oamd-design.md` listing every register offset verified vs `RTL9603CVD`.

## Report Back
- Branch `feat/v24-epon-oamd-dsa` pushed + commit SHA
- Exact compile result (zero warnings in new code!)
- Any `RTL9603CVD` register offsets that still need live hardware verification
- Whether Worker 1 can build the branch directly
