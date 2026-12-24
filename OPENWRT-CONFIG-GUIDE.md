# DIGISOL DG-GR6011 OpenWrt Configuration Guide (Public Reference)

This guide covers clean, from-scratch configuration of **DIGISOL DG-GR6011** OpenWrt editions (`realtek/rtl960x`, `Linux 6.18.68`, `mips_24kc_musl` BE). All ISP values, credentials, phone numbers, MAC addresses, and internal VoIP subnets below are **placeholders** — replace them with your own ISP details and keep your private notes strictly outside Git.

> **Important warnings**
> - **GPON is early stage and untested.** Only **EPON** is verified on live silicon.
> - **Onboard FXS (RJ11 phone port) is experimental** and fragile. For reliable voice calling, use **`gui-rb-voip-nofxs` (`gui-v-nofxs`)**, which ships **`siproxd`** (`MAX_CLIENTS=32`, plain SIP over UDP, zero ISP SIP credentials stored on the router).[^tls]
> - Keep optical TX (`gr6011.pon.laser`) at **`0`** until fiber or an optical attenuator is connected.
> - Never write to `boot`, `env`, `env2`, `config` (`mtd3`), or `opt3`, and never run `saveenv`.

[^tls]: Slim builds use plain **SIP over UDP** by default; TLS/SRTP libraries are not bundled to save flash and RAM.

---

## 1. Choose Your Edition (5 Clean Editions)

| # | Spec | Artifact Name | Short Name | Voice / Extras | Best For |
|---:|---|---|---|---|---|
| **1** | `gui+sqm+doh+rb+chr+voip+nofxs+pon` | **`gui-rb-voip-nofxs`** *(recommended)* | `gui-v-nofxs` | `siproxd` (`MAX_CLIENTS=32`) + SQM `90/90` + DoH + Chrony | Most users (GUI + PPPoE + calling via softphones/IP phones) |
| **2** | `gui+sqm+doh+rb+chr+voip+fxs+pon` *(AIO)* | **`gui-rb-aio-fxs`** *(exp.)* | `gui-aio-fxs` | `baresip` + FXS *(exp.)* + SQM `90/90` + DoH + Chrony | Testing experimental onboard RJ11 phone port with full router stack |
| **3** | `gui+pon+rb` | `gui-rb-bare` | `gui-pon-rb` | None (bare GUI router) | Lean GUI router without VoIP/SQM/DoH/Chrony |
| **4** | `gui+pon+b` | `gui-bridge` | `gui-pon-b` | None (GUI bridge only, no `fw4`) | Bridge behind your own router while keeping web ONU status |
| **5** | `hl+pon+bridge` | `headless-bridge-bare` | `hl-pon-bridge` | None (headless bridge only, no `fw4`) | Minimum RAM/flash pure EPON bridge |

---

## 2. Placeholder Values Checklist

Collect these from your ISP or existing working router before starting:

| Placeholder | Example Format | Notes |
|---|---|---|
| `<EPON_MAC_CLONE>` | `xx:xx:xx:xx:xx:01` | ONU device/OAM MAC (used on `pon0` / `gr6011.pon.epon_mac`) |
| `<WAN_PPPOE_MAC>` | `xx:xx:xx:xx:xx:02` | PPPoE VLAN MAC (keep distinct from `<EPON_MAC_CLONE>` if ISP binds both) |
| `<VOIP_MAC>` | `xx:xx:xx:xx:xx:03` | Distinct VoIP VLAN MAC on `pon0.<VOIP_VLAN_ID>` (stock units typically assign 3 consecutive MACs: device/EPON, PPPoE, VoIP) |
| `<WAN_VLAN_ID>` / `<WAN_VLAN_PRI>` | `202` / `0` | Internet 802.1Q VLAN ID and 802.1p priority |
| `<PPPOE_USERNAME>` / `<PPPOE_PASSWORD>` | ISP login | Leave blank for bridge-only setups |
| `<PPPOE_SERVICE>` | `isp-service` | Optional PPPoE service name (leave blank if unused) |
| `<VOIP_VLAN_ID>` / `<VOIP_VLAN_PRI>` | `1831` / `0` | Optional VoIP 802.1Q VLAN ID and 802.1p priority |
| `<SIP_REGISTRAR_HOST>` / `<SIP_PORT>` | `sip.example.invalid` / `5060` | ISP SIP server hostname/port |
| `<VOIP_DNS_DOMAIN>` | `voip.example.invalid` | Domain suffix for split-DNS on the VoIP VLAN |
| `<VOIP_EXTRA_CIDRS>` | `<VOIP_CIDR_1> <VOIP_CIDR_2>` | Optional static CIDRs reachable via the VoIP gateway |
| `<LAN_SUBNET_CIDR>` | `192.168.3.0/24` | Router LAN subnet allowed to register via `siproxd` |
| `<MQTT_BIND_IP>` | `192.168.3.1` | LAN IPv4 bind address for Mosquitto (or `0.0.0.0`; `fw4` blocks `wan`/`voip`) |
| `<MQTT_PORT>` / `<MQTT_WS_PORT>` | `1883` / `9001` | MQTT TCP and WebSocket listener ports (blank WS disables WebSockets) |
| `<MQTT_USER>` / `<MQTT_PASS>` | IoT client login | Stored `0600 mosquitto:mosquitto` plaintext (`WITH_TLS=OFF`, no OpenSSL) |

Default router LAN address after factory reset (`sysupgrade -n`): **`192.168.3.1/24`**. Wait ~45–60 seconds on first boot while JFFS2 formats `/overlay` on `/dev/mtdblock7`, then verify `mount | grep overlay` shows `/dev/mtdblock7` (reboot once if still on `tmpfs`).

---

## 3. Method A — Interactive Setup Wizard (`gr6011-setup`)

SSH into the router (`ssh root@192.168.3.1`) and run:

```sh
gr6011-setup
```

The wizard prompts for:
1. WAN PPPoE MAC (`<WAN_PPPOE_MAC>`) — distinct from `epon_mac`.
2. PPPoE username, password, optional service name (or leave blank for L2 bridge mode).
3. Internet VLAN ID and 802.1p priority.
4. Optional VoIP setup (on `siproxd` builds, configures zero-credential proxy on `pon0.<VOIP_VLAN_ID>` with optional distinct `<VOIP_MAC>`, RTP `7070-7089`, and `fw4` `voip` zone).
5. Optional LAN MQTT + WebSocket broker (`mosquitto-nossl` builds only): bind IP, TCP port (`1883`), WebSocket port (`9001`), anonymous access (`n` default), username, and hidden password.
6. Explicit optical laser opt-in (`laser=1` only with fiber or an attenuator attached).

All sensitive config files are locked to mode `0600` automatically.

---

## 4. Method B — Manual CLI / UCI Configuration (Router + `siproxd` Editions)

This applies cleanly to **`gui-rb-voip-nofxs` (`gui-v-nofxs`)** after a factory reset.

### 4.1 EPON Identity & Laser (Keep Distinct MACs)

```sh
uci set gr6011.pon=pon
uci set gr6011.pon.mode='epon'
uci set gr6011.pon.epon_mac='<EPON_MAC_CLONE>'
uci set gr6011.pon.wan_mac='<WAN_PPPOE_MAC>'
set gr6011.pon.voip_mac='<VOIP_MAC>'
uci set gr6011.pon.topology='pppoe'
uci set gr6011.pon.laser='1'   # ONLY with fiber/attenuator connected
uci commit gr6011
chmod 600 /etc/config/gr6011
```

### 4.2 Dual-Stack Internet VLAN (PPPoE IPv4 + IPv6 PD)

```sh
uci batch <<'EOF'
set network.pon=interface
set network.pon.device='pon0'
set network.pon.proto='none'
set network.pon.auto='1'

set network.pon0_wan=device
set network.pon0_wan.type='8021q'
set network.pon0_wan.ifname='pon0'
set network.pon0_wan.vid='<WAN_VLAN_ID>'
set network.pon0_wan.name='pon0.<WAN_VLAN_ID>'
set network.pon0_wan.macaddr='<WAN_PPPOE_MAC>'
delete network.pon0_wan.egress_qos_mapping
add_list network.pon0_wan.egress_qos_mapping='0:<WAN_VLAN_PRI>'

set network.wan=interface
set network.wan.device='pon0.<WAN_VLAN_ID>'
set network.wan.proto='pppoe'
set network.wan.username='<PPPOE_USERNAME>'
set network.wan.password='<PPPOE_PASSWORD>'
set network.wan.service='<PPPOE_SERVICE>'
set network.wan.ipv6='auto'
set network.wan.keepalive='5 5'
set network.wan.peerdns='1'   # use '0' on -doh / -sqdoh editions
set network.wan.mtu='1480'    # avoids 1488 B PPPoE/VLAN PMTU blackholes (e.g. Tailscale TLS 1.3 timeouts)
set network.wan.defaultroute='1'
set network.wan.auto='1'

set network.lan.ip6assign='60'
delete network.wan6
commit network
EOF
chmod 600 /etc/config/network
```

*(Note: removing any static `network.wan6` lets PPPoE `ipv6='auto'` own dynamic `wan_6` cleanly.)*

### 4.3 VoIP VLAN (DHCP + Split-DNS / Static Routes via Hotplug)

`defaultroute='0'` and `peerdns='0'` keep ISP VoIP routing isolated from regular internet traffic; `/etc/hotplug.d/iface/95-gr6011-voip-routes` reads netifd's inactive DHCP routes/DNS automatically and updates `dnsmasq` split-DNS plus `siproxd`.

```sh
uci batch <<'EOF'
set network.pon0_voip=device
set network.pon0_voip.type='8021q'
set network.pon0_voip.ifname='pon0'
set network.pon0_voip.vid='<VOIP_VLAN_ID>'
set network.pon0_voip.name='pon0.<VOIP_VLAN_ID>'
set network.pon0_voip.macaddr='<VOIP_MAC>'
delete network.pon0_voip.egress_qos_mapping
add_list network.pon0_voip.egress_qos_mapping='0:<VOIP_VLAN_PRI>'

set network.voip=interface
set network.voip.device='pon0.<VOIP_VLAN_ID>'
set network.voip.proto='dhcp'
set network.voip.defaultroute='0'
set network.voip.peerdns='0'
commit network

set gr6011.voip=voip
set gr6011.voip.dns_domain='<VOIP_DNS_DOMAIN>'
set gr6011.voip.routes='<VOIP_EXTRA_CIDRS>'
set gr6011.voip.bind_sip='0'
commit gr6011
EOF
chmod 600 /etc/config/network /etc/config/gr6011
```

### 4.4 Firewall4 (`fw4` Fail-Closed Defaults + `voip` Zone)

```sh
uci batch <<'EOF'
set firewall.@defaults[0].syn_flood='1'
set firewall.@defaults[0].input='REJECT'
set firewall.@defaults[0].output='ACCEPT'
set firewall.@defaults[0].forward='REJECT'

set firewall.voip=zone
set firewall.voip.name='voip'
delete firewall.voip.network
add_list firewall.voip.network='voip'
set firewall.voip.input='REJECT'
set firewall.voip.output='ACCEPT'
set firewall.voip.forward='REJECT'
set firewall.voip.masq='0'

set firewall.voip_dhcp=rule
set firewall.voip_dhcp.name='Allow-VoIP-DHCP-Renew'
set firewall.voip_dhcp.src='voip'
set firewall.voip_dhcp.proto='udp'
set firewall.voip_dhcp.dest_port='68'
set firewall.voip_dhcp.family='ipv4'
set firewall.voip_dhcp.target='ACCEPT'

set firewall.voip_sip_rtp=rule
set firewall.voip_sip_rtp.name='Allow-VoIP-SIP-RTP'
set firewall.voip_sip_rtp.src='voip'
set firewall.voip_sip_rtp.proto='udp'
set firewall.voip_sip_rtp.dest_port='<SIP_PORT> 7070-7089'
set firewall.voip_sip_rtp.target='ACCEPT'
commit firewall
EOF
```

### 4.5 Configure `siproxd` (`MAX_CLIENTS=32`, Zero ISP Creds on Router)

```sh
touch /etc/config/siproxd
uci batch <<'EOF'
set siproxd.general=siproxd
set siproxd.general.interface_inbound='lan'
set siproxd.general.interface_outbound='voip'
set siproxd.general.sip_listen_port='<SIP_PORT>'
set siproxd.general.rtp_proxy_enable='1'
set siproxd.general.rtp_port_low='7070'
set siproxd.general.rtp_port_high='7089'
set siproxd.general.rtp_timeout='300'
set siproxd.general.rtp_dscp='46'
set siproxd.general.default_expires='600'
set siproxd.general.silence_log='1'
set siproxd.general.hosts_allow_reg='<LAN_SUBNET_CIDR>'
commit siproxd
EOF
chmod 600 /etc/config/siproxd
```

### 4.6 Enforce `0600` Permissions & Start Services

```sh
for f in /etc/config/gr6011 /etc/config/network /etc/config/siproxd /etc/config/baresip /etc/config/dropbear /etc/baresip/config /etc/baresip/accounts; do
  [ -f "$f" ] && chmod 600 "$f"
done

/etc/init.d/gr6011-tune start
/etc/init.d/network reload
/etc/init.d/odhcpd enable && /etc/init.d/odhcpd restart
/etc/init.d/firewall enable && /etc/init.d/firewall reload
/etc/init.d/oamd enable && /etc/init.d/oamd restart
/etc/init.d/siproxd enable && /etc/init.d/siproxd restart
```

---

## 5. Method C — LuCI Web GUI (`gui-rb-voip-nofxs` / `gui-v-nofxs`)

Open `http://192.168.3.1`:
1. **Network → Interfaces → Devices:** Add two **802.1Q VLAN** devices on `pon0` for `<WAN_VLAN_ID>` (setting MAC `<WAN_PPPOE_MAC>` and egress QoS `0:<WAN_VLAN_PRI>`) and `<VOIP_VLAN_ID>` (egress QoS `0:<VOIP_VLAN_PRI>`).
2. **Network → Interfaces:**
   - Edit `wan` → Protocol **PPPoE**, device `pon0.<WAN_VLAN_ID>`, fill `<PPPOE_USERNAME>`, `<PPPOE_PASSWORD>`, optional `<PPPOE_SERVICE>`, enable IPv6 `auto`.
   - Add `voip` → Protocol **DHCP client**, device `pon0.<VOIP_VLAN_ID>`, uncheck **Use default gateway** and **Use DNS servers advertised by peer**.
3. **Network → Firewall:** Confirm default policy is **Input: reject**, **Forward: reject**; add zone `voip` (`input=reject`, `forward=reject`, `output=accept`, masquerade off) and traffic rules allowing UDP `68`, `<SIP_PORT>`, and `7070-7089` from `voip`.
4. **Status → PON / ONU:** Confirm optical power, `oamd` operational state, and `eth0` IRQ affinity.
5. Set `gr6011.pon` (`epon_mac`, `wan_mac`, `laser='1'`), `gr6011.voip` (`dns_domain`, `routes`), and `siproxd` over SSH as shown in Sections 4.1, 4.3, and 4.5 (LuCI does not ship a dedicated `siproxd` form in the slim image).

---

## 6. LAN Softphone / IP Phone Setup (with `siproxd`)

Because `siproxd` holds zero ISP SIP credentials on the router:
- Install your SIP client (e.g., Zoiper or Linphone) on a LAN device inside `<LAN_SUBNET_CIDR>`.
- **Domain / Registrar:** `<SIP_REGISTRAR_HOST>`
- **Outbound Proxy:** `192.168.3.1:<SIP_PORT>` (UDP)
- **Username / Password:** your ISP SIP number and password (stored only on your phone/client).
- **Audio Codecs:** `PCMA` (G.711 A-law) / `PCMU` (G.711 µ-law).
- Only register one active endpoint per SIP account if your ISP rejects duplicate bindings.

---

## 7. Bridge-Only Mode (`headless-bridge-bare` / `b-bare`)

On bridge-only editions (`fw4`, PPPoE, and `dnsmasq` are omitted), keep `pon0` isolated and bridge only the required tagged VLAN sub-interfaces (`pon0.<WAN_VLAN_ID>` ↔ `lan1.<WAN_VLAN_ID>`) to your downstream router. See [`docs/BRIDGE-MODE.md`](docs/BRIDGE-MODE.md) for the complete bridge topology guide.

---

## 8. Experimental Onboard FXS (`*-fxs` Editions)

On `*-fxs` editions, `/dev/rtkfxs0` (`0600`) is single-open and ringing drives `~50–70 Vrms AC`. You must extract the proprietary DXS firmware blobs locally from your own stock flash backup into `/lib/firmware/dxs/` (never commit them to Git). See [`docs/VOIP-SIP-FXS-GUIDE.md`](docs/VOIP-SIP-FXS-GUIDE.md) for full details.

---

## 9. Live Verification Checklist

```sh
# 1. Optical link, OAM & hardware counters
pon-track

# 2. Persistent overlay & memory
mount | grep overlay
df -h /overlay /tmp
free

# 3. Dual-stack IPv4 & IPv6 connectivity
ping -c 3 1.1.1.1
ping -6 -c 3 2606:4700:4700::1111

# 4. VoIP VLAN split-DNS, routes, firewall & siproxd
nslookup <SIP_REGISTRAR_HOST> 127.0.0.1
ip route show
nft list chain inet fw4 input_voip
pidof siproxd
netstat -ulnp | grep siproxd || ss -ulnp | grep siproxd

# 5. Config permissions (must all be -rw-------)
ls -l /etc/config/gr6011 /etc/config/network /etc/config/siproxd /etc/config/dropbear

# 6. Reboot persistence check
reboot
```

After reboot, re-run `pon-track`, verify `mount | grep overlay` still shows `/dev/mtdblock7`, and confirm `siproxd`, dual-stack PPPoE, and `fw4` come back cleanly.

---

## 10. Quick Troubleshooting

| Symptom | Check |
|---|---|
| `pon-track` shows `TX: OFF` | Verify `uci get gr6011.pon.laser` is `1` (only with fiber attached), then restart `gr6011-tune` and `oamd`. |
| PPPoE stays down | Confirm `epon_mac` and `wan_mac` are set properly, VLAN ID/priority match ISP, and `service` is exact. |
| No IPv6 on LAN clients | Confirm `network.wan.ipv6='auto'`, no conflicting static `network.wan6`, `network.lan.ip6assign='60'`, and `odhcpd` is running. |
| `nslookup <SIP_REGISTRAR_HOST>` fails | Check `ifstatus voip`, `gr6011.voip.dns_domain`, and `logread -e gr6011-voip-routes`. |
| Softphone fails to register | Ensure `pidof siproxd` is running, `hosts_allow_reg` matches your LAN CIDR, outbound proxy points to `192.168.3.1:<SIP_PORT>` (UDP), and no competing client is holding the ISP's single binding. |

---

## 11. Built-In Router Extras (`SQM`, `DoH`, `Chrony`, `MQTT+WS`) & `gr6011-tidy`

Both GUI router VoIP editions (**`gui-rb-voip-nofxs`** and **`gui-rb-aio-fxs`**) bundle these preconfigured extras by default (omitted on `gui-rb-bare`, `gui-bridge`, and `headless-bridge-bare`):

- **SQM (`sqm-scripts` + `kmod-sched-cake` + `luci-app-sqm`):** preconfigured at `90/90 Mbps` (`90000`/`90000` kbit/s) on `pppoe-wan` (`layer_cake.qos`, `ethernet` overhead `44`, `tcMPU=64`, flow offloading off). Adjust `sqm.wan.download` / `sqm.wan.upload` to ~90% of your measured line rate.
- **DoH (`https-dns-proxy` + `luci-app-https-dns-proxy`):** preconfigured with dual-stack IPv4+IPv6 **Cloudflare** (`5053`) and **Google** (`5054`), `force_ip_family='auto'`, `noresolv='1'`, `network.wan.peerdns='0'` (no ISP DNS by default), and `notrack_dns='0'`. Per-domain `server=/<VOIP_DNS_DOMAIN>/...` entries added by `95-gr6011-voip-routes` remain intact.
- **Chrony (`chrony`, plain non-NTS, no LuCI app):** disables built-in `sysntpd`, keeps the driftfile in RAM (`/var/run/chrony/chrony.drift`), omits `local stratum` (no hardware RTC on DG-GR6011), uses India Stratum 1/2 + metrology Stratum 1 sources (no leap-smearing providers), and serves **IPv4-only LAN NTP** on UDP/123 (`bindaddress 0.0.0.0`, `deny ::/0`, `cmdport 0`). Verify with `chronyc tracking` and `chronyc sources`.
- **MQTT + WebSockets (`mosquitto-nossl` `2.0.23` + `libwebsockets-mbedtls` `5.1.0`, no LuCI, zero OpenSSL, `WITH_TLS=OFF`):** preconfigured at `/etc/mosquitto/mosquitto.conf` (`use_uci='0'`, `write_pid='0'`, mode `0600 mosquitto:mosquitto`) and **disabled until configured** via `gr6011-setup` (or manual edits to `/etc/mosquitto/mosquitto.conf` + `/etc/mosquitto/passwd`). RAM-only (`persistence false`, `autosave_interval 0`, `sys_interval 0`, `log_dest syslog` ring buffer), low-memory capped (`memory_limit 4194304`, `max_inflight_messages 16`, `max_queued_messages 64`, `max_queued_bytes 65536`, `max_packet_size 65536`, `message_size_limit 32768`, `queue_qos0_messages false`, `set_tcp_nodelay true`), IPv4 LAN-only `192.168.3.1:1883` (`protocol mqtt`, `max_connections 48`) and `192.168.3.1:9001` (`protocol websockets`, `max_connections 16`). `LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT` is patched inside `#ifdef WITH_TLS` so no SSL global context initializes at runtime. Plaintext credentials are LAN-scoped behind `fw4` (`wan`/`voip` input rejected).
- **`gr6011-tidy` (all 5 editions):** runs via cron every 15 min (`gr6011-tidy -q`) with RAM-only cooldown; check status anytime with `gr6011-tidy -s`.

### Note on Upstream PPPoE/VLAN Path MTU (`1488 B` Blackhole)
Some PPPoE + 802.1Q VLAN FTTH paths silently drop IP packets larger than **`1488` bytes** even when `pppoe-wan` advertises MTU `1492`. Large TLS 1.3 / post-quantum handshakes (such as Tailscale control-plane connections) can hang unless `network.wan.mtu='1480'` is set (now the default in `gr6011-setup`, paired with `net.ipv4.tcp_mtu_probing=1` in `/etc/sysctl.d/99-gr6011.conf`).

---

## Optional Daily Reconnect & Conditional Weekly Reboot (`gr6011-maint`)

For an optional, RAM-only scheduler (daily 60 s PON/PPPoE reconnect at `06:00` local time + Monday `06:00` conditional reboot gated on PON/PPPoE/internet/DNS/NTP health, **not** baked into firmware builds), see [`scripts/optional/gr6011-maint/README.md`](scripts/optional/gr6011-maint/README.md).
