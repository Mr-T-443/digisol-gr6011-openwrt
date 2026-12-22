# DG-GR6011 Phase 3 FXS VoIP Guide (`baresip` + `/dev/rtkfxs0`)

Lightweight SIP/VoIP template for the **DIGISOL DG-GR6011** ONU running OpenWrt `Linux 6.18.68` (`v27` live on BSNL FTTH EPON, **`22.9 MiB` free RAM** out of `64 MiB` DDR2 SiP).

> **Zero secrets policy:** Do not commit real SIP usernames, passwords, phone numbers, or provider credentials into git. Populate `<SIP_USER>`, `<SIP_PASSWORD>`, and `<SIP_REGISTRAR>` locally on the router (`/etc/baresip/accounts`, `chmod 0600`).

---

## 1. RAM Budget on `64 MiB` DDR2 (`v27` Live Baseline)
- Live `v27` (`oamd` + `pppd` + `dnsmasq` + kernel/EPON): **`~22.9 MiB` free RAM**.
- **`baresip`** (minimal C SIP UA with `stdio`/`g711`/`sip`/`rtkfxs` modules only, no TLS/video/UI bloat): typically **`~1.5–2.5 MiB` RSS**, leaving **`~20 MiB` free** for page cache and NAT/PPPoE bursts.
- Optional **Asterisk 22/24 LTS (`chan_pjsip` + `chan_rtkfxs`)**: higher flash (~`1.7–2.5 MiB`) and RAM (~`8–12 MiB` RSS); use only if multi-account dialplans or IVR are required.

---

## 2. India / BSNL Tone & Ring Constants (Matches `uapi/linux/rtkfxs.h`)
| Parameter | Value | Notes |
|---|---|---|
| Dial tone | **`400 Hz`** continuous | Matches stock `VOIP_TBL.TONE_OF_COUNTRY=13` |
| Ringback tone | **`400 Hz`**, `0.4 s ON / 0.2 s OFF / 0.4 s ON / 2.0 s OFF` | Standard India/BSNL cadence |
| Busy tone | **`400 Hz`**, `0.75 s ON / 0.75 s OFF` | Standard India/BSNL cadence |
| Ring signal | **`25 Hz`**, `1.0 s ON / 2.0 s OFF` (bench max `<= 10 s` burst!) | Hard-capped in kernel FSM (`RTKFXS_MAX_RING_BURST_MS=10000`) |
| Preferred codec | **`PCMA` (`G.711 A-law`)**, fallback `PCMU` | Standard in India/BSNL PSTN/IMS |
| Kernel PCM frame | `8 kHz`, `16-bit` signed linear mono, `160 B` (`10 ms`) | `/dev/rtkfxs0` `read()`/`write()` |

---

## 3. Minimal `baresip` Configuration Template (`/etc/baresip/`)

### `/etc/baresip/config`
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
module			stdio.so

# India / BSNL 400 Hz tone hints (when synthesized by baresip/auplay)
# dial_tone=400, ringback=400 (0.4/0.2/0.4/2.0s), busy=400 (0.75/0.75s)
```

### `/etc/baresip/accounts` (keep `chmod 0600`, NEVER commit real values!)
```ini
# LAN bench test (zero WAN/IMS dependency):
# <sip:fxs@192.168.3.1>;regint=0;audio_codecs=PCMA/8000/1,PCMU/8000/1

# BSNL FTTH IMS / SIP template (fill locally on device only):
<sip:<SIP_USER>@<SIP_REGISTRAR>>;auth_user=<SIP_AUTH_USER>;auth_pass=<SIP_PASSWORD>;outbound="sip:<SIP_OUTBOUND_PROXY>;transport=udp";regint=3600;audio_codecs=PCMA/8000/1,PCMU/8000/1;answermode=manual
```

---

## 4. Health Check & Safety Checklist
Run before and after every bench test:
```sh
gr6011-fxs-check
```
Verify:
1. `i2c_mst1_bit12=1` and `i2cdetect -y -r 0` shows `50: UU` (`0` phantoms).
2. `sds_cfg_live` remains `0x0000000c` (`epon`) or `0x00000008` (`gpon`) — never `0x04`.
3. `gpio0-2` belongs to `&pon`, `gpio1-3` to `green:power`, `gpio1-5` to `btn,reset`.
4. `/lib/firmware/dxs/{fw_dxs-2.1.3.bin,IBB12_R600.BIN}` show `OK` SHA-256 (stored locally, never committed).

---

## 5. Minimal `baresip` OpenWrt Package Snippet & `rtkfxs_selftest` (`v31`)

`RTKFXS_IOC_SELF_TEST` now uses `_IOWR` (`sizeof == 16` unchanged, updated in `include/uapi/linux/rtkfxs.h`). Keep `baresip` stripped to audio/SIP essentials for the `64 MiB` DDR2 RAM budget (`~1.5–2.5 MiB` RSS; no video, ALSA, TLS, or SRTP):

```sh
# In pinned OpenWrt build tree:
./scripts/feeds update packages
./scripts/feeds install baresip

# Add to openwrt-port/config/gr6011-squashfs.config:
#   CONFIG_PACKAGE_rtkfxs-selftest=y
#   CONFIG_PACKAGE_baresip=y
#   CONFIG_PACKAGE_baresip-mod-g711=y
#   CONFIG_PACKAGE_baresip-mod-account=y
#   CONFIG_PACKAGE_baresip-mod-menu=y
#   CONFIG_PACKAGE_baresip-mod-stdio=y
```

Run bench verification before starting `baresip` (zero credentials stored in git):
```sh
gr6011-fxs-check
rtkfxs_selftest --status
rtkfxs_selftest --loopback
```
