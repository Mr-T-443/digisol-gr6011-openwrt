# DIGISOL DG-GR6011 — Real-World Resilience & Cutover Plan (`hl-mc`)

> **Scope:** Operator runbook for handling everyday and fault-driven events on DG-GR6011 (`hl-mc` pure-L2 media converter) paired with an upstream OpenWrt router (e.g., Mercusys MR90X), plus MIB counter interpretation, full-duplex throughput math, and stock-restore safety.
> **Related docs:** [MEDIA-CONVERTER-GUIDE.md](MEDIA-CONVERTER-GUIDE.md), [GR6011-NEXT-LIVE-TEST.md](GR6011-NEXT-LIVE-TEST.md), [GR6011-VS-ODIOSS-DEEP-DIFF.md](GR6011-VS-ODIOSS-DEEP-DIFF.md), [CHANGELOG-AND-NEXT-STEPS.md](CHANGELOG-AND-NEXT-STEPS.md).
> **Privacy:** RFC 1918 / RFC 5737 addresses and placeholders only. Zero real MACs, public/ISP IPs, credentials, or workstation paths.

---

## 1. Real-World Event Resilience Matrix

Until the EPON `1:1` vs. `1:2` (`0x036104` `NOT_FORCE_RPT`) registration-mode root cause is permanently fixed in `rtl9603d-pon`, classify operational events by whether they force a fresh EPON `LLID0` registration:

| Event | EPON Impact | Operational Verdict | Required Operator Action |
|---|---|---|---|
| **Daily 24 h PPPoE redial** | None (L3 above EPON; `LLID0` & `0.500` ratio untouched) | **SAFE** | Keep enabled on the upstream router (e.g., daily `06:00` PPPoE reconnect). |
| **Weekly Monday 6 AM automated reboot** | Rebooting the ONU forces a fresh EPON registration (`1:1` vs. `1:2` `NOT_FORCE_RPT` risk) | **PAUSE ONU REBOOT TEMPORARILY** | Keep **MR90X-only** weekly reboot + daily PPPoE redial enabled; disable automated DG-GR6011 reboots until the root-cause fix lands. |
| **Monthly BSNL OLT reboot / fiber cut** | Forces fresh EPON `LLID0` re-registration on OLT/fiber recovery | **RE-REGISTERS (check post-recovery)** | Let `gr6011-antiflap` guard against `1:1` flap storms; verify `rpt_gate_ratio` (`0.500`) and `0x036104` `NOT_FORCE_RPT` after link returns. |
| **Accidental power unplug / power outage** | Cold boot forces fresh EPON `LLID0` re-registration | **RE-REGISTERS (check post-recovery)** | Same `1:1` vs. `1:2` check after power returns; verify `gr6011-antiflap`, `pon-track` `rpt_gate_ratio`, and `0x036104` `NOT_FORCE_RPT`. |

---

## 2. Event-by-Event Operator Guidance

### 2.1 Daily 24 h PPPoE Redial — Safe
- PPPoE runs at Layer 3 on the upstream router (VLAN `202` over `lan1:t <-> pon0:t`).
- Tearing down and re-dialing `pppoe-wan` does **not** reset `LLID0`, does **not** restart `oamd`, and leaves a healthy `0.500` (`1:2`) `rpt_gate_ratio` session completely untouched.

### 2.2 Weekly Monday 6 AM Automated Reboot — Pause ONU Reboot Temporarily
- **Pause** any cron/maintenance hook that reboots DG-GR6011 on Monday `06:00` until the `1:1` vs. `1:2` `NOT_FORCE_RPT` registration fix is merged and verified.
- **Keep** the upstream router (MR90X) weekly Monday reboot and daily `06:00` PPPoE redial active — rebooting MR90X alone leaves DG-GR6011 powered and keeps `LLID0` + `0.500` intact.

### 2.3 Monthly OLT Reboot, Fiber Cut, or Power Outage — Post-Recovery Check
Whenever DG-GR6011 re-registers after an OLT maintenance reboot, fiber cut, or power unplug/outage:

1. **Check anti-flap guard state** (confirm it did not trip or hard-latch during recovery):
   ```sh
   ssh root@192.168.3.1 'gr6011-antiflap status'
   ```
   Expected: `mode=monitoring`, `latched=0`, `trips=0/3`. If `mode=parked`, inspect `reason` and the read-only register check below before running `gr6011-antiflap unpark`.
2. **Check `pon-track` HTTP/JSONL telemetry** (zero SSH required from MR90X):
   ```sh
   curl -fsS http://192.168.3.1:9100/metrics
   ```
   Verify `"oam_up":1`, `"dereg":0`, `"oam_lost":0`, `"antiflap":{"present":true,"mode":"monitoring",...}`, and **`"rpt_gate_ratio"` near `0.500`** (stable `1:2` reporting rather than `~0.992` `1:1` flapping).
3. **Check `0x036104` (`NOT_FORCE_RPT`) read-only via debugfs:**
   ```sh
   ssh root@192.168.3.1 'grep -i "036104" /sys/kernel/debug/rtl9603d-pon/epon'
   ```
   Compare `0x036104` (`NOT_FORCE_RPT`) alongside `0x036044` (`LLID0 W2` `RPT_TIMER`/`RPT_TIMEOUT`) per [GR6011-NEXT-LIVE-TEST.md](GR6011-NEXT-LIVE-TEST.md#23-key-register-checks-to-decode-immediately). If the ONU landed in a flapping `1:1` state and `gr6011-antiflap` parked the laser, fall back cleanly to `R3 + ODI` per [GR6011-NEXT-LIVE-TEST.md](GR6011-NEXT-LIVE-TEST.md#5-cutover--rollback-checklist-r3--odi---dg-gr6011).

---

## 3. Telemetry & Throughput Notes

### 3.1 Harmless `pon0.rx_dropped` MIB Quirk
- Do **not** treat `pon0.rx_dropped` alone as evidence of real packet loss on `RTL9603CVD`.
- In the switch/PON MIB mapping, **`etherStatsDropEvents` is aliased to / tracks `etherStatsCrcAlignErrors`**, so increments in `pon0.rx_dropped` can appear even when zero forwarded frames are actually lost.
- To verify real L2 forwarding integrity, check **`dot1dTpPortInDiscards`** and compare end-to-end **`pon0 -> lan1` packet deltas**. In the verified `1G` cable sustained run (`68.22 GB` / `67 min` / `61.3M` packets in `0.500` mode), the `pon0 -> lan1` packet delta was **`0.03%`** with **`0` real drops** and **`6.87 ms` avg latency (`1.21 ms` jitter)** (see [MEDIA-CONVERTER-GUIDE.md](MEDIA-CONVERTER-GUIDE.md#verified-1g-cable-sustained-benchmark-0500-mode)).

### 3.2 Full-Duplex `100/100` Throughput Math
- A symmetric `100/100 Mbps` FTTH plan is **full-duplex**: download and upload run simultaneously over the `1G` `lan1` cable and `1.25G` EPON link.
- Real-world combined throughput reaches **`135–188 Mbps`** (`~115 Mbps` DL + `20–73 Mbps` UL concurrently), all offloaded in hardware by the `RTL9603CVD` ASIC L2 bypass (`vlan_filtering=1`, `~0.10%` CPU).

---

## 4. Stock-Restore Reminder (Unit #2)

If you ever need to return Unit #2 to stock DIGISOL firmware:

- **No SOIC-8 SPI clip is needed** as long as U-Boot (`mtd0`) is intact.
- Use Unit #2's verified offline backups — **`mtd4.bin` (`2.5 MiB`)**, **`mtd5.bin` (`6.0 MiB`)**, and **`mtd6.bin` (`6.0 MiB`)** — over 3.3 V UART (`115200 8N1`) + U-Boot `tftp` / `sf` (`tftp 0x81000000 <file>`, `sf probe 0`, `sf erase`, `sf write`) into `0x100000` (`mtd4`), `0x380000` (`mtd5`), and `0x980000` (`mtd6`), serving from a local TFTP host on `192.168.3.2` (set `ipaddr`/`serverip` in RAM only).
- **Hard flash safety rules:**
  - **Never touch** `mtd0` (`boot`), `mtd1` (`env`), `mtd2` (`env2`), `mtd3` (`config`), or `mtd8` (`opt3`).
  - **Never run `saveenv`** in U-Boot.
  - Full recovery commands are documented in [CHANGELOG-AND-NEXT-STEPS.md](CHANGELOG-AND-NEXT-STEPS.md#2-recovery-procedures-never-lose-stock) and [INSTALLATION.md](INSTALLATION.md#5-future-upgrades--rollback-to-stock).
