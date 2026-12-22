# `v24` Design: EPON `oamd` + `PORT_PON=4` Data Plane (`RTL9603CVD`)

Branch: `feat/v24-epon-oamd-dsa` (branched off `347aecf` / `v23`; pinned OpenWrt `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`, `Linux 6.18.68`, `mips_24kc_musl`).

## 1. Architecture Overview

- **Userspace (`openwrt-port/package/oamd/`):**
  - Reuses 12 pure freestanding C11 protocol files verbatim from `AndreZiviani/odi-oss` commit `d37abe14e9552c0c5cc342cc0b50edb5156bda0c` (PR #578): `oam.h`, `pdu.c`, `disc.{h,c}`, `link.{h,c}`, `status.{h,c}`, and `oui/{util,util_in,ctc,tk,kt,pmc,dasan,gcom,cortina}.{h,c}`.
  - Replaces `drv.c` with a minimal POSIX transport over `/dev/pon0epon` (`open`/`poll`/`read`/`write`/`ioctl`) and live SFF-8472 DDM reads from `/sys/class/hwmon/hwmon*` (`gn25l95`).
  - Replaces `cfg.c` with a UCI reader for `/etc/config/gr6011` (`gr6011.pon.*`) via `libuci` (`USE_UCI=1` in OpenWrt; direct UCI parser fallback `USE_UCI=0` for host tests). No hardcoded MAC address; `oamd` refuses to start if `gr6011.pon.epon_mac` is missing, all-zero, or multicast.
  - Installed procd service `/etc/init.d/oamd` (`START=99`), inert unless `mode='epon'` and `epon_mac` is set.
- **Kernel EPON driver (`rtl9603d_pon.c`, `rtl9603d-pon-regs.h`, `include/uapi/linux/rtl9603d_epon.h`):**
  - Exposes misc char device `/dev/pon0epon` (single-open `atomic_cmpxchg`).
  - Uses RCU-protected RX dispatch hook (`include/linux/rtl960x_pon_rx.h`, hosted in built-in `pon_core.c`) to intercept `EtherType 0x8809` subtype `0x03` (IEEE 802.3ah OAM) and `0x8808` opcodes `0x0002` (GATE) / `0x0005` (REGISTER) arriving on `PORT_PON=4`.
  - Reads `skb->data - ETH_HLEN` after `dsa_strip_etype_header()` (avoiding stale `skb_mac_header()`).
  - Writes RX frames directly into a 16-slot ring buffer via `skb_copy_bits()` (no 1.5 KiB stack buffers in softirq) and uses a mutex-protected `p->tx_buf` on write().
  - Sends OAM TX frames directly through `eth0` (`conduit_name` module param, guarded by `netif_running()`) with an explicit 8-byte Realtek protocol-4 CPU tag (`TX_PORTMASK_LOW = BIT(4)`, `PRI_EN=1`, `PRI=7`, `KEEP=1`, `LEARN_DIS=1`, `PSEL=1`, `DIRTX=1`, `PON_STREAM_ID = 8` for LLID0 OAM flow).
  - Runs `epon_work` (200 ms unregistered/LOS, 1000 ms registered) polling `0x036020` (`EPON_INTR`), `0x03603c` (LLID0 valid/value), `0x040a74` (`SDS_EXT_REG29`), and driving the 2 s CDR reset watch when light is present without sync.
  - Gates PBO US data flows `0..7` (`PON_SIDVALID` at `0x1bf0218c`) on LLID0 registration/deregistration/LOS, draining data queues via `DRN_CMD` (`0x1bf020f8`) before opening; keeps OAM flow `8` open in EPON mode.
  - Updates `pon_dev_status` so `/sys/class/pon/pon0` reflects `O5` and assigned LLID once registered.
- **Laser Safety Contract:**
  - Boot default is strictly OFF (`TX_DISABLE_OPTIC=1`, `BURST_OE=0`, `CFG_FRC_TX_DISABLE_OPTIC=2'b11`, `FORCE_BEN=1`).
  - `99-gr6011` seeds `gr6011.pon.laser='0'`.
  - Enabling TX requires explicit `gr6011.pon.laser='1'` AND `RTL9603D_EPON_IOC_LASER_SET` with `confirm_magic = RTL9603D_EPON_LASER_MAGIC` (`0x4c415352`, `"LASR"`) while `epon_mode` is active (or explicit debugfs `enable` write). Mode switches and module removal always force laser OFF and clear `laser_auth`.
- **Switch / DSA (`openwrt-port/phase1.patch`, `rtl9607_digisol_dg-gr6011.dts`):**
  - Adds standalone `port@4` (`label = "pon0"`, `fixed-link 1000/full`) in DTS without altering `lan1` (`port@3`), `02_network`, or `br-lan` (`192.168.3.1/24`).
  - Extends `rtl9603d_switch_info` in `rtl960x_dsa.{h,c}` with `has_pon_oam`, `pon_port=4`, `rma_ctrl02_reg=0x1c068`, `oam_parser_reg=0x171ac`, `oam_mux_reg=0x171b0`, `oam_en_reg=0x171b4`, `oam_prio_reg=0x1c254`.
  - Enables Slow Protocols (`01:80:c2:00:00:02`) trap (`RMA_CTRL02 = 0x1f`, priority 7) and `OAM_EN` bit 4 while keeping `RMA_CTRL01` untouched so `lan1` Ethernet PAUSE frames continue working.
  - Updates `tag_rtl8_4ap.c` to extract `PON_STREAM_ID` (`GENMASK(12, 6)`) and invoke `rtl960x_pon_rx_dispatch()` on `port == 4`, suppressing spurious unknown-reason warnings for trapped port-4 frames.
  - Transparent PON ↔ LAN bridging uses standard Linux DSA bridging (`ip link set pon0 master br-lan` or PPPoE directly on `pon0` / `pon0.<vid>`). When PON is down, `lan1` GbE remains unaffected.

## 2. `/dev/pon0epon` Wire Format & IOCTL ABI

Stream framing on `read()` and `write()` (native endian, MIPS32 BE on SoC):

```
Byte 0: kind   (1 = OAM_RX / OAM_TX, 2 = EVENT)
Byte 1: idx    (LLID table index 0..7)
Byte 2: event  (1=LOS, 2=SIGNAL, 3=REGISTERED, 4=DEREGISTERED, 5=REFUSED; 0 for OAM)
Byte 3: 0      (reserved; must be 0 on write)
Bytes 4..N:    raw Ethernet frame without FCS (18..1514 B, 0x8809/0x03) for OAM; empty for EVENT
```

Fixed-size ioctl structs (magic `'E'`, verified with `_Static_assert` on both x86_64 and MIPS32r2 BE):

| IOCTL | Nr | Struct Size | Purpose |
|---|---:|---:|---|
| `RTL9603D_EPON_IOC_STATUS` | `0x00` | 32 B | `active`, `los`, `laser`, `laser_auth`, `chip_id`, `chip_rev`, `uni_link`, `rx_state` |
| `RTL9603D_EPON_IOC_LLID_GET` | `0x01` | 20 B | Read LLID entry `idx` (`valid`, `llid`, `mac[6]`) |
| `RTL9603D_EPON_IOC_LLID_SET` | `0x02` | 20 B | Write/drop LLID entry; clears PBO flows `0..7` and drains DG flow 31 on last drop |
| `RTL9603D_EPON_IOC_REGISTER` | `0x03` | 12 B | Set MAC, clear valid, drain queues, trigger MAC `REGISTER_REQ` (requires `laser_on`) |
| `RTL9603D_EPON_IOC_FEC_GET` | `0x04` | 8 B | Read US/DS FEC enable bits |
| `RTL9603D_EPON_IOC_FEC_SET` | `0x05` | 8 B | Set US/DS FEC (PBO + EPON MAC + SerDes) |
| `RTL9603D_EPON_IOC_CHURN_KEY` | `0x06` | 12 B | Write 24-bit churning key `0`/`1` for LLID `idx` |
| `RTL9603D_EPON_IOC_OAM_CTRL` | `0x07` | 8 B | `UP`, `DOWN`, `LOOPBACK_ON/OFF`, `DATA_HOLD/OPEN` |
| `RTL9603D_EPON_IOC_TX_POWER` | `0x08` | 4 B | OLT laser-off timer (`0`=on if authorized, `0xffff`=hold, else seconds) |
| `RTL9603D_EPON_IOC_LASER_SET` | `0x09` | 8 B | Laser OFF (`enable=0`) or opt-in ON (`enable=1`, `confirm_magic=0x4c415352`, EPON mode) |
| `RTL9603D_EPON_IOC_PORT_MIB` | `0x0a` | 24 B | Read-only switch port MIB counter (ports `0..5`, TX `0x00..0x7c`, RX `0x600..0x67c`) |

`gn25l95` hwmon scaling verified against `drivers/net/pon/gn25l95.c` lines 340–353: `temp = raw*1000/256`, `vcc = raw/10`, `bias = raw/500`, `tx/rx = raw/10`. `drv_optics()` applies the exact inverse to synthesize SFF-8472 A2h 16-bit BE words.

## 3. `RTL9603CVD` Register Verification Table

Sources: stock `uImage.kernel` `rtk_reg_t` (1,391 entries @ `0x806a585c..0x806adab0`, load base `0x80010000`, note field pointer is in `entry[i+1].w0`), `reglist-rtl9607c.csv`, `odi-oss` PR #578 (`RTL9602C`), and live `v12..v22` silicon logs.

| Subsystem / Register | `RTL9602C` (`odi`) | `RTL9607C` CSV | `RTL9603CVD` Offset | Verification Status |
|---|---|---|---|---|
| `PORT_UNI` / `PORT_PON` / `PORT_CPU` | `0 / 2 / 3` | `0..3 / 5 / 9` | **`3 / 4 / 5`** | Live verified (`v6..v22`) |
| `CHIP_ID_WORD` / `CHIP_INFO` | `0x010000 / 0x010004` | `0x010000 / 0x010004` | `0x010000 / 0x010004` | Stock `rtk_reg_t` + live (`0x96032000`) |
| `PORT_ABILITY` (port 0..5) | `0x000198` | `0x000200` | `0x0001c0` (+4*p) | Needs live read verification (`link` bit 4) |
| `SDS_CFG` | `0x0001d0` | `0x000270` | **`0x000200`** (`0x0c`=EPON) | Live verified (`v16..v22`) |
| `WSDS_ANA_00` / `WSDS_DIG_18` / `FORCE_BEN` | `0x022xxx` | `0x040xxx` | `0x040000 / 0x040090 / 0x0400e4` | Live verified (`v12..v22`; `v23` `CFG_FRC_TX_DISABLE_OPTIC`) |
| `SDS_EXT_REG29` (`rx_state`) | `0x022a74` | `0x040a74` | `0x040a74` | Live verified (`0x00000111` on `v22`) |
| `EPON_FEC_CONFIG` (`EPON_CTRL`) | `0x036000` | `0x036000` | `0x036000` (12 fields) | Stock `rtk_reg_t` + live (`v22`) |
| `EPON_RGSTR1` / `EPON_RGSTR2` | `0x03600c / 0x036010` | `0x03600c / 0x036010` | `0x03600c / 0x036010` | Stock `rtk_reg_t` + live (`reg_req=6` on `v22`) |
| `EPON_INTR` | `0x036020` | `0x036020` | `0x036020` (19 fields, active-low IMS) | Stock `rtk_reg_t`; live IRQ/poll behavior needs test |
| `EPON_TIME_CTRL` | `0x036034` | `0x036034` | `0x036034` | Stock `rtk_reg_t`; DS FEC overhead needs live test |
| `EPON_LLID_TABLE` (8x 96b) | `0x03603c` | `0x03603c` | `0x03603c` (stride 12, 13 fields) | Stock `rtk_reg_t`; live LLID0 latch needs test with laser ON |
| `EPON_MPCP_CTR` / `TX_CTRL` / `DECRYP_CFG` | `0x03609c / a0 / a4` | `0x03609c / a0 / a4` | `0x03609c / a0 / a4` | Stock `rtk_reg_t` |
| `EPON_CHURN_KEY0/1(n)` | `0x0360a8 / 0x0360c8` | `0x0360a8 / 0x0360c8` | `0x0360a8 / 0x0360c8` | Stock `rtk_reg_t` |
| `EPON_LOCAL_TIME` / `REG_ACK` / `DRIFT_DBG` / `ERR2` / `REG_BAK0` / `RDM_SEED` | `0x0360f4 / f8 / 138 / 144 / 14c / 180` | same | same | Stock `rtk_reg_t` + live (`v22`) |
| EPON stats (`disc`, `fec_corr`, `fec_uncorr`, `crc8`, `reg_ack`, `rpt`, `gate`, `reg_req`) | `0x032800..0x0329b4` | `0x032e80..0x032f34` | **`0x032e80..0x032f34`** (`0x032800` absent) | Stock `rtk_reg_t` + live (`v22`) |
| `PBO_US_CTRL` (`PONIP_CTL_US`) | `0xf020d8` (FEC) | `0xf020e8` | **`0x1bf020ec`** (`+0x04`, 8 fields) | Stock `rtk_reg_t`; verify `BIT(2)` EPON / `BIT(3)` US FEC live |
| `PBO_US_DRN_CMD` | `0xf020e4` | `0xf020f4` | **`0x1bf020f8`** (`+0x04`, 5 fields) | Stock `rtk_reg_t`; verify drain completion live |
| `PBO_US_SID2QID` / `SIDVALID` | `0xf020f8 / 0xf0213c` | `0xf02108 / 0xf02188` | **`0x1bf0210c / 0x1bf0218c`** (`+0x04`) | Stock `rtk_reg_t`; verify flow gating on live OLT |
| `PBO_DS_CTRL` (`PONIP_CTL_DS`) | — | `0xf0a0bc` | **`0x1bf0a0c0`** (`+0x04`, 9 fields) | Stock `rtk_reg_t`; verify `BIT(2)` EPON mode live |
| `CHIP_IRQ_EN` / `CHIP_IRQ_STS` | `0x01d00c / 0x01d010` | `0x01d00c / 0x01d010` | `0x01d00c / 0x01d010` (22 fields, EPON=`BIT(11)`) | Stock `rtk_reg_t`; unused in v24 (polled safely) |
| `OAM_P_CTRL_0` (parser) | `0x017088` | `0x0170ec` | **`0x0171ac`** (2b/port, `0x017080..130` empty) | Stock `rtk_reg_t`; **needs live silicon verify** |
| `OAM_P_CTRL_1` (mux) | `0x01708c` | `0x0170f0` | **`0x0171b0`** (1b/port) | Stock `rtk_reg_t`; **needs live silicon verify** |
| `OAM_P_EN` | `0x017090` | `0x0170f4` | **`0x0171b4`** (1b/port) | Stock `rtk_reg_t`; **needs live silicon verify** |
| `OAM_CTRL_0` (trap priority) | — | `0x01c2ec` | **`0x01c254`** (bits `2:0`) | Stock `rtk_reg_t`; **needs live silicon verify** |
| `RMA_CTRL01` / `RMA_CTRL02` | `0x01c03c / 0x01c040` | `0x01c0c8 / 0x01c0cc` | **`0x01c064 / 0x01c068`** (19x 6-field block `0x1c060..a8`) | Stock `rtk_reg_t`; **needs live verify (`OPERATION=1` trap, `lan1` unaffected)** |
| `PORT_ISOLATION` | `0x027000` (11b packed) | `0x027000` (1/word) | `0x027000` (12b packed, 2 ports/word) | Live verified (`v6..v22`) |
| `MIB_PORT_BASE` (`TX`/`RX`/`OAM`) | `0x032000 / 200 / 400` | `0x032000 / 600 / c00` | `0x032000 / 600 / c00` (stride `0x80`) | Live verified in `rtl960x_dsa.c` |

## 4. Items Requiring Live Hardware Verification (BSNL Fiber + `v23`/`v24` Image)

1. **`RMA_CTRL02` (`0x01c068 = 0x1f`) & `OAM_P_*` (`0x0171ac..b4`, `0x01c254`):** Confirm `0x8809`/`0x03` frames arrive on `port 4` with `tag_rtl8_4ap` and hit `/dev/pon0epon` (`oam_rx > 0`), and confirm `lan1` (`port 3`) is unaffected.
2. **CPU-tag TX (`PSEL=1`, `PON_STREAM_ID=8`) on `RTL9603CVD`:** Confirm `oamd` TX replies exit `PORT_PON=4` on LLID0 OAM flow (`oam_tx > 0`, OLT advances CTC discovery to `v0x30`). Also verify whether `EPON_TX_OAM_OPTS1` needs any additional bit in `tag16[2]`/`tag16[3]`.
3. **MPCP `REGISTER` (`0x8808`/`0x0005`) trap:** `RMA_CTRL01` (`0x01c064`) is left untouched to preserve Ethernet PAUSE flow control; verify whether the EPON MAC auto-handles `Deregister`/`Nack` via `EPON_INTR` / `LLID_TABLE` polling alone, or if `EPON_MPCP_CTR` (`0x03609c`) `OTHER_HANDLE` (`BIT(2)`) should be toggled.
4. **`PORT_ABILITY` (`0x0001c0` + 4*p):** Verify `0x0001cc` bit 4 reflects `lan1` (port 3) link state on `RTL9603CVD`.
5. **PBO US/DS EPON flow gating (`0x1bf020ec`, `0x1bf020f8`, `0x1bf0218c`, `0x1bf0a0c0`):** Confirm `PBO_US_SIDVALID` bits `0..7` open cleanly on LLID0 registration and `DRN_CMD` returns without timeout.
6. **Full OpenWrt kernel compile:** Verify `rtl9603d_pon.c`, `pon_core.c`, `rtl960x_dsa.c`, `tag_rtl8_4ap.c`, and `package/oamd` (`USE_UCI=1`, linked with `libuci`) under `w1-build` / `scripts/build-local.sh` once ready to build `v24`.
