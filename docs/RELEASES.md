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
  CONFIG_PACKAGE_baresip-mod-account=y
  CONFIG_PACKAGE_baresip-mod-menu=y
  CONFIG_PACKAGE_baresip-mod-stdio=y
  CONFIG_PACKAGE_baresip-mod-rtkfxs=y
  ```
  See [`BSNL-FXS-BARESIP.md`](BSNL-FXS-BARESIP.md) and [`BSNL-FXS-TONES.md`](BSNL-FXS-TONES.md).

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
