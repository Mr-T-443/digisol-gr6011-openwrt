# Transparent Bridge Mode (`DIGISOL DG-GR6011` OpenWrt Port)

Guide for running the **DIGISOL DG-GR6011** as a Layer 2 ONT bridge connected to a separate upstream/main router (similar to an SFP ONU stick or stock bridge mode), while keeping management (`192.168.3.1/24`, SSH, and LuCI `luci-app-onu`) isolated on the ONU.

> **Scope & Status:** This mode uses the production-verified **native EPON** datapath (`oamd` + CTC `0x30` OAM + standalone `pon0`, `PORT_PON=4`). Full **GPON (`O1 -> O5` OMCI)** activation is not yet implemented.
>
> **Safety Note:** Keep raw untagged `pon0` out of `br-lan`. `oamd` communicates directly on untagged `pon0` for OLT registration and CTC OAM, so only bridge the **ISP VLAN sub-interface (`pon0.<WAN_VLAN>`)** toward the external router.

Related docs:
- ISP-specific VLAN `202` PPPoE reference: [`BSNL-EPON-PPPOE.md`](BSNL-EPON-PPPOE.md)
- Release editions (`full-fxs` / `pon-only`) & LuCI: [`RELEASES.md`](RELEASES.md)
- Optional FXS / `baresip` VoIP setup: [`BSNL-FXS-BARESIP.md`](BSNL-FXS-BARESIP.md)
- Performance & future offload backlog: [`OPTIMIZATION-BACKLOG.md`](OPTIMIZATION-BACKLOG.md)

---

## 1. How It Works

By default (`etc/uci-defaults/99-gr6011` and `etc/init.d/gr6011-tune`), OpenWrt brings up:

- **`lan1`** inside **`br-lan`** (`192.168.3.1/24`, optional DHCP server when `dnsmasq` is installed) for management.
- **`pon0`** (`port@4`, `proto 'none'`, `auto '1'`) as a **standalone, unbridged** L2 device with a distinct unicast MAC so it does not collide with `lan1`.
- **`oamd`** bound to `/dev/pon0epon` / untagged `pon0` for EPON MPCP and CTC `0x30` OAM.

In bridge mode, a dedicated Linux bridge (for example `br-wan202`) links **`pon0.<WAN_VLAN>`** to **`lan1.<WAN_VLAN>`** (or untagged **`lan1`** if the external router cannot tag its WAN port). The GR6011 does **not** terminate PPPoE or NAT internet traffic; your external router handles PPPoE/DHCP, firewalling, NAT, and IPv6 prefix delegation.

```text
Fiber OLT ──(EPON + VLAN <WAN_VLAN>)── pon0 (oamd stays on untagged pon0)
                                          │
                                    pon0.<WAN_VLAN>
                                          │
                                  br-wan<WAN_VLAN>   (L2 software bridge, proto 'none')
                                          │
                                    lan1.<WAN_VLAN>  ──► External router WAN (PPPoE / DHCP)
                                    lan1 (untagged)  ──► GR6011 mgmt (192.168.3.1/24, LuCI/SSH)
```

---

## 2. Prerequisites

1. Flash either **`full-fxs`** or **`pon-only`** from [`RELEASES.md`](RELEASES.md) (no firewall package is needed on the GR6011 in bridge mode because no public IP terminates on the ONU).
2. Connect fiber, set your authorized ONU MAC (if your ISP checks it), and explicitly enable the optical laser:

```sh
uci set gr6011.pon.mode='epon'
uci set gr6011.pon.epon_mac='<ONU_EPON_MAC>'
uci set gr6011.pon.laser='1'
uci commit gr6011
/etc/init.d/gr6011-tune start
/etc/init.d/oamd restart
```

3. Verify the optical link and OAM registration before configuring the bridge:

```sh
gr6011-pon-check
```

Expected signals:
- `pon0 state=up` (MAC distinct from `lan1`)
- `oamd -s` shows `state operational`, `registered 1`, `oam_complete 1`
- `pbo_sidvalid0` includes `0x000001ff` (LLID 0 data flows `0..7` + OAM flow `8` open)
- Healthy optical RX power (typically `-8` to `-26 dBm`) and active TX power (typically `~+1` to `+3 dBm`)

---

## 3. Topology A — Tagged VLAN Bridge (Recommended)

Use this when your external router supports **802.1Q VLAN tagging on its WAN port** (for example, OpenWrt `ethX.202` or a router with IPTV/VLAN WAN settings). Replace `202` with your ISP's internet VLAN ID.

### On the DIGISOL DG-GR6011

```sh
uci set network.br_wan202=device
uci set network.br_wan202.name='br-wan202'
uci set network.br_wan202.type='bridge'
uci add_list network.br_wan202.ports='pon0.202'
uci add_list network.br_wan202.ports='lan1.202'

uci set network.wan202=interface
uci set network.wan202.device='br-wan202'
uci set network.wan202.proto='none'

uci commit network && /etc/init.d/network reload
```

- **Untagged `lan1`** stays on `br-lan` (`192.168.3.1/24`) for SSH and LuCI (`luci-app-onu`).
- **Tagged VLAN `202`** passes transparently between `pon0.202` and `lan1.202`.
- Leave `network.wan` (direct PPPoE on GR6011) deleted/disabled so both boxes do not dial PPPoE simultaneously.

### On the External Router

1. Connect the external router's **WAN port** to GR6011 **`lan1`**.
2. Set the external router's WAN interface to VLAN **`202`** (e.g., `wan.202` / `ethX.202`), protocol **PPPoE** (or DHCP, depending on ISP), with your ISP login credentials.
3. If your ISP binds PPPoE sessions to a specific subscriber MAC (as BSNL FTTH commonly does), clone that **PPPoE/WAN MAC onto the external router's WAN VLAN interface** — **not** onto `br-lan` of the GR6011.
4. *(Optional management access from external router LAN)* Add a secondary static IP interface on the external router's untagged WAN physical port (e.g., `192.168.3.2/24`, no gateway) or a route to `192.168.3.1/24` so you can reach GR6011 LuCI/SSH without unplugging cables.

---

## 4. Topology B — Untagged Bridge (External Router Without WAN VLAN)

Use this only if your external router cannot tag VLAN `202` on its WAN port. Because `lan1` becomes the raw untagged ISP WAN handoff, move GR6011 management to a tagged VLAN (`lan1.<MGMT_VLAN>`, e.g., `lan1.10`) **before** removing `lan1` from `br-lan` so you keep SSH/LuCI access.

```sh
# 1. Create a tagged management interface (example: VLAN 10) first.
uci set network.br_lan_mgmt=device
uci set network.br_lan_mgmt.name='br-lan'
uci set network.br_lan_mgmt.type='bridge'
uci -q delete network.br_lan_mgmt.ports
uci add_list network.br_lan_mgmt.ports='lan1.10'

# 2. Bridge tagged ISP VLAN from pon0 directly to untagged lan1.
uci set network.br_wan202=device
uci set network.br_wan202.name='br-wan202'
uci set network.br_wan202.type='bridge'
uci add_list network.br_wan202.ports='pon0.202'
uci add_list network.br_wan202.ports='lan1'

uci set network.wan202=interface
uci set network.wan202.device='br-wan202'
uci set network.wan202.proto='none'

uci commit network && /etc/init.d/network reload
```

> **Lockout Warning:** Check the existing `network.@device[0]` section (`uci show network`) before running the snippet above so you replace the original `br-lan` device entry instead of leaving duplicate `br-lan` sections. Keep UART access or a tagged VLAN `10` host ready before reloading.

---

## 5. MAC Address Behavior

| Interface / Setting | Role in Bridge Mode |
|---|---|
| `gr6011.pon.epon_mac` | Authorized ONU MAC programmed into EPON LLID0 hardware for OLT registration and CTC `0x30` OAM. |
| `gr6011.pon.wan_mac` | Optional L2 MAC override for `pon0` (if unset, `gr6011-tune` picks `epon_mac` when distinct from `lan1`, else a locally-administered MAC derived from `lan1`). |
| External router WAN MAC | Source MAC seen by the ISP BRAS/PPPoE server. Set ISP-bound PPPoE MAC cloning here when bridging. |

---

## 6. Optional RFC 4638 Baby-Jumbo MTU (`1500` Byte PPPoE)

The `RTL9603CVD` datapath supports up to `1572` B user-port MTU (`gr6011-tune` accepts `1500`–`1572` on `pon0`). To carry full `1500`-byte PPPoE payloads across the bridge, raise MTU to **`1508`** on `pon0`, `lan1`, the VLAN devices, and the bridge (and verify end-to-end with `ping`):

```sh
uci set gr6011.pon.pon_mtu='1508'

uci set network.pon0_dev=device
uci set network.pon0_dev.name='pon0'
uci set network.pon0_dev.mtu='1508'

uci set network.pon0_202=device
uci set network.pon0_202.type='8021q'
uci set network.pon0_202.ifname='pon0'
uci set network.pon0_202.vid='202'
uci set network.pon0_202.mtu='1508'

uci set network.lan1_dev=device
uci set network.lan1_dev.name='lan1'
uci set network.lan1_dev.mtu='1508'

uci set network.lan1_202=device
uci set network.lan1_202.type='8021q'
uci set network.lan1_202.ifname='lan1'
uci set network.lan1_202.vid='202'
uci set network.lan1_202.mtu='1508'

uci set network.br_wan202.mtu='1508'
uci commit gr6011 && uci commit network
/etc/init.d/gr6011-tune start && /etc/init.d/network reload
```

*Note:* If your ISP or external router does not negotiate RFC 4638, leave MTU at `1500` on the bridge and `1492` on PPPoE. Verify DSA VLAN tag handling across `tag_rtl8_4ap.c` and your bridge device during first live test before relying on `1508`.

---

## 7. FXS / VoIP Coexistence (`full-fxs` Edition)

Running the GR6011 in bridge mode does **not** disable the onboard FXS port on the `full-fxs` edition:

- Keep **`pon0.<INTERNET_VLAN>`** bridged to the external router.
- If your ISP delivers VoIP on a **separate VLAN** (common on FTTH), configure a separate `pon0.<VOIP_VLAN>` interface directly on the GR6011 (or keep `baresip` routed via `192.168.3.1/24` through your external router's LAN/SIP gateway) without bridging the VoIP VLAN into the internet bridge.
- Keep `gr6011.pon.laser='1'` active only when fiber is connected and coexist-test voice + data under load.

---

## 8. Performance Expectations & Architecture Caveats

- **Software CPU bridge:** This setup bridges frames in Linux (`pon0` ↔ `eth0`/GMAC0 ↔ `lan1`) rather than using hardware switch-ASIC L2/VLAN offload.
- **Expected throughput:** Based on existing `lan1` `iperf3` numbers (`645` Mbps RX / `468` Mbps TX / `591` Mbps bidirectional) and `101 Mbps` PPPoE live testing (`eth0` IRQ pinned to `CPU1` by `gr6011-tune`), software bridging should generally handle `100–300 Mbps` FTTH tiers comfortably. Full symmetric `1 Gbps` requires future hardware offload work tracked in [`OPTIMIZATION-BACKLOG.md`](OPTIMIZATION-BACKLOG.md).
- **Non-VLAN-filtering assumption:** Topology A relies on `br-lan` keeping default non-VLAN-filtering behavior when sharing `lan1` (untagged) and `lan1.<WAN_VLAN>` (tagged across a second bridge). If you enable `vlan_filtering=1` on `br-lan` later, switch to a single VLAN-aware bridge definition instead.
- **Verify VLAN stripping & MTU live:** Confirm tagged/untagged frames pass cleanly across `pon0.<WAN_VLAN>` ↔ `lan1.<WAN_VLAN>` with zero unexpected drops on `pon0` and `lan1`.

---

## 9. Verification Checklist

Run these checks on the GR6011 after reloading `/etc/init.d/network`:

```sh
# 1. Confirm bridge membership (pon0.<VLAN> and lan1.<VLAN> together, untagged pon0 NOT in br-lan)
ip -d link show br-wan202
bridge link show

# 2. Confirm optical link, OAM state, and packet counters
gr6011-pon-check
ip -s link show pon0.202 lan1.202 br-wan202
```

Then from a client behind the **external router**:

```sh
# Confirm no fragmentation at PPPoE 1492 MTU (1464 payload + 28 ICMP/IP header = 1492)
ping -c 4 -M do -s 1464 1.1.1.1

# Or for RFC 4638 PPPoE 1500 MTU (1472 payload + 28 header = 1500)
ping -c 4 -M do -s 1472 1.1.1.1
```

If PPPoE hangs at discovery (`PADO` timeout):
1. Confirm `oamd -s` is `operational` and `pbo_sidvalid0` is `0x000001ff`.
2. Verify both sides use the same VLAN ID (`202` in the example).
3. Verify the external router's WAN interface has the ISP-expected MAC if MAC binding is enabled.
4. Check `ip -s link show pon0.202 lan1.202` to see whether frames increment on `lan1.202` RX and `pon0.202` TX.

---

## 10. Rollback to Default Isolated Mode

```sh
uci -q delete network.wan202
uci -q delete network.br_wan202
uci -q delete network.pon0_202
uci -q delete network.pon0_dev
uci -q delete network.lan1_202
uci -q delete network.lan1_dev
uci -q delete gr6011.pon.pon_mtu
uci commit gr6011 && uci commit network
/etc/init.d/gr6011-tune start && /etc/init.d/network reload
```
