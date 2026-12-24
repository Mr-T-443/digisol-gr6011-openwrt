# DIGISOL DG-GR6011 Release Editions & Auto-Builds

Five clean OpenWrt (`realtek/rtl960x`, `Linux 6.18.68`, `mips_24kc_musl` BE, pinned snapshot `b4e9ce1`) editions are built for the **DIGISOL DG-GR6011** (`~52.5 MiB` usable RAM, `14.5 MiB` `firmware` partition, **EPON only** — GPON `O1 -> O5` untested; see [`GPON-PORTING-GUIDE.md`](GPON-PORTING-GUIDE.md)).

Every edition keeps slim flash/RAM defaults (`-Os` kernel, `CONFIG_SLUB_TINY=y`, `NO_HZ_IDLE`, `RX 256 / TX 512` GMAC rings, `eth0` IRQ `26` on `CPU1`, `vm.min_free_kbytes=2048`, `net.ipv4.tcp_mtu_probing=1`, `stp='0'`, `packet_steering='0'`, C-only `i2c-tools`, and **zero** `CONFIG_DEVMEM`, `uboot-envtools`, `ubi-utils`, `ustp`, `python3`, `fw3`, or OpenSSL).

> **Verify checksums before flashing:** Run `sha256sum -c sha256sums`, keep your original `16 MiB` SPI NOR backup safe, and allow ~45–60 s on first boot after `sysupgrade -n` for JFFS2 `/overlay` formatting on `mtd7`. See [`INSTALLATION.md`](INSTALLATION.md).

---

## Current Verified Release `v0.1.4` (`master` @ `817876f`, GH `51562810441`)

| # | Spec | Artifact Name | Short Name | Config File | GUI | Mode / `fw4` | Router Extras (`SQM`+`DoH`+`Chrony`+`MQTT+WS`) | VoIP / FXS |
|---:|---|---|---|---|---|---|---|---|
| **1** | `gui+sqm+doh+rb+chr+mqtt+ws+voip+nofxs+pon` | **`gui-rb-voip-nofxs`** *(rec.)* | `gui-v-nofxs` | `gr6011-gui-rb-voip-nofxs.config` | Yes + `iperf3` | `r/b` (`fw4` + `luci-app-firewall`) | **SQM `90/90` + LuCI, DoH + LuCI, non-NTS Chrony (CLI), MQTT+WS (CLI)** | **`siproxd`** (`MAX_CLIENTS=32`, no FXS) |
| **2** | `gui+sqm+doh+rb+chr+mqtt+ws+voip+fxs+pon` *(AIO)* | **`gui-rb-aio-fxs`** *(exp.)* | `gui-aio-fxs` | `gr6011-gui-rb-aio-fxs.config` | Yes + `iperf3` | `r/b` (`fw4` + `luci-app-firewall`) | **SQM `90/90` + LuCI, DoH + LuCI, non-NTS Chrony (CLI), MQTT+WS (CLI)** | `baresip` + FXS *(exp.)* |
| **3** | `gui+pon+rb` | `gui-rb-bare` | `gui-pon-rb` | `gr6011-gui-rb-bare.config` | Yes + `iperf3` | `r/b` (`fw4` + `luci-app-firewall`) | None | None |
| **4** | `gui+pon+b` | `gui-bridge` | `gui-pon-b` | `gr6011-gui-bridge.config` | Yes (`luci-app-onu` only) | `b` (Bridge only, no `fw4`) | None | None |
| **5** | `hl+pon+bridge` | `headless-bridge-bare` | `hl-pon-bridge` | `gr6011-headless-bridge-bare.config` | No | `b` (Bridge only, no `fw4`) | None | None |

| Edition | Size (Bytes / MiB) | Pkgs | SHA-256 (`v0.1.4`) |
|---|---:|---:|---|
| **`gui-rb-voip-nofxs`** (`gui-v-nofxs`) | `7,352,591 B` (`7.01 MiB`) | `133` | `084c42f385ecdedb2065b4abb4fee2209940905f6477a25c689efa427f713eda` |
| **`gui-rb-aio-fxs`** (`gui-aio-fxs`) | `8,179,983 B` (`7.80 MiB`) | `136` | `5624187647a3f8063e6bce06bdd8b1aaf69e2d753cb691ad1592b073ed12ec0f` |
| `gui-rb-bare` (`gui-pon-rb`) | `5,980,431 B` (`5.70 MiB`) | `110` | `f92e81f49f2a30601f235164dd0525ec64ef21588dd5f87e827e503f0a76939b` |
| `gui-bridge` (`gui-pon-b`) | `5,128,463 B` (`4.89 MiB`) | `81` | `2fc22e235fb7bde1370ca57d2218888a1de0ad0667b5c3552442b1a7bb36a142` |
| `headless-bridge-bare` (`hl-pon-bridge`) | `4,645,135 B` (`4.43 MiB`) | `56` | `30805fa290690d5f7db345ebdf1b75f3ce081c832b522efe0e98454319435e12` |

- **Manifest audit (5/5):** Zero `libopenssl`, `openssl`, `libcrypto`, `libssl`, `uboot-envtools`, `ubi-utils`, `ustp`, `python3`, `firewall` (`fw3`), `chrony-nts`, `luci-app-chrony`, `mosquitto-ssl`, `libwebsockets-openssl`, `libwebsockets-full`, or `luci-app-mosquitto`. `mosquitto-nossl 2.0.23-r2`, `libwebsockets-mbedtls23 5.1.0-r1`, and `libcap 2.78-r1` appear strictly on Editions 1 & 2. (`v0.1.3` remains available as rollback.)
- **Live-verified `gui-rb-voip-nofxs` (`v0.1.4`, `817876f`, SHA-256 `084c42f3...`):** Clean `sysupgrade -n` factory reset onto `/dev/mtdblock7` JFFS2 (`7.5M` total, `444.0K` used, **`7.1M` free**, idle `MemAvailable 29,840 kB`, post-config `22,872–23,572 kB`). Distinct EPON/WAN/VoIP MACs configured (`pon0.202` + `pon0.1831`), `TZ=IST-5:30`, `oamd` `OPERATIONAL`/`auth ok` (TX `+2.1 dBm`, RX `-23.0 dBm`, `dereg/los/err=0`, `FEC corr/uncorr/crc8=0`, IRQ `26` -> `CPU1`, `green:wan [netdev]`). `pppoe-wan` **`mtu 1480`** (`V4_1480` & `V6_1480` `0%` loss; `6.39 ms` IPv4 / `38.42 ms` IPv6, `2` global `br-lan` IPv6 addrs), SQM `cake` `90/90` (`0` drops, `flow_offloading=0/0`), DoH + split-DNS OK. Chrony Stratum `3` (`1.00 ms` offset, `-56 µs` last offset, `0.73 ms` root dispersion, `Leap status: Normal`, bound `0.0.0.0:123` only; IPv6 UDP/123 refused across ULA/GUA/LLA). **`mosquitto 2.0.23` + `libwebsockets-mbedtls 5.1.0`** (`2,380 kB` RSS, zero OpenSSL/LuCI, RAM-only, bound `192.168.3.1:1883` + `:9001` only, IPv6 TCP refused, `0600 mosquitto:mosquitto`): disabled by default on fresh boot; once configured, both TCP `1883` and WebSocket `9001` rejected anonymous + wrong password (`rc=5`) and passed authenticated `PUB`/`SUB` echo. `siproxd` (`2,212+1,236 kB` RSS), `fw4` `input_wan` blocks `123`/`1883`/`9001`/`5060`, `gr6011-tidy` + optional `gr6011-maint` (`5/5` gates `PASS`) active.
- **Live-verified `gui-rb-voip-nofxs` (`v0.1.3`, `82aea9a`, SHA-256 `23f0bd34...`, `up 46 min`):** Clean `sysupgrade -n` onto `/dev/mtdblock7` JFFS2 (`7.9M` total, `444.0K` used, **`7.5M` free**, `MemAvailable 21,888–23,284 kB`). `oamd` `OPERATIONAL`/`auth ok` (`laser=1`, TX `+2.1 dBm`, RX `-23.0 dBm`, `dereg/los/err=0`, `FEC corr/uncorr/crc8=0`, IRQ `26` -> `CPU1`, `green:wan [netdev]`). `pppoe-wan` **`mtu 1480`** (`tcp_mtu_probing=1`, `V4_1480` & `V6_1480` `0%` loss; `5.75 ms` IPv4 / `38.11 ms` IPv6, `2` global `br-lan` IPv6 addrs). SQM `cake` active (`90Mbit`, `diffserv3`, `overhead 44`, `mpu 64`, `0` drops, `143` overlimits shaping, `flow_offloading=0/0`). DoH (`https-dns-proxy` `2,820–2,852 kB` RSS, `libcurl`+`libmbedtls`, zero OpenSSL, `noresolv=1`, `peerdns=0`) + VoIP split-DNS active. Chrony (`1,248 kB` RSS, `sysntpd` disabled, RAM `/var/run/chrony/chrony.drift`, `0.000158 s` offset, `0.090 ppm` skew, Stratum 3, bound `0.0.0.0:123` only). `siproxd` (`0.0.0.0:5060`, `2,152+1,204 kB` RSS, zero OpenSSL/FXS), `gr6011-tidy` (`8,213 B`, 15-min cron verified), `fw4` `input_voip` active, `0600` perms.
- **Post-`v0.1.3` live updates & optional tools (`master`):** Added optional distinct `voip_mac` support in `gr6011-setup` + docs (keep EPON/WAN/VoIP MACs distinct), and added optional RAM-only [`scripts/optional/gr6011-maint/`](../scripts/optional/gr6011-maint/README.md) (daily 60 s PON/PPPoE reconnect + Monday conditional reboot gated on PON/PPPoE/internet/DNS/NTP; **not** baked into firmware).

### Built-In Router Extra Defaults (Editions 1 & 2 Only)
- **MQTT + WebSockets (`mosquitto-nossl` `2.0.23` + `libwebsockets-mbedtls` `5.1.0`, no LuCI, *new in `v0.1.4`+*):** `WITH_TLS=OFF` (zero OpenSSL, `WITH_TLS_PSK=OFF`, `WITH_EC=OFF`, `LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT` guarded behind `#ifdef WITH_TLS`), RAM-only (`persistence false`, `sys_interval 0`, `memory_limit 4194304`), disabled until configured via `gr6011-setup`, IPv4 LAN-only `192.168.3.1:1883` (TCP, `max_connections 48`) + `192.168.3.1:9001` (WS, `max_connections 16`), `allow_anonymous false`, `0600 mosquitto:mosquitto`.
- **SQM (`sqm-scripts` + `kmod-sched-cake` + `luci-app-sqm`):** `pppoe-wan`, **`90000`/`90000` kbit/s (`90/90 Mbps`)**, `layer_cake.qos`, `ethernet` overhead `44`, `tcMPU=64`, `nat dual-dsthost`/`dual-srchost`, flow offloading disabled.
- **DoH (`https-dns-proxy` + `luci-app-https-dns-proxy`):** dual-stack IPv4+IPv6 **Cloudflare (`5053`) + Google (`5054`)**, `force_ip_family='auto'`, `noresolv='1'`, `wan.peerdns='0'` (no ISP DNS by default), `notrack_dns='0'`, preserves VoIP split-DNS.
- **Chrony (`chrony`, plain non-NTS, NO `luci-app-chrony`):** `sysntpd` disabled, RAM driftfile (`/var/run/chrony/chrony.drift`), India S1 + PTB/Netnod/TimeNL/HKO/NICT consensus (no leap smearing, no fake `local stratum`), **IPv4-only LAN NTP server** (`bindaddress 0.0.0.0`, `deny ::/0`, `cmdport 0`).

### Common CLI Tools in All 5 Editions
- **`pon-track`**: tiny C11 `chronyc tracking`-style EPON telemetry CLI (zero external libs).
- **`gr6011-tidy`**: tiny C11 threshold-gated RAM, conntrack & `/tmp` hygiene helper scheduled every 15 min via cron (RAM-only cooldown, drops pagecache only below `8 MiB` `MemAvailable` and slab only if still below `5 MiB`, zero SPI-NOR wear).
- **`gr6011-setup`**: interactive EPON-only onboarding wizard (`0600` configs, sets `wan.mtu='1480'` for `1488 B` PPPoE/VLAN PMTU blackhole safety, keeps `wan.peerdns='0'` / `noresolv='1'` when DoH is installed).

---

## Previous Release `v0.1.2` (Historical 27-Edition Matrix — GH `51461661043`, 27/27 Green)

Published at [`releases/tag/v0.1.2`](https://github.com/Mr-T-443/digisol-gr6011-openwrt/releases/tag/v0.1.2) (`56` assets; all 27 passed `sha256sum` & OpenSSL-free manifest checks). Consolidated into the **5 clean editions** above for `v0.1.3+`. Reference sizes from `v0.1.2`:
- `aio-gui-nofxs`: `6,074,639 B` (`115` pkgs) · `aio-gui-nofxs-sqdoh`: `6,758,671 B` (`129` pkgs) · `aio-gui-nofxs-chr`: `6,197,519 B` (`117` pkgs)
- `aio-gui-fxs-sqdoh`: `7,586,063 B` (`131` pkgs) · `aio-gui-fxs-chr`: `6,959,375 B` (`119` pkgs)
- `headless-bridge-bare`: `4,641,039 B` (`56` pkgs)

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

## Monthly Cold Auto-Release & Warm-Cache Retries (`.github/workflows/weekly-release.yml`)
- **Schedule:** **1st of every month at 03:00 UTC** (`cron: '0 3 1 * *'`).
- **Cold monthly builds (`is_cold=true`):** Triggered automatically on schedule (or manually with `nuke_cache=true`). The `prepare` job resolves the latest OpenWrt `main` commit SHA and **deletes all existing GitHub Actions caches** before building all 5 editions from scratch with fresh feeds/sources/toolchain — while **saving fresh warm caches** (`actions/cache/save@v6` with `if: always()`) even if a build fails.
- **Instant warm-cache retries (`is_cold=false`):** Trigger manually via `workflow_dispatch` with defaults (`nuke_cache=false`, blank `openwrt_ref`) after fixing a build error — automatically reuses the newest warm `dl` cache's OpenWrt commit SHA (or the pinned fallback) and restores `dl`, `feeds`, `toolchain`, and per-edition `ccache` for a fast rebuild.
- **Race-free pruning:** A single `prune-caches` job (`if: always()`) keeps only the newest cache per prefix after all matrix jobs finish to stay inside GitHub's 10 GB cache cap.
- **Non-overwriting versioning:** Resolves the highest existing `vX.Y.Z` tag and increments the patch (`v0.1.4`, `v0.1.5`, ...); refuses to overwrite existing tags/releases.
- **On failure:** Retries single-threaded with `V=s`, appends the last 120 lines to the workflow summary, and uploads `build-verbose-<edition>-<run>.log` (`30`-day retention).

---

## Historical Verified Baselines
- **Phase 6 pre-release (`7de4179`, GH `51412710629`, prior to `99-gr6011` `lan1` MAC fix):** identical byte sizes to `weekly-2026-12-23`.
- **Phase 5 (`master` @ `be3ec8b`, OpenSSL-free MbedTLS 4-edition):** `aio-gui-fxs` `6,668,559 B` (`baresip VmRSS 1,924 kB`, `998/1000`), `aio-gui-nofxs` `6,660,367 B` (`1,892 kB`), `headless-bridge-fxs` `5,849,359 B` (`997/1000`, `MemAvailable 32,532 kB`), `headless-bridge-bare` `4,985,103 B` (`55` pkgs, `MemAvailable 34,048 kB`).
- **Pass 2 (`master` @ `4d9f224`):** `full-fxs` `5,808,399 B`, `pon-only` `5,804,303 B` (`RX 256 / TX 512`, `eth0` IRQ `26` on `CPU1`).
- **Legacy config files:** `gr6011-full-fxs.config`, `gr6011-full-fxs-voip.config`, `gr6011-pon-only.config`, `gr6011-squashfs.config`, and `gr6011-initramfs.config` remain in `openwrt-port/config/` for reference/bench debugging (`initramfs` keeps `CONFIG_DEVMEM`).
