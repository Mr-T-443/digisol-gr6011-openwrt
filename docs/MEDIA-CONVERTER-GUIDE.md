# DIGISOL DG-GR6011 Media Converter Guide (`hl-mc`)

`hl-mc` (`openwrt-port/config/gr6011-media-converter.config`) is the ultra-lean **pure Layer-2 EPON-to-Ethernet media converter** edition. It strips LuCI/HTTP, firewall/`nftables`/conntrack, DHCP/DNS, PPPoE, IPv6 RA/DHCP clients, VoIP/FXS, SQM, DoH, Chrony, MQTT, `sysntpd`, `iperf3`, and `ustp`, keeping only:

- `rtl9603d-pon` + `oamd` (EPON optical/OAM stack)
- GN25L95 DDM optical sensors
- Dropbear SSH (bound strictly to untagged `lan1`)
- `pon-track` (including `-j` / `--jsonl` schema v1 output)
- `ethtool` and `kmod-gpio-button-hotplug` (`log_size='32'`)

Your main OpenWrt router handles all L3 routing, VLAN tagging, PPPoE, IPv4/IPv6, DHCP, DNS, and firewalling.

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

For tagged vs untagged L2 bridge UCI setup on `pon0`/`lan1`, see [`BRIDGE-MODE.md`](BRIDGE-MODE.md).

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

## 5. Stage 2 Migration Checklist — Mercusys MR90X (OpenWrt)

Once Stage 1 passes on BPI-R3, move the tested WAN configuration to the Mercusys MR90X:

- [ ] Back up current MR90X OpenWrt config (`sysupgrade -b`).
- [ ] Note the exact physical WAN device name on MR90X (it may differ from BPI-R3's `<WAN_DEV>`).
- [ ] Disconnect/disable PPPoE on BPI-R3 so only one router dials the ISP session.
- [ ] Move the Ethernet cable from DG-GR6011 `lan1` to MR90X's WAN port.
- [ ] Apply the verified `wan` (`<MR90X_WAN_DEV>.<VLAN_ID>`, PPPoE, `mtu='1480'`, optional MAC clone) and `wan6` (`dhcpv6`) UCI config on MR90X.
- [ ] Add `onu_mgmt` static alias `192.168.3.2/24` (`defaultroute='0'`) on untagged `<MR90X_WAN_DEV>` with LAN-only/restricted firewall policy.
- [ ] Verify IPv4 + IPv6 connectivity, DNS, and PMTU from a LAN client behind MR90X.
- [ ] Confirm `ssh root@192.168.3.1 pon-track --jsonl` succeeds from MR90X (copy SSH key if polling unattended).
- [ ] Verify WAN-side isolation (confirm `192.168.3.1:22` is not reachable or routed from the public WAN interface).
- [ ] Power-cycle both DG-GR6011 and MR90X simultaneously and verify unattended recovery.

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
