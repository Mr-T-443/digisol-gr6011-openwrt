# VoIP, SIP & FXS Guide (`DIGISOL DG-GR6011`)

Complete guide to setting up **SIP/VoIP calling** on the **DIGISOL DG-GR6011** running OpenWrt (`realtek/rtl960x`, `Linux 6.18.68`).

> **Recommendations & warnings:**
> - **Recommended for calling:** Use **`aio-gui-nofxs` (`gui-v-nofxs`)** or **`headless-rb-voip` (`rb-v-nofxs`)**. Both include **`siproxd`** (plain SIP over UDP proxy, `CONFIG_SIPROXD_MAX_CLIENTS=32`, **zero ISP SIP credentials stored on the router**), so softphones (Zoiper/Linphone) or IP phones on your LAN work cleanly with reliable two-way audio.
> - **Onboard FXS (RJ11 landline port) is experimental:** It somewhat works, is tricky to set up (requires locally extracted proprietary DXS firmware blobs), and can break easily. Use `*-fxs` editions only if you specifically want to experiment with an analog telephone handset.
> - **Plain SIP (`sip:` UDP):** Standard ISP FTTH VoIP runs plain **SIP over UDP** (default port `5060`) with `G.711` (`PCMA` A-law preferred, `PCMU` fallback). Encrypted SIP-over-TLS (`sips:` port `5061`) and SRTP are **not** bundled in these slim builds — only needed if you intentionally want encrypted softphone legs behind a LAN PBX or VPN.
> - **Zero secrets in git:** Never commit phone numbers, SIP usernames/passwords, registrar hostnames, MACs, or vendor firmware blobs (`fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`).

---

## 1. Which Edition to Pick for VoIP

| Short Name | Artifact Name | VoIP Stack | Onboard RJ11 FXS? | `fw4` Firewall | Recommended Use |
|---|---|---|---|---|---|
| **`gui-v-nofxs`** | **`aio-gui-nofxs`** | **`siproxd`** (SIP/UDP proxy) | No | Yes (`luci-app-firewall`) | **Best choice** — Web GUI + router + calling via softphones/IP phones |
| **`rb-v-nofxs`** | **`headless-rb-voip`** | **`siproxd`** (SIP/UDP proxy) | No | Yes | **Best headless** — router + calling via softphones/IP phones |
| **`rb-nofxs`** | `headless-rb-nofxs` | None | No | Yes | Router without VoIP (or bridge VoIP VLAN downstream) |
| **`b-bare`** | `headless-bridge-bare` | None | No | No (bridge only) | Bridge VoIP + Internet VLANs to your own router |
| **`gui-fxs`** *(exp.)* | `aio-gui-fxs` | `baresip` + `rtkfxs.so` | Yes *(experimental)* | Yes (`luci-app-firewall`) | Experimental RJ11 phone + GUI |
| **`rb-fxs`** *(exp.)* | `headless-rb-fxs` | `baresip` + `rtkfxs.so` | Yes *(experimental)* | Yes | Experimental RJ11 phone (headless) |
| **`b-fxs`** *(exp.)* | `headless-bridge-fxs` | `baresip` + `rtkfxs.so` | Yes *(experimental)* | No (bridge only) | Experimental RJ11 phone behind a router |

---

## 2. Recommended Setup: `siproxd` (`aio-gui-nofxs` / `headless-rb-voip`)

`siproxd` runs jailed as `nobody:nogroup` (`CONFIG_SIPROXD_MAX_CLIENTS=32` to keep RAM low on `64 MiB` DDR2), binds its inbound side to `br-lan` (`lan`) and outbound side to `pon0.<VOIP_VID>` (`voip`), rewrites SIP `Via`/`Contact`/SDP headers, and proxies RTP audio on UDP `7070–7089` — **without** needing kernel SIP ALG (`nf_nat_sip`) or storing SIP passwords on the GR6011.

### Option A — Guided Wizard (`gr6011-setup`)
After EPON is connected and `pon-track` shows optical lock:

```sh
gr6011-setup
```

When prompted for VoIP on a `siproxd` edition (no SIP username/password is requested):
1. **Enable VoIP?** → `y`
2. **VoIP VLAN ID (`1–4094`) & priority (`0–7`):** Your ISP's VoIP VLAN and 802.1p priority (usually `0`).
3. **VoIP SIP domain / hostname:** Optional hostname for `dnsmasq` split-DNS + `rebind_domain` (e.g., `<ISP_SIP_HOST>`).
4. **VoIP SIP listen port:** Usually `5060`.

What `gr6011-setup` configures automatically:
- Creates `pon0.<VOIP_VID>` (`8021q`) and UCI `network.voip` (`proto='dhcp'`, `defaultroute='0'`, `peerdns='0'`).
- Writes `/etc/config/siproxd` (`chmod 600`): `interface_inbound='lan'`, `interface_outbound='voip'`, `sip_listen_port='5060'`, `rtp_proxy_enable='1'`, `rtp_port_low='7070'`, `rtp_port_high='7089'`, `rtp_dscp='46'`, `default_expires='600'`, and `hosts_allow_reg` restricted to your LAN `/24` subnet (e.g., `192.168.3.0/24`).
- Sets `gr6011.voip.dns_domain` and `gr6011.voip.bind_sip='0'`.
- Configures `fw4` zone `voip` (`input='REJECT'`, `output='ACCEPT'`, `forward='REJECT'`, `masq='0'`) allowing only UDP `68`, `5060`, and `7070-7089`.
- Enables and starts `/etc/init.d/siproxd`.

### Extra ISP VoIP Subnets (Multi-Subnet VoIP Networks)
If your ISP serves VoIP DNS or SIP gateways outside your DHCP subnet (e.g., RFC1918 private ranges), add those CIDRs so `/etc/hotplug.d/iface/95-gr6011-voip-routes` routes them via `pon0.<VOIP_VID>` on every `ifup`/`ifupdate`:

```sh
uci set gr6011.voip.routes='<ISP_VOIP_CIDR_1> <ISP_VOIP_CIDR_2>'
uci commit gr6011
ACTION=ifup INTERFACE=voip /etc/hotplug.d/iface/95-gr6011-voip-routes
```

*Why the hotplug matters:* Setting `defaultroute='0'` and `peerdns='0'` prevents VoIP DHCP from hijacking internet routing/DNS, which causes OpenWrt's `netifd` to park the gateway and DNS servers inside `inactive.route` and `inactive["dns-server"]` in `ifstatus voip`. `95-gr6011-voip-routes` reads both active and `inactive` fields, pins `/32` routes for each VoIP DNS server, adds `gr6011.voip.routes`, updates `dnsmasq` split-DNS + `rebind_domain`, and restarts `siproxd` whenever the VoIP IP changes.

### Verify `siproxd` Is Healthy
```sh
ifstatus voip | grep -E '"up"|"l3_device"|"address"'
ip route
nslookup <ISP_SIP_HOST> 127.0.0.1
pidof siproxd && netstat -ulnp | grep 5060
nft list chain inet fw4 input_voip
logread | grep -E 'siproxd|gr6011-voip-routes' | tail -n 15
```
Expected: `ifstatus voip` is `"up": true`, `nslookup` resolves to the private SIP IP via `pon0.<VOIP_VID>`, `siproxd` listens on UDP `5060`, and `fw4` `input_voip` allows UDP `68`, `5060`, and `7070-7089`.

---

## 3. Softphone Settings (Zoiper / Linphone) on AP / Switch-Only LAN

When the GR6011 is your main router (`192.168.3.1/24`) and your switches/APs sit on that same LAN:

| Setting | Via GR6011 `siproxd` *(Recommended)* | Direct `lan -> voip` NAT *(Fallback)* | Via Local PBX (Asterisk) |
|---|---|---|---|
| **Username / Account** | `<SIP_USER>` *(exact ID; bare digits if SBC forbids `+`)* | `<SIP_USER>` | Local extension (e.g., `101`) |
| **Auth Username** | `<SIP_USER>` | `<SIP_USER>` | Local extension |
| **Password** | `<SIP_PASSWORD>` | `<SIP_PASSWORD>` | Extension password |
| **Domain / Host** | `<ISP_SIP_HOST>` *(omit `:5060`)* | `<ISP_SIP_HOST>` *(omit `:5060`)* | `<PBX_LAN_IP>` |
| **Outbound Proxy** | **`192.168.3.1:5060`** *(GR6011 LAN IP)* | **Off / blank** | Off / blank |
| **Transport** | **UDP (`5060`)** | **UDP (`5060`)** | UDP (or TLS `5061` if PBX has TLS) |
| **Media Encryption (SRTP)** | **Off** | **Off** | Optional (`SDES`/`DTLS`) |
| **Audio Codecs** | **`PCMA` (A-law)** first, `PCMU` fallback | **`PCMA`**, `PCMU` | `PCMA`, `PCMU` (or `G.722`) |
| **STUN / ICE** | **Off / Disabled** | **Off / Disabled** (`rport` On) | **Off / Disabled** |
| **Register Expires** | `600–1200` s | `1200` s | `300–600` s |

- **Zoiper:** *Settings → Accounts → Add → SIP* → enter `<SIP_USER>@<ISP_SIP_HOST>` and password → **SIP UDP** → set *Outbound Proxy* to `192.168.3.1:5060` (when using `siproxd`) → disable STUN/ICE → enable `aLaw` (`PCMA`) + `uLaw` (`PCMU`).
- **Linphone:** *Assistant → Use SIP Account* → Username `<SIP_USER>`, Domain `<ISP_SIP_HOST>`, Transport **UDP** → set *SIP Proxy* to `192.168.3.1:5060` (when using `siproxd`) → disable SRTP and STUN/ICE → enable `PCMA` (`8 kHz`) first.
- **Single-binding caveat:** Most ISP SBCs limit an account to **one** active registration. Registering two softphones simultaneously can overwrite each other or trigger `503 Service Unavailable` (`Retry-After: 600`). For parallel multi-device ringing, run a B2BUA/PBX (e.g., Asterisk `chan_pjsip`) on a LAN server.
- **Direct NAT fallback (if not using `siproxd`):** Set `firewall.voip.masq='1'` and add a `lan -> voip` forwarding rule, then leave Outbound Proxy off. Because slim images omit kernel SIP ALG, one-way audio or missed inbound rings can occur without `siproxd`.

---

## 4. Double-Router Mode (GR6011 Routing + Second Router Behind It)

### Layout 4A — Hybrid Mode: GR6011 Routes Internet, Bridges Only VoIP VLAN *(Recommended)*
Avoids double-NAT for SIP/RTP completely while keeping PPPoE and `fw4` on the GR6011:
1. **On GR6011:** Disable `siproxd`, delete DHCP `network.voip`, and bridge **only** `<VOIP_VID>` between `pon0` and `lan1`:
   ```sh
   uci -q delete network.voip
   uci set network.pon0_<VOIP_VID>=device
   uci set network.pon0_<VOIP_VID>.type='8021q'
   uci set network.pon0_<VOIP_VID>.ifname='pon0'
   uci set network.pon0_<VOIP_VID>.vid='<VOIP_VID>'
   uci set network.pon0_<VOIP_VID>.name='pon0.<VOIP_VID>'
   uci set network.br_voip<VOIP_VID>=device
   uci set network.br_voip<VOIP_VID>.name='br-voip<VOIP_VID>'
   uci set network.br_voip<VOIP_VID>.type='bridge'
   uci -q delete network.br_voip<VOIP_VID>.ports
   uci add_list network.br_voip<VOIP_VID>.ports='pon0.<VOIP_VID>'
   uci add_list network.br_voip<VOIP_VID>.ports='lan1.<VOIP_VID>'
   uci set network.voip<VOIP_VID>=interface
   uci set network.voip<VOIP_VID>.device='br-voip<VOIP_VID>'
   uci set network.voip<VOIP_VID>.proto='none'
   uci commit network && /etc/init.d/network reload
   ```
   *Verify:* `pppoe-wan` stays up on `pon0.<WAN_VID>` while `br-voip<VOIP_VID>` links `pon0.<VOIP_VID>` and `lan1.<VOIP_VID>`.
2. **On the downstream router:** Create `<WAN_IF>.<VOIP_VID>` (`proto='dhcp'`, `defaultroute='0'`, `peerdns='0'`), add a `voip` firewall zone (UDP `68`, `5060`, `7070-7089`), route ISP VoIP CIDRs via `<WAN_IF>.<VOIP_VID>`, configure `dnsmasq` split-DNS + `rebind_domain`, and run `siproxd` or Asterisk there.

### Layout 4B — Double-NAT Routed Fallback (No Tagged VLAN on Downstream Router)
Enable `firewall.voip.masq='1'` and `lan -> voip` forwarding on the GR6011, ensure the downstream LAN subnet does not overlap `192.168.3.0/24` or ISP VoIP RFC1918 subnets, and forward `<ISP_SIP_HOST>` DNS queries to `192.168.3.1` with `rebind_domain` enabled. Expect to need `siproxd` or Asterisk if two-way audio fails.

*(Optional note on TLS/`sips:`):* Slim GR6011 builds intentionally exclude TLS/SRTP SIP modules to keep RAM/flash low, and most ISP FTTH VoIP trunks only accept plain SIP/UDP (`5060`). If you specifically want encrypted TLS/SRTP for softphones, terminate the ISP trunk in plain SIP/UDP on a LAN PBX (Asterisk `chan_pjsip`) and enable TLS `5061` + SRTP on the LAN side — or wrap SIP traffic inside WireGuard.

---

## 5. Experimental: Onboard RJ11 FXS Port (`*-fxs` Editions Only)

> **Warning:** Onboard FXS (`DUSLIC XS` + `/dev/rtkfxs0` + `baresip-mod-rtkfxs`) is **experimental** — it somewhat works, is tricky to set up, and can break easily. During ringing, the RJ11 tip/ring pair drives `~50–70 Vrms` AC (`25 Hz`, `REN <= 1`); keep hands clear of bare wires.

1. **Stage local proprietary DXS firmware** (extracted from your own stock `mtd5`/`mtd6` backup; re-stage after `sysupgrade -n`!):
   - `/lib/firmware/dxs/fw_dxs-2.1.3.bin` — SHA-256 `779afa0255e079319ccb264acba714816505c7bcda60c73b967b0c2259dae824`
   - `/lib/firmware/dxs/IBB12_R600.BIN` — SHA-256 `4069017d3ae0c516fc593598d73b98ee7ce71822535223be2d4a4cb5d066b63b`
   - Verify with `gr6011-fxs-check` (`S97gr6011-dxs-cal` runs automatically before `S98baresip-rtkfxs`).
2. **Configure via `gr6011-setup` or `gr6011-voip-setup`:**
   - Supports `SIP_USER`, `SIP_PASSWORD`, `SIP_REGISTRAR`, `SIP_DISPLAY_NAME`, `SIP_AUTH_USER`, `SIP_OUTBOUND` (omit for strict C-DOT SBCs that reject `Route: <...;lr>` with `503`), `SIP_REGINT` (`1200`), `SIP_LISTEN` (synced automatically when `gr6011.voip.bind_sip='1'`), and `SIP_RTP_PORTS` (`10000-10020`).
   - Keep `module stdio.so` commented out under `procd` (avoids `epoll_ctl: fd=0 (Operation not permitted)`).
   - Enable with `/etc/init.d/baresip-rtkfxs enable && /etc/init.d/baresip-rtkfxs restart`.
3. **Offline hardware checks (stop `baresip` first — `/dev/rtkfxs0` is single-open):**
   ```sh
   /etc/init.d/baresip-rtkfxs stop
   rtkfxs_selftest --status
   rtkfxs_selftest --loopback     # expect PASS (>= 995/1000, 0/0/0 DMA errors)
   ```
   See [`BSNL-FXS-BARESIP.md`](BSNL-FXS-BARESIP.md) (Phase 3 notes) and [`BSNL-FXS-TONES.md`](BSNL-FXS-TONES.md) (India/BSNL `400 Hz` tone and `25 Hz` ring cadence).

---

## 6. Troubleshooting

| Symptom | Likely Cause | Fix |
|---|---|---|
| **`401 Unauthorized`** on `REGISTER` | Username format mismatch (e.g., leading `+` when registrar expects bare digits) or wrong password | Try bare digits without `+` and verify credentials on the softphone (or `/etc/baresip/accounts` on FXS). |
| **`503 Service Unavailable`** + `Retry-After: 600` | Registrar rejected `Route: <...;lr>` (`;outbound=`) or hit cooldown after rapid retries | Remove `;outbound=`, wait the full `Retry-After` window (`10 min`), and try **one** clean `REGISTER`. |
| **Registered, but 1-way audio or no incoming ring** | Client bypassed `siproxd` over raw NAT | Set *Outbound Proxy* in Zoiper/Linphone to `192.168.3.1:5060`, disable STUN/ICE, and check `fw4` `input_voip` allows UDP `7070-7089`. |
| **DNS timeout for `<ISP_SIP_HOST>`** | Missing VoIP route or `dnsmasq` DNS-rebind protection dropped RFC1918 answer | Check `gr6011.voip.dns_domain`, `gr6011.voip.routes`, `logread -e gr6011-voip-routes`, and `dhcp.@dnsmasq[0].rebind_domain`. |
| **Two softphones drop/conflict** | Single-binding ISP account | Keep only one active registration, or terminate the trunk on a LAN PBX (Asterisk). |
| **`device busy (16)`** on `rtkfxs_selftest` *(FXS)* | `baresip` holds single-open `/dev/rtkfxs0` | Stop `baresip-rtkfxs` before running `rtkfxs_selftest`; use `ubus call luci.onu status` for read-only status while running. |
| **`fw_loaded=0` / `cal_done=0`** *(FXS)* | Missing `/lib/firmware/dxs/` blobs after `sysupgrade -n` | Re-stage both DXS files and re-run `/etc/init.d/gr6011-dxs-cal start`. |
| **Note on `baresip` on older `8ca34b8` `nofxs` builds** | Earlier `nofxs` releases bundled `baresip` instead of `siproxd` | Upgrade to the current `siproxd` release (`aio-gui-nofxs` / `headless-rb-voip`) for softphone calling. |

---

## 7. Copy-Paste Prompt for an LLM Assistant

```text
Help me configure/debug SIP VoIP (or experimental FXS) on my DIGISOL DG-GR6011 running OpenWrt
(realtek/rtl960x, Linux 6.18.68). Read docs/VOIP-SIP-FXS-GUIDE.md first.

Hard rules:
1. Never ask me to commit or paste real SIP passwords, phone numbers, MACs, or vendor
   firmware blobs into git. Keep /etc/config/{gr6011,network,siproxd} at mode 0600.
2. No-FXS VoIP editions (aio-gui-nofxs / gui-v-nofxs, headless-rb-voip / rb-v-nofxs) ship
   siproxd (MAX_CLIENTS=32, RTP 7070-7089, zero SIP creds on router). Softphones use plain
   SIP/UDP 5060 with the GR6011 LAN IP as outbound proxy and STUN/ICE off.
3. For strict IMS/C-DOT SBCs: use bare auth user (no leading +), omit :5060 from the domain,
   and avoid rapid failed REGISTER retries (Retry-After: 600).
4. Onboard FXS (*-fxs editions, baresip-mod-rtkfxs) is experimental and uses single-open
   /dev/rtkfxs0; stop baresip before running rtkfxs_selftest.

My edition: <aio-gui-nofxs|headless-rb-voip|aio-gui-fxs|headless-rb-fxs|headless-bridge-fxs>
Symptom / goal: <describe setup step or redacted SIP/FXS error>
```
