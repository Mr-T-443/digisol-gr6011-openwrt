# VoIP, SIP & FXS Setup Guide (`DIGISOL DG-GR6011`)

Complete user guide for configuring **SIP/VoIP** and the onboard **FXS (RJ11) port** on the **DIGISOL DG-GR6011** running OpenWrt (`realtek/rtl960x`, `Linux 6.18.68`, `baresip 4.9.0`, MbedTLS).

> **Safety & privacy rules:**
> - **High voltage:** The RJ11 FXS port drives `~50–70 Vrms` AC during ringing (`25 Hz`, single handset `REN <= 1`). Keep hands clear of bare tip/ring wires during calibration (`bbd_cal`) and ring tests.
> - **Zero secrets in git:** Never commit real phone numbers, SIP usernames/passwords, registrar hostnames, MAC addresses, or proprietary vendor firmware blobs (`fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`).
> - **Handset note:** Leaving an on-hook analog landline phone plugged into the FXS port is safe and does **not** cause SIP registration errors (`401` / `503`)—those occur over IP on the VoIP VLAN. Unplug the handset only if diagnosing a suspected off-hook/short/line-load issue during DXS calibration or loopback tests, then plug it back in for dial tone, DTMF, ringing, and voice tests.

---

## 1. Edition Support & SIP vs. SIPS (TLS) Status

| Edition | Onboard FXS (`/dev/rtkfxs0`) | `baresip` SIP Client | `fw4` Firewall | Typical VoIP Role |
|---|---|---|---|---|
| **`aio-gui-fxs`** | Yes (`rtkfxs.so` + `rtkfxs-selftest`) | Yes | Yes (`luci-app-firewall`) | All-in-one router + GUI + analog phone |
| **`headless-rb-fxs`** | Yes (`rtkfxs.so` + `rtkfxs-selftest`) | Yes | Yes | Headless router + analog phone |
| **`headless-bridge-fxs`** | Yes (`rtkfxs.so` + `rtkfxs-selftest`) | Yes | Omitted (bridge only) | Bridge/ONT + analog phone behind a router |
| **`aio-gui-nofxs`** | No | Yes (SIP only) | Yes (`luci-app-firewall`) | Router + GUI + SIP client / bridge VoIP VLAN |
| **`headless-rb-voip`** | No | Yes (SIP only) | Yes | Headless router + SIP-only VoIP |
| **`headless-bridge-bare`** / **`headless-rb-nofxs`** | No | No | Bare: no / `rb`: yes | Bridge VoIP VLAN to a downstream PBX/ATA |

**SIP (`sip:` UDP) vs. SIPS (`sips:` TLS / SRTP):**
- **Supported and verified now:** Plain **SIP over UDP** (default port `5060`) with `G.711` audio (`PCMA` A-law preferred, `PCMU` fallback), typical for isolated ISP FTTH VoIP VLANs. Installed `baresip 4.9.0` modules are: `account.so`, `contact.so`, `g711.so`, `ice.so`, `menu.so`, `rtkfxs.so` (FXS builds), `stdio.so`, `stun.so`, and `turn.so`.
- **`sips:` (SIP-over-TLS) and SRTP:** Not currently packaged in the slim release builds (`libre 4.9.0` links against existing `libmbedtls` / `libmbedcrypto` solely to avoid OpenSSL bloat, and `patch-mbedtls.py` stubs missing `re_tls.h` symbols). For strict encrypted SIP over the public internet, terminate VoIP through a WireGuard/VPN tunnel or a downstream PBX (e.g., Asterisk `chan_pjsip` with TLS/SRTP) until dedicated TLS/SRTP modules are added.

---

## 2. Stage Local DXS Firmware (FXS Editions Only)

Onboard FXS uses the MaxLinear **DUSLIC XS** chip. Its two proprietary firmware files are **not** bundled in OpenWrt images—extract them locally from your own stock `mtd5`/`mtd6` backup and copy them to `/lib/firmware/dxs/`:

| File | Expected SHA-256 (verified by `gr6011-fxs-check`) |
|---|---|
| `fw_dxs-2.1.3.bin` | `779afa0255e079319ccb264acba714816505c7bcda60c73b967b0c2259dae824` |
| `IBB12_R600.BIN` | `4069017d3ae0c516fc593598d73b98ee7ce71822535223be2d4a4cb5d066b63b` |

*(Note: `sysupgrade -n` wipes `/overlay`, including `/lib/firmware/dxs/`. Re-copy both files after any `-n` upgrade.)*

Verify staging and boot-time calibration:
```sh
mkdir -p /lib/firmware/dxs && chmod 644 /lib/firmware/dxs/fw_dxs-2.1.3.bin /lib/firmware/dxs/IBB12_R600.BIN
gr6011-fxs-check
/etc/init.d/gr6011-dxs-cal enable
/etc/init.d/gr6011-dxs-cal start
```
- **Verify:** `gr6011-fxs-check` prints `OK` for both SHA-256 sums, `/dev/rtkfxs0` is `crw-------` (`0600`, `root:root`), `i2c_mst1_bit12=1`, `i2cdetect -y -r 0` shows `50: UU`, and `logread | grep gr6011-dxs-cal` reports `DXS calibrated cleanly in STANDBY (cal_done=1)` (or `already calibrated; skipping` on repeat runs).
- **Boot order:** `S97gr6011-dxs-cal` automatically runs before `S98baresip-rtkfxs`. It is idempotent and skips calibration when `cal_done=1` and `fault_latched=0`. On `8ca34b8+`, `baresip` restarts also sync DXS state cleanly without re-uploading BBD TLVs.

---

## 3. Method A (Recommended): Guided Setup with `gr6011-setup`

After EPON is connected and `pon-track` shows optical signal lock:

```sh
gr6011-setup
```

When prompted for VoIP:
1. **Enable VoIP?** → `y`
2. **VoIP username / phone number:** Enter the **exact auth username** your ISP registrar expects. Many strict IMS/C-DOT SBC servers expect the digits **without** a leading `+` (e.g., `<CC><AREA><NUMBER>` rather than `+<CC><AREA><NUMBER>`).
3. **VoIP password:** Enter your SIP password (input is hidden, never logged).
4. **VoIP VLAN ID (`1–4094`) & priority (`0–7`):** Enter your ISP's VoIP VLAN and 802.1p PCP (typically `0` unless your ISP requires another priority).
5. **VoIP SIP hostname / registrar & port:** Enter the registrar hostname (e.g., `<ISP_SIP_HOST>`) and port (`5060`).

What `gr6011-setup` configures automatically:
- Creates `pon0.<VOIP_VID>` (`8021q`, `egress_qos_mapping='0:<PRI>'`) and UCI interface `network.voip` (`proto='dhcp'`, `defaultroute='0'`, `peerdns='0'`).
- Sets `gr6011.voip.dns_domain='<ISP_SIP_HOST>'` and `gr6011.voip.bind_sip='1'` (`chmod 600 /etc/config/gr6011`).
- Keeps `gr6011.pon.epon_mac` (OLT registration MAC) separate from `gr6011.pon.wan_mac` (PPPoE VLAN MAC) so cloning a WAN MAC does not break EPON LLID registration.
- On **FXS editions**, runs `gr6011-voip-setup` to write `0600` `/etc/baresip/config` (with `module stdio.so` commented out for clean `procd` execution and `rtp_ports 10000-10020`) and `/etc/baresip/accounts` (`regint=1200`, `PCMA/8000/1,PCMU/8000/1`, omitting `:5060` in the registrar URI and omitting `;outbound=` by default for IMS/SBC compatibility).
- On **`nofxs` editions** (`aio-gui-nofxs`, `headless-rb-voip`), uses upstream `/etc/init.d/baresip` (which regenerates `/etc/baresip/accounts` from UCI `/etc/config/baresip` and runs as user `baresip`). `gr6011-setup` replaces upstream placeholder sample accounts in `/etc/config/baresip` (`option enable '0'` by default, `chmod 600`), writes matching `0600` `/etc/baresip/{config,accounts}` (`chown baresip:baresip`), and leaves `S97gr6011-dxs-cal` disabled.
- On `fw4` editions, creates the isolated `firewall.voip` zone (`input='REJECT'`, `output='ACCEPT'`, `forward='REJECT'`, `masq='0'`) allowing only UDP `68` (DHCP renew), `5060` (SIP), and `10000-10020` (RTP).

**Optional extra VoIP subnets (multi-subnet ISP networks):**
Many ISPs serve VoIP DNS servers and SIP/media gateways on private RFC1918 ranges outside your DHCP subnet (for example, `10.0.0.0/8` or `172.16.0.0/12`). Add only the CIDRs your ISP uses so `/etc/hotplug.d/iface/95-gr6011-voip-routes` installs them on every `ifup`/`ifupdate`:

```sh
uci set gr6011.voip.routes='<ISP_VOIP_CIDR_1> <ISP_VOIP_CIDR_2>'
uci commit gr6011
ACTION=ifup INTERFACE=voip /etc/hotplug.d/iface/95-gr6011-voip-routes
```
- **Verify:** `ip route` shows those CIDRs and your DHCP-supplied VoIP DNS `/32` hosts routed via `pon0.<VOIP_VID>` (not `pppoe-wan`), and `nslookup <ISP_SIP_HOST> 127.0.0.1` resolves to the private SIP server IP.

Enable and start `baresip`:
```sh
# FXS editions (baresip-rtkfxs):
/etc/init.d/baresip-rtkfxs enable
/etc/init.d/baresip-rtkfxs check
/etc/init.d/baresip-rtkfxs restart

# nofxs editions (upstream /etc/init.d/baresip):
uci set baresip.main.enable='1' && uci commit baresip
/etc/init.d/baresip enable
/etc/init.d/baresip restart
```

---

## 4. Method B: Manual / Scripted Configuration (`gr6011-voip-setup`)

`gr6011-voip-setup` supports these environment variables (all credentials are validated, scrubbed from the environment, and written atomically with `0700` dir / `0600` file permissions):

| Variable | Required | Purpose |
|---|---|---|
| `SIP_USER` | Yes | SIP URI user part (and default `auth_user`) |
| `SIP_PASSWORD` | Yes | SIP password (no whitespace, `;`, `"`, `<`, or `>`) |
| `SIP_REGISTRAR` | Yes | Hostname (omit `:5060` for strict IMS/SBC) or `host:port` |
| `SIP_DISPLAY_NAME` | No | Optional caller display name |
| `SIP_AUTH_USER` | No | Alternate auth username if different from `SIP_USER` |
| `SIP_OUTBOUND` | No | Explicit `sip:<proxy>:<port>` (**omit** for C-DOT/IMS SBCs that reject `Route: <...;lr>` with `503`) |
| `SIP_REGINT` | No | Registration interval in seconds (`60–86400`, default `3600`; `gr6011-setup` uses `1200`) |
| `SIP_LISTEN` | No | Bind IP:port (e.g., `<VOIP_IP>:5060`; kept updated on DHCP renewals when `gr6011.voip.bind_sip='1'`) |
| `SIP_RTP_PORTS` | No | RTP UDP port range (e.g., `10000-10020`, matching the `fw4` rule) |

Example (run locally on the router—never commit populated values):
```sh
SIP_USER='<SIP_USER>' \
SIP_PASSWORD='<SIP_PASSWORD>' \
SIP_REGISTRAR='<ISP_SIP_HOST>' \
SIP_REGINT='1200' \
SIP_RTP_PORTS='10000-10020' \
/usr/sbin/gr6011-voip-setup
```

**Why `95-gr6011-voip-routes` is needed:** When `defaultroute='0'` and `peerdns='0'` are set on `network.voip` (to stop VoIP DHCP from hijacking internet routing/DNS), OpenWrt's `netifd` parks the DHCP gateway and DNS servers under `inactive.route` and `inactive["dns-server"]` in `ifstatus voip`. The bundled hotplug script automatically reads both active and `inactive` fields, pins `/32` routes for each VoIP DNS server, adds `gr6011.voip.routes`, updates `dnsmasq` split-DNS + `rebind_domain` for `gr6011.voip.dns_domain`, and keeps `baresip`'s `sip_listen` bound to the current VoIP VLAN IP when `gr6011.voip.bind_sip='1'` (restarting either `baresip-rtkfxs` on FXS editions or upstream `baresip` on `nofxs` editions when enabled).

**Using a downstream router/PBX instead of onboard `baresip`:** On non-VoIP editions (or if you prefer `siproxd` / Asterisk downstream), bridge the VoIP VLAN transparently in `/etc/config/network`:
```sh
uci set network.pon0_<VOIP_VID>=device
uci set network.pon0_<VOIP_VID>.type='8021q'
uci set network.pon0_<VOIP_VID>.ifname='pon0'
uci set network.pon0_<VOIP_VID>.vid='<VOIP_VID>'
uci set network.pon0_<VOIP_VID>.name='pon0.<VOIP_VID>'
uci set network.br_voip<VOIP_VID>=device
uci set network.br_voip<VOIP_VID>.name='br-voip<VOIP_VID>'
uci set network.br_voip<VOIP_VID>.type='bridge'
uci add_list network.br_voip<VOIP_VID>.ports='pon0.<VOIP_VID>'
uci add_list network.br_voip<VOIP_VID>.ports='lan1.<VOIP_VID>'
uci set network.voip<VOIP_VID>=interface
uci set network.voip<VOIP_VID>.device='br-voip<VOIP_VID>'
uci set network.voip<VOIP_VID>.proto='none'
uci commit network && /etc/init.d/network reload
```

---

## 5. Offline FXS & LAN SIP Testing (No Fiber Needed)

Stop `baresip` first because `/dev/rtkfxs0` is **single-open** (`-EBUSY` if already open):

```sh
/etc/init.d/baresip-rtkfxs stop
rtkfxs_selftest --status
rtkfxs_selftest --loopback     # expect PASS (>= 995/1000, 0/0/0 DMA errors)
```

For analog handset verification (RJ11 phone plugged in; see [`BSNL-FXS-TONES.md`](BSNL-FXS-TONES.md) for India/BSNL `400 Hz` tones and `25 Hz` ring cadence):
1. `rtkfxs_selftest --watch` → lift handset (`OFF_HOOK`), tap flash (`HOOK_FLASH`), press `0-9 * #` (`DTMF`), hang up (`ON_HOOK`).
2. `rtkfxs_selftest --tone dial --ms 3000` (off-hook) → listen for clean `400 Hz` dial tone.
3. `rtkfxs_selftest --ring-test` (on-hook) → bounded `<= 3000 ms` `25 Hz` ring burst; lifting handset triggers instant ring-trip.
4. Peer-to-peer LAN SIP call (no registrar/credentials):
   ```sh
   gr6011-voip-setup --lan-test <LAN_PC_IP>
   baresip -f /etc/baresip
   ```
   Call `sip:fxs@192.168.3.1` from a softphone on the LAN (`192.168.3.x`), verify ring-trip and 2-way `PCMA` audio, then restore your ISP config when done.

---

## 6. Verification Checklist

Run these checks after starting `baresip-rtkfxs`:

```sh
ifstatus voip | grep -E '"up"|"l3_device"|"address"'
ip route
nslookup <ISP_SIP_HOST> 127.0.0.1
netstat -ulnp | grep 5060
pidof baresip && grep -E 'VmRSS:|Cpus_allowed_list:' /proc/$(pidof baresip)/status
nft list chain inet fw4 input_voip
ubus call luci.onu status | grep -A 18 '"fxs"'
```

Expected healthy output:
- `ifstatus voip`: `"up": true`, `"l3_device": "pon0.<VOIP_VID>"`, private DHCP IP assigned.
- `netstat -ulnp`: `baresip` bound to `<VOIP_IP>:5060` (not `0.0.0.0:5060` if `bind_sip='1'`).
- `baresip`: `VmRSS ~1.9–2.1 MiB`, `Cpus_allowed_list: 0` (pinned to `CPU0`).
- `luci.onu` (`aio-gui-fxs`): shows `busy: true`, `state: "IDLE (in-use)"`, `fw_loaded: 1`, `linefeed: "STANDBY"`, `fault: "NONE (0)"` (reads read-only `/sys/kernel/debug/rtl9603d-dxs/status` while `baresip` owns `/dev/rtkfxs0`).
- `fw4`: `input_voip` allows UDP `68`, `5060`, and `10000-10020`, then `reject_from_voip`.

**Single-shot sanitized SIP registration check (avoid rapid retries!):**
```sh
/etc/init.d/baresip-rtkfxs stop
(timeout 6 /usr/bin/taskset 1 /usr/bin/baresip -f /etc/baresip -s -c </dev/null >/tmp/bs.log 2>&1 || true)
sed -E 's/(auth_pass=|Authorization:|Proxy-Authorization:|response="|nonce="|opaque=")[^;,"\r\n]+/\1<REDACTED>/gi' /tmp/bs.log
rm -f /tmp/bs.log
/etc/init.d/baresip-rtkfxs start
```
Expect the standard challenge/auth flow:
1. Initial `REGISTER sip:<ISP_SIP_HOST>` → `SIP/2.0 401 Unauthorized` (`WWW-Authenticate: Digest ...`).
2. Authenticated `REGISTER` (`algorithm=MD5`) → **`SIP/2.0 200 OK` (`Expires: 1200`, `[1 binding]`)**.

*(Live-verified end-to-end on both `aio-gui-fxs` and `aio-gui-nofxs` @ `8ca34b8` against a strict C-DOT SBC registrar with `VmRSS ~1.9–2.0 MiB`.)*

---

## 7. Troubleshooting

| Symptom | Likely Cause | Fix |
|---|---|---|
| **`401 Unauthorized`** on `REGISTER` | Username format mismatch (e.g., leading `+` when registrar expects bare digits) or wrong SIP password | Verify exact `SIP_USER` / `SIP_AUTH_USER` (try without `+`) and password in `/etc/baresip/accounts` (`0600`). |
| **`503 Service Unavailable`** + `Retry-After: 600` | Strict IMS/SBC (e.g., C-DOT) rejected `;outbound=` (`Route: <...;lr>` header) or hit rate-limit cooldown after rapid retries | Remove `;outbound=` from `/etc/baresip/accounts`, stop `baresip` for the full `Retry-After` window (`10 min`), then run **one** clean `REGISTER`. |
| **Competing softphone / dropped calls** | Another device (e.g., mobile SIP app) registered on the same single-binding ISP account | Disable the duplicate SIP app registration while testing or running the GR6011 as the active SIP endpoint (or bridge the VoIP VLAN to your PBX/proxy if calling from softphones). |
| **`Address in use [125]`** | Another `baresip` instance is already holding UDP `5060` | Run `/etc/init.d/baresip-rtkfxs stop` (or `killall baresip`) before running a manual foreground trace. |
| **`device busy (16)`** on `rtkfxs_selftest` | `/dev/rtkfxs0` is single-open and currently held by `baresip` | Stop `baresip-rtkfxs` before running `rtkfxs_selftest`; use `ubus call luci.onu status` or `/sys/kernel/debug/rtl9603d-dxs/status` for read-only checks while running. |
| **DNS timeout for `<ISP_SIP_HOST>`** | VoIP DNS servers routed over `pppoe-wan`, or `dnsmasq` DNS-rebind protection dropped private RFC1918 answers | Check `gr6011.voip.dns_domain` and `gr6011.voip.routes`, confirm `95-gr6011-voip-routes` ran (`logread -e gr6011-voip-routes`), and check `dhcp.@dnsmasq[0].rebind_domain`. |
| **`epoll_ctl: fd=0 (Operation not permitted)`** | `module stdio.so` enabled under `procd` (no TTY) | Comment out `#module stdio.so` in `/etc/baresip/config` (default on `8ca34b8+`). |
| **`fw_loaded=0` / `cal_done=0` after reboot** | Local DXS firmware missing after `sysupgrade -n`, or `gr6011-dxs-cal` disabled | Re-stage `fw_dxs-2.1.3.bin` + `IBB12_R600.BIN` to `/lib/firmware/dxs/`, check `gr6011-fxs-check`, and enable `gr6011-dxs-cal`. |
| **FXS port behaves oddly with phone plugged in** | Phone left off-hook, shorted cord, or `REN > 1` (note: an on-hook phone does **not** cause SIP `401`/`503`) | Unplug RJ11, confirm `hook=on-hook`, `dcdc_ok=1`, `fault_latched=0` in `/sys/kernel/debug/rtl9603d-dxs/telemetry`, then re-attach a single tested handset. |
| **Blank FXS card in LuCI while `baresip` runs** | Older `luci-app-onu` without debugfs fallback | Upgrade to `luci-app-onu` `d137b29`+ (included in `8ca34b8+` `aio-gui-fxs` builds). |
| **Need `sips:` TLS / SRTP** | Not bundled in slim MbedTLS build | Use a WireGuard tunnel or downstream PBX for TLS/SRTP, or extend `re-min` + `baresip` with TLS/SRTP modules in a custom build. |

---

## 8. Softphones (Zoiper / Linphone) on AP / Switch-Only LAN

If the **GR6011** is your main router and all other devices are plain APs/switches on the same LAN (default `192.168.3.0/24`), keep `baresip` **disabled** on the GR6011 so two endpoints do not fight over a single-binding ISP account.

> **Key limitation:** ISP VoIP registrars and DNS servers live on private RFC1918 networks reachable **only** via the VoIP VLAN (`pon0.<VOIP_VID>`), never over the public internet (`pppoe-wan`). Choose either **Option A** (simple direct routing + NAT) or **Option B** (recommended `siproxd` / Asterisk PBX for reliable 2-way audio and multiple softphones).

### Option A — Quick Direct LAN-to-VoIP Routing + NAT (`fw4`)
Allows LAN clients (Zoiper/Linphone) to reach the ISP VoIP subnet directly through `pon0.<VOIP_VID>`:

```sh
# 1. Enable NAT (masquerade) on the voip zone and allow lan -> voip forwarding
uci set firewall.voip.masq='1'
uci set firewall.lan_voip=forwarding
uci set firewall.lan_voip.src='lan'
uci set firewall.lan_voip.dest='voip'
uci commit firewall && /etc/init.d/firewall reload

# 2. Verify LAN clients use GR6011 as DNS so <ISP_SIP_HOST> resolves to the private SIP IP
nslookup <ISP_SIP_HOST> 192.168.3.1
```
- **Verify:** `nft list chain inet fw4 srcnat_voip` shows `masquerade`, and your phone/PC on the AP LAN resolves `<ISP_SIP_HOST>` and reaches it via `pon0.<VOIP_VID>`.
- **NAT / 1-way audio caveat:** Slim release images omit kernel SIP ALG (`nf_nat_sip`). Direct NAT often succeeds for registration and signaling, but strict SBCs may send inbound `INVITE` or RTP media to the client's LAN IP (`192.168.3.x`), causing missing incoming calls or one-way audio. If that happens, use **Option B** below.

### Option B — Reliable Two-Way Audio & Multi-Device (`siproxd` / Asterisk)
- Install/run **`siproxd`** (lightweight transparent SIP/RTP proxy) or **Asterisk** (`chan_pjsip`) on a small LAN server (with Option A routing above, or a dedicated bridged VoIP VLAN) or on a downstream router (Section 9).
- The proxy/PBX binds its outbound side to the VoIP VLAN IP, rewrites SIP `Contact:` / SDP media headers, relays RTP cleanly, and lets multiple Zoiper/Linphone clients on your APs ring together.

### Zoiper & Linphone Client Settings (Generic, No Secrets)

| Setting | Direct Mode (Option A) | Via `siproxd` Proxy (Option B) | Via Local PBX (Asterisk) |
|---|---|---|---|
| **Account / Username** | `<SIP_USER>` (bare digits, no `+` if SBC requires) | `<SIP_USER>` | Local extension (e.g., `101`) |
| **Auth Username** | `<SIP_USER>` (same exact ID) | `<SIP_USER>` | Local extension (e.g., `101`) |
| **Password** | `<SIP_PASSWORD>` | `<SIP_PASSWORD>` | Local extension password |
| **Domain / Host** | `<ISP_SIP_HOST>` (no `:5060`) | `<ISP_SIP_HOST>` (no `:5060`) | `<PBX_LAN_IP>` |
| **Outbound Proxy** | **Off / blank** *(do not send `Route: <...;lr>` to C-DOT SBC)* | `<PROXY_LAN_IP>:5060` | Off / blank |
| **Transport** | **UDP** (`5060`) | **UDP** (`5060`) | UDP (or **TLS `5061` / `sips:`** if PBX has TLS) |
| **Media Encryption (SRTP)** | **Off / Disabled** | **Off / Disabled** | Optional (`SRTP` / `SDES` if PBX supports) |
| **Codecs** | **`PCMA` (G.711 A-law)** first, `PCMU` fallback | **`PCMA`**, `PCMU` | `PCMA`, `PCMU` (or `G.722`) |
| **STUN / ICE / rport** | STUN **Off**, ICE **Off**, `rport` On | STUN **Off**, ICE **Off** | STUN **Off**, ICE **Off** |
| **Register Expires** | `1200` s (match SBC; avoid rapid retries) | `600–1200` s | `300–600` s |

- **Zoiper notes:** *Settings → Accounts → Add → SIP* → enter `<SIP_USER>@<ISP_SIP_HOST>` and `<SIP_PASSWORD>` → skip auto-probe or pick **SIP UDP** → under *Network* disable STUN/ICE and set *Audio Codecs* to `aLaw` (`PCMA`) + `uLaw` (`PCMU`). Enable *Outbound Proxy* **only** when routing through `siproxd`.
- **Linphone notes:** *Assistant → Use SIP Account* → Username `<SIP_USER>`, Domain `<ISP_SIP_HOST>`, Transport **UDP** → disable *Media encryption (SRTP)* and *STUN/ICE* → enable `PCMA` (`8 kHz`) first → set *SIP Proxy* only when using `siproxd`.
- **Avoid cooldown lockouts:** Do **not** register the same ISP account simultaneously on GR6011 `baresip` and Zoiper/Linphone, and avoid spamming repeated failed registrations (some SBCs reply `503` + `Retry-After: 600`).

---

## 9. Double-Router Mode (GR6011 Routing + Second Router Behind It)

If you run a second router in **router mode** (not AP mode) behind a routing **GR6011** (`pon0.202` PPPoE + `fw4` + `192.168.3.1/24`), use **one** of these two layouts:

### Layout 9A — Hybrid Mode: GR6011 Routes Internet, Bridges Only VoIP VLAN (Recommended)
Cleanest design because it eliminates double-NAT for SIP/RTP completely while keeping PPPoE and `fw4` on the GR6011:

1. **On GR6011:** Remove DHCP `network.voip` (and stop/disable `baresip` / `baresip-rtkfxs`), then transparently L2-bridge **only** the VoIP VLAN between `pon0` and `lan1`:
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
   - *Verify:* `brctl show` / `ip link` shows `br-voip<VOIP_VID>` containing `pon0.<VOIP_VID>` and `lan1.<VOIP_VID>`, while `pppoe-wan` stays up on `pon0.202`.
2. **On the downstream router (OpenWrt example):** Attach a tagged `8021q` interface (`<WAN_IF>.<VOIP_VID>`, `proto='dhcp'`, `defaultroute='0'`, `peerdns='0'`), add a `voip` firewall zone (`input='REJECT'`, `output='ACCEPT'`, `forward='REJECT'`, `masq='0'`, allowing UDP `68`, `5060`, and your RTP port range), route your ISP VoIP CIDRs via `<WAN_IF>.<VOIP_VID>`, add `dnsmasq` split-DNS (`/<ISP_SIP_HOST>/<VOIP_DNS>`) + `rebind_domain='<ISP_SIP_HOST>'`, and run `siproxd` or Asterisk `chan_pjsip` bound to `<WAN_IF>.<VOIP_VID>`.
   - *Verify:* `ifstatus voip` on the downstream router shows `"up": true` with an ISP private DHCP IP, `nslookup <ISP_SIP_HOST> 127.0.0.1` resolves, and LAN softphones register cleanly through the downstream proxy/PBX.

### Layout 9B — Double-NAT Routed VoIP (No Tagged VLAN on Downstream Router)
If the downstream router cannot tag `<VOIP_VID>` on its WAN port:
1. On **GR6011**, apply **Section 8 Option A** (`firewall.voip.masq='1'`, `lan -> voip` forwarding) so `192.168.3.x` reaches the VoIP VLAN. Ensure the downstream router's LAN subnet does **not** overlap `192.168.3.0/24` or your ISP VoIP RFC1918 ranges (e.g., `10.0.0.0/8`, `172.16.0.0/12`).
2. On the **downstream router**, forward DNS queries for `<ISP_SIP_HOST>` to `192.168.3.1` and allow RFC1918 replies (`rebind_domain='<ISP_SIP_HOST>'`).
3. If two-way audio fails due to double NAT, run **`siproxd`** or Asterisk on the GR6011 (listening on `192.168.3.1:5060`) or switch to **Layout 9A**.

### Configuring `sips:` (TLS `5061` + SRTP) with ISP SIP Trunks
- **ISP trunk side (`pon0.<VOIP_VID>`):** Typical FTTH IMS/C-DOT registrars accept **plain SIP over UDP `5060` + RTP only** (no `sips:` TLS on `5061`, no SRTP). Keep the upstream ISP account on **UDP `5060`**, SRTP **off**.
- **LAN / remote client side (`sips:` TLS + SRTP):** Slim GR6011 builds intentionally exclude `sips:`/SRTP modules (to avoid OpenSSL bloat on `64 MiB` RAM). To use `sips:` TLS + SRTP on Zoiper/Linphone:
  1. Run a **local PBX** (e.g., Asterisk `chan_pjsip` on a downstream router or LAN server) using **Layout 9A** (or 9B).
  2. Keep the **ISP trunk** endpoint in plain SIP/UDP (`5060`, `media_encryption=no`, `transport=transport-voip`).
  3. Enable a separate **LAN TLS transport** (`[transport-tls]`, `protocol=tls`, `bind=<PBX_LAN_IP>:5061`, valid cert/key), set `media_encryption=sdes` (or `dtls`) on local extensions, and point Zoiper/Linphone at `sips:<EXT>@<PBX_LAN_IP>:5061` (or carry plain SIP inside a WireGuard VPN tunnel for zero-certificate encryption).
- *Verify:* On Asterisk, `pjsip show registrations` shows the ISP trunk `Registered` over UDP while `pjsip show contacts` shows the softphone registered over `TLS`.

---

## 8. Copy-Paste Prompt for an LLM Assistant

```text
Help me configure/debug VoIP, SIP, and FXS on my DIGISOL DG-GR6011 running OpenWrt
(realtek/rtl960x, Linux 6.18.68, baresip 4.9.0, MbedTLS). Read docs/VOIP-SIP-FXS-GUIDE.md first.

Hard rules:
1. Never ask me to commit or paste real SIP passwords, phone numbers, MACs, or vendor
   firmware blobs into git. Keep /etc/config/gr6011, /etc/config/network, and
   /etc/baresip/{config,accounts} at mode 0600.
2. Remember: plain SIP over UDP works out of the box; sips: TLS/SRTP modules are not
   packaged in the slim builds.
3. For strict IMS/C-DOT SBC registrars: try bare auth_user (no leading +), omit :5060
   from the registrar URI, omit ;outbound= unless required, bind sip_listen to the VoIP
   VLAN IP (gr6011.voip.bind_sip='1'), and never spam rapid REGISTER retries (Retry-After: 600).
4. Stop baresip before running rtkfxs_selftest (/dev/rtkfxs0 is single-open). Use
   gr6011-dxs-cal (START=97) before S98baresip-rtkfxs, and keep module stdio.so commented out.

My edition: <aio-gui-fxs|headless-rb-fxs|headless-bridge-fxs|aio-gui-nofxs|headless-rb-voip>
Symptom / goal: <describe setup step or redacted SIP/FXS error>
```

See also [`BSNL-FXS-BARESIP.md`](BSNL-FXS-BARESIP.md) (Phase 3 history & live benchmarks) and [`BSNL-FXS-TONES.md`](BSNL-FXS-TONES.md) (India/BSNL tone & ring cadence reference).
