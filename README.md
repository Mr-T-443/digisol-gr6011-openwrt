# DIGISOL DG-GR6011 OpenWrt Port

**Platform:** `realtek/rtl960x` · **Kernel:** `Linux 6.18.68` (`mips_24kc_musl` BE) · **EPON:** Verified · **GPON:** Experimental / Untested · **FXS:** Experimental · **License:** `GPL-2.0`

From-scratch OpenWrt port for the **DIGISOL DG-GR6011** single-LAN + FXS ONU (VSOL HG322G PCB `M12.210005`, `HW_PRIVATE_HWVER=HG-R14010G`, chip ID `0x96032000` / `RTL9603CVD`, silkscreen `RTL9601D`, `64 MiB` DDR2 SiP, `16 MiB` SPI NOR).

> [!WARNING]
> **Read before choosing an edition:**
> - **GPON is very early stage and untested.** The maintainer only has an **EPON** line and no GPON OLT/equipment to verify GPON (`O1 -> O5` + OMCI). Contributors can see [`docs/GPON-PORTING-GUIDE.md`](docs/GPON-PORTING-GUIDE.md).
> - **Onboard FXS (RJ11 landline port) is experimental.** It somewhat works, is tricky to set up (requires locally extracted proprietary DXS blobs), and can break easily.
> - **Need reliable calling / VoIP?** Pick a **`nofxs` + VoIP (`siproxd`)** edition — **`gui-rb-voip-nofxs` (`gui-v-nofxs`)**. They ship **`siproxd`** (plain SIP over UDP proxy, `MAX_CLIENTS=32`) with zero ISP SIP credentials stored on the router, so you can call cleanly from softphones (Zoiper/Linphone) or IP phones over your LAN.

Every device-specific value (factory LAN MAC, BOSA calibration table, EPON MAC clone, WAN VLAN credentials, and optional FXS firmware) is read at runtime from `mtd3:config`, UCI, or local `/lib/firmware/dxs/` files — **zero** personal identifiers, ISP credentials, or vendor firmware blobs are committed to this repo.

---

## Network Layouts

```mermaid
flowchart LR
  subgraph ISP["ISP Fiber (EPON)"]
    OLT["EPON OLT"]
  end

  subgraph RMODE["Recommended: Router + VoIP Proxy (gui-rb-voip-nofxs)"]
    GR1["DG-GR6011<br/>PPPoE + fw4 + IPv4/IPv6 + siproxd"]
    SW["Switch / APs"]
    CL["PCs · Servers · Softphones (Zoiper / Linphone)"]
    OLT <-->|"pon0 (VLAN PPPoE + VoIP)"| GR1 <-->|"lan1 (192.168.3.1/24)"| SW <--> CL
  end

  subgraph BMODE["Bridge-Only Option (b-bare)"]
    GR2["DG-GR6011<br/>L2 Bridge"]
    RT["Your Own Router"]
    OLT <-->|"pon0"| GR2 <-->|"lan1 (tagged VLANs)"| RT
  end
```

---

## Release Editions & Short Names (5 Clean Editions)

Download verified images and `sha256sums` from [GitHub Releases](https://github.com/Mr-T-443/digisol-gr6011-openwrt/releases). Releases auto-increment (`v0.1.4`, `v0.1.5`, ...) on the **1st of every month at 03:00 UTC** (cold build: nukes all caches, fetches latest OpenWrt `main`, and saves warm caches even on failure for fast manual retries) and never overwrite prior tags.

| # | Spec | Artifact Name (`gr6011-...`) | Short Name | GUI | Mode | Extras (`SQM` + `DoH` + `Chrony` + `MQTT+WS`) | VoIP / FXS |
|---:|---|---|---|---|---|---|---|
| **1** | `gui+sqm+doh+rb+chr+mqtt+ws+voip+nofxs+pon` | **`gui-rb-voip-nofxs`** *(recommended)* | `gui-v-nofxs` | Yes | `r/b` (`fw4`) | **Yes** (`90/90` SQM + LuCI, DoH + LuCI, Chrony CLI, MQTT+WS CLI) | **`siproxd`** (`MAX_CLIENTS=32`, no FXS) |
| **2** | `gui+sqm+doh+rb+chr+mqtt+ws+voip+fxs+pon` *(AIO)* | **`gui-rb-aio-fxs`** *(exp. FXS)* | `gui-aio-fxs` | Yes | `r/b` (`fw4`) | **Yes** (`90/90` SQM + LuCI, DoH + LuCI, Chrony CLI, MQTT+WS CLI) | `baresip` + FXS *(exp.)* |
| **3** | `gui+pon+rb` | `gui-rb-bare` | `gui-pon-rb` | Yes | `r/b` (`fw4`) | None | None |
| **4** | `gui+pon+b` | `gui-bridge` | `gui-pon-b` | Yes | `b` (Bridge only) | None | None |
| **5** | `hl+pon+bridge` | `headless-bridge-bare` | `hl-pon-bridge` | No | `b` (Bridge only) | None | None |

### Short-Code Legend & Defaults
- **`gui`** = lean LuCI (`luci-app-onu` + `uhttpd`/`rpcd`) · **`hl`** = headless CLI/SSH only · **`rb`** = router + bridge (`fw4` `input=REJECT`, PPPoE, `dnsmasq`, IPv4+IPv6) · **`b` / `bridge`** = bridge only (no `fw4`/PPPoE/`dnsmasq`; keeps `odhcp6c` + `odhcpd-ipv6only`).
- **Built-in GUI router extras** *(Editions 1 & 2 only — omitted on bare & bridge builds)*:
  - **`sqm`**: `sqm-scripts` + `kmod-sched-cake` + `luci-app-sqm` — preconfigured **`90/90 Mbps`** (`layer_cake.qos`, `pppoe-wan`, overhead `44`, `tcMPU=64`, flow offloading off).
  - **`doh`**: `https-dns-proxy` + `luci-app-https-dns-proxy` — dual-stack IPv4+IPv6 **Cloudflare (`5053`) + Google (`5054`)**, `noresolv='1'`, `wan.peerdns='0'` (no ISP DNS default), `notrack_dns='0'`, preserves VoIP split-DNS.
  - **`chr`**: plain non-NTS **`chrony`** *(no `luci-app-chrony`)* — `sysntpd` disabled, RAM driftfile (`/var/run/chrony/chrony.drift`), India S1 + metrology S1 consensus (no leap smearing, no fake `local stratum`), **IPv4-only LAN NTP server** (`bindaddress 0.0.0.0`, `deny ::/0`, `cmdport 0`).
  - **`mqtt+ws`**: plain **`mosquitto-nossl` `2.0.23`** + **`libwebsockets-mbedtls` `5.1.0`** *(no LuCI, zero OpenSSL, `WITH_TLS=OFF`, `LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT` guarded behind `#ifdef WITH_TLS`)* — RAM-only (`persistence false`, `sys_interval 0`, `memory_limit 4194304`), disabled until configured via `gr6011-setup`, IPv4 LAN-only `1883` (TCP, `max_connections 48`) + `9001` (WebSockets, `max_connections 16`), `allow_anonymous false` default.
- **VoIP:** **`nofxs`** uses `siproxd` (plain SIP over UDP, zero ISP creds on router); **`fxs`** *(experimental)* uses `baresip` + `rtkfxs.so` (`libmbedtls21`).
- **Included in all 5 editions:** `oamd`, dual-stack IPv4/IPv6, `pon-track`, **`gr6011-tidy`** (C11 threshold-gated RAM/`/tmp` hygiene cron every 15 min, zero flash wear), `gr6011-setup` (`wan.mtu='1480'` default to prevent `1488 B` PPPoE/VLAN PMTU blackholes), `green:wan` LED + reset button, zero OpenSSL, zero `fw3`.

---

## Feature Support & Status

| Area | Status | Details |
|---|---|---|
| **Boot, Flash & Overlay** | **Verified (`v14`+)** | Cold-boots directly from `0xb4100000` (no TFTP). `14.5 MiB` dynamic `firmware` (`0x100000..0xf80000`) with writable JFFS2 `/overlay` (`~7.5–8.1 MiB` free). Stock `boot`/`env`/`env2`/`config`/`opt3` stay read-only. |
| **CPU, L2 Cache & SMP** | **Verified (`v15`)** | 128 KiB L2 cache (`Config2 80001307 -> 80000347`), dual-VPE MIPS MT SMP (`697.95 BogoMIPS × 2`) via custom dual-bank `irq-rtl9603d-gisr.c`. |
| **LAN GbE (`lan1`)** | **Verified (`v15`)** | Port 3 / PHY 3, factory MAC read from `mtd3:config_hs.xml`, `eth0` IRQ `26` pinned to `CPU1`. Peak `iperf3`: **`645 Mbps` RX / `468 Mbps` TX / `591 Mbps` bidir**, `0` drops, `~40 °C`. |
| **BOSA I2C & DDM (`GN25L95`)** | **Verified (`v12`/`v20`)** | Native zero-phantom `i2c-0` (`mst1`, `IO_MODE_EN` `BIT(12)`, `50: UU`), `hwmon0` DDM, read-only cold-boot `mtd3:rtkbosa_k.bin` loader (`gr6011-bosa`). |
| **EPON + CTC OAM + PPPoE** | **Verified (`v27` / Phase 6)** | `SDS_CFG=0x0c`, `IO_GPIO_EN=0x3c`, `gpio0-2` `tx-disable-gpios` (`laser=0` default), `PBO_US` scheduler, `oamd` (`CTC 0x30`), dual-stack IPv4 + IPv6 PD on `pon0.<VLAN>`. Live-tested `101 Mbps` HTTP (`~5–7 ms` ping, `2.5 h` soak `0` deregs / `0` FEC errors). |
| **VoIP (`siproxd`, no-FXS)** | **Default in `gui-rb-voip-nofxs`** | Plain SIP/UDP proxy (`CONFIG_SIPROXD_MAX_CLIENTS=32`, RTP `7070-7089`), wired into `gr6011-setup`, `95-gr6011-voip-routes`, and `fw4` `voip` zone — zero ISP SIP creds on router. |
| **GPON (`O1 -> O5` + OMCI)** | **Experimental / Untested** | MAC wakes (`O1_INITIAL`), PBO `INIT_DONE=1`, `/dev/pon0omci0` exposed — PLOAM/GEM/OMCI activation is incomplete and untested (no GPON line available). See [`docs/GPON-PORTING-GUIDE.md`](docs/GPON-PORTING-GUIDE.md). |
| **FXS (`DUSLIC XS` RJ11)** | **Experimental (`v42` / Phase 6)** | `/dev/rtkfxs0` (`0600`), `S97gr6011-dxs-cal`, `rtkfxs_selftest --loopback` `PASS` (`997–998/1000`), `baresip 4.9.0` (`libmbedcrypto`, `~1.9 MiB` RSS). Tricky to set up and breaks easily — requires local vendor DXS blobs. |
| **UX & CLI Tools** | **Verified (Phase 6)** | `green:wan` (`pon0` `netdev`) + `green:power` LEDs, `btn,reset` (`gpio1-5`), C11 **`pon-track`**, **`gr6011-setup`** wizard, `95-gr6011-voip-routes`, `0600` configs. |

---

## Package Lists (Verified Manifest Inventory)

Every edition enforces `-Os`, `CONFIG_SLUB_TINY=y`, `NO_HZ_IDLE`, `RX 256 / TX 512` GMAC rings, C-only `i2c-tools`, and `libmbedtls21` (no OpenSSL).

### Common Base (All 5 Editions — `56` Packages)
`apk-mbedtls`, `base-files`, `busybox`, `ca-bundle`, `dropbear`, `ethtool`, `fstools`, `fwtool`, `getrandom`, `gr6011-tidy`, `i2c-tools`, `jshn`, `jsonfilter`, `kernel`, `kmod-gpio-button-hotplug`, `libblobmsg-json20261127`, `libc`, `libgcc1`, `libi2c`, `libjson-c5`, `libjson-script20261127`, `libmbedtls21`, `libnl-tiny1`, `libubox20261127`, `libubus20261123`, `libuci20250120`, `libuclient20201210`, `libucode20261009`, `libudebug`, `libustream-mbedtls20201210`, `logd`, `mtd`, `netifd`, `oamd`, `odhcp6c`, `odhcpd-ipv6only`, `openwrt-keyring`, `pon-track`, `procd`, `procd-seccomp`, `procd-ujail`, `ubox`, `ubus`, `ubusd`, `uci`, `uclient-fetch`, `ucode`, `ucode-mod-digest`, `ucode-mod-fs`, `ucode-mod-ubus`, `ucode-mod-uci`, `ucode-mod-uloop`, `urandom-seed`, `urngd`, `usign`, `zlib`

### Added by Feature Group

| Group | Editions | Added Packages |
|---|---|---|
| **Router (`rb`) Stack** | `gui-rb-voip-nofxs`, `gui-rb-aio-fxs`, `gui-rb-bare` | `dnsmasq`, `firewall4`, `iperf3`, `jansson4`, `kmod-lib-crc-ccitt`, `kmod-nf-*`, `kmod-nft-*`, `kmod-ppp`, `kmod-pppoe`, `kmod-pppox`, `kmod-slhc`, `libmnl0`, `libnftnl11`, `nftables-json`, `ppp`, `ppp-mod-pppoe` |
| **Web GUI Stack** | All `gui-*` editions | `cgi-io`, `libiwinfo*`, `liblucihttp*`, `luci-app-onu`, `luci-base`, `luci-lib-uqr`, `luci-mod-*`, `luci-proto-ipv6`, `luci-theme-bootstrap`, `rpcd*`, `ucode-mod-{html,log}`, `uhttpd`, `uhttpd-mod-ubus` *(+ `luci-app-firewall`, `luci-proto-ppp` on router builds)* |
| **Built-In Router Extras** | `gui-rb-voip-nofxs`, `gui-rb-aio-fxs` | `sqm-scripts`, `kmod-sched-cake`, `tc-tiny`, `luci-app-sqm`, `https-dns-proxy`, `luci-app-https-dns-proxy`, `libcurl4` (`libmbedtls21`), `libnghttp2-14`, `libcares`, `libev`, `chrony` *(non-NTS, no LuCI)*, `mosquitto-nossl` (`2.0.23`), `libwebsockets-mbedtls` (`5.1.0`), `libcap` *(no LuCI)* |
| **No-FXS VoIP (`siproxd`)** | `gui-rb-voip-nofxs` | `siproxd` (`MAX_CLIENTS=32`), plus `libosip2`, `libltdl`, `librt`, `libpthread` |
| **Experimental FXS (`baresip`)** | `gui-rb-aio-fxs` | `baresip`, `baresip-mod-g711`, `baresip-mod-rtkfxs`, `baresip-mod-stdio`, `libatomic1`, `libpthread`, `libre2`, `rtkfxs-selftest` |

**Excluded across all 5 editions:** `libopenssl` / `openssl` / `libcrypto` / `libssl`, legacy `firewall` (`fw3`), `chrony-nts`, `luci-app-chrony`, `mosquitto-ssl`, `libwebsockets-openssl`, `libwebsockets-full`, `luci-app-mosquitto`, `uboot-envtools`, `ubi-utils`, `ustp`, `python3`, and `CONFIG_DEVMEM` *(kept only in `gr6011-initramfs.config` for RAM-boot debugging)*.

### Optional Host/Router Scripts (Not Baked Into Firmware)
- **[`scripts/optional/gr6011-maint/`](scripts/optional/gr6011-maint/README.md)** — RAM-only daily 60 s PON/PPPoE reconnect (`06:00` local time) and Monday conditional reboot scheduler gated on PON, PPPoE, internet, DNS, and Chrony NTP accuracy (zero persistent runtime writes; install only if wanted).

---

## Hardware Compatibility Check

**Verify hardware before flashing** — sibling ONUs (e.g., `RTL9607C`) use different register maps and pinmuxes.

| Component | Verified Value |
|---|---|
| **SoC** | Silkscreen `RTL9601D` (LQFP-128, `64 MiB` DDR2 SiP @ `525 MHz`); chip ID **`0x96032000`** (`RTL9603CVD`, dual-VPE interAptiv @ `1050 MHz`, no CM/GIC/CPC) |
| **Flash** | `16 MiB` SOIC-8 **`FM25Q128A`** (`FMSH/A14018`, `4 KiB` sectors) |
| **Bootloader** | Bismarck3.5 + U-Boot `2011.12.NA` (`9603CVD# `, load `0x81000000`, XIP `0xb4000000`) |
| **Switch** | 6-port `RTL9603CVD` (`port 3` / PHY 3 = `lan1`, `port 4` = PON, `port 5` = CPU / GMAC0) |
| **BOSA / Optics** | Semtech **`GN25L95`** on `i2c_mst1` (`IO_MODE_EN` `BIT(12)`), `TX_DISABLE` on **`gpio0-2`** (`IO_GPIO_EN` `0x1b00003c`) |
| **FXS (exp.)** | MaxLinear **`DUSLIC XS`** (`PEF32001`, `IBB12`), PCM `0x18008000` (GISR `17`), VoIP SPI `0x18009000` |

---

## Quick Start: Backup, Install & First Boot

See [`docs/INSTALLATION.md`](docs/INSTALLATION.md) for the full `16 MiB` flash layout, `4 KiB` erase table, upgrades, rollback, and the statically verified Telnet slot-1 (`r1`) pivot guide.

> [!CAUTION]
> Back up the entire `16 MiB` SPI NOR flash (`mtd0..mtd7`) **before** erasing anything. Never write to `boot`, `env`, `env2`, `config` (`mtd3`), or `opt3`, and never run `saveenv`. Keep optical TX off until fiber or an attenuator is connected.

1. **Back up stock flash:** Run `python3 tools/gr6011_stock_collect.py dump 192.168.3.1 --user admin --password "$ONT_PASSWORD" --out dumps` (or clip-read `IC1`).
2. **RAM-boot first (zero flash writes):** Over UART (`115200 8N1`, `9603CVD# `), set `ipaddr`/`serverip` in RAM only and boot `initramfs`:
   ```text
   tftp 0x81000000 openwrt-realtek-rtl960x-digisol_dg-gr6011-initramfs-kernel.bin
   bootm 0x81000000
   ```
3. **Flash SquashFS:** After confirming `eth0`, `i2cdetect`, and `hwmon0`, flash your chosen `.bin` at `0x100000` (rounding `${filesize}` **up** to `4 KiB`, never exceeding `0xe80000`). Wait **`~45–60 s`** on first boot for JFFS2 `/overlay` formatting, then reboot once.
4. **Configure EPON (+ optional VoIP):** Attach fiber and run **`gr6011-setup`** (sets VLANs, PPPoE or bridge, optional `siproxd` / `baresip`, and explicit `laser=1`). Monitor with **`pon-track`**.

---

## Building from Scratch

Pinned OpenWrt commit: **`b4e9ce1383970bbc50b59e082eefb453ff5f34e3`** (`Linux 6.18.68`).

```sh
git clone https://github.com/Mr-T-443/digisol-gr6011-openwrt.git
cd digisol-gr6011-openwrt
./scripts/build-local.sh gr6011-gui-rb-voip-nofxs.config   # recommended GUI + siproxd
# ./scripts/build-local.sh gr6011-gui-rb-bare.config
# ./scripts/build-local.sh gr6011-initramfs.config     # RAM-boot diagnostics (devmem)
```

Or run **Weekly Release (DG-GR6011 7 Editions)** / **Build OpenWrt (DG-GR6011)** from GitHub Actions. See [`docs/BUILD-SERVER.md`](docs/BUILD-SERVER.md) for Debian/Ubuntu build dependencies.

---

## Generic UCI Quick Reference

Default LAN is **`192.168.3.1/24`**. Optical TX (`gr6011.pon.laser`) defaults to **`0` (OFF)**.

```sh
uci set gr6011.pon.mode='epon'
uci set gr6011.pon.epon_mac='<CLONED_EPON_MAC>'  # optional; kept separate from wan_mac
uci set gr6011.pon.wan_mac='<CLONED_WAN_MAC>'    # optional PPPoE VLAN MAC
uci set gr6011.pon.laser='1'                     # ONLY with fiber attached
uci commit gr6011
/etc/init.d/gr6011-tune start && /etc/init.d/oamd restart
gr6011-pon-check
```

---

## Recovery & Rollback

- **Return to stock:** Write backed-up `mtd4.bin` (`0x100000`, `2.5 MiB`), `mtd5.bin` (`0x380000`, `6 MiB`), and `mtd6.bin` (`0x980000`, `6 MiB`) back into `firmware` (`0x100000..0xf80000`), verify SHA-256 readback, and reboot.
- **Bad flash:** Recover via U-Boot `9603CVD# ` over UART (`115200 8N1`) + TFTP.
- **Hard brick:** Clip-flash your full `16 MiB` backup to SOIC-8 **`IC1`** (`FM25Q128A`, beside `XS3`).

---

## Documentation Index

- [`OPENWRT-CONFIG-GUIDE.md`](OPENWRT-CONFIG-GUIDE.md) — Placeholder-based GUI/CLI configuration guide (EPON, dual-stack, `fw4`, `siproxd`)
- [`docs/RELEASES.md`](docs/RELEASES.md) — 7-edition matrix, short names, SHAs & auto-incrementing releases
- [`docs/INSTALLATION.md`](docs/INSTALLATION.md) — Stock-to-OpenWrt installation, `16 MiB` flash map, upgrades & rollback
- [`docs/VOIP-SIP-FXS-GUIDE.md`](docs/VOIP-SIP-FXS-GUIDE.md) — Complete VoIP guide (`siproxd` recommended, softphones, double-router, experimental FXS)
- [`docs/BSNL-EPON-PPPOE.md`](docs/BSNL-EPON-PPPOE.md) — Standalone `pon0` VLAN PPPoE & transparent bridge guide
- [`docs/BRIDGE-MODE.md`](docs/BRIDGE-MODE.md) — Transparent L2 bridge mode guide (upstream router handoff, MACs, MTU)
- [`docs/GPON-PORTING-GUIDE.md`](docs/GPON-PORTING-GUIDE.md) — Experimental GPON (`O1 -> O5` + OMCI) porting guide & LLM prompt
- [`docs/BSNL-FXS-BARESIP.md`](docs/BSNL-FXS-BARESIP.md) — Experimental onboard FXS / `baresip` Phase 3 notes
- [`docs/BSNL-FXS-TONES.md`](docs/BSNL-FXS-TONES.md) — India/BSNL `400 Hz` tone & `25 Hz` ring cadence reference
- [`docs/BUILD-SERVER.md`](docs/BUILD-SERVER.md) — Local / build-server setup guide
- [`docs/CHANGELOG-AND-NEXT-STEPS.md`](docs/CHANGELOG-AND-NEXT-STEPS.md) — Full `v1` -> Phase 6 changelog & roadmap
- [`docs/OPTIMIZATION-BACKLOG.md`](docs/OPTIMIZATION-BACKLOG.md) — Profiling plan, benchmarks & trackers
- [`docs/analysis/04-live-silicon-facts.md`](docs/analysis/04-live-silicon-facts.md) — Silicon facts, switch map & `v6` -> `v15` benchmarks
- [`docs/analysis/05-phase2-pon-map.md`](docs/analysis/05-phase2-pon-map.md) — GPON/PBO/SerDes & `GN25L95` register audit
- [`docs/analysis/06-phase2d-epon-and-phase3-fxs.md`](docs/analysis/06-phase2d-epon-and-phase3-fxs.md) — EPON `0x036000` map & `rtkbosa_k.bin` init
- [`docs/analysis/07-v24-epon-oamd-design.md`](docs/analysis/07-v24-epon-oamd-design.md) — `oamd` + `/dev/pon0epon` + `PORT_PON=4` design
- [`docs/analysis/08-phase3-fxs-pcm-map.md`](docs/analysis/08-phase3-fxs-pcm-map.md) — `0x18008000..0xe0` PCM map
- [`docs/analysis/09-phase3-dxs-bringup-plan.md`](docs/analysis/09-phase3-dxs-bringup-plan.md) — Stage 0 -> Stage 7 FXS bring-up runbook
- [`docs/analysis/10-phase3-dxs-spi-protocol.md`](docs/analysis/10-phase3-dxs-spi-protocol.md) — `0x18009000` VoIP SPI & `DUSLIC XS` framing

---

## License & Credits

Repository license: **`GPL-2.0-only`** (see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE)). Individual files retain their SPDX identifiers: `oamd/` protocol files reused from `odi-oss` are `GPL-2.0-or-later`, UAPI headers use `GPL-2.0-only WITH Linux-syscall-note`, and the DTS is `GPL-2.0-or-later OR MIT`.

### Reusing This Repository
If you fork, redistribute, publish firmware images based on this port, or reuse its drivers, patches, or docs, please keep all copyright and license notices intact (required under GPL-2.0) and credit **Mr-T-443** with a link to [`Mr-T-443/digisol-gr6011-openwrt`](https://github.com/Mr-T-443/digisol-gr6011-openwrt) and any issues or discussions you reference (including [#1](https://github.com/Mr-T-443/digisol-gr6011-openwrt/issues/1)).

### Upstream & Contributor Credits
- **[`AndreZiviani/odi-oss`](https://github.com/AndreZiviani/odi-oss)** (`GPL-2.0`, PR #578 `d37abe14e955`) — Copyright © 2026 The `odi-oss` contributors; 12 freestanding C11 EPON OAM protocol files in `openwrt-port/package/oamd/src/` (`GPL-2.0-or-later`).
- **[`openwrt/openwrt`](https://github.com/openwrt/openwrt)** (`b4e9ce138397`) — Linux `6.18.68`, `realtek/rtl960x` target, and `packages` / `luci` / `telephony` feeds.
- **[`jameywine`](https://github.com/jameywine)** — `realtek-registers`, `realtek-user-sources` (`GPL-2.0`), `GPL-for-GP3000` (reference), and RTL9607C OpenWrt bring-up.
- **OpenWrt Forum Thread #240741 & upstream contributors** — `ProMix0` (`g6-feed`, GPIO/PCIe findings), `undisputed-seraphim` (Tan Li Boon), `Rustam Adilov`, `svanheule`, `plappermaul`, and `dheerajreddy_j`.
- **[`imathanasia`](https://github.com/imathanasia)** ([GitLab](https://gitlab.com/imathanasia)) — RTL9607C install, `nandsim`, and USB/DWC xHCI notes exchanged on [issue #1](https://github.com/Mr-T-443/digisol-gr6011-openwrt/issues/1).
- **Documentation reference only (no code copied):** [`Anime4000/RTL960x`](https://github.com/Anime4000/RTL960x) (`GPL-3.0`).
