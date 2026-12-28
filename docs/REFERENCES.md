# Public Engineering References & Verified RTL9607C Register Decode

Permanent catalog of public engineering references and verified Realtek register definitions used in the DIGISOL DG-GR6011 OpenWrt port (`rtl9603d` / `RTL9603CVD` family). Register fields below were verified directly against `jameywine/realtek-registers` (`8da7fc70581e0d0be1adb1dde863e67c0b48692d`): `reglist-rtl9607c.csv`, `regfieldlist-rtl9607c.csv`, and generated `docs/RTL9607C/register/<REG>/index.md`.

---

## 1. Realtek Register Maps & SDK Documentation

| Reference | Purpose |
|---|---|
| https://github.com/jameywine/realtek-registers | RTL9607C register/field CSV maps (`reglist-rtl9607c.csv`, `regfieldlist-rtl9607c.csv`) and generator scripts (pinned `8da7fc70581e0d0be1adb1dde863e67c0b48692d`). |
| https://jameywine.github.io/realtek-registers/ | Browsable web rendering of the generated Realtek RTL9607C register documentation. |
| https://github.com/jameywine/realtek-doc (`datasheets/_NIC_Roadmap.pdf`, `datasheets/_SOC_Roadmap.pdf`) | Realtek NIC and SoC roadmap datasheets covering chip-family lineage and positioning. |
| https://github.com/jameywine/realtek-user-sources | Realtek userspace SDK sources and reference utilities (pinned `58c6daaeb296ae8d0e3e1f5531936a36247a7267`). |
| https://github.com/jameywine/GPL-for-GP3000 | GP3000 GPL source release containing Realtek switch and xPON driver references (pinned `5090fbcb6ba743dd7b1314811ef557bad0460147`). |
| https://github.com/jameywine/bismarck-preloader | Realtek SoC preloader and early boot reference source. |
| https://github.com/jameywine/ca-network-drivers | Cortina / Realtek network driver reference sources for comparison. |

## 2. xPON, RTL960x & ODI References

| Reference | Purpose |
|---|---|
| https://github.com/AndreZiviani/odi-oss | Open-source `rtl9602c` EPON/GPON driver and `oamd` reference used as the live A/B control (`HSGQ-XPON-Stick`, pinned `728c68d9be1c767a4d2a487f140ca56b98f3baa9`). |
| https://github.com/Anime4000/RTL960x | Community RTL960x SFP/ONT firmware, tooling, and hardware notes. |
| https://github.com/fawazahmed0/Generic-GEPON-Modem/discussions/2 | Community discussion documenting generic Realtek GEPON modem internals and register behavior. |
| https://github.com/dtechterminal/g2425g-openwrt/blob/main/notes/research/gpon.md | OpenWrt xPON/GPON research notes and bring-up observations. |

## 3. Semtech GN25L95 Laser / DDM Transceiver

| Reference | Purpose |
|---|---|
| https://datasheet4u.com/datasheets/SEMTECH/GN25L95/837145 | Datasheet4U index page for the Semtech GN25L95 transceiver IC. |
| https://datasheet4u.com/download/837145/GN25L95.html | Datasheet4U download page for the GN25L95 datasheet. |
| https://datasheet4u.com/pdf/837145/GN25L95.pdf | Datasheet4U PDF mirror for the GN25L95 datasheet. |
| https://openxpon.confiabits.com/chip/GN25L95/chip-gn25l95.pdf | OpenXPON mirror of the Semtech GN25L95 chip datasheet. |
| https://www.semtech.com/products/signal-integrity/laser-drivers-transceivers/gn25l95 | Official Semtech GN25L95 product page and summary specs. |
| https://www.mouser.com/PCN/Semtech_Corporation_PCN_000454_GN25L95C_A02_061017.pdf | Semtech PCN 000454 (`GN25L95C`, rev `A02`, 2017-06-10) documenting revision/process change details. |

## 4. Related Pinned Repos & Local Docs

- Additional pinned upstream repositories (`openwrt/openwrt`, `saquili/open-dfp-34x-2c`, `cssbruno/uf-wifi-openwrt`, `ricklou2/RTL8198D-Control-Guide`) are tracked in [CHANGELOG-AND-NEXT-STEPS.md](CHANGELOG-AND-NEXT-STEPS.md#4-upstream-reference-repositories-pinned-commits).
- Local stock DG-GR6011 shell/flash guide archive: [references/gist-ankurpandeyvns-gr6011.md](references/gist-ankurpandeyvns-gr6011.md).
- Related EPON/SerDes analyses and runbooks: [analysis/15-epon-serdes-rpt-diff.md](analysis/15-epon-serdes-rpt-diff.md), [analysis/16-2026-12-28-ab-test-and-ctc-0061.md](analysis/16-2026-12-28-ab-test-and-ctc-0061.md), [GR6011-VS-ODIOSS-DEEP-DIFF.md](GR6011-VS-ODIOSS-DEEP-DIFF.md), and [GR6011-NEXT-LIVE-TEST.md](GR6011-NEXT-LIVE-TEST.md).

---

## 5. Verified RTL9607C Register Decode (6 Key EPON / SerDes Registers)

Offsets are relative to switch syscon base `0x1b000000`. All rows below match `reglist-rtl9607c.csv` and `regfieldlist-rtl9607c.csv` exactly (field column order: `feature,reg,field,lsb,len`); descriptions are copied from the corresponding generated `docs/RTL9607C/register/<REG>/index.md` files (marked `—` where upstream leaves the description blank).

### Summary

| Offset | Feature | Register | Fields | Investigation Role |
|---|---|---|---|---|
| `0x036004` | `EPON_CONFIGURATION` | `EPON_ASIC_TIMING_ADJUST1` | 4 | EPON IPG, `REPORT`, `REGISTER`, and queue-info timing offsets. |
| `0x036014` | `EPON_CONFIGURATION` | `EPON_DEBUG1` | 9 | EPON debug/handling flags (incl. `DIS_RANDOM_DELAY_EN` `[13]`). |
| `0x036020` | `EPON_CONFIGURATION` | `EPON_INTR` | 19 | Active-low IMS / `1=IMR` interrupt register (`MPCP_TIMEOUT_IMS` `[0]`). |
| `0x036104` | `EPON_CONFIGURATION` | `EPON_GATE_ANA_CNT` | 3 | Gate analysis debug counters (`NOT_FORCE_RPT[31:16]`: `0` GOOD vs `1` BAD). |
| `0x036168` | `EPON_CONFIGURATION` | `EPON_GRANT_INDACS_DATA2` | 2 | Grant indirect-access data 2 (`GN_INDACS_DATA2[6:0]`; ruled out). |
| `0x040808` | `PHY_SERDES` | `SDS_REG2` | 9 | SerDes force controls (`SP_FRC_IPG[13:12]`, `SP_SDS_FRC_AN[9:8]`; `BIT(8)` ruled out). |

### Exact Field Layouts

#### `0x036004` — `EPON_ASIC_TIMING_ADJUST1` (`EPON_CONFIGURATION`)

| Bit(s) | Field | Upstream Description |
|---|---|---|
| `31:24` | `CFG_EP_IPG` | — |
| `23:16` | `RPT_TMG` | control timing to get Queue information; `8'd0`: report pkt end at grant end; `8'd1`: ahead 1T (`1T = 8ns`); `8'd2`: ahead 2T; `8'd3`: ahead 3T; ... |
| `15:8` | `REG_TMG` | control timing to get send regsiter pkt; `8'd0`: report pkt begin after random delay; `8'd1`: ahead 1T; `8'd2`: ahead 2T; `8'd3`: ahead 3T; ... |
| `7:0` | `QU_TMG` | control timing to get Queue information; `8'd0`: at begening of the grant; `8'd1`: ahead 1T; `8'd2`: ahead 2T; `8'd3`: ahead 3T; ... |

#### `0x036014` — `EPON_DEBUG1` (`EPON_CONFIGURATION`)

| Bit(s) | Field | Upstream Description |
|---|---|---|
| `31:17` | `RESERVED` | — |
| `16` | `MODE0_7FFF_HANDLE` | Set to 1 by SDK for "TK OLT issue" |
| `15` | `CHURN_MODE` | Churning Key Mode (`0`: Normal) |
| `14` | `IGNORE_MPCP_CRC` | — |
| `13` | `DIS_RANDOM_DELAY_EN` | enable random delay |
| `12` | `MODE0_INVALID_HDL` | Mode 0 but LLID not match local LLID table handle (`0`: drop, `1`: trap to CPU) |
| `11` | `MODE1_INVALID_HDL` | Mode 1 but LLID not match local LLID table handle (`0`: drop, `1`: trap to CPU) |
| `10` | `RESERVED` | — |
| `9:0` | `DBG_SEL` | selection for debug signals |

#### `0x036020` — `EPON_INTR` (`EPON_CONFIGURATION`)

> **Polarity note:** Per [rtl9603d-pon-regs.h](../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h#L117), `EPON_INTR` uses active-low `IMS` status bits and `1=IMR` mask bits.

| Bit(s) | Field | Upstream Description |
|---|---|---|
| `31:25` | `RESERVED` | — |
| `24` | `EPON_ROUGE_ONT_TOO_LONG_IMS` | — |
| `23` | `EPON_ROUGE_ONT_TOO_LONG_IMR` | — |
| `22` | `EPON_ROUGE_ONT_MISMATCH_IMS` | — |
| `21` | `EPON_ROUGE_ONT_MISMATCH_IMR` | — |
| `20` | `EPON_1PPS_IMR` | — |
| `19` | `EPON_1PPS_IMS` | — |
| `18` | `RCOV_RXFEC_IMR` | — |
| `17` | `RCOV_RXFEC_IMS` | — |
| `16:9` | `MPCP_TIMEOUT_LLIDIDX` | llid mpcp timeout mask |
| `8` | `REG_RESULT` | — |
| `7` | `LOS_IMR` | interrupt mask for LOS |
| `6` | `REG_COMPLETE_IMR` | IMR register LLID tx |
| `5` | `TIME_DRIFT_IMR` | IMR time drift |
| `4` | `MPCP_TIMEOUT_IMR` | IMR mpcp timeout |
| `3` | `LOS_IMS` | interrupt status for LOS |
| `2` | `REG_COMPLETE_IMS` | interrupt staus for register LLID tx (write 1 clear) |
| `1` | `TIME_DRIFT_IMS` | interrupt staus for time drift (write 1 clear) |
| `0` | `MPCP_TIMEOUT_IMS` | interrupt staus for mpcp timeout (write 1 clear) |

**Observed decode (`0x0142030e`):** `MPCP_TIMEOUT_IMS` (`[0]`) = `0` (**asserted**, active-low), `TIME_DRIFT_IMS` (`[1]`) = `1`, `REG_COMPLETE_IMS` (`[2]`) = `1`, `LOS_IMS` (`[3]`) = `1`, `MPCP_TIMEOUT_IMR` (`[4]`) = `0`, `REG_RESULT` (`[8]`) = `1`, `MPCP_TIMEOUT_LLIDIDX` (`[16:9]`) = `0x01` (LLID 0), `RCOV_RXFEC_IMS` (`[17]`) = `1`, `EPON_ROUGE_ONT_MISMATCH_IMS` (`[22]`) = `1`, `EPON_ROUGE_ONT_TOO_LONG_IMS` (`[24]`) = `1`.

#### `0x036104` — `EPON_GATE_ANA_CNT` (`EPON_CONFIGURATION`)

> Upstream description: `EPON Gate Analog Counter? Contains debug counters.` Live A/B note: `NOT_FORCE_RPT` = `0` (GOOD) vs `1` (BAD).

| Bit(s) | Field | Upstream Description |
|---|---|---|
| `31:16` | `NOT_FORCE_RPT` | Gate No Force Report counter |
| `15:8` | `HIDDEN_GNT_CNT` | hidden gate counter |
| `7:0` | `BTB_GNT_CNT` | back to back gate counter |

#### `0x036168` — `EPON_GRANT_INDACS_DATA2` (`EPON_CONFIGURATION`)

| Bit(s) | Field | Upstream Description |
|---|---|---|
| `31:7` | `RESERVED` | — |
| `6:0` | `GN_INDACS_DATA2` | — |

#### `0x040808` — `SDS_REG2` (`PHY_SERDES`)

> Note: `HIGH_SG_SERDES` also defines identically laid-out `HSG0_SDS_REG2` (`0x41808`) and `HSG1_SDS_REG2` (`0x42808`). On `rtl9603d`, `rtl9603d_pon.c` exposes `sds_reg2` debugfs (`0600`, scoped strictly to `BIT(8)`, added in `1866cae`); `SDS_REG2[8]` (`SP_SDS_FRC_AN`) was ruled out in A/B testing.

| Bit(s) | Field | Upstream Description |
|---|---|---|
| `31:16` | `RESERVED` | — |
| `15:14` | `SP_FRC_PREAMBLE` | force insert preamble for solving the lose preamble issue (`[0]=0`: auto, `[0]=1`: force value `[1]`) |
| `13:12` | `SP_FRC_IPG` | force insert IPG for solving the lose preamble issue (`[0]=0`: auto, `[0]=1`: force value `[1]`) |
| `11:10` | `SP_FRC_CGGOOD` | force code-group good (`[0]=0`: auto, `[0]=1`: force value `[1]`) |
| `9:8` | `SP_SDS_FRC_AN` | serdes force N-way enable/disable (`[0]=0`: auto, `[0]=1`: force value `[1]`) |
| `7` | `SP_CFG_INS_IPG_MDY` | — |
| `6` | `SP_CFG_RDS_CMA_DET` | — |
| `5:4` | `SP_CFG_SEL_TMR_LIM` | — |
| `3:0` | `SP_SDS_RESTART_AN` | serdes restart N-way for 4-port (`0`: normal, `1`: restart N-way) |
