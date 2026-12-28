# DIGISOL DG-GR6011 Media Converter Guide (`hl-mc`)

`hl-mc` (`openwrt-port/config/gr6011-media-converter.config`) is the ultra-lean **pure Layer-2 EPON-to-Ethernet media converter** edition. It strips LuCI/HTTP, firewall/`nftables`/conntrack, DHCP/DNS, PPPoE, IPv6 RA/DHCP clients, VoIP/FXS, SQM, DoH, Chrony, MQTT, `sysntpd`, `iperf3`, and `ustp`, keeping only:

- `rtl9603d-pon` + `oamd` (EPON optical/OAM stack)
- GN25L95 DDM optical sensors
- Dropbear SSH + read-only `pon-track --serve` HTTP telemetry (`192.168.3.1:9100`, bound strictly to untagged `lan1`)
- `pon-track` (`-j` / `--jsonl` schema v1 + `--serve IP:PORT`)
- `ethtool` and `kmod-gpio-button-hotplug` (`log_size='32'`)

Your main OpenWrt router handles all L3 routing, VLAN tagging, PPPoE, IPv4/IPv6, DHCP, DNS, firewalling, NTP (`chrony-nts`), and MQTT.

### Live `hl-mc` Resource Baseline (`master@7809812`, CI `52070294784`)

| Metric | Live Measured Value |
|---|---|
| **Firmware Image Size** | **`3.87 MiB`** (`4,055,311 B`, `gr6011-media-converter.config`) |
| **Installed Packages** | **`44` packages** (`apk-mbedtls`, `uclient-fetch`, `libustream-mbedtls`, `ca-bundle` removed) |
| **Available RAM (`MemAvailable`)** | **`34.8–35.6 MiB`** (`53,880 KiB` total, `Slab ~5.8 MiB`) |
| **Writable `/overlay` (JFFS2 `mtd7`)** | **`10.1 MiB` free** (`548K` used / `10.6M` total, `/rom 1.3M`) |
| **Running Daemons** | **`8` daemons** (incl. read-only `pon-track --serve 192.168.3.1:9100`) |
| **Telemetry Latency** | **`13.1 ms` direct HTTP / `86.4 ms` CGI** (`0` Dropbear polling logins) |
| **ASIC L2 Bypass Benchmark** | **`110.2 Mbps`** 4-stream HTTPS, **`0` softirq ticks**, **`~0.10%` CPU**; **8 h overnight soak:** `6.30 GB` DL / `612.8 MB` UL, **`~99.90%` bytes bypassed**, **`0` deregs / `0` OAM lost / `0` FEC / `0` CRC8** ([`MEDIA-CONVERTER-L2-BYPASS.md`](MEDIA-CONVERTER-L2-BYPASS.md)) |

### Verified `1G` Cable Sustained Benchmark (`0.500` Mode)

| Metric | Live Measured Value (Unit #2 `hl-mc`, `1G` Cable) |
|---|---|
| **Data Transferred / Duration** | **`68.22 GB`** over **`67 min`** |
| **Packet Volume** | **`61.3M` packets** (`0.03%` `pon0 -> lan1` delta) |
| **Real Packet Drops** | **`0` drops** (see MIB note below) |
| **Latency / Jitter** | **`6.87 ms`** avg / **`1.21 ms`** jitter |
| **EPON Report/Gate Ratio** | **`0.500`** (`1:2` stable mode) |
| **Combined Full-Duplex `100/100`** | **`135–188 Mbps`** (`~115 Mbps` DL + `20–73 Mbps` UL concurrently) |

> **Harmless `pon0.rx_dropped` MIB quirk:** On `RTL9603CVD`, `pon0.rx_dropped` maps to `etherStatsDropEvents`, which aliases `etherStatsCrcAlignErrors` rather than real L2 forwarding drops. Verify real drops via **`dot1dTpPortInDiscards`** and the `pon0 -> lan1` packet delta (`0.03%` across `61.3M` packets above). See [`GR6011-RESILIENCE-PLAN.md`](GR6011-RESILIENCE-PLAN.md#31-harmless-pon0rx_dropped-mib-quirk) for details.

---

## 1. Quick Start

1. **Back up** the stock `16 MiB` SPI NOR flash first (see [`INSTALLATION.md`](INSTALLATION.md)).
2. **Flash `hl-mc`** using one of the zero-UART methods in Section 2.
3. **Wire it up:**
   - **Optical fiber** → DG-GR6011 SC/APC PON port *(keep unconnected until ready to enable `laser=1`)*
   - **Power** → DG-GR6011 12 V adapter
   - **`lan1`** → Main router **WAN** port
4. **First-boot optical setup** (via SSH from a temporary PC or router alias on `192.168.3.2/24`):

```sh
ssh root@192.168.3.1
# Set your authorized ONU MAC (if required by your ISP) and bridge VLAN (example: 202)
uci set gr6011.pon.mode='epon'
uci set gr6011.pon.epon_mac='<ONU_EPON_MAC>'
# Only set laser='1' AFTER optical fiber is seated
uci set gr6011.pon.laser='1'
uci commit gr6011
/etc/init.d/gr6011-tune start
/etc/init.d/oamd restart
```

For the live-verified ASIC-offloaded VLAN-aware L2 bypass UCI config (`vlan_filtering=1`, recommended) see [`MEDIA-CONVERTER-L2-BYPASS.md`](MEDIA-CONVERTER-L2-BYPASS.md); for software bridge fallback topologies see [`BRIDGE-MODE.md`](BRIDGE-MODE.md).

---

## 2. Zero-UART Installation Overview

Both installers operate over `lan1` Ethernet without opening the case or attaching UART, preserve `mtd0` (`boot`), `mtd1/2` (`env`/`env2`), `mtd3` (`config`), and `mtd7` (`opt3`), and always flash `mtd5` (`r0`) with full 6 MiB `0xff`-padded MD5 readback **before** touching `mtd4` (`k0`).

### Option A — Stock WebUI `.tar` (Recommended for Beginners)

Built with `tools/gr6011_make_webui_tar.py`:

```sh
# Optional read-only probe (zero flash writes, zero nv writes, zero reboot):
python3 tools/gr6011_make_webui_tar.py --probe-only -o gr6011-probe.tar

# Build the real installer archive from your verified hl-mc squashfs-sysupgrade.bin:
python3 tools/gr6011_make_webui_tar.py <openwrt-squashfs-sysupgrade.bin> -o gr6011-hl-mc.tar
```

1. Upload `gr6011-hl-mc.tar` in the stock WebUI firmware upgrade page.
2. **If booted on slot 0 (`r0`, `root=31:5`):** `fwu.sh` refuses to overwrite mounted `r0`, sets `sw_commit=1`, `sw_active=1`, `sw_tryactive=2`, and reboots into stock slot 1 (`r1`). Wait ~45 s and upload the **exact same `.tar`** again.
3. **On slot 1 (`r1`, `root=31:6`):** `fwu.sh` checks `mtd4/5/6`, `img0_kernel=b4100000`, `sw_valid1=1`, free RAM (`>= 10240 KiB`), and stream MD5s of both members, writes `mtd5` first (3x readback retry), then `mtd4` (3x readback retry), sets `sw_commit=0`, `sw_active=0`, `sw_tryactive=2`, and triggers reboot. Wait ~60 s for first boot.

### Option B — Stock Telnet CLI (`tools/gr6011_install.py`)

Requires Telnet on LAN enabled in the stock WebUI (`Security -> Login Privilege -> Telnet on LAN`) and your PC on the same `192.168.3.0/24` subnet (replace `192.168.3.2` with your PC IP):

```sh
export ONT_PASSWORD='<stock-admin-password>'

# 1. Dry-run pre-flight (zero transfers, zero writes, zero reboot):
python3 tools/gr6011_install.py install-telnet 192.168.3.1 \
  --image <openwrt-squashfs-sysupgrade.bin> \
  --local-ip 192.168.3.2 \
  --dry-run

# 2. Live run (if booted on r0, pivots to r1 and exits — re-run after ~45 s):
python3 tools/gr6011_install.py install-telnet 192.168.3.1 \
  --image <openwrt-squashfs-sysupgrade.bin> \
  --local-ip 192.168.3.2
```

- Transfers use busybox `nc` over TCP `--tcp-port` (default `45720` for `r0`, `45721` for `k0`).
- On transfer MD5 mismatch, `/tmp/part_*.bin` is deleted and flash is untouched.
- On 3x `mtd5` readback mismatch, it aborts **before** touching `mtd4`.
- On 3x `mtd4` readback mismatch, it raises a `CRITICAL` error **without** rebooting or changing `sw_commit`/`sw_active`/`sw_tryactive`, keeping the running kernel in RAM and leaving `/tmp/part_k0.bin` for retry.

### Recovery & Rollback

- **OpenWrt upgrades:** Copy the new `.bin` to `/tmp/fw.bin`, verify `sha256sum`, test with `sysupgrade -T /tmp/fw.bin`, then run `sysupgrade -n /tmp/fw.bin`.
- **Return to stock:** Write your backed-up `mtd4.bin` (`0x100000`, `2.5 MiB`), `mtd5.bin` (`0x380000`, `6 MiB`), and `mtd6.bin` (`0x980000`, `6 MiB`) back into OpenWrt's `firmware` region, verify SHA-256 readback, and reboot (see [`INSTALLATION.md`](INSTALLATION.md#5-future-upgrades--rollback-to-stock)).
- **Interrupted `mtd4` write:** Do **not** power off if the shell is still alive; retry flashing immediately. If already powered off, recover via U-Boot `9603CVD# ` over 3.3 V UART or a SOIC-8 clip on `IC1` using your full `16 MiB` backup.

---

## 3. Safety Defaults & Zero-Firewall Management Isolation

> **Important safety notes**
>
> - **`laser=0` by default:** On first boot, `99-gr6011` sets `gr6011.pon.laser='0'`. The optical transmitter stays OFF until fiber is attached and you explicitly set `uci set gr6011.pon.laser='1'`.
> - **Zero firewall on `hl-mc`:** Because `firewall4`, `nftables`, and conntrack are stripped, the ONU performs no packet filtering of its own. Instead, `99-gr6011` applies:
>   - `dropbear.@dropbear[0].Interface='lan'` (SSH listens only on untagged `lan1`, `192.168.3.1/24`)
>   - `network.lan.ip6assign` removed
>   - `/etc/sysctl.d/99-gr6011-mc.conf`: `net.ipv4.ip_forward = 0`, `net.ipv6.conf.all.forwarding = 0`, `net.ipv6.conf.default.forwarding = 0`
> - **Isolate the management link:** Keep untagged `192.168.3.0/24` strictly on the point-to-point cable between `lan1` and your router's WAN port. Do **not** bridge `192.168.3.1` onto untrusted networks or allow WAN-side traffic to reach the management interface. Set a strong root password / SSH key on the ONU.

---

## 3A. Front-Panel LED Map (6/6 Verified `GPIO_ACTIVE_LOW`)

All **6/6** front-panel LEDs are wired in `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts` and physically verified **`GPIO_ACTIVE_LOW`** on live Unit #2 (`814b6c4`, `2c40be0`, `7809812` / CI `52070294784`; hardware/design references in [`analysis/12-led-hardware-map.md`](analysis/12-led-hardware-map.md) and [`analysis/13-openwrt-led-design.md`](analysis/13-openwrt-led-design.md)).

| # | Front-Panel LED | DTS Node / Sysfs Name | GPIO & Polarity | Color | Final `hl-mc` Trigger & Behavior |
|---|---|---|---|---|---|
| 1 | **POWER** | `led_power` (`green:power`) | `gpio1-3`, `GPIO_ACTIVE_LOW` | Green | `default-state = "on"` — solid on whenever powered |
| 2 | **PON** | `led_pon` (`green:status`, HW `pled4`) | `gpio0-10`, `GPIO_ACTIVE_LOW` | Green | Native kernel `pon-link` (`rtl9603d-pon` `delayed_work`): OFF on LOS, blinks (`250 ms`) only while unregistered, **solid ON** once `oam_up=1` |
| 3 | **LOS** | `led_los` (`red:fault`, HW `pled14`) | `gpio0-21`, `GPIO_ACTIVE_LOW` | Red | Native kernel `pon-los` (`rtl9603d-pon` `delayed_work`): **rapid red blink (`100 ms`)** on no RX / LOS, OFF when signal locked |
| 4 | **WAN** | `led_internet` (`green:wan`) | `gpio1-7`, `GPIO_ACTIVE_LOW` | Green | OFF by default locally; driven by upstream router **`onu-sync`** + `99-onu-wan-led` hotplug (`pon0 tx rx`, `150 ms` when active PPPoE WAN is UP, OFF when down) |
| 5 | **LAN** | `led_lan` (`green:lan`, HW `pled5`) | `gpio0-12`, `GPIO_ACTIVE_LOW` | Green | `01_leds` `netdev` on `lan1` (`link tx`, `interval=150 ms`) — solid ON when linked/idle, blinks on **download**, OFF when unplugged |
| 6 | **FXS/PHONE** | `led_phone` (`green:indicator`) | `gpio1-6`, `GPIO_ACTIVE_LOW` | Green | On `hl-mc`/`*bridge*`: `01_leds` `netdev` on `lan1` (`rx`, `interval=150 ms`) — OFF when idle, blinks on **upload**. On `*nofxs*` router editions: stays OFF (`default-state = "off"`). |

> **Why `delayed_work` in `rtl9603d_pon.c` (`7809812`):** Linux `LED_BLINK_SW` timers do not cancel on `LED_FULL` and can race `LED_OFF`+`LED_FULL` back-to-back (leaving `brightness=1` while `gpio-10` sits `out hi` / OFF). Driving `pon-link` and `pon-los` via per-trigger `delayed_work` eliminates the desync completely and uses zero CPU wakeups when `PON` is solid ON and `LOS` is OFF.

---

## 3B. EPON Anti-Flap Laser-Parking Guard (`gr6011-antiflap`)

Added in `master@56d105f` (`/usr/sbin/gr6011-antiflap`, `/etc/init.d/gr6011-antiflap`, mock suite `tools/test_gr6011_antiflap.sh`), **`gr6011-antiflap`** protects the upstream OLT from `REGISTER_REQ` storms if the EPON link repeatedly flaps. It runs under `procd` (`START=99`, `STOP=10`) when `gr6011.pon.mode='epon'` and `gr6011.pon.antiflap_enabled='1'`.

- **Zero flash wear:** All runtime state lives in RAM under `/var/run/gr6011-antiflap.{state,events,lock}`.
- **Monotonic delta tracking:** Polls `/var/run/oamd.status` (`deregistered`, `oam_lost`, `los`, `register_refused`, falling back to `/sys/devices/platform/1b040000.pon/epon_status`) against `/proc/uptime` so NTP clock jumps never trigger false trips.
- **Escalation & hard-latch:** When flaps exceed the short or long sliding window, it writes `0` to `/sys/kernel/debug/rtl9603d-pon/laser`, `1` to `/sys/kernel/debug/rtl9603d-pon/tx_dis`, and stops `oamd`. Trips `1` and `2` enter exponential cooldown (`300 s`, `900 s`, capped at `1800 s`) before retrying; reaching `antiflap_max_trips` (default `3`) **hard-latches** the laser OFF until manual intervention. Live-verified on Unit #2 during the 2026-12-28 A/B test (`1/3 -> 2/3 -> 3/3` hard-latch, `laser=0`, `0 mA`, `0 uW`; see [`analysis/16-2026-12-28-ab-test-and-ctc-0061.md`](analysis/16-2026-12-28-ab-test-and-ctc-0061.md)).

### CLI Subcommands

```sh
gr6011-antiflap status          # Show mode, latched flag, trips, window counts, and retry timer
gr6011-antiflap check           # Run one evaluation cycle and exit
gr6011-antiflap park [reason]   # Immediately hard-latch laser OFF (laser=0, tx_dis=1) and stop oamd
gr6011-antiflap unpark          # Clear latch/park state, reset trips, and restart oamd (if laser='1')
gr6011-antiflap daemon          # Continuous monitor loop (invoked by /etc/init.d/gr6011-antiflap)
```

### UCI Knobs (`gr6011.pon.*`)

| UCI Option | Default | Min | Description |
|---|---|---|---|
| `gr6011.pon.antiflap_enabled` | `1` | — | `1` enables the guard; `0` disables monitoring and procd startup. |
| `gr6011.pon.antiflap_poll_s` | `10` | `1` | Poll interval in seconds. |
| `gr6011.pon.antiflap_short_max` | `5` | `1` | Flap count threshold within `antiflap_short_win_s` to trigger a park. |
| `gr6011.pon.antiflap_short_win_s` | `120` | `10` | Short sliding window duration (seconds). |
| `gr6011.pon.antiflap_long_max` | `12` | `1` | Flap count threshold within `antiflap_long_win_s` to trigger a park. |
| `gr6011.pon.antiflap_long_win_s` | `600` | `30` | Long sliding window duration (seconds). |
| `gr6011.pon.antiflap_max_trips` | `3` | `1` | Consecutive trips before hard-latching laser OFF (`unpark` required). |
| `gr6011.pon.antiflap_backoff_s` | `300` | `10` | Initial cooldown (seconds); triples per trip (`300 -> 900`), capped at `1800 s`. |
| `gr6011.pon.antiflap_latch` | `0` | — | Set to `1` to hard-latch immediately on the first trip (no auto-retry). |
| `gr6011.pon.antiflap_reset_s` | `3600` | `60` | Continuous flap-free uptime (seconds) required to reset `trips` to `0`. |
| `gr6011.pon.laser` | `0` | — | Safety opt-in respected by `unpark`: if `!= 1`, `unpark` clears state without starting `oamd`/laser. |

```sh
# Example: tune thresholds and inspect guard status
uci set gr6011.pon.antiflap_short_max='4'
uci set gr6011.pon.antiflap_max_trips='3'
uci commit gr6011
/etc/init.d/gr6011-antiflap restart
gr6011-antiflap status
```

---

## 4. Stage 1 Testing — Banana Pi R3 (OpenWrt)

Use the Banana Pi R3 (BPI-R3) as a low-risk bench router to validate VLAN tagging, dual-stack PPPoE, and telemetry before cutting over your main router.

### 4.1 Cabling

- Optical fiber → DG-GR6011 PON port
- DG-GR6011 `lan1` → BPI-R3 physical WAN port (placeholder `<WAN_DEV>` below, e.g., `wan` or `eth1` depending on your OpenWrt build/DSA layout)

### 4.2 BPI-R3 OpenWrt UCI Configuration

Replace `<WAN_DEV>`, `<VLAN_ID>` (e.g., `202`), `<ISP_USER>`, `<ISP_PASS>`, and optionally `<WAN_MAC>` if your ISP binds PPPoE sessions to a specific MAC address:

```sh
# 1. Tagged ISP WAN interface (PPPoE dual-stack IPv4 + IPv6)
uci set network.wan=interface
uci set network.wan.device='<WAN_DEV>.<VLAN_ID>'
uci set network.wan.proto='pppoe'
uci set network.wan.username='<ISP_USER>'
uci set network.wan.password='<ISP_PASS>'
uci set network.wan.ipv6='auto'
uci set network.wan.mtu='1480'

# Optional: clone subscriber MAC onto the router WAN VLAN device (not GR6011 br-lan)
# uci set network.wan_dev=device
# uci set network.wan_dev.name='<WAN_DEV>.<VLAN_ID>'
# uci set network.wan_dev.macaddr='<WAN_MAC>'

# DHCPv6-PD client for ISP IPv6 prefix delegation
uci set network.wan6=interface
uci set network.wan6.device='@wan'
uci set network.wan6.proto='dhcpv6'
uci set network.wan6.reqaddress='try'
uci set network.wan6.reqprefix='auto'

# 2. Management alias on untagged <WAN_DEV> (no default route / no gateway)
uci set network.onu_mgmt=interface
uci set network.onu_mgmt.device='<WAN_DEV>'
uci set network.onu_mgmt.proto='static'
uci set network.onu_mgmt.ipaddr='192.168.3.2'
uci set network.onu_mgmt.netmask='255.255.255.0'
uci set network.onu_mgmt.defaultroute='0'

uci commit network && /etc/init.d/network reload
```

Assign `onu_mgmt` to its own firewall zone (or the `wan` zone with outbound access from `lan` only and `input`/`forward` dropped from outside) so your LAN hosts can reach `192.168.3.1` only if intended. If your ISP binds PPPoE, disable `wan` on any other router first.

### 4.3 On-Demand `pon-track --jsonl` Polling (Zero ONU History)

`hl-mc` keeps **zero** historical telemetry on flash or RAM. Poll live schema-v1 JSONL directly from the BPI-R3 whenever you want diagnostics or external graphing:

Exact `pon-track` CLI flags: `pon-track [-w [SEC]] [-c] [-j|--jsonl]`

```sh
# Single JSONL snapshot from BPI-R3:
ssh root@192.168.3.1 pon-track --jsonl

# Lightweight polling loop (writes history to the router/collector, never the ONU):
while true; do
  ssh -o BatchMode=yes -o ConnectTimeout=5 root@192.168.3.1 'pon-track --jsonl' \
    >> /tmp/pon-metrics.jsonl || echo "poll failed at $(date -Iseconds)" >&2
  sleep 30
done
```

Top-level JSONL keys (`schema: 1`):
- `sys`: `uptime_s`, `load1`/`5`/`15`, `mem_*_kb`, `slab_kb`, `cpu_*`, `eth_irq`, `eth_c0`/`c1`, `irq_err`
- `thermal`: `soc_mc`, `bosa_mc`
- `optics`: `has_ddm`, `temp_mc`, `vcc_mv`, `bias_ma`, `tx_uw`, `rx_uw`, `tx_dbm_x10`, `rx_dbm_x10`
- `pon`: `mode`, `sds_cfg`, `llid0`, `sidvalid`, `laser`, `signal_detect`, `rx_sync`, `rx_state`, `oam_up`, `fec_corr`/`uncorr`, `crc8`, `disc`, `oam_rx`/`tx`(+`drop`)
- `oamd`: `present`, `state`, `ctc_version`, `auth`, `reg`, `dereg`, `los`, `oam_lost`, `drv_err`
- `net`: `pon0`, `lan1` (and `eth0` if present), each with `state`, `speed`, `duplex`, `rx_*`, `tx_*`

### 4.4 Stage 1 Exit Criteria

- [ ] `pon-track --jsonl` shows `"oam_up":1`, `"signal_detect":1`, `"rx_sync":1`, and healthy `rx_dbm_x10`/`tx_dbm_x10`.
- [ ] `pppoe-wan` acquires IPv4 and `wan6` acquires an IPv6 prefix on BPI-R3.
- [ ] Both IPv4 and IPv6 traffic pass cleanly with `mtu='1480'` (no PMTU stalls).
- [ ] `ssh root@192.168.3.1` works via `onu_mgmt` (`192.168.3.2/24`) and is unreachable from WAN.
- [ ] Cold power-cycle of DG-GR6011 recovers link, OAM, and PPPoE automatically.

---

## 5. Stage 2 Cutover — Mercusys MR90X (OpenWrt)

Once Stage 1 passes on BPI-R3 (and `hl-mc` is configured with the live-verified ASIC-offloaded L2 bypass in [`MEDIA-CONVERTER-L2-BYPASS.md`](MEDIA-CONVERTER-L2-BYPASS.md#4-uci-configuration-snippets)), cut over your production **Mercusys MR90X** OpenWrt router.

### 5.1 Placeholders to Fill Before Running

| Placeholder | Meaning |
|---|---|
| `<MR90X_WAN_DEV>` | Physical OpenWrt WAN netdev on Mercusys MR90X (check `ip -br link` / `uci show network`, e.g., `wan` or `eth1`) |
| `<ISP_VLAN>` | ISP Internet 802.1Q VLAN ID (e.g., `202`) |
| `<VOIP_VLAN>` | Optional ISP VoIP 802.1Q VLAN ID (e.g., `1831`; omit Section 4 of the snippet if unused) |
| `<BSNL_USER>` / `<BSNL_PASS>` | ISP PPPoE subscriber username and password |
| `<WAN_MAC>` / `<VOIP_MAC>` | Optional subscriber MAC clones (only uncomment if your ISP binds PPPoE or VoIP DHCP to a specific MAC) |

### 5.2 Copy-Paste MR90X OpenWrt UCI Snippet

This configures:
- **RFC 4638 baby-jumbo MTU** (`1508` B on `<MR90X_WAN_DEV>` and `<MR90X_WAN_DEV>.<ISP_VLAN>`, `1500` B L3 MTU on `pppoe-wan`; prerequisite: `lan1` and `pon0` set to `mtu='1508'` on `hl-mc`)
- **Dual-stack PPPoE (`wan` + `wan6`)** on `<MR90X_WAN_DEV>.<ISP_VLAN>`
- **Optional VoIP DHCP VLAN (`voip`)** on `<MR90X_WAN_DEV>.<VOIP_VLAN>` (`defaultroute='0'`, `peerdns='0'`)
- **ONU Management alias (`onu_mgmt`)** on untagged `<MR90X_WAN_DEV>` at **`192.168.3.2/24` with NO default gateway** (`defaultroute='0'`, `peerdns='0'`) and a dedicated LAN-only firewall zone

```sh
# === Replace placeholders before pasting on Mercusys MR90X ===
WAN_DEV='<MR90X_WAN_DEV>'
ISP_VLAN='<ISP_VLAN>'
VOIP_VLAN='<VOIP_VLAN>'
BSNL_USER='<BSNL_USER>'
BSNL_PASS='<BSNL_PASS>'

# 1. RFC 4638 baby-jumbo L2 MTU (1508 B) on physical WAN & tagged ISP VLAN
uci -q delete network.wan_phys
uci set network.wan_phys=device
uci set network.wan_phys.name="${WAN_DEV}"
uci set network.wan_phys.mtu='1508'

uci -q delete network.wan_isp_vlan
uci set network.wan_isp_vlan=device
uci set network.wan_isp_vlan.type='8021q'
uci set network.wan_isp_vlan.ifname="${WAN_DEV}"
uci set network.wan_isp_vlan.vid="${ISP_VLAN}"
uci set network.wan_isp_vlan.name="${WAN_DEV}.${ISP_VLAN}"
uci set network.wan_isp_vlan.mtu='1508'
# Uncomment only if your ISP binds PPPoE to a registered MAC:
# uci set network.wan_isp_vlan.macaddr='<WAN_MAC>'

# 2. Internet PPPoE (RFC 4638 MTU 1500; fall back to '1492' or '1480' if BRAS rejects MRU 1500)
uci set network.wan=interface
uci set network.wan.device="${WAN_DEV}.${ISP_VLAN}"
uci set network.wan.proto='pppoe'
uci set network.wan.username="${BSNL_USER}"
uci set network.wan.password="${BSNL_PASS}"
uci set network.wan.ipv6='auto'
uci set network.wan.mtu='1500'

# 3. DHCPv6-PD client over PPPoE
uci set network.wan6=interface
uci set network.wan6.device='@wan'
uci set network.wan6.proto='dhcpv6'
uci set network.wan6.reqaddress='try'
uci set network.wan6.reqprefix='auto'

# 4. Optional VoIP VLAN (DHCP lease only; no default route or DNS override)
uci -q delete network.wan_voip_vlan
uci set network.wan_voip_vlan=device
uci set network.wan_voip_vlan.type='8021q'
uci set network.wan_voip_vlan.ifname="${WAN_DEV}"
uci set network.wan_voip_vlan.vid="${VOIP_VLAN}"
uci set network.wan_voip_vlan.name="${WAN_DEV}.${VOIP_VLAN}"
# Uncomment only if your ISP binds VoIP DHCP to a registered MAC:
# uci set network.wan_voip_vlan.macaddr='<VOIP_MAC>'

uci -q delete network.voip
uci set network.voip=interface
uci set network.voip.device="${WAN_DEV}.${VOIP_VLAN}"
uci set network.voip.proto='dhcp'
uci set network.voip.defaultroute='0'
uci set network.voip.peerdns='0'

# 5. ONU Management subnet (192.168.3.2/24 on untagged WAN, NO default gateway)
uci -q delete network.onu_mgmt
uci set network.onu_mgmt=interface
uci set network.onu_mgmt.device="${WAN_DEV}"
uci set network.onu_mgmt.proto='static'
uci set network.onu_mgmt.ipaddr='192.168.3.2'
uci set network.onu_mgmt.netmask='255.255.255.0'
uci set network.onu_mgmt.defaultroute='0'
uci set network.onu_mgmt.peerdns='0'

# 6. Firewall isolation: allow LAN -> onu_mgmt only, block WAN/ONU -> router
uci -q delete firewall.onu_mgmt_zone
uci set firewall.onu_mgmt_zone=zone
uci set firewall.onu_mgmt_zone.name='onu_mgmt'
uci add_list firewall.onu_mgmt_zone.network='onu_mgmt'
uci set firewall.onu_mgmt_zone.input='REJECT'
uci set firewall.onu_mgmt_zone.output='ACCEPT'
uci set firewall.onu_mgmt_zone.forward='REJECT'
uci set firewall.onu_mgmt_zone.masq='1'

uci -q delete firewall.lan_to_onu_mgmt
uci set firewall.lan_to_onu_mgmt=forwarding
uci set firewall.lan_to_onu_mgmt.src='lan'
uci set firewall.lan_to_onu_mgmt.dest='onu_mgmt'

uci commit network
uci commit firewall
/etc/init.d/network reload
/etc/init.d/firewall reload
```

> **RFC 4638 MTU fallback:** After PPPoE comes up, verify `ip link show pppoe-wan` reports `mtu 1500` and test DF packets with `ping -c 5 -M do -s 1472 192.0.2.1` (substitute a reachable IPv4 peer). If your ISP BRAS caps PPPoE MRU below `1500`, run `uci set network.wan.mtu='1492'` (or `'1480'` if you observe PMTU blackholes), `uci commit network`, and `/etc/init.d/network reload`.

### 5.3 Recommended MR90X OpenWrt Package List & Services (`apk-mbedtls`)

```text
apk-mbedtls base-files ca-bundle dnsmasq dropbear firewall4 fitblk fstools kmod-crypto-hw-safexcel kmod-gpio-button-hotplug kmod-leds-gpio kmod-nft-offload libc libgcc libustream-mbedtls logd mtd netifd nftables odhcp6c odhcpd-ipv6only ppp ppp-mod-pppoe procd-ujail uboot-envtools uci uclient-fetch urandom-seed urngd wpad-mbedtls kmod-mt7915e kmod-mt7986-firmware mt7986-wo-firmware luci luci-app-attendedsysupgrade owut sqm-scripts luci-app-sqm kmod-sched-cake tc-full https-dns-proxy luci-app-https-dns-proxy luci-app-commands ttyd luci-app-ttyd etherwake luci-app-wol kmod-wireguard wireguard-tools luci-proto-wireguard ip-full iperf3 curl tcpdump-mini luci-app-nlbwmon irqbalance luci-app-irqbalance chrony-nts umdns bash nano htop mosquitto-client-ssl mosquitto-ssl libmosquitto-ssl
```

- **Hostname & local discovery:** Set `system.@system[0].hostname='mr90x'`; `dnsmasq` serves `*.lan` (`expandhosts='1'`, `domain='lan'`, `local='/lan/'`) and `umdns` serves zero-config `mr90x.local` / `*.local`.
- **Time server (`chrony-nts`):** Disable `sysntpd` so UDP `123` never collides; use India Stratum 1 + NTS atomic Stratum 1 peers, omit `rtcsync` (no battery-backed RTC on MR90X), keep `logdir /var/log/chrony` in RAM, and serve LAN/IoT (`allow 192.168.0.0/16`, `fc00::/7`, `fe80::/10`, `2000::/3`).
- **SQM/CAKE & `nlbwmon`:** Keep `firewall4` HW/SW flow offloading **OFF** when CAKE is enabled; do not mix `tc-tiny` with `tc-full`; point `nlbwmon` `database_directory` to `/tmp/nlbwmon` to avoid UBI flash wear.
- **Local MQTT + WebSockets (`mosquitto-ssl`):** Verify `libwebsockets-openssl` / `MOSQUITTO_LWS` is compiled in before enabling `listener 8083` + `protocol websockets` (alongside `listener 1883`, auth enabled, no anonymous LAN exposure).
- **2.4 GHz & 5 GHz tuning (range + compatibility + security):** Country `IN`; 2.4 GHz **`HT20`**, fixed channel `1`/`6`/`11`, `sae-mixed` + `ieee80211w='1'` (or a dedicated `psk2` IoT SSID for legacy ESP devices); 5 GHz **`HE80`**, non-DFS channel `149` (or `36` — check `iw phy` allowed TX power in `IN`), `sae-mixed` + `ieee80211w='1'` (or `sae` + `ieee80211w='2'`), `legacy_rates='0'`.
- **IPv4 + IPv6:** `wan` (`pppoe`, `ipv6='auto'`), `wan_6` (`dhcpv6` on `@wan`), `lan` (`ip6assign='60'`, `ra='server'`, `dhcpv6='server'`, `ra_slaac='1'`, `ra_flags='managed-config' 'other-config'`).

### 5.4 Zero-SSH HTTP Telemetry, `onu-mon.html` & `onu-sync`

`hl-mc` (`master@7809812` / CI `52070294784` or newer) runs read-only **`pon-track --serve 192.168.3.1:9100`** (`~13 ms` direct HTTP, zero Dropbear polling spam) and keeps **zero** history on flash or RAM. Deploy [`ONU-MON-WEB.md`](ONU-MON-WEB.md) onto MR90X:

```sh
# 1. Direct JSONL check from MR90X (zero SSH):
curl -fsS http://192.168.3.1:9100/metrics

# 2. Configure /etc/onu-mon.conf (chmod 0600) to use HTTP fast path:
#    ONU_URL=http://192.168.3.1:9100/metrics

# 3. Install /usr/sbin/onu-sync + /etc/hotplug.d/iface/99-onu-wan-led + hourly cron:
#    0 * * * * /usr/sbin/onu-sync auto
#    Mirrors active WAN LED (pon0 tx rx 150 ms) and pushes valid UTC epoch (>= 1700000000).
```

> **Router companion tips (MR90X / OpenWrt `25.12+`):**
> - **Per-SSID `tc` + `CAKE` shaping:** Match AP netdevs dynamically by SSID (`iw dev`) using `root cake` on egress (client download) and `ingress -> mirred -> ifb-*` `cake` on ingress (client upload), re-applied via `/etc/hotplug.d/net/` on `wifi reload`.
> - **Isolated guest Wi-Fi + separate DoH:** Put `guest` on an IPv4-only bridge (`ipv6='0'`), set `https-dns-proxy.config.dnsmasq_config_update='-'` (**not** `'0'`, which targets `dhcp.@dnsmasq[0]` / LAN!), run a dedicated DoH port (`5055`), and run a second `dnsmasq` instance with `localuse='0'` and `notinterface='loopback'` bound strictly to `guest` (forwarding to `wan` only, rejecting RFC1918 incl. `192.168.3.1`, IPv6, DoT `853`, public DoH, and VPN ports).
> - **Maintenance & backup:** Keep the daily `06:00` PPPoE redial (safe — L3 above EPON leaves `LLID0` & `0.500` untouched) and outage-aware **MR90X-only** weekly Monday `06:00` reboot, while **pausing automated DG-GR6011 weekly reboots temporarily** until the `1:1` vs. `1:2` `NOT_FORCE_RPT` root-cause fix lands (see [`GR6011-RESILIENCE-PLAN.md`](GR6011-RESILIENCE-PLAN.md)). List all custom scripts, hotplug hooks, keys, crontabs, `/etc/mosquitto/*`, `/etc/chrony/chrony.conf`, `/etc/onu-mon.conf`, and `/www/onu-mon.html` in **`/etc/sysupgrade.conf`** so `sysupgrade -b` / LuCI backups restore everything in one shot (reinstall/bake the same `apk` package list via `owut` or Firmware Selector).

### 5.5 MR90X Cutover Checklist

- [ ] **Back up current MR90X config:** `sysupgrade -b /tmp/mr90x-backup.tar.gz` and copy it off the router.
- [ ] **Confirm `<MR90X_WAN_DEV>`:** Run `ip -br link` and `uci show network` on MR90X to verify the exact physical WAN device name.
- [ ] **Confirm `hl-mc` prerequisites:** Verify DG-GR6011 runs `hl-mc` (`master@7809812` or newer) with ASIC L2 bypass (`vlan_filtering=1`), `mtu='1508'` on `lan1`/`pon0`, `<ISP_VLAN>` (and optional `<VOIP_VLAN>`) tagged on `lan1:t` + `pon0:t` (`local='0'`), management VLAN `1` on `lan1:u*` only, `pon-track --serve` listening on `192.168.3.1:9100`, and a **root password set**.
- [ ] **Stop previous PPPoE dialer:** Disable `wan` on BPI-R3 (or previous router) so only one router dials `<BSNL_USER>`.
- [ ] **Move Ethernet patch cable:** Connect DG-GR6011 `lan1` directly to the Mercusys MR90X physical WAN port.
- [ ] **Apply Section 5.2 UCI snippet** on MR90X with real values substituted for `<MR90X_WAN_DEV>`, `<ISP_VLAN>`, `<VOIP_VLAN>`, `<BSNL_USER>`, and `<BSNL_PASS>`.
- [ ] **Deploy `onu-mon.html` + `ONU_URL` + `onu-sync` + hourly cron** per [`ONU-MON-WEB.md`](ONU-MON-WEB.md).
- [ ] **Check all 6 front-panel LEDs on DG-GR6011:** `POWER` solid green, `PON` solid green, `LOS` off, `WAN` blinking green (`pon0 tx rx 150 ms`), `LAN` solid/blinking green (`lan1 link tx 150 ms`), `FXS/PHONE` blinking green on upload (`lan1 rx 150 ms`).
- [ ] **Verify L3 WAN + RFC 4638 MTU:** Confirm `pppoe-wan` acquires IPv4, `wan6` acquires IPv6 PD, optional `voip` acquires a DHCP lease on `<VOIP_VLAN>`, and DF ping passes (`-s 1472` for MTU `1500`, or `-s 1464`/`-s 1452` if using fallback MTU).
- [ ] **Verify HTTP telemetry & zero SSH spam:** Confirm `curl -fsS http://192.168.3.1:9100/metrics` and `http://mr90x.lan/onu-mon.html` show `"oam_up":1`, `"dereg":0`, `"fec_corr":0`, `"crc8":0`.
- [ ] **Verify isolation:** Confirm `ip route` shows no default gateway via `192.168.3.0/24` and that `192.168.3.1:22` and `192.168.3.1:9100` are unreachable from the WAN side.
- [ ] **Cold power-cycle test:** Power-cycle DG-GR6011 and MR90X simultaneously and confirm unattended recovery of EPON OAM, PPPoE IPv4/IPv6, VoIP DHCP, `onu-sync` WAN LED + UTC clock, and HTTP telemetry.

---

## 6. Installer Audit Findings (Known Bugs — Not Yet Patched)

During unit-test auditing of the installer helpers, the following real issues were found (production files left untouched in this task):

| File | Location | Issue / Impact |
|---|---|---|
| `tools/gr6011_install.py` | `_preflight()` (L112–129) | Does not check free RAM, `/dev/mtd4`/`/dev/mtd5` char devices, or chip ID, despite docstring (L10) claiming chip/MTD/env/RAM checks. |
| `tools/gr6011_install.py` | `_preflight()` (L118–123) | Uses substring checks (`"b4100000" not in img0`, `"=1" not in valid1`); values such as `sw_valid1=10` or `img0_kernel=b41000001` would pass. |
| `tools/gr6011_install.py` | `_preflight()` (L124–127) | `ls /bin/flash_erase /bin/nc /bin/md5sum /bin/nv` does not strip the echoed command line from `shell_run()`. Over an echoing Telnet PTY, missing tools can false-pass (and executability `-x` is not checked). |
| `tools/gr6011_install.py` | `_flash_part_telnet()` (L85–90) | On TCP worker error (`err`), any partial `/tmp/part_*.bin` is not deleted (unlike MD5 mismatch on L93); `th.join(timeout=65)` does not check `th.is_alive()` before calling `md5sum`. |
| `tools/gr6011_install.py` | `cmd_install_telnet()` (L150, L161) | Return codes from `nv setenv` are not checked before issuing `reboot`. |
| `tools/gr6011_install.py` | `cmd_install_telnet()` (L148–151) | With `--dry-run` on `root=31:5`, prints `"Pivoting cleanly to slot 1 (r1)..."` even though no pivot command is executed. |
| `tools/gr6011_install.py` | `_connect_shell()` (L46) | Return value of `tn.read_until([rb"#\s*$", rb"\$\s*$"])` after `enterlinuxshell` is ignored (subsequent `_preflight()` fails safely if shell was not reached). |
| `tools/gr6011_install.py` | Docstring (L12–13) | States `mtd4` gets up to 3 readback retries; actually both `mtd5` and `mtd4` get 3 attempts via `_flash_part_telnet()`. |
| `tools/gr6011_make_webui_tar.py` | Docstring (L11–12) vs `INSTALL_FWU_SH_TMPL` (L172–178) | Docstring claims explicit `RTL9603CVD` / `0x96032000` hardware verification, but `fwu.sh` checks only `mtd4/5/6`, `img0_kernel`, `sw_valid1`, and RAM (relying on `fwu_ver` tags for hardware match). |
| `tools/gr6011_make_webui_tar.py` | `INSTALL_FWU_SH_TMPL` (L126–133) | Falls back from `MemAvailable` to `MemFree` on older kernels (conservative/safe, but may abort if reclaimable cache leaves `MemFree < 10240 KiB`). |
| `tools/gr6011_make_webui_tar.py` | `INSTALL_FWU_SH_TMPL` (L238–244) | After `mtd4` verification succeeds, `nv setenv` failures only log a warning and still write `0` to `/var/firmware_upgrade_status` and `exit 0`. |
