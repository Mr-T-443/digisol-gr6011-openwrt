# DIGISOL DG-GR6011 — Next Live A/B Test Runbook (`hl-mc` Post-`7d06e0d`)

> **Target:** DG-GR6011 Unit #2 (`hl-mc`) after the next CI build incorporating `master@7d06e0d` and the active EPON/OAM instrumentation batch.
> **Reference Control:** `HSGQ-XPON-Stick` (`odi-oss`, `RTL9602C`) on the exact same physical EPON fiber drop and OLT (`00:13:25`).
> **Context:** See [GR6011-VS-ODIOSS-DEEP-DIFF.md](GR6011-VS-ODIOSS-DEEP-DIFF.md), [analysis/15-epon-serdes-rpt-diff.md](analysis/15-epon-serdes-rpt-diff.md), and [analysis/16-2026-12-28-ab-test-and-ctc-0061.md](analysis/16-2026-12-28-ab-test-and-ctc-0061.md).
> **Privacy:** All commands and checklists use RFC 1918/5737 addresses and placeholders only. Never commit real subscriber MACs, public/ISP IPs, PPPoE/LOID credentials, or local workstation paths.

---

## 1. Pre-Flight & Flash Safety

Complete every gate below **before** connecting live fiber or enabling the optical laser:

1. **Flash safety invariants (non-negotiable):**
   - **Never touch** `mtd0` (`boot`), `mtd1` (`env`), `mtd2` (`env2`), `mtd3` (`config`), or `mtd8` (`opt3`). Only flash `mtd4` (`firmware`, via `sysupgrade -n`).
   - **Never run `saveenv`** in U-Boot (set `ipaddr`/`serverip` in RAM only if UART/TFTP recovery is ever needed).
   - Verify the downloaded `hl-mc` `sysupgrade.bin` SHA-256 matches the CI artifact checksum before flashing, and confirm `gr6011-full-16m.bin` + `mtd4`–`mtd6` backups are safely archived offline (see [CHANGELOG-AND-NEXT-STEPS.md](CHANGELOG-AND-NEXT-STEPS.md#2-recovery-procedures-never-lose-stock)).
2. **Laser-OFF default until explicit opt-in:**
   - After `sysupgrade -n` and reboot, confirm `uci get gr6011.pon.laser` is `0`, `cat /sys/kernel/debug/rtl9603d-pon/epon_status` shows `laser 0`, and BOSA DDM reads `0 mA` / `0 uW` TX.
   - Do **not** set `gr6011.pon.laser='1'` until Steps 3–4 pass and the router cutover window is ready.
3. **Verify `gr6011-antiflap` health (`master@7d06e0d`+ contract):**
   - Confirm `gr6011-antiflap` parks strictly via `laser=0` (`sds_keep_laser_off()`: `gpio0-2 HIGH`, `BURST_OE=0`, `TX_DIS_OPTIC_OE=0`, `FORCE_BEN`) with **no** `tx_dis=force1` write:
     ```sh
     /etc/init.d/gr6011-antiflap status
     gr6011-antiflap status
     grep -n 'tx_dis' /usr/sbin/gr6011-antiflap || echo "OK: no tx_dis park write"
     ```
   - Confirm `pon-track --jsonl` emits the optional `schema:1` `"antiflap":{...}` object cleanly and `onu-mon.html` (via `/cgi-bin/onu-mon` or `pon-track --serve 192.168.3.1:9100`) loads without errors.
4. **Verify config & backup readiness:**
   - Confirm distinct MACs are configured (`<EPON_MAC>` for LLID0 vs. `<WAN_MAC>` for `pon0.202` PPPoE vs. `<VOIP_MAC>` for `pon0.1831` DHCP).
   - Confirm upstream router rollback backups (`.pre-odi-test` / `.pre-odi-r3`) exist before touching WAN interfaces (see [Section 5](#5-cutover--rollback-checklist-r3--odi---dg-gr6011)).

---

## 2. Equal-Duration Read-Only Capture Steps

> **Strict rule:** Every command in this section is **100% read-only**. Do **not** write to `laser`, `tx_dis`, `epon_init`, `epon_cdr_reset`, `epon_mac`, `epon_reg_req`, or `oam_tx_cfg` during the measurement window.

### 2.1 Equal-Duration Protocol

1. Run the **same fixed duration** (recommended: **30 min** initial A/B window; extend to **2 h** soak only if 30 min passes cleanly) and the **same traffic profile** (idle + periodic IPv4/IPv6 ping + VoIP VLAN `1831` DHCP renewal check) on:
   - **Run A (Control):** `HSGQ-XPON-Stick` (`odi-oss`) on the live fiber drop.
   - **Run B (Candidate):** DG-GR6011 Unit #2 (`hl-mc`) on the **exact same fiber drop** after setting `uci set gr6011.pon.laser='1' && uci commit gr6011 && /etc/init.d/oamd restart`.
2. Capture a **T0 snapshot** immediately after `oamd` reaches `state up` (`auth ok`), a **T0 + 60 s** delta snapshot, and a **T_end snapshot** (or immediately on first flap / `gr6011-antiflap` park event).

### 2.2 Read-Only Capture Script (Run on DG-GR6011 Unit #2)

Save outputs in RAM (`/tmp/ab-capture-<tag>.log`) and copy off-device via SSH (`scp`) after the window:

```sh
TAG="${1:-t0}"
OUT="/tmp/ab-capture-${TAG}.log"
{
  echo "=== TIMESTAMP $(date -u +%Y-%m-%dT%H:%M:%SZ) UPTIME $(cat /proc/uptime) ==="

  echo "=== 1. EPON MAC REGS (0x036044 LLID0 W2: RPT_TIMER[21:16], RPT_TIMEOUT[22]) ==="
  cat /sys/kernel/debug/rtl9603d-pon/epon
  awk '/0x036044|036044/{print "LLID0_W2_RAW=" $0}' /sys/kernel/debug/rtl9603d-pon/epon

  echo "=== 2. SERDES REGS (0x090 DIG_18, 0x0a4 DIG_1D, 0x800 REG0, 0x808 REG2) ==="
  cat /sys/kernel/debug/rtl9603d-pon/serdes
  grep -iE '(^| )(0x)?(090|0a4|800|808)\b' /sys/kernel/debug/rtl9603d-pon/serdes || true

  echo "=== 3. EPON STATUS (debugfs + sysfs) ==="
  cat /sys/kernel/debug/rtl9603d-pon/epon_status
  [ -r /sys/devices/platform/1b700000.pon/epon_status ] && \
    cat /sys/devices/platform/1b700000.pon/epon_status

  echo "=== 4. EPON FIRST-FAILURE TRACE RING (if present in build) ==="
  if [ -r /sys/kernel/debug/rtl9603d-pon/epon_trace ]; then
    cat /sys/kernel/debug/rtl9603d-pon/epon_trace
  else
    echo "epon_trace not present in this kernel build"
  fi

  echo "=== 5. OAMD STATUS & ANTIFLAP ==="
  [ -r /var/run/oamd.status ] && cat /var/run/oamd.status
  /usr/sbin/oamd -s || true
  gr6011-antiflap status || true
  pon-track --jsonl || true

  echo "=== 6. PON0 / LAN1 / ETH0 INTERFACE COUNTERS ==="
  for dev in pon0 lan1 eth0; do
    for f in rx_packets rx_bytes rx_errors rx_length_errors rx_crc_errors rx_frame_errors rx_dropped tx_packets tx_bytes tx_errors tx_dropped; do
      p="/sys/class/net/${dev}/statistics/${f}"
      [ -r "$p" ] && echo "${dev}.${f}=$(cat "$p")"
    done
  done

  echo "=== 7. BOSA DDM (hwmon0 + SoC thermal) ==="
  for f in name temp1_input in0_input curr1_input power1_input power2_input; do
    p="/sys/class/hwmon/hwmon0/${f}"
    [ -r "$p" ] && echo "hwmon0.${f}=$(cat "$p")"
  done
  [ -r /sys/class/thermal/thermal_zone0/temp ] && \
    echo "soc_temp=$(cat /sys/class/thermal/thermal_zone0/temp)"
} > "$OUT"
echo "Saved $OUT ($(wc -l < "$OUT") lines)"
```

### 2.3 Key Register Checks to Decode Immediately

| Source | Offset / Field | `odi-oss` Reference | What to Check on Unit #2 |
|---|---|---|---|
| `epon` | `0x036044` (`LLID0 W2`) | `0x00058033` (`RPT_TIMER=5`, `RPT_TIMEOUT=0`) | Decode `RPT_TIMER = (w2 >> 16) & 0x3f` and `RPT_TIMEOUT = (w2 >> 22) & 1`. Never copy the assigned LLID bits `[14:0]`. |
| `serdes` | `0x090` (`WSDS_DIG_18`) | `0x00009000` (GR expected `0x00009880`) | Confirm `0x0880` delta is strictly board `TX_DIS` pin ownership (`BIT(11)`/`BIT(7)`). |
| `serdes` | `0x0a4` (`WSDS_DIG_1D`) | `0x0001c000` (`BIT(15)=1`, `BIT(14)=1`) | Record whether `BIT(14)` (`0x4000`) is `0` or `1` on Unit #2. |
| `serdes` | `0x800` (`SDS_REG0`) | `0x00001403` (`BIT(4)` RX reset hold = `0`) | Confirm `BIT(4)=0` and diff bits `[12, 10, 0]`. |
| `serdes` | `0x808` (`SDS_REG2`) | `0x000051e0` (`[13:12]=01`, `SP_FRC_IPG=1`) | Confirm `BIT(12)` was **not** clobbered to `0` by a US FEC transition. |
| `pon0` stats | `rx_length_errors`, `rx_dropped` | `0` error bursts | Compute unsigned deltas `T_end - T0` over the exact same window as `rpt0`/`gate0`. |
| `hwmon0` | `temp1`, `in0`, `curr1`, `power1`, `power2` | RX ~`-22.2 dBm`, TX ~`+2.3 dBm`, `0` FEC | Confirm optical budget stays steady and TX drops to `0 mA` / `0 uW` if parked. |

---

## 3. First-Failure Event Decision Matrix

Inspect `/sys/kernel/debug/rtl9603d-pon/epon_trace` (alongside `dmesg` and `logread -e oamd`) on the **very first** disruption event. Classify by which event appears **first** in monotonic time:

| First Monotonic Event | Sub-Case / Signature | Root-Cause Interpretation | Immediate Next Action |
|---|---|---|---|
| **`MPCP_REG_RX`** | **Mismatched LLID** (or IEEE 802.3 MAC-control group destination with assigned LLID `!=` active LLID0) | `epon_rx_cb()` accepted an OLT `REGISTER` dereg/refuse intended for another ONU/LLID without checking assigned LLID. | Verify LLID-match filter (`fix/pon-rx-llid-and-intr` branch); confirm mismatched frames are ignored without invalidating LLID0. |
| **`MPCP_REG_RX`** | **Matched LLID** (assigned LLID `==` active LLID0, flag `2` dereg or `4` refuse) | OLT explicitly deregistered this ONU. | Correlate preceding 5 s of `RPT_TIMER`/`RPT_TIMEOUT`, `rpt0/gate0` delta, `OAM` TX/RX 1:1 pacing, and `serdes` `0x808`/`0x0a4` against `odi-oss`. |
| **`INTR_RAW`** | Non-zero raw interrupt bits (`MPCP_TIMEOUT`, `DRIFT`, `LOS`) before ack, or read error producing all-`0` active-low false positive | Hardware MPCP timeout/drift/LOS triggered first, or an unguarded register read error mimicked all interrupts pending. | Distinguish real `MPCP_TIMEOUT`/`DRIFT` (check `0x036044` & `serdes`) from read-error false positives (check `fix/pon-rx-llid-and-intr` error guard). |
| **`MAC_VALID_CLR`** | `LLID0 W2` `VALID` bit dropped to `0` while flow bitmap still set (no prior `MPCP_REG_RX` or `OAM_DOWN`) | Hardware MAC invalidated LLID0 autonomously (MPCP gate/report timeout or SerDes glitch). | Check `RPT_TIMEOUT` (`0x036044 BIT(22)`), `cdr_resets`, `rx_state`, and `pon0.rx_length_errors` delta at that exact timestamp. |
| **`OAM_DOWN` / `OAM_UP`** | `OAM_DOWN` after `5000 ms` OAM silence (`oam_lost++`) with `MPCP` still `VALID=1` | OAM PDU loss in trap/ring/daemon path or OLT stopped sending Info PDUs. | Compare `oam_rx`/`oam_rx_drop` (kernel) vs `oamd.status` `rx`/`tx` counts; check `drv.c` write errors and `oamd` exit/restart `OAM_DOWN` handling (`fix/oamd-exit-oamdown-and-retry`). |
| **`OAM_UP` stale** | `oam_up=1` persists after `laser=0` park or `oamd` stop | Stale kernel latch or daemon exit skipped `OAM_DOWN` ioctl. | Verify `fix/pon-txdis-and-oamup` (`cd15604`) and `fix/oamd-exit-oamdown-and-retry` are included in the tested build. |
| **`RETRY_REQ`** | `RETRY_REQ` fires 1 s / 3 s after registration while `LLID0` is already `VALID=1` (late first Info PDU) | `oamd` `PASSIVE_WAIT` retry loop invalidated a valid LLID before the OLT's first Info PDU arrived, causing self-inflicted flap amplification. | Inspect `oamd` grace window / `RETRY_REQ` gating (`fix/oamd-exit-oamdown-and-retry`); verify `oamd` does not tear down a valid LLID mid-discovery. |
| **None (OAM stays UP)** | `dereg=0`, `oam_lost=0`, `auth ok`, yet `0` PPPoE PADO on `pon0.202` or no VoIP lease on `pon0.1831` | Data-plane / PBO / VLAN / switch forwarding fault (Unit #1 symptom), separate from EPON control-plane stability. | Check `data_hold`, `pbo_sidvalid0` bits `0..7`, `bridge vlan show`, and per-port counters (`pon0`, `lan1`, `eth0`). |

---

## 4. Equal-Duration Go/No-Go Gate vs. `HSGQ-XPON-Stick` (`odi-oss`)

DG-GR6011 Unit #2 (`hl-mc`) earns a **GO** for MR90X production cutover **only if every criterion below passes** over an equal-duration window on the same fiber drop:

| Criterion | `HSGQ-XPON-Stick` (`odi-oss`) Reference | DG-GR6011 Unit #2 **GO** Gate | **NO-GO** Trigger |
|---|---|---|---|
| **EPON deregistrations (`dereg`)** | `0` | **`0`** | Any `dereg > 0` |
| **OAM link losses (`oam_lost`)** | `0` | **`0`** | Any `oam_lost > 0` |
| **Repeated CTC agreements** | `0` | **`0`** (single completion per boot) | Repeated CTC discovery loops |
| **VoIP VLAN `1831` DHCP** | Instant lease (`~0.5 s`) | **Lease acquired promptly (`<= 5 s`)**, stable renewals | Timeout / `0` Offer RX |
| **Internet VLAN `202` PPPoE** | IPv4 `14.5–16.1 ms`, IPv6 `36.8–38.5 ms` | **Dual-stack IPv4 + IPv6 UP**, `0%` packet loss | No PADO, drops, or session resets |
| **Latency jitter** | **`<2 ms` jitter** | **`<2 ms` jitter** (comparable to control) | Sustained `>= 2 ms` jitter or spikes |
| **L1 / `pon0` / `antiflap`** | Clean optics, `0` FEC/CRC8 | `fec_uncorr=0`, `crc8=0`, `antiflap.trips=0`, `mode="monitoring"` | Any `antiflap` trip/park or error burst |

- **If GO:** Archive the T0/T_end capture bundle, update [CHANGELOG-AND-NEXT-STEPS.md](CHANGELOG-AND-NEXT-STEPS.md), and proceed to sustained soak / MR90X cutover.
- **If NO-GO:** Park DG-GR6011 (`gr6011-antiflap park ab_nogo` or `uci set gr6011.pon.laser='0' && uci commit gr6011`), archive `/tmp/ab-capture-*.log`, and roll back immediately to `R3 + ODI` using [Section 5](#5-cutover--rollback-checklist-r3--odi---dg-gr6011).

---

## 5. Cutover & Rollback Checklist (`R3 + ODI` <-> `DG-GR6011`)

Use **only** the upstream router's saved config backups (`.pre-odi-test` for the DG-GR6011 `wan` PPPoE topology; `.pre-odi-r3` for the `R3 + ODI` `wan_r3` fallback topology). Replace `<ROUTER_LAN_IP>`, `<ONU_MGMT_IP>`, and `<IFACE>` with your local RFC 1918 values at runtime.

### 5.1 Pre-Cutover Backup Check (Upstream Router)

```sh
# Run on upstream router (e.g. ssh root@<ROUTER_LAN_IP>)
ls -la /etc/config/network.pre-odi-test /etc/config/network.pre-odi-r3
# Verify both backups are non-empty before switching WAN modes
for f in network firewall dhcp; do
  [ -s "/etc/config/${f}.pre-odi-test" ] && echo "OK: ${f}.pre-odi-test"
  [ -s "/etc/config/${f}.pre-odi-r3" ]   && echo "OK: ${f}.pre-odi-r3"
done
```

### 5.2 Cutover: `R3 + ODI` (`wan_r3`) -> `DG-GR6011` (`wan` PPPoE)

1. Confirm DG-GR6011 Unit #2 passed [Section 1](#1-pre-flight--flash-safety) with `laser=0` and `gr6011-antiflap` active.
2. Disconnect fiber from `HSGQ-XPON-Stick` (`odi-oss`) and connect fiber to DG-GR6011 Unit #2; connect DG-GR6011 `LAN1` to the upstream router WAN port.
3. On the upstream router, restore the DG-GR6011 PPPoE config backup (`.pre-odi-test`) and reload networking:
   ```sh
   for f in network firewall dhcp; do
     [ -s "/etc/config/${f}.pre-odi-test" ] && cp "/etc/config/${f}.pre-odi-test" "/etc/config/${f}"
   done
   /etc/init.d/network reload
   ```
4. Opt in to laser on DG-GR6011 (`ssh root@<ONU_MGMT_IP>`, default `192.168.3.1`):
   ```sh
   uci set gr6011.pon.laser='1'
   uci commit gr6011
   /etc/init.d/oamd restart
   ```
5. Verify `wan` (PPPoE IPv4/IPv6 on VLAN `202`) and VoIP (DHCP on VLAN `1831`) come UP, then run the [Section 2](#2-equal-duration-read-only-capture-steps) capture.

### 5.3 Immediate Rollback: `DG-GR6011` (`wan`) -> `R3 + ODI` (`wan_r3`)

1. Park DG-GR6011 laser cleanly first (zero flash wear, stops `oamd`):
   ```sh
   # On DG-GR6011 (ssh root@<ONU_MGMT_IP>)
   gr6011-antiflap park rollback_to_odi
   ```
2. Move the physical fiber back to `HSGQ-XPON-Stick` (`odi-oss`) on the `R3` uplink and reconnect the `R3` Ethernet uplink to the upstream router.
3. Restore the `R3 + ODI` backup (`.pre-odi-r3`) on the upstream router and reload:
   ```sh
   # On upstream router (ssh root@<ROUTER_LAN_IP>)
   for f in network firewall dhcp; do
     [ -s "/etc/config/${f}.pre-odi-r3" ] && cp "/etc/config/${f}.pre-odi-r3" "/etc/config/${f}"
   done
   /etc/init.d/network reload
   ```
4. Verify rollback health on the upstream router:
   ```sh
   ifstatus wan_r3 | grep -E '"up"|"address"'
   ping -c 4 <PING_TARGET_IP>  # e.g., RFC 5737 192.0.2.1 or ISP gateway/DNS
   ```
