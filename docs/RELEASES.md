# DIGISOL DG-GR6011 Release Editions & Weekly Auto-Builds

Twenty-seven lean OpenWrt (7 base + 20 router add-on variants) (`realtek/rtl960x`, `Linux 6.18.68`, `mips_24kc_musl` BE, pinned snapshot `b4e9ce1`) editions are built for the **DIGISOL DG-GR6011** (`~52.5 MiB` usable RAM, `14.5 MiB` `firmware` partition, **EPON only** — GPON `O1 -> O5` untested; contributors see [`GPON-PORTING-GUIDE.md`](GPON-PORTING-GUIDE.md)).

Every edition includes:
- **Minimal flash & RAM defaults:** `-Os` kernel (`CONFIG_KERNEL_CC_OPTIMIZE_FOR_SIZE=y`), `CONFIG_SLUB_TINY=y`, `NO_HZ_IDLE`, `RX 256 / TX 512` GMAC rings (`eth0` IRQ `26` pinned to `CPU1`), `vm.min_free_kbytes=2048`, `stp='0'`, `packet_steering='0'`, C-only `i2c-tools`, and **zero** `CONFIG_DEVMEM`, `uboot-envtools`, `ubi-utils`, `ustp`, `python3`, or `libopenssl`.
- **Full dual-stack IPv4 + IPv6 client support:** `odhcp6c` (DHCPv6 + PD client) and `odhcpd-ipv6only` (RA/SLAAC/DHCPv6 server), `network.lan.ip6assign='60'`, `dhcp.lan.{ra,dhcpv6}='server'`, `dhcp.lan.ra_slaac='1'`, `ra_flags='managed-config' 'other-config'`, `dhcp.wan.ignore='1'`, and `filter_aaaa='0'` where `dnsmasq` is installed (serving both delegated public ISP prefixes and ULA to LAN clients).
- **Hardware UX & common CLI tools:** `green:wan` (`pon0` `netdev`) + `green:power` LEDs, `btn,reset` (`gpio1-5`, `kmod-gpio-button-hotplug`), `oamd`, tiny C11 **`pon-track`**, and interactive EPON wizard **`gr6011-setup`** (sets `0600` on `/etc/config/gr6011`, `/etc/config/network`, and `/etc/baresip/{config,accounts}`).
- **VoIP stack split:**
  - **Recommended no-FXS VoIP (`aio-gui-nofxs` / `gui-v-nofxs`, `headless-rb-voip` / `rb-v-nofxs`):** Ships **`siproxd`** (`CONFIG_SIPROXD_MAX_CLIENTS=32`, RTP `7070-7089`, zero ISP SIP creds on router) — clean, lightweight SIP/UDP proxy for softphones/IP phones over LAN (replaces `baresip` post-`8ca34b8`).
  - **Experimental FXS (`*-fxs`):** Ships OpenSSL-free `baresip 4.9.0` + `baresip-mod-rtkfxs` (`libre 4.9.0` linked against `libmbedtls21` via `strip-openssl.py`, `VmRSS ~1.9 MiB`). Experimental — tricky to configure and can break easily.
- **GPON warning:** **EPON only** is verified; GPON (`O1 -> O5` + OMCI) is very early stage and untested (no GPON hardware available).

> **Verify checksums before flashing:** Always run `sha256sum -c sha256sums`, confirm hardware revision first, and keep your original `16 MiB` SPI NOR backup safe. After `sysupgrade -n`, allow ~45–60 s on first boot for JFFS2 `/overlay` formatting on `mtd7`. For first-time stock-to-OpenWrt installation, see [`INSTALLATION.md`](INSTALLATION.md).

---

## 7-Edition Release Matrix (Phase 6 — Dual-Stack IPv4/IPv6, Slim Defaults)

| Short Name | Edition (Artifact Name) | Config File | GUI (`luci-app-onu`) | FXS (`/dev/rtkfxs0`) | VoIP Stack | Route Stack (`fw4`/`ppp`/`dnsmasq`) | Default Mode |
|---|---|---|---|---|---|---|---|
| **`gui-v-nofxs`** | **`aio-gui-nofxs`** *(rec.)* | `gr6011-aio-gui-nofxs.config` | Lean LuCI + `luci-app-firewall` | No | **`siproxd`** (`MAX_CLIENTS=32`) | Yes (`fw4` `input=REJECT` + `ppp` + `dnsmasq` + `iperf3`) | Router / Bridge |
| **`rb-v-nofxs`** | **`headless-rb-voip`** *(rec.)* | `gr6011-headless-rb-voip.config` | No | No | **`siproxd`** (`MAX_CLIENTS=32`) | Yes (`fw4` `input=REJECT` + `ppp` + `dnsmasq`) | Router / Bridge |
| **`rb-nofxs`** | `headless-rb-nofxs` | `gr6011-headless-rb-nofxs.config` | No | No | None | Yes (`fw4` `input=REJECT` + `ppp` + `dnsmasq`) | Router / Bridge |
| **`b-bare`** | `headless-bridge-bare` | `gr6011-headless-bridge-bare.config` | No | No | None | None *(keeps `odhcp6c` + `odhcpd-ipv6only`)* | Bridge only |
| **`gui-fxs`** *(exp.)* | `aio-gui-fxs` | `gr6011-aio-gui-fxs.config` | Lean LuCI + `luci-app-firewall` | Experimental + `rtkfxs-selftest` | `baresip` + `rtkfxs.so` | Yes (`fw4` `input=REJECT` + `ppp` + `dnsmasq` + `iperf3`) | Router / Bridge |
| **`rb-fxs`** *(exp.)* | `headless-rb-fxs` | `gr6011-headless-rb-fxs.config` | No | Experimental + `rtkfxs-selftest` | `baresip` + `rtkfxs.so` | Yes (`fw4` `input=REJECT` + `ppp` + `dnsmasq`) | Router / Bridge |
| **`b-fxs`** *(exp.)* | `headless-bridge-fxs` | `gr6011-headless-bridge-fxs.config` | No | Experimental + `rtkfxs-selftest` | `baresip` + `rtkfxs.so` | None *(keeps `odhcp6c` + `odhcpd-ipv6only`)* | Bridge only |

*Code legend:* `aio`/`gui` = LuCI web UI · `headless` = SSH/CLI only · `r/b` (`rb`) = router + bridge (`fw4`/PPPoE/`dnsmasq`) · `b` = bridge only (no `fw4`/PPPoE/`dnsmasq`) · `nofxs` = no RJ11 phone port · `fxs` = experimental RJ11 phone port · `v`/`voip` = SIP/UDP calling via `siproxd` · `bare` = bare-metal bridge.

*Firewall policy:* All 5 router/standalone editions (`aio-gui-*` with `luci-app-firewall` and `headless-rb-*`) plus legacy router configs include `firewall4` (`nftables`, `input=REJECT` default, zero legacy `fw3`). Only the 2 bridge-only editions (`headless-bridge-fxs`, `headless-bridge-bare`) omit `firewall4`.

### Router Add-On Suffix Matrix (20 Additional Editions — Total `27`)

Every **router (`r/b`)** base (`gui-v-nofxs`, `gui-fxs`, `rb-v-nofxs`, `rb-nofxs`, `rb-fxs`) also builds with each suffix below (`5 × 4 = 20` new images). **Bridge-only (`b-bare`, `b-fxs`)** editions do not receive `sq`/`doh`/`chr`/`sqdoh`.

| Suffix | Backend Packages | LuCI App (GUI only) | Preconfigured Defaults |
|---|---|---|---|
| **`-sq`** | `sqm-scripts`, `kmod-sched-cake` | `luci-app-sqm` *(omitted on headless)* | `pppoe-wan`, **`90000`/`90000` kbit/s (`90/90 Mbps`)**, `layer_cake.qos`, `ethernet` overhead `44`, `tcMPU=64`, `nat dual-dsthost`/`dual-srchost`, flow offloading off |
| **`-doh`** | `https-dns-proxy` | `luci-app-https-dns-proxy` *(omitted on headless)* | Dual-stack IPv4+IPv6 **Cloudflare** (`5053`) + **Google** (`5054`), `force_ip_family='auto'`, `noresolv='1'`, `wan.peerdns='0'` (no ISP DNS), `notrack_dns='0'`, preserves VoIP split-DNS |
| **`-chr`** | `chrony` *(plain, non-NTS)* | **None** *(no `luci-app-chrony` on any edition)* | `sysntpd` disabled, RAM driftfile (`/var/run/chrony/chrony.drift`), India S1 + PTB/Netnod/TimeNL/HKO/NICT consensus (no leap smearing, no fake `local stratum`), **IPv4-only LAN NTP server** (`bindaddress 0.0.0.0`, `deny ::/0`, `cmdport 0`) |
| **`-sqdoh`** | Both `-sq` + `-doh` | Both `luci-app-sqm` + `luci-app-https-dns-proxy` *(GUI only)* | Combines both preconfigured defaults above |

**Common across all `27` editions:** tiny C11 **`gr6011-tidy`** (threshold-gated RAM/`/tmp` hygiene via cron every 15 min, RAM-only cooldown, zero flash writes), `pon-track`, `gr6011-setup` (defaults `network.wan.mtu='1480'` for `1488 B` PPPoE/VLAN PMTU blackhole safety), `oamd`, dual-stack IPv4/IPv6, zero OpenSSL, zero `fw3`.

### Common CLI Tools in All 27 Editions
- **`gr6011-tidy`** (`gr6011-tidy -s`, `-q`, `-f`, `--dry-run`): tiny C11 threshold-gated RAM, conntrack & `/tmp` hygiene helper scheduled every 15 min via cron (RAM-only cooldown, drops pagecache only when `MemAvailable < 8 MiB` and slab only if still `< 5 MiB`, zero SPI-NOR wear).
- **`pon-track`** (`pon-track`, `pon-track -w [SEC]`, `pon-track -c`): standalone C11 utility (`chronyc tracking`-style aligned EPON optical/OAM/FEC/IRQ/RAM status; zero external libs, zero `libm`, zero forks).
- **`gr6011-setup`**: interactive EPON-only onboarding wizard prompting for WAN PPPoE MAC, PPPoE username/password (blank = L2 bridge), Internet VLAN ID + 802.1p priority, optional VoIP (phone user, password, VLAN ID + priority, SIP host, port on VoIP builds), and explicit laser TX opt-in (`0600` configs, no logged secrets). Configures `network.lan.ip6assign='60'`, removes static `network.wan6` so PPPoE `ipv6='auto'` owns dynamic `wan_6`, enables `odhcpd` RA/SLAAC/DHCPv6, and enforces `firewall.@defaults[0].input='REJECT'` when `fw4` is present.

---

## Published Incrementing Release `v0.1.1` (`master` @ `7e825df`, GH `51453569871`)

Live on GitHub Releases as **`v0.1.1`** (16 assets, 7 base editions) alongside untouched **`weekly-2026-12-23`**. Next push/dispatch builds the expanded **27-edition** lineup (`+sq`, `+doh`, `+chr`, `+sqdoh` on all 5 router bases + `gr6011-tidy` + `wan.mtu=1480`) and publishes **`v0.1.2`**.

---

## Previous Baseline Release `weekly-2026-12-23` (`master` @ `0dba90f`, GH `51447238264`)

Live at [`releases/tag/weekly-2026-12-23`](https://github.com/Mr-T-443/digisol-gr6011-openwrt/releases/tag/weekly-2026-12-23) (16 assets: 7 `.bin`, 7 `.manifest`, `profiles.json`, `sha256sums`; all 7 verified with `sha256sum -c sha256sums`). Future runs publish unique incrementing semver tags (`v0.1.1`, `v0.1.2`, ...) and never overwrite existing releases.

| Edition | Size (Bytes / MiB) | Pkgs | VoIP | `fw4` / `luci-fw` | SHA-256 (`0dba90f`) |
|---|---:|---:|---|---|---|
| **`aio-gui-fxs`** | `6,836,495 B` (`6.52 MiB`) | `116` | `baresip` + `rtkfxs.so` | `fw4` + `luci-app-firewall` | `f99f3ad437a84b5e90bb57babce2f2713ba341c699a3039f96a1762e95bdecdf` |
| **`aio-gui-nofxs`** | `6,070,543 B` (`5.79 MiB`) | `114` | **`siproxd`** (`MAX_CLIENTS=32`) | `fw4` + `luci-app-firewall` | `3f65c45b52e18de4122b534f4fb6a4353ea844308e5b4d01bf86cde255d408c1` |
| **`headless-bridge-fxs`** | `5,501,199 B` (`5.25 MiB`) | `63` | `baresip` + `rtkfxs.so` | *(omitted — bridge only)* | `f4d6a3d5c7455b098488fa33aba134cfb2ba7a9812474ff2076dc1f55b434a39` |
| **`headless-bridge-bare`** | `4,636,943 B` (`4.42 MiB`) | `55` | None | *(omitted — bridge only)* | `bf7fb84ff6564294c621683a42e9e8e0dcc48a341f671f52cf4cfcec483d9da3` |
| **`headless-rb-fxs`** | `6,271,247 B` (`5.98 MiB`) | `87` | `baresip` + `rtkfxs.so` | `fw4` | `8803e06b4056febf6880514eb99d7c6afa341e44c6cda17dc6850567985161a9` |
| **`headless-rb-nofxs`** | `5,406,991 B` (`5.16 MiB`) | `79` | None | `fw4` | `ae41c02b72056d73e1a2b5875e559d3678cbd3f15a71aad561a553d3e45c97d0` |
| **`headless-rb-voip`** | `5,501,199 B` (`5.25 MiB`) | `84` | **`siproxd`** (`MAX_CLIENTS=32`) | `fw4` | `e076751b02769da642e430d070ed8e16f2bac019a28cb8f672349e9bfc39e23a` |

- **Manifest audit (7/7):** Zero `libopenssl`, `openssl`, `libcrypto`, `libssl`, `uboot-envtools`, `ubi-utils`, `ustp`, `python3`, or legacy `firewall` (`fw3`). `siproxd` (`2025.07.24~0bb5dd4a-r1`, `CONFIG_SIPROXD_MAX_CLIENTS=32`) replaces `baresip` on `aio-gui-nofxs` (`-753,664 B` vs `8ca34b8`) and `headless-rb-voip` (`-761,856 B` vs `8ca34b8`). `baresip 4.9.0` + `rtkfxs-selftest` only on `*-fxs`. `firewall4` on all 5 router editions; omitted on both `headless-bridge-*`.
- **Live-verified `aio-gui-nofxs` (`0dba90f`, `siproxd`, SHA-256 `3f65c45b...`):** Clean `sysupgrade -n` + reboot persistence confirmed (`/dev/mtdblock7` `8.7M` / `8.3M` free, `MemAvailable 30,296 kB`, `oamd` `auth ok` `laser=1`, `pppoe-wan` IPv4 `6.85 ms` avg + `wan_6` DHCPv6 PD `37.60 ms` avg `0%` loss, `2` global `br-lan` IPv6 addrs, `fw4` `voip` zone UDP `68`/`5060`/`7070-7089`, split-DNS active, jailed `siproxd` `0.0.0.0:5060` `VmRSS 2,220 kB` + `ujail 1,248 kB`, `libosip2`/`libltdl` only — zero OpenSSL/FXS, `0600` configs, `green:wan [netdev]`, IRQ `26` -> `CPU1`).

---
## Previous Verified Release `weekly-2026-12-23` (`master` @ `8ca34b8`, GH `51436035644`)

*(Note: Table below shows verified `8ca34b8` SHAs prior to switching `aio-gui-nofxs` and `headless-rb-voip` from `baresip` to `siproxd`.)*


Pre-IPv6 Phase 6 (`59bc0fa`, GH `51402765859`) trimmed `-6.1%` to `-8.7%` vs Phase 5 via `-Os` + `SLUB_TINY` + dropping `uboot-envtools`; adding full dual-stack IPv4/IPv6 (`odhcpd-ipv6only` on all 7, plus `odhcp6c` on `headless-bridge-*`) added only `+48–52 KiB` (`+80 KiB` on bridge editions):

Live at [`releases/tag/weekly-2026-12-23`](https://github.com/Mr-T-443/digisol-gr6011-openwrt/releases/tag/weekly-2026-12-23) (16 assets: 7 `.bin`, 7 `.manifest`, `profiles.json`, `sha256sums`; all 7 verified with `sha256sum -c sha256sums`).

| Edition | Size (Bytes / MiB) | Pkgs | `fw4` / `luci-fw` | SHA-256 (`8ca34b8`) |
|---|---:|---:|---|---|
| **`aio-gui-fxs`** | `6,832,399 B` (`6.52 MiB`) | `116` | `fw4` + `luci-app-firewall` | `c618495f09956bd3cc6a95373db92b6045103bdc9e560be436c1378616de988d` |
| **`aio-gui-nofxs`** | `6,824,207 B` (`6.50 MiB`) | `113` | `fw4` + `luci-app-firewall` | `eef1bf0894181524b506061f9eaed90cf43b895653918b13e2e4947bb59b41a1` |
| **`headless-bridge-fxs`** | `5,497,103 B` (`5.24 MiB`) | `63` | *(omitted — bridge only)* | `8ff531dc00645d2c376909b70ca9a51fe4546ec5066aabcb27c7a18ea5daa3b2` |
| **`headless-bridge-bare`** | `4,632,847 B` (`4.42 MiB`) | `55` | *(omitted — bridge only)* | `b9a065e133df11d47a97894e6e3517cb7d151382983e6a7d17a1abec30bb141f` |
| **`headless-rb-fxs`** | `6,271,247 B` (`5.98 MiB`) | `87` | `fw4` | `64ca2a4ac71228d0902003087501f381ccd6cd6bae645255dad174a8a0c45dc0` |
| **`headless-rb-nofxs`** | `5,406,991 B` (`5.16 MiB`) | `79` | `fw4` | `2ba0a95889e25a2b691454752f5934f39c9a9ec261896099f6bbe7922f37a9e9` |
| **`headless-rb-voip`** | `6,263,055 B` (`5.97 MiB`) | `84` | `fw4` | `5df4e02ee88ef71b22402ff53d7c8acedbbb37425e0ab6ceb5c92e3bc6a06555` |

- **Manifest audit (7/7):** Zero `libopenssl`, `openssl`, `libcrypto`, `libssl`, `uboot-envtools`, `ubi-utils`, `ustp`, or `python3`. `libmbedtls21` (`3.6.8-r2`) on all 7; `odhcp6c` + `odhcpd-ipv6only` on all 7; `firewall4` + `nftables-json` + `kmod-nf-nat` on all 5 router editions (`aio-gui-*`, `headless-rb-*`) as of post-`weekly-2026-12-23` fix (omitted only on `headless-bridge-*`); `rtkfxs-selftest` + `baresip-mod-rtkfxs` only on `*-fxs`; `libre2` + `baresip` on the 5 VoIP editions; `luci-app-onu` only on `aio-gui-*`.
- **Live silicon (`headless-rb-fxs` @ `7de4179`, JFFS2 `/overlay`):**
  - `MemTotal 53,776 kB`, `MemFree 28,912 kB` (`29,268 kB` with `oamd`), **`MemAvailable 32,008–32,556 kB`**, `/overlay` `8.5M` (`472.0K` used, **`8.1M` free**), `lsmod=37`.
  - `table inet fw4` active (`input=REJECT`), jailed `odhcpd` + `dnsmasq` (`filter_aaaa='0'`), `br-lan` ULA `/60` with `odhcpd.pio.br-lan` SLAAC `/64` prefix active.
  - `green:wan` `[netdev]` `dev=pon0`, `eth0` IRQ `26` auto-pinned `smp_affinity=2`, `0600` on `/dev/rtkfxs0`, `/etc/config/gr6011`, `/etc/config/dropbear`, `/etc/baresip/config`, and `/etc/baresip/accounts`.
  - `ldd` on `baresip` and `rtkfxs.so`: `libmbedcrypto.so.16` only (zero OpenSSL).
  - DXS calibration (`fw_ver=0x02010300`, `fw_mode=2`, `bbd_cal standby` 6 TLVs / 21 chunks) + `dxs_loop=0` / `lf_state=active`: **`rtkfxs_selftest --loopback` `PASS` (`997/1000`, `raw_peak=5120`, `byteswap_rec=0`, `0/0/0` errors)**; `oamd restart` (x2, `laser=0`) passed cleanly.
  - **Live-verified `aio-gui-fxs` (`8ca34b8`, `luci-app-onu` `d137b29`):** Clean `sysupgrade -n` + reboot persistence confirmed (`/dev/mtdblock7` `8.0M` / `7.5M` free, `fw4` `input=REJECT`/`forward=REJECT`, `S97gr6011-dxs-cal` auto-calibrated at boot, `rtkfxs_selftest --loopback` `PASS` `997/1000`, `DXS BBD TLV` count unchanged on `baresip` start, `luci.onu` busy fallback active, `pbo_reserved_mem` `0x%pa` fixed, `oamd` `OPERATIONAL` with `laser=1`, dual-stack IPv4+IPv6 PD active, `baresip` registered **`SIP/2.0 200 OK` (`Expires: 1200`, `1 binding`)** against C-DOT SBC without `Route:` header).
  - **Live-verified `aio-gui-nofxs` (`8ca34b8`, SHA-256 `eef1bf08...`):** Clean `sysupgrade -n`, zero FXS kernel drivers/devices (`/dev/rtkfxs0`, `rtl9603d-dxs`, `rtl9603d-pcm`, `rtkfxs.so` absent, `luci.onu` `"fxs": null`), `/dev/mtdblock7` `8.0M` / `7.6M` free, `MemAvailable 28,308 kB`, `fw4` `input=REJECT`/`forward=REJECT`, `oamd` `OPERATIONAL` with `laser=1`, dual-stack IPv4 + IPv6 PD (`ping 1.1.1.1` `4.93–6.50 ms`, `ping -6` `38.26–38.99 ms`), `95-gr6011-voip-routes` routing/split-DNS verified, and `baresip` (`VmRSS 1,968 kB`) registered **`SIP/2.0 200 OK` (`Expires: 1200`, `[1 binding]`)**.
  - *Earlier `99-gr6011` note:* scans `network.@device[0..3]` for `name='lan1'` (instead of reading empty `@device[0].macaddr`) so `gr6011.pon.epon_mac` populates automatically on fresh boots (`laser='0'` still OFF by default).

---

## Auto-Incrementing Versioned Releases (`.github/workflows/weekly-release.yml`)
- **Schedule:** Every **Monday at 03:00 UTC** (`cron: '0 3 * * 1'`) plus manual `workflow_dispatch` (`publish_release` toggle, optional `release_version`, `openwrt_ref` defaulting to `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`).
- **Non-overwriting versioning:** Each published release resolves the highest existing `vX.Y.Z` tag across GitHub Releases and git tags, increments the patch number (`v0.1.1`, `v0.1.2`, ...; starts at `v0.1.1` leaving historical `weekly-2026-12-23` intact), and refuses to overwrite if a tag or release already exists.
- **GitHub Releases active:** Historical baseline **`weekly-2026-12-23`** (`0dba90f`, GH `51447238264`) holds all 7 `siproxd`-updated `.bin` images, `.manifest` files, combined `sha256sums`, and `profiles.json`.
- **On failure:** Retries single-threaded with `V=s`, appends the last 120 lines to the workflow summary, and uploads **`build-verbose-<edition>-<run>.log`** (`30`-day retention).
- **Branch policy:** Stay on OpenWrt snapshot (`b4e9ce1`, `Linux 6.18.68`) until an OpenWrt stable release includes `realtek/rtl960x`.

---

## Historical Verified Baselines
- **Phase 6 pre-release (`7de4179`, GH `51412710629`, prior to `99-gr6011` `lan1` MAC fix):** identical byte sizes to `weekly-2026-12-23`.
- **Phase 5 (`master` @ `be3ec8b`, OpenSSL-free MbedTLS 4-edition):** `aio-gui-fxs` `6,668,559 B` (`baresip VmRSS 1,924 kB`, `998/1000`), `aio-gui-nofxs` `6,660,367 B` (`1,892 kB`), `headless-bridge-fxs` `5,849,359 B` (`997/1000`, `MemAvailable 32,532 kB`), `headless-bridge-bare` `4,985,103 B` (`55` pkgs, `MemAvailable 34,048 kB`).
- **Pass 2 (`master` @ `4d9f224`):** `full-fxs` `5,808,399 B`, `pon-only` `5,804,303 B` (`RX 256 / TX 512`, `eth0` IRQ `26` on `CPU1`).
- **Legacy config files:** `gr6011-full-fxs.config`, `gr6011-full-fxs-voip.config`, `gr6011-pon-only.config`, `gr6011-squashfs.config`, and `gr6011-initramfs.config` remain in `openwrt-port/config/` for reference/bench debugging (`initramfs` keeps `CONFIG_DEVMEM`).
