# EPON MAC, SerDes & `rpt0:gate0` Register Diff: DG-GR6011 vs Live `odi-oss`

> **Scope:** Read-only root-cause analysis of the 2026-12-28 live A/B register captures comparing **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, chip ID `0x96032000`, OpenWrt `Linux 6.18.68`) against a known-good **`odi-oss`** stick (`HSGQ-XPON-Stick`, `RTL9602C`).
> **Base commit:** `master@56d105f` (branch `docs/epon-serdes-rpt-diff`).
> **Hardware safety:** Strictly read-only repository analysis. Zero live hardware, UART, router SSH, or register writes were executed. Unknown/uncaptured fields are explicitly marked **UNVERIFIED** or **MISSING** rather than guessed.
> **Related docs:** [05-phase2-pon-map.md](05-phase2-pon-map.md), [06-phase2d-epon-and-phase3-fxs.md](06-phase2d-epon-and-phase3-fxs.md), [07-v24-epon-oamd-design.md](07-v24-epon-oamd-design.md), [14-phy-power-clock-audit.md](14-phy-power-clock-audit.md), [OAMD-STABILITY-AUDIT.md](../OAMD-STABILITY-AUDIT.md), [CHANGELOG-AND-NEXT-STEPS.md](../CHANGELOG-AND-NEXT-STEPS.md).

---

## 1. Executive Summary & Key Observations

- **13 captured EPON MAC registers (`0x036000..0x03614c`) match 1:1** between DG-GR6011 and the working `odi-oss` (`rtl9602c`) reference. Both run with DS/US FEC disabled (`EPON_CTRL = 0x000c8000`: `FEC_DS_EN=0`, `FEC_US_EN=0`, `FEC_BYPASS=1`).
- **Live stability contrast (2026-12-28 A/B capture):**
  - **`odi-oss` (`HSGQ-XPON-Stick`, `rtl9602c`):** 8+ min stable, `dereg=0`, `oam_lost=0`, `auth=ok`, instant VoIP DHCP, `14.5-16.1 ms` IPv4 / `36.8-38.5 ms` IPv6 (`<2 ms` jitter).
  - **DG-GR6011 Unit #1 (`gui-rb-voip-nofxs`):** `dereg=0`, `oam_lost=0`, `0 PADO`, `rpt0=527/s`, `gate0=1055/s` (**`rpt0/gate0 = 0.50`**).
  - **DG-GR6011 Unit #2 (`hl-mc`):** `dereg=115`, `oam_lost=88`, `rpt0=1094/s`, `gate0=1096/s` (**`rpt0/gate0 = 0.992`** reported; instantaneous `1094/1096 = 0.998`), `pon0` `rx_errors=78` (`rx_length_errors=78`), `rx_dropped=7856..8725`.
- **MAC collision is ruled out** empirically (5 ONTs operated simultaneously in bridge mode).
- **Two concrete source-level findings in the repo** stand out immediately:
  1. **Real register-mask collision bug in `rtl9603d_pon.c`:** `rtl9603d_epon_sds_post[]` sets `SDS_REG2[13:12] = 0b01` (`SP_FRC_IPG=1`, matching `odi-oss`), whereas `rtl9603d_epon_fec_set()` writes the *same* `0x3000` mask (`RTL9603D_SDS_REG2_FEC_MASK`) and clears **both** bits to `0b00` when disabling US FEC.
  2. **Critical observability gap:** `LLID0 W2` (`0x036044`, containing `RPT_TIMER[21:16]` and `RPT_TIMEOUT[22]`), `WSDS_DIG_1D` (`0x0400a4`, containing `BIT(14)`), `SDS_REG0` (`0x040800`), and `SDS_REG2` (`0x040808`) were **not captured on DG-GR6011** in the 2026-12-28 diff, and `epon_status` debugfs does not print `RPT_TIMER`/`RPT_TIMEOUT` (they are masked out in `rtl9603d_epon_llid_get()`). However, existing read-only debugfs files (`epon` and `serdes`) already expose all of them without `devmem`.
- **`WSDS_DIG_18` (`0x00009000` vs `0x00009880`)** differs on exactly two bits (`BIT(11)` and `BIT(7)`), explained directly by `sds_enable_laser()` forcing `TX_DISABLE_OPTIC_OE=1` and `CFG_FRC_TX_DISABLE_OPTIC=2'b10` (logically deasserted LOW).
- **`gn25l95.c` is clean:** it performs zero writes at probe, exposes SFF-8472 DDM via `hwmon`, and only toggles `tx-disable` GPIO; it touches zero SerDes or EPON MAC registers.

---

## 2. Matched EPON MAC Registers (`0x036000..0x03614c`, 1:1)

All 13 captured EPON MAC registers inside switch syscon (`0x1b000000` + offset) match verbatim between DG-GR6011 and `odi-oss`:

| Offset | Phys Addr | Name (`rtl9603d-pon-regs.h` / `rtl9603d_pon.c`) | Value | Set Bits | Verified Repo Decode / Init Source |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `0x036000` | `0x1b036000` | `EPON_CTRL` (`EPON_FEC_CONFIG`) | `0x000c8000` | `[15, 18, 19]` | `FEC_DS_EN` (`BIT(0)`) = `0`, `FEC_US_EN` (`BIT(1)`) = `0`, `FEC_BYPASS` (`BIT(15)`) = `1` (`rtl9603d-pon-regs.h:104-107`). Init sets `0x000c0000` & `0x8000` (`rtl9603d_pon.c:1259,1264`). `[19:18]` field name **UNVERIFIED** in repo. |
| `0x036004` | `0x1b036004` | `EPON_ASIC_TIMING_ADJUST1` | `0x00040000` | `[18]` | Init writes `mask=0x00ff0000, val=0x00040000` (`rtl9603d_pon.c:1263`). Subfield decode **UNVERIFIED** in repo. |
| `0x036008` | `0x1b036008` | `EPON_ASIC_TIMING_ADJUST2` | `0x00e50004` | `[2, 16, 18, 21, 22, 23]` | Init writes `mask=0x01ffffff, val=0x00e50004` (`rtl9603d_pon.c:1262`). Subfield decode **UNVERIFIED** in repo. |
| `0x036014` | `0x1b036014` | `EPON_DEBUG1` | `0x0001a000` | `[13, 15, 16]` | `BIT(13)` defined as `RTL9603D_EPON_DEBUG1_BIT13` (`rtl9603d-pon-regs.h:113-114`), pulsed in `rtl9603d_epon_hw_register()` (`rtl9603d_pon.c:861-865`). Init sets `BIT(15)`, `BIT(13)`, `BIT(16)` (`rtl9603d_pon.c:1260,1267,1278`). |
| `0x036024` | `0x1b036024` | `EPON_SYNC_TIME` | `0x00200020` | `[5, 21]` | Offset defined (`rtl9603d-pon-regs.h:130`); field names **UNVERIFIED** in repo. |
| `0x036028` | `0x1b036028` | `EPON_LASER_TIME` (`LASER_ON_OFF_TIME`) | `0x000008a0` | `[5, 7, 11]` | Init writes `mask=0x00000fff, val=0x000008a0` (`rtl9603d_pon.c:1261`, comment notes matches `odi`). Exact `[11:6]`/`[5:0]` split (`0x22`/`0x20` = `34`/`32`) **UNVERIFIED** in repo. |
| `0x036034` | `0x1b036034` | `EPON_TIME_CTRL` | `0x00030000` | `[16, 17]` | `[15:0]` = `RTL9603D_EPON_FEC_DS_OVERHEAD_MASK` = `0x0000` (DS FEC off; `0x050e` when on, `rtl9603d-pon-regs.h:132-134`). Init sets `mask=0x003f0000, val=0x00030000` (`rtl9603d_pon.c:1271`); `[21:16]` meaning **UNVERIFIED**. |
| `0x036038` | `0x1b036038` | `EP_MISC` | `0x00000024` | `[2, 5]` | Init sets `mask=0x00000024, val=0x00000024` (`rtl9603d_pon.c:1265`). Field names **UNVERIFIED**. |
| `0x03609c` | `0x1b03609c` | `EPON_MPCP_CTR` | `0x00000000` | none | `GATE_HANDLE` (`BIT(1)`) = `0`, `OTHER_HANDLE` (`BIT(2)`) = `0` (`rtl9603d-pon-regs.h:142-144`). Init clears `0x05` (`rtl9603d_pon.c:1269`). |
| `0x0360a4` | `0x1b0360a4` | `EPON_DECRYP_CFG` | `0x00000001` | `[0]` | Init writes `mask=0x00000003, val=0x00000001` (`rtl9603d_pon.c:1270`). Field names **UNVERIFIED**. |
| `0x036138` | `0x1b036138` | `EPON_DRIFT_DBG` | `0x00000e00` | `[9, 10, 11]` | Offset defined (`rtl9603d-pon-regs.h:152`); field names **UNVERIFIED**. |
| `0x036144` | `0x1b036144` | `EPON_ERR2` | `0x00000045` | `[0, 2, 6]` | Offset defined (`rtl9603d-pon-regs.h:153`); field names **UNVERIFIED**. |
| `0x03614c` | `0x1b03614c` | `EPON_REG_BAK0` | `0x00000000` | none | `BIT(1)` defined (`rtl9603d-pon-regs.h:154-155`), pulsed in `rtl9603d_epon_hw_register()` (`rtl9603d_pon.c:866-870`). Init writes `0` (`rtl9603d_pon.c:1275`). |

> **Important scope note:** Several EPON MAC registers inside `0x036000..0x0361b4` were **not** part of the 13-register diff above, notably `0x03600c` (`EPON_RGSTR1`), `0x036010` (`EPON_RGSTR2`, pending grants = 4), `0x036020` (`EPON_INTR`), `0x03603c..0x036098` (`EPON_LLID_TABLE`, including `LLID0 W2` at `0x036044`), `0x0360a0` (`EPON_TX_CTRL`), `0x0360f0` (`EPON_MISC_CFG`), `0x0360f4` (`EPON_LOCAL_TIME`), `0x0360f8` (`EPON_REG_ACK`), `0x036120` (`EPON_SCH_TIMING`), `0x03613c`, `0x036180` (`EPON_RDM_SEED`), and `0x036188` (`EPON_ASIC_OPTI1`). All of these are dumped read-only by `/sys/kernel/debug/rtl9603d-pon/epon` (`rtl9603d_pon.c:1928-1942`).

---

## 3. Exact Bit-Level Diffs & Captured Differences

Note on SerDes addressing: on `RTL9603CVD`, PON SerDes base is `0x1b040000` (`+0x1e000` shift relative to `RTL9602C` `0x022xxx`; see [rtl9603d-pon-regs.h](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h#L198)). Every binary mask and bit index below was computed and verified in Python.

### 3.1 `WSDS_DIG_18` (`0x040090` / phys `0x1b040090`)

```text
odi-oss   : 0x00009000  = 0000_1001_0000_0000_0000  (set bits: [12, 15])
DG-GR6011 : 0x00009880  = 0000_1001_1000_1000_0000  (set bits: [7, 11, 12, 15])
XOR       : 0x00000880  = 0000_0000_1000_1000_0000  (diff bits: [7, 11])
Only odi  : 0x00000000  = (none)
Only GR   : 0x00000880  = bits [7, 11]
```

| Bit(s) | Mask | `odi-oss` | DG-GR6011 | Verified Definition / Source |
| :--- | :--- | :---: | :---: | :--- |
| `15` | `0x8000` | `1` | `1` | Set unconditionally in `sds_enable_laser()` ([rtl9603d_pon.c](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c#L240)). Name **UNVERIFIED** in `rtl9603d-pon-regs.h`. |
| `12` | `0x1000` | `1` | `1` | `RTL9603D_WSDS_DIG_18_BURST_OE` (`BEN_OE`, [rtl9603d-pon-regs.h](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h#L207)). Enabled on both. |
| **`11`** | **`0x0800`** | **`0`** | **`1`** | `RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE` ([rtl9603d-pon-regs.h](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h#L208)). Set by `sds_enable_laser()` (`rtl9603d_pon.c:242`). |
| `8` | `0x0100` | `0` | `0` | Cleared by both `sds_keep_laser_off()` and `sds_enable_laser()` (`rtl9603d_pon.c:222,239`; comment notes `EPON LOS sel=1`, inverted/polarity name **UNVERIFIED** in header). |
| **`7:6`** | **`0x00c0`** | **`0b00`** | **`0b10`** | Comment in `rtl9603d_pon.c:223-224,238-243`: `CFG_FRC_TX_DISABLE_OPTIC` (`2'b11` = force `TX_DISABLE_OPTIC=1`, `2'b10` = force `TX_DISABLE_OPTIC=0`). Only `BIT(7)` differs (`0` vs `1`). |

**Hardware context:** Earlier [05-phase2-pon-map.md](05-phase2-pon-map.md#L92) noted `TX_DISABLE_OPTIC` as the hypothesized laser gate, but `v23` disassembly of `dal_rtl9603cvd_ponmac_txDisableGpio_set` proved DG-GR6011's `GN25L95` hard `TX_DISABLE` is wired to **`gpio0-2`** (`RTL9603D_TX_DIS_GPIO_PIN = 2U`, [rtl9603d-pon-regs.h](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h#L33); see [CHANGELOG-AND-NEXT-STEPS.md](../CHANGELOG-AND-NEXT-STEPS.md#L31)). Thus `2'b10` + `OE=1` actively drives the `TX_DISABLE_OPTIC` pad LOW (unasserted) rather than leaving it `OE=0` (`odi-oss` on `rtl9602c`).

### 3.2 `WSDS_DIG_1D` (`0x0400a4` / phys `0x1b0400a4`)

```text
odi-oss   : 0x0001c000  = 0001_1100_0000_0000_0000  (set bits: [14, 15, 16])
DG-GR6011 : MISSING (not captured in 2026-12-28 diff)
Init writes: 0x00018000 (bits [15, 16] via RMW; delta vs odi-oss = 0x00004000, BIT(14))
```

| Bit | Mask | `odi-oss` | DG-GR6011 | Verified Definition / Source |
| :--- | :--- | :---: | :---: | :--- |
| `16` | `0x10000` | `1` | MISSING | Set in `rtl9603d_epon_sds_init[]` (`rtl9603d_pon.c:1223`, comment: `CFG_SFT_RSTB_INF_TX=1`). Not defined in `rtl9603d-pon-regs.h`. |
| `15` | `0x8000` | `1` | MISSING | **Repo naming inconsistency:** defined as `RTL9603D_WSDS_DIG_1D_CDR_HOLD` (`rtl9603d-pon-regs.h:210`) and toggled by `rtl9603d_cdr_reset()` (`rtl9603d_pon.c:817-830`), while `rtl9603d_epon_sds_init[]` (`rtl9603d_pon.c:1224-1225`) comments it as `CFG_SFT_RSTB_INF_RX=0 -> 1`. Left at `1` after both paths. |
| **`14`** | **`0x4000`** | **`1`** | **MISSING** | **UNVERIFIED / undefined** in `rtl9603d-pon-regs.h`; untouched by `rtl9603d_pon.c`. Needs live readback on Unit #1 and Unit #2 (`serdes` debugfs offset `0x0a4`). |

### 3.3 `SDS_REG0` (`0x040800` / phys `0x1b040800`)

```text
odi-oss   : 0x00001403  = 0001_0100_0000_0011  (set bits: [0, 1, 10, 12])
DG-GR6011 : MISSING (not captured in 2026-12-28 diff)
```

| Bit | Mask | `odi-oss` | DG-GR6011 | Verified Definition / Source |
| :--- | :--- | :---: | :---: | :--- |
| `12` | `0x1000` | `1` | MISSING | **UNVERIFIED / undefined** in repo; untouched by `rtl9603d_pon.c`. |
| `10` | `0x0400` | `1` | MISSING | **UNVERIFIED / undefined** in repo; untouched by `rtl9603d_pon.c`. |
| `4` | `0x0010` | `0` | MISSING | `RTL9603D_SDS_REG0_RX_RST_HOLD` (`rtl9603d-pon-regs.h:215`); pulsed `1 -> 0` in `rtl9603d_epon_hw_register()` (`rtl9603d_pon.c:849-858`) and `rtl9603d_epon_fec_set()` (`rtl9603d_pon.c:926-935`). |
| `1` | `0x0002` | `1` | MISSING | `RTL9603D_SDS_REG0_EN_RX` (`rtl9603d-pon-regs.h:216`); pulsed `0 -> 1` (10-12 ms off) in `rtl9603d_cdr_reset()` (`rtl9603d_pon.c:822-826`). |
| `0` | `0x0001` | `1` | MISSING | **UNVERIFIED / undefined** in repo; untouched by `rtl9603d_pon.c`. |

Note that `rtl9603d_epon_sds_init[]`, `rtl9603d_epon_sds_com[]`, and `rtl9603d_epon_sds_post[]` (`rtl9603d_pon.c:1222-1256`) **never initialize `SDS_REG0`**. Bits `[12, 10, 0]` remain at whatever silicon reset default `RTL9603CVD` powers up with.

### 3.4 `SDS_REG2` (`0x040808` / phys `0x1b040808`)

```text
odi-oss   : 0x000051e0  = 0101_0001_1110_0000  (set bits: [5, 6, 7, 8, 12, 14])
DG-GR6011 : MISSING (not captured in 2026-12-28 diff)
Mask 0x3000 cleared: 0x000051e0 & ~0x3000 = 0x000041e0
```

| Bit(s) | Mask | `odi-oss` | DG-GR6011 | Verified Definition / Source |
| :--- | :--- | :---: | :---: | :--- |
| `14` | `0x4000` | `1` | MISSING | **UNVERIFIED / undefined** in repo; untouched by `rtl9603d_pon.c`. |
| **`13:12`** | **`0x3000`** | **`0b01` (`1`)** | **MISSING** | **Mask collision in driver:** `rtl9603d_epon_sds_post[]` (`rtl9603d_pon.c:1248`) sets `mask=0x3000, val=0x1000` (`0b01`, comment: `SP_FRC_IPG=1`, matching `odi-oss`). Meanwhile `rtl9603d_epon_fec_set()` ([rtl9603d_pon.c](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c#L900-L911)) defines `RTL9603D_SDS_REG2_FEC_MASK = GENMASK(13, 12)` (`0x3000`, `rtl9603d-pon-regs.h:218`) — writing `0b11` when `us=1` and **`0b00` when `us=0`**, which wipes `BIT(12)` (`SP_FRC_IPG`) after any `1 -> 0` US FEC transition. |
| `8:5` | `0x01e0` | `0b1111` (`0xf`) | MISSING | **UNVERIFIED / undefined** in repo; untouched by `rtl9603d_pon.c`. |

### 3.5 `LLID0 W2` (`0x036044` = `0x03603c + 8` / phys `0x1b036044`)

```text
odi-oss   : 0x00058033  = 0000_0101_1000_0000_0011_0011  (set bits: [0, 1, 4, 5, 15, 16, 18])
DG-GR6011 : MISSING (not captured in 2026-12-28 diff; hidden by epon_status)
```

| Bit(s) | Mask | `odi-oss` Value | Verified Field (`rtl9603d-pon-regs.h:138-141`) |
| :--- | :--- | :--- | :--- |
| `31:23` | `0xff800000` | `0x000` | Reserved / **UNVERIFIED** |
| `22` | `0x00400000` | `0` | `RTL9603D_EPON_LLID_W2_RPT_TIMEOUT` |
| **`21:16`** | **`0x003f0000`** | **`5` (`0x05`)** | `RTL9603D_EPON_LLID_W2_RPT_TIMER` (tick unit **UNVERIFIED** in repo) |
| `15` | `0x00008000` | `1` | `RTL9603D_EPON_LLID_W2_VALID` |
| `14:0` | `0x00007fff` | `0x0033` (`51`) | `RTL9603D_EPON_LLID_W2_LLID` |

- `rtl9603d_epon_llid_get()` ([rtl9603d_pon.c](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c#L263-L285)) and `rtl9603d_epon_fmt_llids()` (`rtl9603d_pon.c:2019-2034`) only expose `llid` and `valid` — **`RPT_TIMER` and `RPT_TIMEOUT` are masked out** and invisible in `epon_status`.
- `rtl9603d_epon_llid_set()` (`rtl9603d_pon.c:551-556`) preserves bits `[22:16]` across RMW, and `rtl9603d_epon_hw_init()` never programs `RPT_TIMER`.

---

## 4. `rpt0 / gate0` Ratio & `pon0` Error Telemetry

| Metric | `odi-oss` (`rtl9602c`) | DG-GR6011 Unit #1 (`gui-rb-voip-nofxs`) | DG-GR6011 Unit #2 (`hl-mc`) |
| :--- | :--- | :--- | :--- |
| `gate0` rate (`0x032ecc`) | MISSING | `1055/s` (`0.948 ms/gate`) | `1096/s` (`0.912 ms/gate`) |
| `rpt0` rate (`0x032eac`) | MISSING | `527/s` (`1.898 ms/report`) | `1094/s` (`0.914 ms/report`) |
| `rpt0 / gate0` | MISSING | **`0.50`** (`527/1055 = 0.4995`) | **`0.992`** reported (`1094/1096 = 0.998` inst.) |
| `dereg` / `oam_lost` | `0` / `0` (8+ min) | `0` / `0` | **`115` / `88`** |
| `pon0` `rx_errors` (`rx_length_errors`) | MISSING | MISSING | **`78` (`78`)** |
| `pon0` `rx_dropped` | MISSING | MISSING | **`7856..8725`** |
| Service state | `auth=ok`, instant VoIP DHCP, `14.5-16.1 ms` v4 / `36.8-38.5 ms` v6 (`<2 ms` jitter) | `0 PADO` | Flapping (`115` dereg) |

**Arithmetic takeaway:** `gate0` rates on Unit #1 and Unit #2 are within **`3.7%`** (`1055 / 1096 = 0.9626`), reflecting a similar ~1 ms OLT DBA polling cycle. What doubles on Unit #2 is **`rpt0`** (`1094 / 527 = 2.076x`) — Unit #2 sends roughly one `REPORT` per `GATE`, while Unit #1 sends one `REPORT` per two `GATE`s.

Note on `pon0` `rx_length_errors=78`: `rtl9603d_pon.c` does **not** increment netdev `rx_length_errors` (it only exposes `/dev/pon0epon` and `epon_status` counters); `pon0` netdev counters originate from the switch/DSA conduit path (see `ACCEPT_MAX_LEN` in [14-phy-power-clock-audit.md](14-phy-power-clock-audit.md#L37)).

---

## 5. Ranked Root-Cause Hypotheses

Strict separation between **verified repo facts** and **unverified/missing items requiring live readback or datasheet confirmation**:

| Rank | Hypothesis | Grounding in Repo Code | Status | What Confirms / Falsifies It |
| :---: | :--- | :--- | :--- | :--- |
| **1** | **Uncaptured SerDes (`WSDS_DIG_1D[14]`, `SDS_REG0`, `SDS_REG2`), `LLID0 W2` (`RPT_TIMER`/`RPT_TIMEOUT`), or uncaptured EPON/PBO init delta** | `rtl9603d_pon.c` never writes `SDS_REG0`, `WSDS_DIG_1D[14]`, `SDS_REG2[14,8:5]`, or `LLID0 W2[22:16]` (`rtl9603d_pon.c:551-556,1222-1256`). Only 13 of the `0x036000..0x0361b4` offsets were compared, and `RTL9603CVD`-specific `SDS_EXT_REG15=0x1562`, `SDS_REG7=0x4059`, `SDS_ANA_COM_*`, and PBO regs (`0x1bf020ec`, `0x1bf021b8`, `0x1bf026e8`) were outside the diff. | **PRIMARY GAP** (missing live readback) | Compare `serdes` (`0x0a4`, `0x800`, `0x808`, `0x81c`, `0xa3c`, `0xa74`) and `epon` (`0x036044` `RPT_TIMER`/`RPT_TIMEOUT`, `0x036010`, `0x036020`, `0x0360a0`, `0x036120`) on **both** Unit #1 and Unit #2 vs `odi-oss`. |
| **2** | **`RPT_TIMER` / upstream `REPORT` pacing / PBO-to-MAC interaction (causing `rpt0/gate0` `0.992` vs `0.50` and `rx_dropped`)** | `LLID0 W2` `[21:16]` = `RPT_TIMER` (`5` on `odi-oss`) and `BIT(22)` = `RPT_TIMEOUT` (`rtl9603d-pon-regs.h:140-141`). Exact `RPT_TIMER` unit is **UNVERIFIED** in repo. PBO `PON_DBA_IFG` (`BIT(0)`) and `CFG_US_EP_IPG` (`0x0d`) are programmed in `rtl9603d_pbo_epon_sched_apply()` (`rtl9603d_pon.c:480-486`). Different traffic/config profiles (`hl-mc` vs `gui-rb-voip-nofxs`) can also shift `rpt0/gate0` and `rx_dropped`. | **PLAUSIBLE** (needs live `0x036044` + `pbo` readback) | If Unit #2 reads `RPT_TIMER != 5` or `RPT_TIMEOUT=1`, or differs from Unit #1, `LLID0 W2` explains the 2.08× `REPORT` rate. If `0x036044` matches across Unit #1/#2/`odi-oss`, look to PBO queue load or OLT grant-type behavior. |
| **3** | **`SDS_REG2` `0x3000` mask collision bug clearing `SP_FRC_IPG` (`BIT(12)`)** | **Verified code defect:** `rtl9603d_epon_sds_post[]` (`rtl9603d_pon.c:1248`) sets `SDS_REG2[13:12]=0b01` (`SP_FRC_IPG=1`), matching `odi-oss` `0x51e0`. `rtl9603d_epon_fec_set()` (`rtl9603d_pon.c:900-911`) clears *both* bits (`0b00`) via `RTL9603D_SDS_REG2_FEC_MASK = GENMASK(13, 12)` when `us` transitions `1 -> 0`. | **VERIFIED BUG** (conditional trigger) | Read `0x808` in `serdes` debugfs on Unit #2. If `BIT(12) == 0`, `SP_FRC_IPG` was clobbered. (Even if `1` today, the mask should be verified against `rtk_reg_t` before a future fix.) |
| **4** | **`WSDS_DIG_18` (`0x00009000` vs `0x00009880`: `TX_DIS_OPTIC_OE` + `CFG_FRC_TX_DISABLE_OPTIC`)** | Verified `XOR = 0x00000880` (`BIT(11)` + `BIT(7)`) from `sds_enable_laser()` (`rtl9603d_pon.c:237-244`). Because `2'b10` drives the pad LOW (unasserted) and `GN25L95` hard `TX_DISABLE` uses `gpio0-2`, this is unlikely to explain Unit #2 deregistering while Unit #1 stays at `dereg=0` (same code path). | **UNLIKELY** (unless pad muxing interacts on `rtl9603cvd`) | Confirm `WSDS_DIG_18` matches on Unit #1 and Unit #2; `0x9880` on both rules it out as the Unit #1 vs #2 differentiator. |
| **5** | **Per-unit optical / BOSA / fiber / `rtkbosa_k.bin` calibration or link-margin issue (NOT `gn25l95.c`)** | `gn25l95.c` writes nothing at probe ([gn25l95.c](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/gn25l95.c#L8)) and drives only `tx-disable` GPIO (`gn25l95.c:936-942`). Unit #2 exhibits `rx_length_errors=78` (`pon0`) alongside `115 dereg / 88 lost`, consistent with physical/burst/framing errors or connector return loss; Unit #1 has `0 dereg / 0 lost` (`0 PADO` is likely separate L2/VLAN/PPPoE state). | **PLAUSIBLE** (for Unit #1 vs #2 divergence) | Read `fec_corr`, `fec_uncorr`, `crc8`, `rx_state`, `cdr_resets`, `hwmon0` (`tx/rx power`, `bias`, `temp`), and swap patch cord / unit roles on the same fiber drop. |
| **6** | **Driver `epon_work` / `cdr_reset` / `oamd` polling side effects** | `rtl9603d_epon_hw_register()` and `rtl9603d_epon_fec_set()` pulse `RX_RST_HOLD` / `RX_RSTB` (`rtl9603d_pon.c:849-858,915-935`); `rtl9603d_cdr_reset()` drops `SDS_REG0.EN_RX` for 10-12 ms when `detect && !sync` for 2 s (`rtl9603d_pon.c:813-831,1089-1113`). `epon_work` polls `EPON_INTR` every `200 ms` unregistered / `1000 ms` registered (`rtl9603d_pon.c:57-58,1124,1187-1189`). | **SECONDARY / SYMPTOM** | Check `cdr_resets` and `oam_rx_drop`/`oam_tx_drop` in `epon_status` and confirm `oamd` preserves 1:1 `period_ms` + `sent_in_period` pacing ([OAMD-STABILITY-AUDIT.md](../OAMD-STABILITY-AUDIT.md)). |

**Explicitly ruled out:**
- **The 13 matched EPON MAC registers (`0x036000..0x03614c`):** identical to working `odi-oss`.
- **MAC address collision:** ruled out by 5 ONTs working in bridge mode.
- **`gn25l95.c` corrupting SerDes/MAC state:** driver only touches I2C (`0x50`/`0x51`) and `tx-disable` GPIO.

---

## 6. Safe Read-Only Verification Commands (Unit #1 & Unit #2)

> **DO NOT** run writes to `laser`, `tx_dis`, `epon_init`, `epon_cdr_reset`, `epon_mac`, `epon_reg_req`, or `oam_tx_cfg` during capture. All commands below are **100% read-only**. Run on both Unit #1 and Unit #2 (save outputs to compare side-by-side).

```sh
# 1. Full EPON MAC register bank 0x036000..0x0361b4 (includes LLID0 W2 @ 0x036044)
cat /sys/kernel/debug/rtl9603d-pon/epon

# 2. SerDes register bank (includes 0x090 WSDS_DIG_18, 0x0a4 WSDS_DIG_1D,
#    0x800 SDS_REG0, 0x808 SDS_REG2, 0x81c SDS_REG7, 0xa3c SDS_EXT_REG15,
#    0xa74 SDS_EXT_REG29)
cat /sys/kernel/debug/rtl9603d-pon/serdes

# 3. Link state, LLID0, counters (rpt0/gate0/fec_corr/fec_uncorr/crc8/dereg),
#    OAM MIB, PBO state, GPIO regs, and cdr_resets
cat /sys/kernel/debug/rtl9603d-pon/epon_status

# 4. Existing one-shot read-only health wrapper (network, hwmon0 DDM, epon_status,
#    oamd -s, oam_dump, recent dmesg)
gr6011-pon-check

# 5. Snapshot rpt0/gate0 delta and pon0 error counters over 10 seconds
grep -E "cnt_032e80|cnt_032ea8|oam_rx=|cdr_resets" /sys/kernel/debug/rtl9603d-pon/epon_status
for f in rx_packets rx_errors rx_length_errors rx_crc_errors rx_frame_errors rx_dropped tx_packets tx_errors tx_dropped; do
	[ -r "/sys/class/net/pon0/statistics/$f" ] && echo "pon0.$f=$(cat /sys/class/net/pon0/statistics/$f)"
done
sleep 10
grep -E "cnt_032e80|cnt_032ea8|oam_rx=|cdr_resets" /sys/kernel/debug/rtl9603d-pon/epon_status
for f in rx_packets rx_errors rx_length_errors rx_crc_errors rx_frame_errors rx_dropped tx_packets tx_errors tx_dropped; do
	[ -r "/sys/class/net/pon0/statistics/$f" ] && echo "pon0.$f=$(cat /sys/class/net/pon0/statistics/$f)"
done

# 6. Read-only OAM frames & oamd status (verify 1:1 reply pacing, no dereg loop)
cat /sys/kernel/debug/rtl9603d-pon/oam_dump
/usr/sbin/oamd -s

# 7. Read-only optical DDM & SFF-8472 A2h diagnostics (temp, Vcc, bias, Tx/Rx power)
for f in name temp1_input in0_input curr1_input power1_input power2_input; do
	[ -r "/sys/class/hwmon/hwmon0/$f" ] && echo "hwmon0.$f=$(cat /sys/class/hwmon/hwmon0/$f)"
done
```

### Priority Comparisons After Capture

1. **`epon` offset `0x036044` (`LLID0 W2`):** decode `(w2 >> 16) & 0x3f` (`RPT_TIMER`) and `(w2 >> 22) & 1` (`RPT_TIMEOUT`) on Unit #1 and Unit #2 vs `odi-oss` (`RPT_TIMER=5`, `RPT_TIMEOUT=0`).
2. **`serdes` offsets `0x090`, `0x0a4`, `0x800`, `0x808`:** diff Unit #1 vs Unit #2 vs `odi-oss` (`0x00009000`, `0x0001c000`, `0x00001403`, `0x000051e0`). Specifically check `0x0a4 BIT(14)`, `0x800 bits [12,10,0]`, and `0x808 bits [14,13:12,8:5]`.
3. **`epon_status` `pbo_*` + `cnt_032e80`:** check whether `fec_corr`, `fec_uncorr`, `crc8`, or `cdr_resets` advance alongside `pon0.rx_length_errors` and `dereg` on Unit #2.
4. **Unit #1 `0 PADO` separation:** confirm `epon_status` shows `oam_up 1`, `llid 0 valid 1`, `flows 1`, and `pbo_sidvalid0` bits `0..7` open (if all are clean, `0 PADO` is downstream of EPON registration — e.g., VLAN/PPPoE/bridge framing, not SerDes lock).
5. **Follow-up (only if live readback confirms):**
   - Expose `w2` (`RPT_TIMER`, `RPT_TIMEOUT`) in `rtl9603d_epon_fmt_llids()` for ongoing `epon_status` telemetry.
   - Verify `SDS_REG2[13:12]` field definitions against stock `rtk_reg_t` before fixing the `rtl9603d_epon_fec_set()` `0x3000` mask collision with `SP_FRC_IPG`.
