# Media Converter ASIC L2 Bypass Audit (`RTL9603CVD` / `DIGISOL DG-GR6011`)

Technical audit of hardware-offloaded Layer 2 VLAN bridging (`lan1` switch port `3` <-> `pon0` switch port `4`) versus the software bridge fallback for the **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, chip ID `0x96032000`, `hl-mc` / `gr6011-media-converter.config`).

> **Bottom line (UPDATED — Q2 Outcome A PASS):** Hardware-offloaded Layer 2 VLAN bridging (`vlan_filtering=1`, Section 4(a)) is **live-verified (`Q2` Outcome A: PASS)** on `hl-mc` (`master@6a08e5a`, CI `52006370884`). Direct `port 3 <-> port 4` frames inherit `PBO_US` `SID 0` / queue `0` cleanly and bypass CPU port `5` (`eth0`): `110.2 Mbps` 4-stream HTTPS moved `+77,160` `pon0` RX / `+76,919` `lan1` TX and `+39,341` `lan1` RX / `+39,380` `pon0` TX while `eth0` saw only `+127` / `+85` packets (`0` softirq ticks, `~0.10%` CPU), with `5.065/5.507/6.057 ms` ping (`0%` loss), simultaneous VLAN `202` PPPoE + VLAN `1831` VoIP DHCP lease, `oam_rx=oam_tx=301`, `oam_lost=0`, `dereg=0`, and `fec_corr=fec_uncorr=crc8=0`. The **software bridge** (Section 4(b)) remains documented as the proven fallback.

---

## 1. Audit Scope & Citation Convention

Baseline static audit branch: `docs/mc-asic-l2-bypass` (branched from `master@36e4643`).
Live-silicon verification baseline: `hl-mc` (`master@6a08e5a`, CI `52006370884`).

Audited files in this worktree:
- `openwrt-port/phase1.patch` (1,089 lines — **diff only** against upstream OpenWrt commit `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`, per `scripts/build-local.sh`)
- `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c` (2,776 lines)
- `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d-pon-regs.h` (335 lines)
- `docs/BRIDGE-MODE.md` (240 lines)
- Supporting context: `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts`, `openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011`, `openwrt-port/target/linux/realtek/base-files/etc/init.d/gr6011-tune`, `openwrt-port/target/linux/realtek/base-files/usr/sbin/gr6011-setup`, `openwrt-port/config/gr6011-media-converter.config`, `docs/BSNL-EPON-PPPOE.md`, `docs/analysis/04-live-silicon-facts.md`, `docs/analysis/07-v24-epon-oamd-design.md`, and `docs/analysis/stock-kernel-exported-symbols.txt`.

> **Limitation:** Unpatched upstream bodies of `rtl960x_dsa.c`, `rtl960x_vlan.c`, `rtl960x_l2.c`, `rtl960x_gmac.c`, `rtl960x_hw.h`, and `tag_rtl8_4ap.c` are **not** stored in this repository — only the modified hunks in `openwrt-port/phase1.patch`. Citations for `phase1.patch` list **both** the exact `phase1.patch` line number and the target file hunk offset (`@@ -old +new @@`). Behavior residing outside those hunks is explicitly marked as *not visible in worktree / verify in upstream source or on live hardware*.

### Switch Port Map (`rtl9607_digisol_dg-gr6011.dts`)
| Switch Port | DTS Node | Role | Link |
|---|---|---|---|
| `0..2` | *(unused)* | Unused internal GPHYs | — |
| `3` | `SWITCH_PORT(3, 1, internal)` (`dts:295`) | `lan1` (RJ45 GbE, PHYAD 3) | Internal, 1G FD |
| `4` | `port@4` (`dts:297-306`) | `pon0` (EPON/PON MAC) | Internal fixed-link 1000FD |
| `5` | `port@5` (`dts:284-293`) | CPU port (`&gmac0` / `eth0`) | Internal fixed-link 1000FD |

---

## 2. Executive Summary

| # | Question | Verdict | Key Caveat / Blocker |
|---|---|---|---|
| **Q1** | Tagged ISP VLANs (`lan1:t`, `pon0:t`, no CPU port 5) switch purely in silicon with `vlan_filtering=1`? | **YES (live-verified on `master@6a08e5a`)** | `RTL9603CVD` VLAN/L2/isolation/MSTI layouts switch purely in silicon with `local '0'`: `pon0` RX `+77,160` / `lan1` TX `+76,919` and `lan1` RX `+39,341` / `pon0` TX `+39,380` vs `eth0` only `+127`/`+85` (`0` softirq ticks, `~0.10%` CPU), with simultaneous VLAN `202` PPPoE + VLAN `1831` VoIP DHCP lease. |
| **Q2** | Bypassing `RTL8_4AP_PSEL` (`BIT(4)`): do `port 3 -> port 4` frames hit `PBO_US` `SID 0` / queue 0, or need a classification rule? | **Outcome A — PASS (live-verified, CI `52006370884`)** | Confirmed live on `hl-mc` (`master@6a08e5a`): unmatched `port 3 -> port 4` frames inherit reset-default `SID 0` / queue `0` cleanly without switch `CF` rules (`110.2 Mbps` 4-stream HTTPS, `5.065/5.507/6.057 ms` ping `0%` loss, `fec_corr=fec_uncorr=crc8=0`). |
| **Q3** | Does `OAM` trap (`RMA_CTRL02=0x1f`, `OAM_P_EN` bit 4) still deliver `01:80:c2:00:00:02` / `0x8809` to `oamd` with `vlan_filtering=1`? | **YES (live-verified on `master@6a08e5a`)** | `RMA_CTRL02=0x1f` (`PORTISO_LEAKY`, `VLAN_LEAKY`, `KEEP_FORMAT`, `DISCARD_STORM`, `OP=TRAP`) and direct `eth0` `oam_tx` verified live under `vlan_filtering=1`: `oam_rx=oam_tx=301`, `oam_lost=0`, `dereg=0`. |
| **Q4** | Does untagged `lan1` mgmt (PVID 1 on `lan1` + CPU port 5 only, not `pon0`) guarantee zero PON-to-SSH leakage without `firewall4`? | **NO absolute guarantee** | Strong baseline isolation for normal single-tagged ISP traffic, **but** lacks `firewall4` defense-in-depth. Must verify `VLAN_PB_VID(4)`/`VLAN_INGRESS`, `BIT(5)` absent on ISP VLANs, global `RMA_CTRL02` exposure, `dropbear` socket binding, and QinQ/IPv6 handling. |
| **Q5** | `1508` B RFC 4638 baby-jumbo MTU (`ACCEPT_MAX_LEN(3/4/5)`) & 802.1p PCP transparency status? | **MTU: Ready (verify live) / PCP: Unremarked in ASIC, NOT auto-preserved in SW** | `ACCEPT_MAX_LEN` base `0x1100c` (`port 3=0x11018`, `4=0x1101c`, `5=0x11020`) scales to `1534` B for `1508` B MTU; must set MTU `1508` on **both** `lan1` and `pon0`. ASIC sets no 1p remarking (verify `VLAN_EGR_TAG` live); SW bridge requires explicit `0:0..7:7` QoS mappings. |

---

## 3. Detailed Audit Findings

### Q1. Pure-Silicon Switching for Tagged ISP VLANs (`vlan_filtering=1`, No CPU Port 5)

**Answer: Conditional YES** — the `RTL9603CVD` 6-port switch data structures and table accessors are wired up in `openwrt-port/phase1.patch`:

1. **`rtl9603d_switch_info` register & table layout** (`openwrt-port/phase1.patch:105-132`, `rtl960x_dsa.c` hunk `@@ -204,27 +205,79 @@`):
   - `.num_ports = 6`, `.default_cpu_port = 5` (`phase1.patch:106-107`)
   - `.piso_packed = true`, `.piso_mask = GENMASK(11, 0)` (`phase1.patch:113-114`), driving packed 2-ports-per-word port isolation at `0x27000 + (port / 2) * 4`, shift `(port % 2) * 12` (`rtl960x_port_set_isolation` / `add` / `remove`, `phase1.patch:186-229`, hunks `@@ -233,27 +286,47 @@` and `@@ -261,6 +334,14 @@`)
   - `.msti_ctrl_base = 0x1713c` (`phase1.patch:115`), programmed per port in `rtl960x_port_stp_state_set()` (`phase1.patch:233-239`, hunk `@@ -868,7 +949,8 @@`)
   - Compact 6-port VLAN table bitmasks (`phase1.patch:118-123`): `vlan_mbr_msk = GENMASK(5, 0)`, `vlan_untag_msk = GENMASK(11, 6)`, `vlan_fid_msk = GENMASK(13, 12)`, `vlan_svlan_chk_msk = BIT(14)`, `vlan_ivl_msk = BIT(15)`, `vlan_ext_maskidx_msk = GENMASK(20, 16)`
   - `.l2_compact_spa = true` (`phase1.patch:124`) — selects the 3-bit SPA layout `GENMASK(4, 2)` and shifted `AGE`/`SA_BLOCK`/`DA_BLOCK`/`ARP_USAGE`/`EXT_SPA`/`VALID` fields in `rtl960x_l2.c` (`phase1.patch:414-421`, hunk `@@ -52,6 +52,15 @@`; decode `phase1.patch:444-451`, encode `phase1.patch:486-495`)
   - `ds->max_num_bridges = priv->info->num_ports` (`phase1.patch:245`, hunk `@@ -987,7 +1069,7 @@`) and `ds->assisted_learning_on_cpu_port = true` (`phase1.patch:247`)
   - `rtl960x_dsa_phylink_get_caps()` advertises `PHY_INTERFACE_MODE_INTERNAL` + `MAC_1000FD` for both `default_cpu_port` (`5`) and `pon_port` (`4`) (`phase1.patch:292-304`, hunk `@@ -1176,6 +1287,17 @@`)
2. **VLAN 4K table programming** (`openwrt-port/phase1.patch:587-728`, `rtl960x_vlan.c`):
   - `rtl960x_vlan_4k_read()` / `rtl960x_vlan_4k_write()` use `field_get()` / `field_prep()` against `priv->info->vlan_*` and call `otto_table_write(RTL9607C_TBL_VLAN, ...)` (`phase1.patch:588-638`, hunks `@@ -83,8 +83,10 @@` and `@@ -94,28 +96,28 @@`).
   - `rtl960x_vlan_4k_sync()` runs with `vlan.ivl = true` (`phase1.patch:639-645`, hunk `@@ -152,7 +154,7 @@`).
   - `rtl960x_vlan_set_transparent()` loops `p < priv->info->num_ports` (`phase1.patch:648-666`, hunks `@@ -197,7 +199,7 @@` and `@@ -213,7 +215,7 @@`).
   - `rtl960x_vlan_setup()` initializes `RTL960X_STANDALONE_VID` and clears `RTL960X_BRIDGE_VID_MIN .. RTL960X_NUM_VLANS - 1` (`phase1.patch:684-701`, hunks `@@ -282,7 +284,7 @@` and `@@ -301,7 +303,7 @@`).
   - `rtl960x_vlan_port_bridge_join()` writes bridge membership for joining ports (`phase1.patch:711-728`, hunks `@@ -548,7 +550,7 @@` and `@@ -582,7 +584,7 @@`).
   - Cross-reference: `docs/analysis/04-live-silicon-facts.md:116-118` confirms `VLAN_INGRESS` (`0x13004`), `VLAN_CTRL` (`0x13008`), `VLAN_PB_VID(p)` (`0x1300c + 4*(p/2)`), and `VLAN_EGR_TAG(p)` (`0x2a000 + 4*p`) match `RTL9607C` offsets on `RTL9603CVD`.
3. **RX offload mark** (`openwrt-port/phase1.patch:891-900`, `tag_rtl8_4ap.c` hunk `@@ -173,7 +188,10 @@`):
   - `dsa_default_offload_fwd_mark(skb)` is set for flood frames and LUT hits where `dst_pmask & RTL8_4AP_DST_CPU_MASK`, preventing Linux from double-forwarding hardware-switched traffic.

**Caveats / Gaps not visible in `phase1.patch`:**
- **CPU port `5` exclusion:** The bodies of `port_vlan_filtering`, `port_vlan_add`, `port_vlan_del`, and `rtl960x_vlan_4k_sync` lie outside the patch hunks in `phase1.patch`. Confirm in upstream OpenWrt or live `TBL_VLAN` / `eth0` counter inspection that setting `lan1:t`, `pon0:t` with `local '0'` leaves `BIT(5) == 0` in `TBL_VLAN[vid].member` (otherwise broadcasts/unknown-unicast still copy to CPU port `5`).
- **No active L2 FDB flush:** `.has_l2_flush = false` (`phase1.patch:117`) makes `rtl960x_l2_flush()` return `0` immediately (`phase1.patch:555-556`, `rtl960x_l2.c` hunk `@@ -300,6 +331,9 @@`). Stale hardware FDB entries persist across topology/VLAN changes until aging expires.
- **Note on `docs/BRIDGE-MODE.md:191`:** Existing docs assume `br-lan` stays non-VLAN-filtering when using separate `br-wan<VID>` bridges; enabling `vlan_filtering=1` requires switching to the single VLAN-aware `br-lan` topology in Section 4(a).

---

### Q2. Upstream `PBO_US` `SID 0` Bypass When `RTL8_4AP_PSEL` (`BIT(4)`) Is Skipped (VERIFIED — Outcome A PASS)

**Answer: Outcome A — PASS (live-verified on `hl-mc`, `master@6a08e5a`, CI `52006370884`).** Direct `port 3 -> port 4` frames inherit reset-default `PBO_US` `SID 0` / LLID0 data queue `0` cleanly in silicon without programming switch classification (`CF`) rules.

1. **Why CPU-originated TX works today (`tag_rtl8_4ap.c`):**
   - `openwrt-port/phase1.patch:839` defines `#define RTL8_4AP_PSEL BIT(4)`.
   - `openwrt-port/phase1.patch:853-867` (`tag_rtl8_4ap.c`, hunk `@@ -105,11 +110,18 @@` in `rtl8_4ap_write_tag()`):
     ```c
     /*
      * Set high forwarding port mask, KEEP, LEARN_DIS and DIRTX.
      * On RTL9603CVD PON port 4, also set PSEL so CPU-originated data frames
      * (e.g. VLAN/PPPoE on pon0) explicitly select PON_STREAM_ID = 0 (LLID0
      * data flow 0) instead of relying on unprogrammed classification rules.
      */
     tag16[2] = htons(FIELD_PREP(RTL8_4AP_TX_PORTMASK_HIGH, pmask_high) |
                      RTL8_4_LEARN_DIS | RTL8_4_KEEP | RTL8_4AP_DIRTX |
                      ((IS_ENABLED(CONFIG_PON_RTL9603D) && pmask == BIT(4)) ?
                       RTL8_4AP_PSEL : 0));
     /* Zero EXTSPA, PPPOE_ACT/IDX and PON_STREAM_ID (flow 0 on PON port) */
     tag16[3] = 0;
     ```
   - `rtl9603d_epon_tx_oam()` (`rtl9603d_pon.c:757-775`) likewise injects OAM TX through `eth0` with `PSEL=1` (`RTL9603D_CPUTAG_W2_OAM_DEFAULT` = `0x0f90`, `rtl9603d-pon-regs.h:323,330-333`) and `PON_STREAM_ID = 8` (`rtl9603d_epon_oam_flow(0)`, `rtl9603d-pon-regs.h:172-175`).
   - That comment explicitly flags that the OpenWrt driver does **not** program switch-side upstream classification rules.

2. **What `rtl9603d_pon.c` actually programs in `PBO_US`:**
   - `rtl9603d_pbo_us_sched_reset()` (`rtl9603d_pon.c:411-442`): disables T-CONTs `0..15`, clears `QMAP[0..15]`, writes `PBO_US_BW_THRES` (`0x01a0`) = `0x00050005`, sets `PBO_US_SCH_CTRL` (`0x01e4`) |= `GEN_PIR_DROP | WFQ_IFG`, sets all 128 queues to strict priority (`WFQ_TYPE=0`), `CIR=0`, `PIR=0x3ffff`, `weight=1`, and sets `PON_TRAP_CFG` (`0x0110ec`) priority `7`.
   - `rtl9603d_pbo_epon_sched_apply()` (`rtl9603d_pon.c:452-495`): enables T-CONT `0` (`0x05fc`), programs `PBO_US_SID2QID` (`0x010c`) so `SID 0..7 -> QID 0..7` (`rtl9603d_pon.c:484`), sets `QMAP[0] = 0xff` (`0x05e8`, `rtl9603d_pon.c:488`), and maps `SID 8` (OAM) & `SID 9` (MPCP) -> `QID 7` (`rtl9603d_pon.c:491-494`).
   - `rtl9603d_pbo_mode_apply()` (`rtl9603d_pon.c:1180-1184`): opens only OAM flow `8` initially.
   - `rtl9603d_epon_llid_flows()` (`rtl9603d_pon.c:497-511`): called from `rtl9603d_epon_work_fn()` on LLID0 registration (`rtl9603d_pon.c:1050-1056`) to set `PBO_US_SIDVALID` (`0x018c`) bits `0..7` (`pbo_sidvalid0 = 0x000001ff`, i.e., data flows `0..7` + OAM flow `8`).
   - **`SID 10..127`** remain `SIDVALID = 0` and unmapped in `SID2QID`.

3. **Crucial architectural distinction (`SID2QID` vs classification / default SID):**
   - `PBO_US_SID2QID` (`0x010c`) only translates an **already-assigned** `SID (0..127)` into a physical `QID (0..127)` *after* switch egress classification. It does **not** assign a `SID` to an untagged-internal frame arriving at `port 4` from `port 3`.
   - Zero switch classification (`CF` / ACL / `default_sid`) registers are defined or written anywhere in `rtl9603d-pon-regs.h`, `rtl9603d_pon.c`, or `openwrt-port/phase1.patch`.
   - By contrast, the stock Linux 4.4 SDK exports a full hardware classifier engine (`rtk_classify_cfgEntry_add`, `rtk_classify_unmatchAction_set`, `rtk_classify_cfSel_set`, etc. — `docs/analysis/stock-kernel-exported-symbols.txt:441-469`), which Realtek Luna uses to steer switch-forwarded upstream frames into `SID 0..7` (T-CONT `0` / LLID0).

4. **Silicon outcomes when bypassing CPU port `5`:**
   - **Outcome A (CONFIRMED PASS on live silicon — `hl-mc`, `master@6a08e5a`, CI `52006370884`):** Unmatched `port 3 -> port 4` frames inherit reset-default `SID = 0`, which is enabled in `PBO_US_SIDVALID` (`BIT(0) = 1`) and mapped in `PBO_US_SID2QID` to `QID 0` on T-CONT `0`. Live 4-stream HTTPS reached **`110.2 Mbps`** with `+77,160` `pon0` RX / `+76,919` `lan1` TX and `+39,341` `lan1` RX / `+39,380` `pon0` TX while `eth0` incremented only `+127` / `+85` (`0` softirq ticks, `~0.10%` CPU), `5.065/5.507/6.057 ms` ping (`0%` loss), simultaneous VLAN `202` PPPoE + VLAN `1831` VoIP DHCP lease, `oam_rx=oam_tx=301`, `oam_lost=0`, `dereg=0`, and `fec_corr=fec_uncorr=crc8=0`.
   - **Outcome B (did NOT occur on `RTL9603CVD` `0x96032000`; kept for reference on other silicon):** Hardware drops unmatched upstream frames, assigns a `SID >= 10` (blocked by `SIDVALID = 0`), or collides with `SID 8/9` (OAM/MPCP queue `7`). Symptom: `lan1` RX and switch forwarding increment while OLT receives zero frames (`PADO` timeout, `pbo_pool` US idle).

5. **Remediation if Outcome B occurs:**
   - Inspect `/sys/kernel/debug/rtl9603d-pon/epon_status` (`rtl9603d_pon.c:1932-1954`) for `pbo_sidvalid0`, `sid2qid_0`, `sid2qid_2`, `qmap0`, `tcont_en`, and `pbo_pool`, plus per-port switch MIB counters (`port 3` RX vs `port 4` TX) while pushing upstream tagged frames from Banana Pi R3.
   - Either add a minimal `RTL9603CVD` upstream classification / default-SID rule (register offsets **not** yet mapped in `rtl9603d-pon-regs.h`; derive from stock `dal_rtl9603cvd_classify_*` / `rtk_reg_t`) mapping `port 3 -> port 4` frames to `SID 0` (or PCP `0..7 -> SID 0..7`), **or** deploy the **fallback software bridge** (Section 4(b)), which guarantees `tag_rtl8_4ap.c` sets `PSEL=1`, `PON_STREAM_ID=0`.

---

### Q3. IEEE 802.3ah OAM Trap (`01:80:c2:00:00:02` / `0x8809`) With `vlan_filtering=1`

**Answer: YES** — by register design, `RMA_CTRL02 = 0x1f` bypasses both VLAN filtering and port isolation.

1. **Switch initialization** (`openwrt-port/phase1.patch:125-131` and `259-280`, `rtl960x_dsa.c` hunk `@@ -1000,11 +1082,40 @@`; reinforced in `rtl9603d_epon_hw_init()`, `rtl9603d_pon.c:1228-1232`):
   - `RMA_CTRL02` (`0x1c068`) = **`0x1f`** (`phase1.patch:262`)
   - `OAM_P_EN` (`0x171b4`) |= `BIT(4)` (`phase1.patch:265`, `rtl9603d_pon.c:1228-1230`)
   - `OAM_P_CTRL_0` parser (`0x171ac`) bits for port `4` cleared to `0` (`FWD`) (`phase1.patch:268-269`)
   - `OAM_P_CTRL_1` mux (`0x171b0`) bit for port `4` cleared to `0` (`phase1.patch:272-273`)
   - `OAM_CTRL_0` (`0x1c254`) bits `2:0` priority = `7` (`phase1.patch:276-277`, `rtl9603d_pon.c:1231-1232`)

2. **`RMA_CTRL02 = 0x1f` (`0b0001_1111`) bitfield decode** (`rtl9603d-pon-regs.h:81-90`):
   - `BIT(0)` = `RTL9603D_RMA_PORTISO_LEAKY` = `1` (bypasses port isolation)
   - `BIT(1)` = `RTL9603D_RMA_VLAN_LEAKY` = `1` (bypasses `vlan_filtering=1` membership checks)
   - `BIT(2)` = `RTL9603D_RMA_KEEP_FORMAT` = `1` (keeps original frame format/tag)
   - `BIT(3)` = `RTL9603D_RMA_DISCARD_STORM` = `1` (exempt from storm-control drop)
   - `GENMASK(5, 4)` = `1` = `RTL9603D_RMA_OP_TRAP` (traps to CPU port `5`)

3. **RX delivery to `oamd`:**
   - Trapped frames arrive on CPU port `5` with `tag_rtl8_4ap` metadata (`port = 4`, `stream_id`).
   - `rtl8_4ap_read_tag()` extracts `out_port` and `out_sid` (`phase1.patch:882-885`, hunk `@@ -161,6 +173,9 @@`) and suppresses `"Unknown reason code"` warnings for `port == 4` (`phase1.patch:895-897`).
   - `rtl8_4ap_tag_rcv()` strips the 8-byte tag (`phase1.patch:918`) and calls `rtl960x_pon_rx_dispatch(skb, port, stream_id, reason)` (`phase1.patch:922-923`, hunk `@@ -195,6 +216,12 @@`).
   - `rtl9603d_epon_rx_cb()` (`rtl9603d_pon.c:658-691`) matches `src_port == RTL9603D_PORT_PON`, `epon_mode`, `etype == 0x8809U`, and subtype `0x03U`, queues the frame to `/dev/pon0epon`, and returns `true` so `tag_rtl8_4ap.c` frees the `skb` cleanly without touching `br-lan`.

4. **TX delivery from `oamd`:**
   - `rtl9603d_epon_tx_oam()` (`rtl9603d_pon.c:723-797`) sends directly through `conduit` (`eth0`) with an explicit 8-byte CPU tag (`TX_PORTMASK_LOW = BIT(4)`, `tag2 = 0x0f90`, `PON_STREAM_ID = 8`), completely bypassing `br-lan` and `vlan_filtering=1`.

5. **Live verification (`hl-mc`, `master@6a08e5a`, CI `52006370884`):** Confirmed healthy with `vlan_filtering=1` active: `oam_rx=oam_tx=301`, `oam_lost=0`, `dereg=0` (`oamd -s` stayed `operational` / `oam_complete 1` after reverting the `disc.c` keepalive change in `6a08e5a`).

---

### Q4. PON-to-SSH Isolation Without `firewall4` (PVID `1` on `lan1` + CPU Only)

**Answer: NO absolute guarantee — strong L2 isolation for normal single-tagged ISP traffic, but edge cases remain without `firewall4`.**

**What IS strongly protected:**
- When `TBL_VLAN[1].member` contains only `{port 3, port 5}` (`BIT(4) == 0`) and ISP VLANs (e.g. `202`, `1831`) contain only `{port 3, port 4}` (`BIT(5) == 0`), normal single-tagged ISP unicast, broadcast, multicast, and unknown-unicast frames stay strictly inside `{port 3, port 4}` and never reach CPU port `5`.
- `openwrt-port/config/gr6011-media-converter.config:26-49` omits `firewall4`, `nftables`, `dnsmasq`, `odhcp6c`, `odhcpd-ipv6only`, `uhttpd`, `rpcd`, and `ppp*`.
- `openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011:314-332` binds Dropbear to `Interface='lan'`, deletes `network.lan.ip6assign`, and writes `net.ipv4.ip_forward = 0`, `net.ipv6.conf.all.forwarding = 0`, `net.ipv6.conf.default.forwarding = 0`.

**Remaining leakage / exposure edge cases to check and harden:**
1. **Untagged frames on `pon0` & hardware `VLAN_PB_VID(4)`:** `phase1.patch` does not show `VLAN_PB_VID` (`0x1300c + 4*(p/2)`) or `VLAN_INGRESS` (`0x13004`) programming. If `port 4` retains silicon-default PVID `1` without strict ingress filtering (`VLAN_INGRESS` bit `4`), untagged frames from the OLT could enter VLAN `1` and reach `lan1`/CPU. **Verify `VLAN_PB_VID(4)` and `VLAN_INGRESS` live.**
2. **Unverified `BIT(5)` omission in `rtl960x_vlan.c`:** As noted in Q1, verify live via `TBL_VLAN` / `bridge vlan show` / `eth0` RX counters that `local '0'` really keeps `BIT(5) == 0` on ISP VLANs `202` and `1831`.
3. **Global `RMA_CTRL02 = 0x1f` (and unconfigured `RMA_CTRL*` registers):** `phase1.patch:262` sets `RMA_CTRL02` globally for **all** ports (not just port `4`). On `port 4`, `rtl9603d_epon_rx_cb()` (`rtl9603d_pon.c:679-718`) consumes only `0x8809`/subtype `0x03` and `0x8808`/op `0x02`/`0x05`; any other frame with DA `01:80:c2:00:00:02` returns `false` and is handed to `pon0` in Linux. That does not hit TCP/22 directly, but it is an un-ratelimited CPU punt vector (and other `RMA_CTRL*` registers remain at silicon defaults).
4. **Dropbear binding & IPv6 link-local:** `dropbear.@dropbear[0].Interface='lan'` (`99-gr6011:317`) limits SSH to the `lan` interface's IP (`192.168.3.1`). Verify with `netstat -lntp` or `ss -lntp` that Dropbear does **not** listen on `::`, `0.0.0.0`, or any link-local address. Disable IPv6 on `pon0` (and `br-wan*` in fallback mode) via `sysctl` so `pon0` holds zero IP addresses.
5. **Double-tagged (QinQ / `0x88a8`) frames:** `rtl9603d_switch_info` defines `.vlan_svlan_chk_msk = BIT(14)` (`phase1.patch:121`), but `phase1.patch` configures no SVLAN TPID or QinQ drop policy. Confirm whether an `0x88a8` frame from the OLT is dropped or classified to `pon0`'s PVID.
6. **Stale FDB entries (`has_l2_flush = false`):** `phase1.patch:555-556` disables active L2 flushing; entries remain until aged out after bridge/VLAN reconfigurations.
7. **Reload/config mistakes without `firewall4`:** Removing `vlan_filtering=1` while `pon0` is in `br-lan` immediately bridges raw `pon0` to `192.168.3.1`. In contrast, the fallback software bridge (Section 4(b)) never puts raw `pon0` or `pon0.<VID>` in `br-lan`.

---

### Q5. `1508` B RFC 4638 Baby-Jumbo MTU & 802.1p PCP Transparency

#### 5.1 `1508` B RFC 4638 Baby-Jumbo MTU (`ACCEPT_MAX_LEN`)
- Register base in `rtl9603d_switch_info`: `.accept_max_len_base = 0x1100c` (`openwrt-port/phase1.patch:116`, cross-verified in `docs/analysis/04-live-silicon-facts.md:112`).
- `rtl960x_port_change_mtu()` writes `priv->info->accept_max_len_base + port * 4` (`openwrt-port/phase1.patch:319-328`, `rtl960x_dsa.c` hunk `@@ -1238,7 +1361,8 @@`):
  - Port `3` (`lan1`): `ACCEPT_MAX_LEN(3)` = `0x1100c + 0x0c` = **`0x11018`**
  - Port `4` (`pon0`): `ACCEPT_MAX_LEN(4)` = `0x1100c + 0x10` = **`0x1101c`**
  - Port `5` (CPU / `GMAC0`): `ACCEPT_MAX_LEN(5)` = `0x1100c + 0x14` = **`0x11020`**
- Overhead math (`docs/BSNL-EPON-PPPOE.md:51-53`; note exact `frame_size` calculation sits immediately above patch hunk line `320`):
  - `1508` B user-port MTU + `26` B overhead (`14` B Eth + `4` B 802.1Q + `8` B Realtek CPU tag) = **`1534` B** (exceeds `1508 + 14 + 4 + 4 FCS = 1530` B on wire).
  - Double-tagged QinQ (`+4` B = `1538` B) would exceed `1534` B — use MTU `1512`+ if QinQ is ever required.
  - Documented ceiling: `1572` B user-port MTU (`eth0` `RX_MAX_FRAME_LEN = 1598` B, `max_mtu = 1580` B minus `8` B DSA tag; `gr6011-tune:45` allows `1500 <= pon_mtu <= 1572`).
- **Operational caveat:** `gr6011-tune:42-50` only applies `gr6011.pon.pon_mtu` to `pon0`. For `lan1 <-> pon0` RFC 4638 bridging, you **must** set `mtu='1508'` on **both** `lan1` and `pon0` (plus the bridge and any VLAN sub-interfaces in fallback mode) so both `0x11018` and `0x1101c` scale to `1534` B.
- **EPON OAM:** `rtl9603d_epon_rx_cb()` checks `RTL9603D_EPON_FRAME_MAX` independently (`rtl9603d_pon.c:681`), so `1508` B data frames do not affect OAM.
- **Status:** Supported by register math; verify `ACCEPT_MAX_LEN(3/4/5)` and end-to-end DF `ping -M do -s 1472` live (per `docs/BRIDGE-MODE.md:173`).

#### 5.2 802.1p PCP Transparency
- **ASIC-offloaded VLAN-aware bridge:**
  - Neither `openwrt-port/phase1.patch` nor `rtl9603d_pon.c` programs any 802.1p remarking (`rtk_qos_1p*` / `rtk_classify_us1pRemarkPrior_set` exist only in stock exported symbols, `docs/analysis/stock-kernel-exported-symbols.txt:468-469`).
  - Tagged-in / tagged-out forwarding (`lan1:t <-> pon0:t`) is expected to preserve the 3-bit PCP and DEI inside the 802.1Q tag unmodified. **Verify live** that `VLAN_EGR_TAG(p)` (`0x2a000 + 4*p`, `docs/analysis/04-live-silicon-facts.md:117`) does not remark PCP to `0`.
  - **QoS queue note:** Even with PCP bits intact on the wire, upstream `PBO_US` scheduling is **not** PCP-aware without switch classification rules (`SID 0..7 -> QID 0..7` is ready at `rtl9603d_pon.c:484`, but no PCP->SID rule is programmed).
- **Fallback software bridge:**
  - **Gotcha:** Linux `8021q` interfaces (`pon0.<VID>`, `lan1.<VID>`) do **not** automatically pass through arbitrary PCP `0..7` across a bridge; without explicit mappings, egress PCP resets to `0`.
  - `docs/BRIDGE-MODE.md:75-85` omits QoS mappings, and `gr6011-setup:348-349,465-466` writes only a static `0:<pri>` rule.
  - Therefore, the fallback UCI snippet below explicitly sets `ingress_qos_mapping` and `egress_qos_mapping` for `0:0` through `7:7`.

---

## 4. UCI Configuration Snippets

Replace `202` (internet VLAN) and `1831` (optional VoIP VLAN) with your ISP VLAN IDs.
> **Safety:** Apply ASIC VLAN-filtering changes with serial console access (or a timed rollback) because misconfiguring `br-lan.1` locks out SSH on `192.168.3.1`. Keep `gr6011.pon.laser='1'` only when fiber is attached.

### (a) ASIC-Offloaded VLAN-Aware Bridge (`vlan_filtering=1`, Live-Verified Q2 Outcome A — Recommended)

```sh
# 1. Harden L2-only media converter: no IPv6 on pon0, no forwarding, SSH on lan only
cat > /etc/sysctl.d/99-gr6011-mc.conf <<-'EOF'
net.ipv4.ip_forward = 0
net.ipv6.conf.all.forwarding = 0
net.ipv6.conf.default.forwarding = 0
net.ipv6.conf.pon0.disable_ipv6 = 1
EOF
sysctl -p /etc/sysctl.d/99-gr6011-mc.conf

uci set dropbear.@dropbear[0].Interface='lan'
uci commit dropbear && /etc/init.d/dropbear restart

# 2. RFC 4638 baby-jumbo MTU (1508 B on both lan1 and pon0)
uci set gr6011.pon.pon_mtu='1508'
uci commit gr6011

uci set network.lan1_dev=device
uci set network.lan1_dev.name='lan1'
uci set network.lan1_dev.mtu='1508'

uci set network.pon0_dev=device
uci set network.pon0_dev.name='pon0'
uci set network.pon0_dev.mtu='1508'

# 3. Remove standalone pon interface so br-lan owns pon0 cleanly
uci -q delete network.pon

# 4. Single VLAN-aware bridge spanning lan1 (port 3) and pon0 (port 4)
uci -q delete network.br_lan_mc
uci set network.br_lan_mc=device
uci set network.br_lan_mc.name='br-lan'
uci set network.br_lan_mc.type='bridge'
uci set network.br_lan_mc.vlan_filtering='1'
uci set network.br_lan_mc.stp='0'
uci set network.br_lan_mc.igmp_snooping='0'
uci set network.br_lan_mc.mtu='1508'
uci add_list network.br_lan_mc.ports='lan1'
uci add_list network.br_lan_mc.ports='pon0'

# 5. VLAN 1: Management ONLY on untagged lan1 + CPU (NO pon0!)
uci -q delete network.vlan_mgmt
uci set network.vlan_mgmt=bridge-vlan
uci set network.vlan_mgmt.device='br-lan'
uci set network.vlan_mgmt.vlan='1'
uci set network.vlan_mgmt.local='1'
uci add_list network.vlan_mgmt.ports='lan1:u*'

uci set network.lan.device='br-lan.1'
uci set network.lan.proto='static'
uci -q delete network.lan.ipaddr
uci add_list network.lan.ipaddr='192.168.3.1/24'
uci -q delete network.lan.ip6assign

# 6. VLAN 202: Internet ISP VLAN (tagged lan1 + tagged pon0, local='0' => no CPU port 5)
uci -q delete network.vlan_wan202
uci set network.vlan_wan202=bridge-vlan
uci set network.vlan_wan202.device='br-lan'
uci set network.vlan_wan202.vlan='202'
uci set network.vlan_wan202.local='0'
uci add_list network.vlan_wan202.ports='lan1:t'
uci add_list network.vlan_wan202.ports='pon0:t'

# 7. Optional VLAN 1831: VoIP ISP VLAN (tagged lan1 + tagged pon0, no CPU port 5)
uci -q delete network.vlan_voip1831
uci set network.vlan_voip1831=bridge-vlan
uci set network.vlan_voip1831.device='br-lan'
uci set network.vlan_voip1831.vlan='1831'
uci set network.vlan_voip1831.local='0'
uci add_list network.vlan_voip1831.ports='lan1:t'
uci add_list network.vlan_voip1831.ports='pon0:t'

# Remove legacy default @device[0] bridge if it also defines br-lan
# (inspect `uci show network` first so only ONE `name='br-lan'` section exists!)
uci commit network
/etc/init.d/gr6011-tune start && /etc/init.d/network reload
```

*Note:* If `uci show network` already defines `network.@device[0]` with `name='br-lan'`, edit that section in place instead of creating a second `name='br-lan'` section (`network.br_lan_mc`). Verify with `bridge vlan show` that `lan1` has `1 PVID Egress Untagged`, `202`, `1831`; `pon0` has `202`, `1831` (**not** `1`); and `br-lan` has `1` (**not** `202`/`1831`).

### (b) Fallback Software Bridge (Proven `tag_rtl8_4ap.c` `PSEL=1`, `SID 0` Path)

```sh
# 1. Harden L2-only media converter (no IPv6 on PON/bridge netdevs, SSH on lan only)
cat > /etc/sysctl.d/99-gr6011-mc.conf <<-'EOF'
net.ipv4.ip_forward = 0
net.ipv6.conf.all.forwarding = 0
net.ipv6.conf.default.forwarding = 0
net.ipv6.conf.pon0.disable_ipv6 = 1
net.ipv6.conf.br-wan202.disable_ipv6 = 1
net.ipv6.conf.br-wan1831.disable_ipv6 = 1
EOF
sysctl -p /etc/sysctl.d/99-gr6011-mc.conf

uci set dropbear.@dropbear[0].Interface='lan'
uci commit dropbear && /etc/init.d/dropbear restart

# 2. Keep pon0 standalone & unbridged in br-lan; bump MTU to 1508 on both ports
uci set gr6011.pon.pon_mtu='1508'
uci commit gr6011

uci set network.pon=interface
uci set network.pon.device='pon0'
uci set network.pon.proto='none'
uci set network.pon.auto='1'

uci set network.pon0_dev=device
uci set network.pon0_dev.name='pon0'
uci set network.pon0_dev.mtu='1508'

uci set network.lan1_dev=device
uci set network.lan1_dev.name='lan1'
uci set network.lan1_dev.mtu='1508'

# 3. VLAN 202 (Internet) with full 802.1p PCP 0..7 passthrough
for side in pon0 lan1; do
	sec="network.${side}_202"
	uci -q delete "$sec"
	uci set "$sec=device"
	uci set "${sec}.type=8021q"
	uci set "${sec}.ifname=${side}"
	uci set "${sec}.vid=202"
	uci set "${sec}.mtu=1508"
	for p in 0 1 2 3 4 5 6 7; do
		uci add_list "${sec}.ingress_qos_mapping=${p}:${p}"
		uci add_list "${sec}.egress_qos_mapping=${p}:${p}"
	done
done

uci -q delete network.br_wan202
uci set network.br_wan202=device
uci set network.br_wan202.name='br-wan202'
uci set network.br_wan202.type='bridge'
uci set network.br_wan202.stp='0'
uci set network.br_wan202.igmp_snooping='0'
uci set network.br_wan202.mtu='1508'
uci add_list network.br_wan202.ports='pon0.202'
uci add_list network.br_wan202.ports='lan1.202'

uci -q delete network.wan202
uci set network.wan202=interface
uci set network.wan202.device='br-wan202'
uci set network.wan202.proto='none'

# 4. Optional VLAN 1831 (VoIP) with full 802.1p PCP 0..7 passthrough
for side in pon0 lan1; do
	sec="network.${side}_1831"
	uci -q delete "$sec"
	uci set "$sec=device"
	uci set "${sec}.type=8021q"
	uci set "${sec}.ifname=${side}"
	uci set "${sec}.vid=1831"
	uci set "${sec}.mtu=1508"
	for p in 0 1 2 3 4 5 6 7; do
		uci add_list "${sec}.ingress_qos_mapping=${p}:${p}"
		uci add_list "${sec}.egress_qos_mapping=${p}:${p}"
	done
done

uci -q delete network.br_wan1831
uci set network.br_wan1831=device
uci set network.br_wan1831.name='br-wan1831'
uci set network.br_wan1831.type='bridge'
uci set network.br_wan1831.stp='0'
uci set network.br_wan1831.igmp_snooping='0'
uci set network.br_wan1831.mtu='1508'
uci add_list network.br_wan1831.ports='pon0.1831'
uci add_list network.br_wan1831.ports='lan1.1831'

uci -q delete network.wan1831
uci set network.wan1831=interface
uci set network.wan1831.device='br-wan1831'
uci set network.wan1831.proto='none'

uci commit network
/etc/init.d/gr6011-tune start && /etc/init.d/network reload
```

*Note:* Untagged `lan1` stays in default non-VLAN-filtering `br-lan` (`192.168.3.1/24`), matching `docs/BRIDGE-MODE.md` Topology A (`docs/BRIDGE-MODE.md:68-97`).

---

## 5. Banana Pi R3 Packet-Level Test Plan

Topology: `Banana Pi R3 WAN` <-> `GR6011 lan1 (port 3)` | `GR6011 pon0 (port 4)` <-> `Live EPON OLT` (or bench peer). Give BPi-R3 untagged WAN port `192.168.3.2/24` (no gateway) for GR6011 mgmt access (`192.168.3.1`), and create `wan.202` + `wan.1831` (`mtu 1508`).

| # | Test Case | Commands / Stimulus (BPi-R3 & GR6011) | Pass Criteria |
|---|---|---|---|
| 1 | **Single-VLAN (`202`) & Q2 ASIC bypass check** | GR6011: `bridge vlan show`; `cat /sys/kernel/debug/rtl9603d-pon/epon_status`; snapshot `ip -s link show eth0 lan1 pon0` before/after sending 1,000 frames on `wan.202`. | `oamd -s` stays `operational` (`deregistered 0`). **ASIC mode:** `lan1` / `pon0` port counters and upstream OLT advance while `eth0` delta is near `0` (confirms Q2 Outcome A). If `lan1` RX rises and OLT sees `0`, Q2 Outcome B is hit -> add `CF`/default-SID rule or revert to Section 4(b). |
| 2 | **Multi-VLAN (`202` + `1831`)** | Pass traffic simultaneously on `wan.202` and `wan.1831`; capture each VLAN on BPi-R3 with `tcpdump -ni wan.202 -e` and `tcpdump -ni wan.1831 -e`. | Zero cross-VLAN bleed; `bridge fdb show` learns MACs under separate VIDs (`202` vs `1831`). |
| 3 | **802.1p PCP transparency** | Inject tagged frames with PCP `0..7` on `wan.202` and `wan.1831`; capture at upstream/OLT peer with `tcpdump -e -vv -c 20 vlan 202`. | All 8 PCP values (`p 0`..`p 7`) arrive unmodified (not rewritten to `p 0`). |
| 4 | **PPPoE & RFC 4638 MTU `1500` (`1508` B L2)** | Bring up PPPoE on BPi-R3 `wan.202` (`mtu 1508`, PPPoE `mtu 1500`). Run `ping -c 10 -M do -s 1472 192.0.2.1` (fallback `1464` for `1492` MTU). | `PADI/PADO/PADS/Session` succeeds; `0%` loss on DF `1472` B ICMP (`1500` B IP); GR6011 `ACCEPT_MAX_LEN(3/4/5)` >= `1534` B (`0x11018/1c/20`). |
| 5 | **IPv4 datapath** | `ping -c 50 192.0.2.1` + DNS/HTTPS fetch from BPi-R3 LAN client. | `0%` loss, stable RTT (~5–8 ms on FTTH). |
| 6 | **IPv6 datapath** | DHCPv6-PD / SLAAC on BPi-R3 `wan6` over `pppoe-wan`; `ping -6 -c 10 -M do -s 1452 2001:db8::1` (fallback `1444`). | Prefix delegated cleanly; `0%` loss on DF ICMPv6. |
| 7 | **VoIP VLAN (`1831`) coexistence** | Bring up ISP VoIP DHCP/SIP (or synthetic tagged UDP `20 ms` stream) on `wan.1831` while loading `wan.202`. | Both VLANs stay up simultaneously; zero voice jitter/drops or VLAN interference. |
| 8 | **PON-to-SSH isolation (no `firewall4`)** | (a) On GR6011: `netstat -lntp` (or `ss -lntp`), `ip addr show pon0`, `bridge vlan show`. (b) From BPi-R3 inside `wan.202`, `wan.1831`, and from an OLT-side peer: attempt TCP/22 connect to `192.168.3.1` and GR6011 link-local IPv6, plus send non-`0x8809` frames to `01:80:c2:00:00:02` from PON side. | Dropbear listens **only** on `192.168.3.1:22`; `pon0` has **no** IPv4/IPv6 addr; `VID 1` omits `pon0`; `VID 202`/`1831` omit CPU port `5`; all TCP/22 probes from `202`/`1831`/PON time out / refuse. Check `pon0` RX/CPU load during `01:80:c2:00:00:02` test. |
| 9 | **`iperf3` + loaded ping** | Run 60 s bidirectional `iperf3 -c <PEER> -P 4 --bidir` through BPi-R3 while running `ping -i 0.2 192.0.2.1`; record GR6011 `top -b -n 1`, `gr6011-pon-check`, `oamd -s`. | **ASIC target:** near line-rate with low GR6011 CPU/softirq and zero drops. **SW fallback:** compare against `645/468/591 Mbps` `lan1` ceiling. Zero `dereg`, `fec_corr=0`, `crc8=0`, minimal loaded-ping bloat. |

### 5.1 Live-Silicon Verification Results (`hl-mc`, `master@6a08e5a`, CI `52006370884`)

Live testing on `hl-mc` (`gr6011-media-converter.config`, `master@6a08e5a`, CI `52006370884`) with Section 4(a) (`vlan_filtering=1`) confirmed **Q2 Outcome A (PASS)** and pure-silicon `lan1 <-> pon0` switching:

| Metric | Live Result (`hl-mc`, `master@6a08e5a`, CI `52006370884`) | Interpretation |
|---|---|---|
| **Q2 Verdict** | **Outcome A (PASS)** | Direct `port 3 -> port 4` frames default to `PBO_US` `SID 0` / queue `0` cleanly without switch `CF` rules. |
| **4-Stream HTTPS Throughput** | **`110.2 Mbps`** | Sustained ISP-tier throughput through ASIC L2 bypass. |
| **Downstream Switch Counters** | `pon0` RX **`+77,160`** / `lan1` TX **`+76,919`** | Line-rate hardware forwarding from PON port `4` to LAN port `3`. |
| **Upstream Switch Counters** | `lan1` RX **`+39,341`** / `pon0` TX **`+39,380`** | Line-rate hardware forwarding from LAN port `3` to PON port `4`. |
| **CPU Conduit (`eth0`) Delta** | **`+127`** / **`+85`** packets only | Confirmed CPU port `5` bypass (`eth0` carried only OAM/SSH control traffic). |
| **GR6011 CPU & Softirq Load** | **`0` softirq ticks**, **`~0.10%` CPU** | Zero data-plane CPU overhead under load. |
| **Ping RTT & Loss** | **`5.065 / 5.507 / 6.057 ms`** (min/avg/max), **`0%` loss** | Stable low-latency FTTH path with zero packet loss. |
| **Multi-VLAN Coexistence** | **VLAN `202` PPPoE + VLAN `1831` VoIP DHCP lease** simultaneously | Hardware VLAN isolation carries both tagged ISP services concurrently. |
| **EPON OAM & Optical Counters** | **`oam_rx=oam_tx=301`**, **`oam_lost=0`**, **`dereg=0`**, **`fec_corr=fec_uncorr=crc8=0`** | 1:1 OAM keepalive stability (`6a08e5a` `disc.c` revert) and error-free optical link. |

### Go / No-Go Decision Gate
- **DECISION: GO — Adopt Section 4(a) (ASIC-offloaded VLAN-aware bridge)** on `hl-mc`. Live verification on `master@6a08e5a` (CI `52006370884`) confirmed **Q2 Outcome A (PASS)** with `eth0` bypassed (`0` softirq ticks, `~0.10%` CPU), `110.2 Mbps` 4-stream HTTPS, simultaneous VLAN `202` PPPoE + VLAN `1831` VoIP DHCP, and `oam_rx=oam_tx=301` / `oam_lost=0` / `dereg=0` / `fec_corr=fec_uncorr=crc8=0`. For production router cutover (Mercusys MR90X), see [`MEDIA-CONVERTER-GUIDE.md`](MEDIA-CONVERTER-GUIDE.md).
- **Fallback retained (Section 4(b) software bridge):** Keep as the documented fallback if a future deployment requires software-level per-VLAN PCP remarking or encounters an unexpected silicon revision exhibiting Q2 Outcome B.
