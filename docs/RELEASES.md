# DIGISOL DG-GR6011 Release Editions & Weekly Auto-Builds

Two lean OpenWrt (`realtek/rtl960x`, `Linux 6.18.68`, `mips_24kc_musl` BE) editions are published for the **DIGISOL DG-GR6011** (`~51 MiB` usable RAM, `14.5 MiB` `firmware` partition). Both omit `CONFIG_DEVMEM` and `firewall4`/`nftables` bloat and include **dual-mode** [`luci-app-onu`](https://github.com/Mr-T-443/luci-app-onu) (auto-detects native `rtl9603d-pon` telemetry on DG-GR6011 while preserving SFP ONU stick support).

> **Verify checksums before flashing:** Always run `sha256sum -c sha256sums` against the release files, confirm hardware revision first, and keep your original `16 MiB` SPI NOR backup safe.

---

## Edition 1 — Full (`gr6011-full-fxs.config`)
- **Artifact:** `openwrt-realtek-rtl960x-digisol_dg-gr6011-full-fxs-squashfs-sysupgrade.bin`
- **Verified Build (Round 20, `15eb3a4`, GH Actions `51322530087`):** **`6.2M`** (built green on first attempt).
- **Live Boot Footprint:** `50.8 MiB` total RAM, **`17.2 MiB` free** + `11.1 MiB` buff/cache with `uhttpd`, `rpcd`, `luci-light`, `luci-app-onu`, and FXS all running.
- **Included:** Native EPON (`oamd`), FXS kernel glue (`/dev/rtkfxs0`, `CONFIG_REALTEK_RTL9603D_RTKFXS=y`), `rtkfxs-selftest`, C-only `i2c-tools`, `iperf3`, `ppp-mod-pppoe`, and lean LuCI (`luci-light` + `luci-app-onu` with optional read-only FXS summary card).
- **Optional SIP / VoIP (`baresip` + `baresip-mod-rtkfxs`):** Left commented out by default to keep the base image lean. Uncomment these lines in your local config to bundle FXS SIP calling (or VoIP-only usage, estimated `~1.5–2.5 MiB` RSS):
  ```kconfig
  CONFIG_PACKAGE_baresip=y
  CONFIG_PACKAGE_baresip-mod-g711=y
  CONFIG_PACKAGE_baresip-mod-stdio=y
  CONFIG_PACKAGE_baresip-mod-rtkfxs=y
  ```
  See [`BSNL-FXS-BARESIP.md`](BSNL-FXS-BARESIP.md) and [`BSNL-FXS-TONES.md`](BSNL-FXS-TONES.md).


## Edition 3 — Full + VoIP (`gr6011-full-fxs-voip.config`)
- **Artifact:** `openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin`
- **Verified Build (`feat/phase3-voip` @ `0807f89`, GH Actions `51374424863`):** **`7.61 MiB` (`7,983,375 B`)**, SHA-256 `9bedae8b5b042880b9430b9dab0a47e40941b3fb30a0ef0c4a1a30024bfa3ba8`.
- **Included:** Everything in `full-fxs` Pass 2 plus `baresip 4.9.0`, `baresip-mod-g711`, `baresip-mod-stdio`, and `baresip-mod-rtkfxs` (`account`/`menu` are built into `baresip 4.9.0` core). Upstream non-root `baresip` init is disabled so root `S98baresip-rtkfxs` owns `/dev/rtkfxs0` (`0600`).
- **Live Silicon RAM:** `MemFree 28,672 kB` / `MemAvailable 31,248 kB` idle; **`MemFree 21,860 kB` / `MemAvailable 30,032 kB`** with `oamd` (`laser=1`) + `baresip` (`VmRSS 5,376 kB`) running. Note: `libre2` pulls `libopenssl3` (`~4.4 MiB` unpacked).

## Edition 2 — PON-Only (`gr6011-pon-only.config`)
- **Artifact:** `openwrt-realtek-rtl960x-digisol_dg-gr6011-pon-only-squashfs-sysupgrade.bin`
- **Verified Build (Round 20, `15eb3a4`, GH Actions `51322537116`):** **`6.2M`** (`17m15s` first LuCI build, built green on first attempt).
- **Included:** Native EPON (`oamd`), C-only `i2c-tools`, `iperf3`, `ppp-mod-pppoe`, and lean LuCI (`luci-light` + `luci-app-onu`).
- **Excluded:** All FXS kernel drivers (`CONFIG_REALTEK_RTL9603D_{PCM,DXS,RTKFXS}` unset at build time) and `rtkfxs-selftest`.
- **VoIP on PON-Only:** Connect an external SIP client (such as Zoiper or Linphone) on your LAN or downstream router instead of using the onboard RJ11 FXS port.

---

## Weekly Monday Auto-Build (`.github/workflows/weekly-release.yml`)
- **Schedule:** Runs automatically every **Monday at 03:00 UTC** (`cron: '0 3 * * 1'`) and supports manual `workflow_dispatch` (optional `publish_release` toggle and `openwrt_ref` input defaulting to the pinned OpenWrt commit).
- **Matrix:** Builds both `full-fxs` and `pon-only` independently (`fail-fast: false`) using slimmed download/toolchain/feed/`ccache` caches.
- **On success:** Publishes GitHub Release **`weekly-YYYY-MM-DD`** with both `.bin` images, `.manifest` files, combined `sha256sums`, and `profiles.json`.
- **On failure:** Retries single-threaded with `V=s`, appends the last 120 lines to the workflow summary, and uploads **`build-verbose-<edition>-<run>.log`** as a downloadable artifact (`30`-day retention).

---

## Live `luci-app-onu` Verification (Round 20 `full-fxs`)
`ubus call luci.onu status` returned `"backend": "native", "online": true` with:
- **`gn25l95` DDM:** `28.1 °C`, `3.245 V`, `rx=5 uW`.
- **PON link:** `pon0 up`.
- **FXS card:** `BBD_CAL=PASS`, `IDLE`, `STANDBY`, `on-hook`, `fw_ver=0x02010300`, `0/0/0` errors (`rx_overruns`/`tx_underruns`/`dma_errors`).

## Round 21 Status (Baseline Complete)
- **`luci-app-onu` `5496a79` UI overhaul verified live** (`full-fxs` `51329324418`, `6.2M`, SHA `047e2855...`; `pon-only` `51337157706`, `6.2M`, SHA `951bd984...`).
- **`laser=1` Phase 2 + Phase 3 coexistence PASS** (2026-12-23): EPON `state up`, VLAN `202` PPPoE IPv4+IPv6 DHCPv6 PD, VLAN `1831` VoIP DHCP lease, FXS `IDLE/STANDBY/on-hook/0/0/0` under 4-stream HTTP load.
- **Branch policy:** Stay on OpenWrt snapshot (`b4e9ce1`, `Linux 6.18.68`) until an OpenWrt stable release includes `realtek/rtl960x`.
- **Next:** Optimization Pass 1 tracked in [`OPTIMIZATION-BACKLOG.md`](OPTIMIZATION-BACKLOG.md) (including stripping legacy `firewall3` / `25` netfilter modules dragged in by `luci-app-firewall`, disabling unused init scripts, idle `pcm0` IRQ gating, `config-6.18` pruning, and GMAC ring sizing).

## Pass 2 Baseline (`master` @ `4d9f224`, GH `51365688072` / `51365696528`)
- **`full-fxs`:** **`5,808,399 B` (`5.54 MiB`)**, SHA-256 `ce19c6e5f3bf8f143e94d8e9cd038435e5865dcf869624f8d243cda533ef2b65` (`-10.0%` vs initial `6,451,471 B`).
- **`pon-only`:** **`5,804,303 B` (`5.54 MiB`)**, SHA-256 `5416cf9e1c9da2880b0798aecd70584d95276692842f7140672e156a02c4a7be`.
- Zero `firewall`/`firewall4`/`ustp`/netfilter/`python`/`ubi-utils`. `MemTotal 52,500 kB`, `MemFree 29,212–29,748 kB`, `MemAvailable 31,244–32,268 kB`, `RX ring 256 / TX ring 512`, `eth0` IRQ `26` auto-pinned `2/2` (`CPU1`).

---

## 4-Edition Release Matrix (Phase 5 — `weekly-release.yml` Monday `03:00 UTC`)

All 4 editions target **OpenWrt snapshot `b4e9ce1`** (`Linux 6.18.68`, `mips_24kc_musl`, **EPON only** — GPON untested), omit `firewall`/`firewall4`/`ustp`/netfilter/`ubi-utils`/`python`, include verified **`green:wan` (`pon0` `netdev`) + `green:power` LEDs** and **`btn,reset` (`gpio1-5`)**, keep **`mbedtls`** for OpenWrt base (`apk-mbedtls`, `libustream-mbedtls`), and build **`libre` 4.9.0 with `-DUSE_OPENSSL=OFF`** (`openwrt-port/package/utils/re-min/strip-openssl.py`) to drop `libopenssl3` (`~4.4 MiB` unpacked) for lean plain-UDP SIP.

| Edition | Config File | GUI (`luci-app-onu`) | FXS (`/dev/rtkfxs0`) | VoIP (`baresip`) | Default Mode |
|---|---|---|---|---|---|
| **`aio-gui-fxs`** | `gr6011-aio-gui-fxs.config` | Yes (lean) | Yes + `rtkfxs-selftest` | Yes + `rtkfxs.so` | Standalone (`192.168.3.1`) |
| **`aio-gui-nofxs`** | `gr6011-aio-gui-nofxs.config` | Yes (lean) | No | Yes (no `rtkfxs.so`) | Standalone (`192.168.3.1`) |
| **`headless-bridge-fxs`** | `gr6011-headless-bridge-fxs.config` | No | Yes + `rtkfxs-selftest` | Yes + `rtkfxs.so` | Bridge default |
| **`headless-bridge-bare`** | `gr6011-headless-bridge-bare.config` | No | No | No | Bridge default (bare-metal) |

### Common CLI Tools in All 4 Editions
- **`pon-track`** (`pon-track`, `pon-track -w [SEC]`, `pon-track -c`): tiny standalone C11 utility (`chronyc tracking`-style aligned EPON optical/OAM/FEC/IRQ/RAM status, zero external libs, zero `libm`, zero forks).
- **`gr6011-setup`**: interactive EPON-only onboarding wizard prompting for WAN PPPoE MAC, PPPoE username/password (blank = L2 bridge), Internet VLAN ID + 802.1p priority, optional VoIP (phone user, password, VLAN ID + priority, SIP host, port on VoIP builds), and explicit laser opt-in (`0600` configs, no logged secrets).

### Phase 5 Verified Live Builds (`ef0a059` / `8310a93`, OpenSSL-free MbedTLS `libre 4.9.0`)
- **`aio-gui-fxs` (`51396690131`, `ef0a059`):** **`6,668,559 B` (`6.36 MiB`, `-1.25 MiB` vs OpenSSL VoIP)**, SHA `b765083b9ef7c0e7f07501c51ca670a3e383ea5c7f226d371e62372af7db540f` · Live: `baresip VmRSS 1,924 kB` (`-64.2%`), `libmbedcrypto` only, FD `-> /dev/rtkfxs0`, `taskset 1`, `1kHz` **`pass=1` (`998/1000`)**, `oamd` `state up`, `pon-track OPERATIONAL`, `/overlay 7.7M free`.
- **`aio-gui-nofxs` (`51396705006`, `ef0a059`):** **`6,660,367 B` (`6.35 MiB`)**, SHA `5342e9064115e41befec1af5e038f761032be05c61153805d0eabf4c720caf14` · Live: zero `/dev/rtkfxs0`/`rtkfxs.so`/`libcrypto`/`libssl`, `baresip VmRSS 1,892 kB` (`taskset 1`), `luci.onu` online, `oamd` `state up`, `/overlay 7.7M free`.
- **`headless-bridge-fxs` (`51396718278`, `ef0a059`):** **`5,849,359 B` (`5.58 MiB`)**, SHA `718dca26f7d974e376845a1ff590dcdefeaa64bf74059aa833c55e1ae499bbca` · Live: `topology=bridge`, zero GUI/PPP/dnsmasq/OpenSSL, `1kHz` **`pass=1` (`997/1000`)**, `MemAvailable 32,532 kB`, `/overlay 8.5M free`, `green:wan [netdev] pon0`, `eth0` IRQ `2/2`.
- **`headless-bridge-bare` (`51385957100`, `8310a93`):** **`4,985,103 B` (`4.75 MiB`)**, SHA `ddd95d49a3a02cd9b26d5a805d17b3326bcefdccd77ff66336fb3f04342552ad` · Live: `55` pkgs, `1` kmod (`16 KiB`), `MemAvailable 34,048 kB` (`oamd up`), `/overlay 9.3M free`, `pon-track OPERATIONAL`.

---

## 7-Edition Release Matrix (Phase 6 — Slim Defaults + Route/Bridge Headless)

Every edition uses `-Os` kernel (`CONFIG_KERNEL_CC_OPTIMIZE_FOR_SIZE=y`), `CONFIG_SLUB_TINY=y`, `RX 256 / TX 512` GMAC rings, C-only `i2c-tools`, tiny C11 `pon-track`, `gr6011-setup` (EPON-only onboarding), verified `green:wan` (`pon0` `netdev`) + `green:power` LEDs, `btn,reset` (`gpio1-5`), and drops `uboot-envtools`, `ubi-utils`, `ustp`, `python`, and `libopenssl`. VoIP editions reuse existing `libmbedtls` (`libmbedcrypto`).

| Edition | Config File | GUI | FXS | VoIP | Route (`fw4`/`ppp`/`dnsmasq`) | Default Mode |
|---|---|---|---|---|---|---|
| **`aio-gui-fxs`** | `gr6011-aio-gui-fxs.config` | Lean LuCI | Yes | Yes (`rtkfxs.so`) | `ppp`/`dnsmasq`/`odhcp6c`/`iperf3` *(no fw4)* | Standalone |
| **`aio-gui-nofxs`** | `gr6011-aio-gui-nofxs.config` | Lean LuCI | No | Yes (SIP) | `ppp`/`dnsmasq`/`odhcp6c`/`iperf3` *(no fw4)* | Standalone |
| **`headless-bridge-fxs`** | `gr6011-headless-bridge-fxs.config` | No | Yes | Yes (`rtkfxs.so`) | None (no `odhcp6c`) | Bridge default |
| **`headless-bridge-bare`** | `gr6011-headless-bridge-bare.config` | No | No | No | None (no `odhcp6c`) | Bridge bare-metal |
| **`headless-rb-fxs`** | `gr6011-headless-rb-fxs.config` | No | Yes | Yes (`rtkfxs.so`) | Yes (`fw4` + `ppp` + `dnsmasq` + `odhcp6c`) | Route/Bridge |
| **`headless-rb-nofxs`** | `gr6011-headless-rb-nofxs.config` | No | No | No | Yes (`fw4` + `ppp` + `dnsmasq` + `odhcp6c`) | Route/Bridge |
| **`headless-rb-voip`** | `gr6011-headless-rb-voip.config` | No | No | Yes (SIP) | Yes (`fw4` + `ppp` + `dnsmasq` + `odhcp6c`) | Route/Bridge |
