# DG-GR6011 Phase 3 FXS VoIP Guide (`baresip` + `baresip-mod-rtkfxs` + `/dev/rtkfxs0`)

Lightweight SIP/VoIP guide for the **DIGISOL DG-GR6011** ONU running OpenWrt `Linux 6.18.68` (`~22.9 MiB` free RAM idle on `64 MiB` DDR2 SiP).

> **New complete guide:** **Experimental notice:** Onboard FXS is experimental and can break easily. For reliable calling over softphones/IP phones, prefer **`aio-gui-nofxs` (`gui-v-nofxs`)** or **`headless-rb-voip` (`rb-v-nofxs`)** with **`siproxd`**. Full setup guide: [`VOIP-SIP-FXS-GUIDE.md`](VOIP-SIP-FXS-GUIDE.md).
>
> **Zero secrets policy:** Do not commit real SIP usernames, passwords, phone numbers, or provider credentials into git. Populate `<SIP_USER>`, `<SIP_AUTH_USER>`, `<SIP_PASSWORD>`, `<SIP_REGISTRAR>`, and `<SIP_OUTBOUND_PROXY>` locally on the router (`/etc/baresip/accounts`, `chmod 0600`).

---

## 1. RAM Budget on `64 MiB` DDR2 (`v27`–`v33` Baseline)
- Live base (`oamd` + `pppd` + `dnsmasq` + kernel/EPON): **`~22.9 MiB` free RAM** (`~51 MiB` usable).
- **`baresip` + `baresip-mod-rtkfxs`** (minimal audio/SIP modules only, no TLS/video/X11/ALSA): typically **`~1.5–2.5 MiB` RSS**, leaving **`~19–20 MiB` free** for page cache and NAT/PPPoE bursts.
- Optional Asterisk 22/24 LTS (`chan_pjsip` + `chan_rtkfxs`): higher flash and RAM (`~8–12 MiB` RSS); use only if multi-account dialplans or IVR are needed.

---

## 2. Building (Opt-In — Not Forced in Default `v34` Config)

`scripts/build-local.sh` stages `openwrt-port/package/baresip-mod-rtkfxs/` into `openwrt/package/baresip-mod-rtkfxs/` and verifies `rtkfxs.h` matches the kernel UAPI header via `cmp -s`. It fetches the OpenWrt `telephony` feed automatically when a `CONFIG_PACKAGE_baresip` entry is enabled in the selected config file.

To build with `baresip-mod-rtkfxs`, add these lines to your local config copy (do not commit credentials or force into minimal bench builds):

```sh
CONFIG_REALTEK_RTL9603D_PCM=y
CONFIG_REALTEK_RTL9603D_DXS=y
CONFIG_REALTEK_RTL9603D_RTKFXS=y
CONFIG_PACKAGE_rtkfxs-selftest=y
# Use openwrt-port/config/gr6011-full-fxs-voip.config (baresip 4.9.0 builds account/menu into core)
CONFIG_PACKAGE_baresip=y
CONFIG_PACKAGE_baresip-mod-g711=y
CONFIG_PACKAGE_baresip-mod-stdio=y
CONFIG_PACKAGE_baresip-mod-rtkfxs=y
```

See also [`BSNL-FXS-TONES.md`](BSNL-FXS-TONES.md) for the India/BSNL `400 Hz` tone and `25 Hz` ring cadence reference (`ITU-T E.180` / `TEC`).

---

## 3. `baresip-mod-rtkfxs` Behavior & Safety Limits

- **Device access:** Opens **`/dev/rtkfxs0`** (`mode 0600`, **single-open**, must run as `root` with `O_RDWR | O_NONBLOCK | O_CLOEXEC`). Stop `rtkfxs_selftest` before launching `baresip`, or `open()` returns `-EBUSY`.
- **Single-line handset control (`call_max_calls 1`):**
  - **Outgoing call:** Lift handset (`OFF_HOOK` → `LF_ACTIVE`), dial digits via DTMF, press **`#`** to place the call.
  - **Incoming call:** Triggers a bounded **`25 Hz` ring burst** (`RTKFXS_MAX_RING_BURST_MS = 10000 ms` hard cap in both `rtkfxs_core.c` and the kernel FSM).
  - **Answer:** Lift handset while ringing (kernel performs instant ring-trip to `CONNECTED` / `LF_ACTIVE` before sending `RTKFXS_EV_OFF_HOOK`).
  - **Hang up:** Replace handset (`ON_HOOK` → `LF_STANDBY`, terminates call and stops ringing).
  - **Exit / crash:** `rtkfxs_cli_close()` sends `SET_RING(enable=0)` and `SET_LINEFEED(DISABLED)`; kernel `release()` also stops ringing, loopback, and PCM DMA.
- **Audio format:** `8 kHz`, `16-bit` signed linear mono (`160 B` / `10 ms` kernel frames, `20 ms` / `160`-sample `baresip` packets). Preferred codec: **`PCMA` (`G.711 A-law`)**, fallback `PCMU`.

---

## 4. Minimal `/etc/baresip/config`

```ini
# Minimal low-RAM config for DIGISOL DG-GR6011 (64 MiB DDR2)
poll_method		epoll
sip_listen		0.0.0.0:5060
sip_trans_def		udp

call_local_timeout	60
call_max_calls		1
call_hold_other_calls	no

audio_player		rtkfxs,/dev/rtkfxs0
audio_source		rtkfxs,/dev/rtkfxs0
audio_alert		rtkfxs,/dev/rtkfxs0
audio_srate		8000-8000
audio_channels		1-1
audio_buffer		20-80

# Load only minimal audio/SIP modules (no video, no SRTP/X11/ALSA bloat)
module_path		/usr/lib/baresip/modules
module			g711.so
module			rtkfxs.so
module			account.so
module			menu.so
#module			stdio.so   # uncomment only for interactive foreground debugging
```

---

## 5. Offline Local LAN SIP Test (No BSNL Laser / WAN Required)

Keep optical `TX_DISABLE` asserted (no fiber needed). Point a LAN softphone (e.g., Linphone / MicroSIP on `192.168.3.x`) directly at the ONU IP using `/etc/baresip/accounts` (`chmod 0600`):

```ini
# Direct LAN peer-to-peer account (zero registrar, zero credentials):
<sip:fxs@192.168.3.1>;regint=0;audio_codecs=PCMA/8000/1,PCMU/8000/1;answermode=manual
```

Run as `root` after `gr6011-fxs-check` and `rtkfxs_selftest --status` confirm `/dev/rtkfxs0` is ready:

```sh
mkdir -p /etc/baresip && chmod 0700 /etc/baresip
chmod 0600 /etc/baresip/accounts
baresip -f /etc/baresip
```

1. Call `sip:fxs@192.168.3.1` from the LAN softphone → verify bounded `25 Hz` ring burst (`<= 10 s`), lift handset → verify instant ring-trip and two-way `PCMA` audio.
2. Hang up, then lift handset, dial `<PEER_EXT>#` (or use `baresip` console `d sip:peer@192.168.3.100`) → verify outgoing call and clean hang-up.

---

## 6. Live BSNL FTTH SIP Template (`/etc/baresip/accounts`, `chmod 0600`)

Replace all angle-bracket placeholders **locally on the router only** — never commit real values:

```ini
<sip:<SIP_USER>@<SIP_REGISTRAR>>;auth_user=<SIP_AUTH_USER>;auth_pass=<SIP_PASSWORD>;outbound="sip:<SIP_OUTBOUND_PROXY>;transport=udp";regint=3600;audio_codecs=PCMA/8000/1,PCMU/8000/1;answermode=manual
```

---

## 7. Health Check & Safety Checklist
```sh
gr6011-fxs-check
rtkfxs_selftest --status
rtkfxs_selftest --loopback
```
Verify:
1. `i2c_mst1_bit12=1` and `i2cdetect -y -r 0` shows `50: UU` (`0` phantoms).
2. `sds_cfg_live` remains `0x0000000c` (`epon`) or `0x00000008` (`gpon`) — never `0x04`.
3. `gpio0-2` belongs to `&pon`, `gpio1-3` to `green:power`, `gpio1-5` to `btn,reset`.
4. `/lib/firmware/dxs/{fw_dxs-2.1.3.bin,IBB12_R600.BIN}` show `OK` SHA-256 (user-extracted locally, never committed).
5. `/dev/rtkfxs0` permissions are `crw-------` (`0600`, `root:root`).

---

## 8. 1-Minute Analog Handset Test Checklist (`v40`+)

Plug a standard analog RJ11 telephone handset into the GR6011 FXS port (keep optical `laser=0` until step 7) and run:

1. **Status & RX floor:**
   ```sh
   rtkfxs_selftest --status
   rtkfxs_selftest --rx-probe
   ```
   Confirm `/dev/rtkfxs0` (`0600`), `cal_done`, and clean `rx_frames=8`.
2. **Hook & flash detect:** Run `rtkfxs_selftest --watch`; lift handset (`OFF_HOOK`), tap hook-flash (`HOOK_FLASH`), hang up (`ON_HOOK`).
3. **India / BSNL `400 Hz` dial tone:** Run `rtkfxs_selftest --tone dial --ms 3000` while off-hook and confirm clean continuous `400 Hz` tone.
4. **DTMF `0-9 * #`:** With `--watch` active, lift handset and press `0`–`9`, `*`, `#`; confirm every digit arrives as `event=DTMF`.
5. **`<= 3 s` `25 Hz` ring test & ring-trip:** With handset **on-hook**, run `rtkfxs_selftest --ring-test` (`<= 3000 ms` burst, India cadence `400/200/400/2000 ms`). Lift handset mid-ring to confirm instant ring-trip stops AC ringing.
6. **Offline LAN SIP call:** Run `gr6011-voip-setup --lan-test` (no BSNL fiber/credentials needed) and place a 2-way `PCMA` test call from a LAN softphone on `192.168.3.x`.
7. **Final `laser=1` coexistence check:** Re-enable optical TX (`gr6011.pon.laser='1'`), confirm EPON `state up`, `i2cdetect -y -r 0` (`50: UU`, `0` phantoms), `sds_cfg` preserved, and `0` deregs/FEC errors alongside active FXS.

---

## 9. Live Silicon Verification (`feat/phase3-voip` @ `0807f89`, GH `51374424863`, 2026-12-23)

- **Artifact:** `gr6011-full-fxs-voip` **`7,983,375 B` (`7.61 MiB`)**, SHA-256 `9bedae8b5b042880b9430b9dab0a47e40941b3fb30a0ef0c4a1a30024bfa3ba8`.
  - Manifest confirmed: `baresip 4.9.0-r1`, `baresip-mod-g711 4.9.0-r1`, `baresip-mod-rtkfxs 34.0-r1`, `baresip-mod-stdio 4.9.0-r1`, `libre2 4.9.0-r1`, `libopenssl3 3.5.10-r1`, `libpthread 1.2.6-r5`, `luci-app-onu 1.0.0-r4`, `oamd 24.0-r1`, `rtkfxs-selftest 32.0-r1`. Zero `firewall`/`firewall4`/`ustp`/netfilter/`python`/`ubi-utils`.
  - Size note: `libre2` pulled `libcrypto.so.3` (`3,573 KiB`) + `libssl.so.3` (`875 KiB`), accounting for the `+2.07 MiB` image jump vs Pass 2 `full-fxs` (`5.54 MiB`).
- **First-boot safety:** Upstream `/etc/init.d/baresip` (non-root `UID 374`) disabled; `S98baresip-rtkfxs` refused start until `/etc/baresip/accounts` is configured; `/dev/rtkfxs0` `crw------- root:root`; `/overlay` `6.9M` total / `6.5M` free; clean RAM `MemFree 28,672 kB` / `MemAvailable 31,248 kB` (`MemTotal 52,500 kB`).
- **Live `baresip` + `rtkfxs.so` (`--lan-test 127.0.0.1`):**
  - Loaded `ausrc: rtkfxs`, `auplay: rtkfxs`, `PCMU/8000/1`, `PCMA/8000/1`, opened FD `12 -> /dev/rtkfxs0`, reached `baresip is ready.`
  - Footprints with `oamd` (`laser=1`, `state up`) + `baresip` running: **`VmSize 7,528 kB`, `VmRSS 5,376 kB` (`VmData 1,000 kB`, `6` threads)**, **`MemFree 21,860 kB`**, **`MemAvailable 30,032 kB`**.
  - On clean exit: returned `/dev/rtkfxs0` to `IDLE (3) / STANDBY (1) / on-hook / NONE (0)`, `0/0/0` DMA errors, `pcm0` IRQ freed (`0`), `oamd state up` (`deregistered 0`, `los 0`, `driver_errors 0`).
  - Minor log note: under non-interactive `</dev/null` stdin, `stdio.so` prints `epoll_ctl: EPOLL_CTL_ADD: fd=0 (Operation not permitted [1])` (benign under `procd`).
- **FXS loopback + `pcm_idle`:** `1khz_nb_lin` **`pass=1` (`997/1000`, `byteswap_rec=0`)**, `rtkfxs_selftest --loopback` **`PASS` (`997/1000`)**, `pcm_idle` freed `pcm0` IRQ (`0`), `echo_test` OK after idle.

---

## Boot-Time Calibration, Routing & Strict IMS Notes (Phase 6 Fixes)
- **`S97gr6011-dxs-cal` (`/etc/init.d/gr6011-dxs-cal`):** Runs before `S98baresip-rtkfxs` when `/dev/rtkfxs0` and local `/lib/firmware/dxs/{fw_dxs-2.1.3.bin,IBB12_R600.BIN}` are present (idempotent if `cal_done=1` & `fault_latched=0`).
- **No redundant BBD re-upload on `baresip` restart:** `rtkfxs_set_lf_standby()` calls `rtkfxs_sync_dxs_status()` before deciding whether to run `rtkfxs_bringup_dxs()`.
- **Dynamic VoIP VLAN routing (`/etc/hotplug.d/iface/95-gr6011-voip-routes`):** Reads `ifstatus voip` (including netifd `inactive.route` and `inactive["dns-server"]` when `defaultroute='0'` and `peerdns='0'`), routes VoIP DNS servers and optional `gr6011.voip.routes` CIDRs via `pon0.<VLAN>`, and updates `dnsmasq` split-DNS when `gr6011.voip.dns_domain` is set.
- **Strict IMS / C-DOT SBC formatting (live-verified `SIP/2.0 200 OK`):** `gr6011-voip-setup` accepts optional `SIP_AUTH_USER`, `SIP_OUTBOUND`, `SIP_REGINT`, `SIP_LISTEN`, and `SIP_RTP_PORTS`. On C-DOT SBC / BSNL-style registrars: (1) use the exact bare auth username without a leading `+` (otherwise MD5 Digest returns `401 Unauthorized`), (2) omit `:5060` from the registrar URI, (3) **omit `;outbound=`** (sending `Route: <...;lr>` triggers `503 Service Unavailable` + `Retry-After: 600` on `BSNL-SMP`), (4) bind `sip_listen` strictly to the VoIP VLAN IP (`gr6011.voip.bind_sip='1'` lets `95-gr6011-voip-routes` keep it synced across DHCP renewals), and (5) keep `module stdio.so` commented out under `procd`.
- **Live `nofxs` note (`aio-gui-nofxs` @ `8ca34b8`):** Verified `SIP/2.0 200 OK` (`Expires: 1200`, `[1 binding]`, `VmRSS 1,968 kB`, zero FXS drivers). On `nofxs` builds, upstream `/etc/init.d/baresip` reads UCI `/etc/config/baresip` and runs as user `baresip`; `gr6011-setup` populates both `/etc/config/baresip` (`enable='0'`, `chmod 600`) and `/etc/baresip/{config,accounts}` (`chown baresip:baresip`), and `95-gr6011-voip-routes` handles both `baresip-rtkfxs` and upstream `baresip`.
