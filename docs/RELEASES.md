# DIGISOL DG-GR6011 Release Editions & Weekly Auto-Builds

Seven lean OpenWrt (`realtek/rtl960x`, `Linux 6.18.68`, `mips_24kc_musl` BE, pinned snapshot `b4e9ce1`) editions are built for the **DIGISOL DG-GR6011** (`~52.5 MiB` usable RAM, `14.5 MiB` `firmware` partition, **EPON only** — GPON `O1 -> O5` untested; contributors see [`GPON-PORTING-GUIDE.md`](GPON-PORTING-GUIDE.md)).

Every edition includes:
- **Minimal flash & RAM defaults:** `-Os` kernel (`CONFIG_KERNEL_CC_OPTIMIZE_FOR_SIZE=y`), `CONFIG_SLUB_TINY=y`, `NO_HZ_IDLE`, `RX 256 / TX 512` GMAC rings (`eth0` IRQ `26` pinned to `CPU1`), `vm.min_free_kbytes=2048`, `stp='0'`, `packet_steering='0'`, C-only `i2c-tools`, and **zero** `CONFIG_DEVMEM`, `uboot-envtools`, `ubi-utils`, `ustp`, `python3`, or `libopenssl`.
- **Full dual-stack IPv4 + IPv6 client support:** `odhcp6c` (DHCPv6 + PD client) and `odhcpd-ipv6only` (RA/SLAAC/DHCPv6 server), `network.lan.ip6assign='60'`, `dhcp.lan.{ra,dhcpv6}='server'`, `dhcp.lan.ra_slaac='1'`, `ra_flags='managed-config' 'other-config'`, `dhcp.wan.ignore='1'`, and `filter_aaaa='0'` where `dnsmasq` is installed (serving both delegated public ISP prefixes and ULA to LAN clients).
- **Hardware UX & common CLI tools:** `green:wan` (`pon0` `netdev`) + `green:power` LEDs, `btn,reset` (`gpio1-5`, `kmod-gpio-button-hotplug`), `oamd`, tiny C11 **`pon-track`**, and interactive EPON wizard **`gr6011-setup`** (sets `0600` on `/etc/config/gr6011`, `/etc/config/network`, and `/etc/baresip/{config,accounts}`).
- **OpenSSL-free VoIP (on VoIP editions):** `libre 4.9.0` reuses OpenWrt's existing `libmbedtls21` (`3.6.8-r2` / `libmbedcrypto`) via `openwrt-port/package/utils/re-min/strip-openssl.py` (cutting `baresip` RSS by `64.2%`: `5,376 -> 1,924 kB`).

> **Verify checksums before flashing:** Always run `sha256sum -c sha256sums`, confirm hardware revision first, and keep your original `16 MiB` SPI NOR backup safe. After `sysupgrade -n`, allow ~45–60 s on first boot for JFFS2 `/overlay` formatting on `mtd7`. For first-time stock-to-OpenWrt installation, see [`INSTALLATION.md`](INSTALLATION.md).

---

## 7-Edition Release Matrix (Phase 6 — Dual-Stack IPv4/IPv6, Slim Defaults)

| Edition | Config File | GUI (`luci-app-onu`) | FXS (`/dev/rtkfxs0`) | VoIP (`baresip`) | Route Stack (`fw4`/`ppp`/`dnsmasq`) | Default Mode |
|---|---|---|---|---|---|---|
| **`aio-gui-fxs`** | `gr6011-aio-gui-fxs.config` | Lean LuCI | Yes + `rtkfxs-selftest` | Yes + `rtkfxs.so` | `ppp`/`dnsmasq`/`iperf3` *(no `fw4`)* | Standalone (`192.168.3.1`) |
| **`aio-gui-nofxs`** | `gr6011-aio-gui-nofxs.config` | Lean LuCI | No | Yes (SIP only) | `ppp`/`dnsmasq`/`iperf3` *(no `fw4`)* | Standalone (`192.168.3.1`) |
| **`headless-bridge-fxs`** | `gr6011-headless-bridge-fxs.config` | No | Yes + `rtkfxs-selftest` | Yes + `rtkfxs.so` | None *(keeps `odhcp6c` + `odhcpd-ipv6only`)* | Bridge default |
| **`headless-bridge-bare`** | `gr6011-headless-bridge-bare.config` | No | No | No | None *(keeps `odhcp6c` + `odhcpd-ipv6only`)* | Bridge bare-metal |
| **`headless-rb-fxs`** | `gr6011-headless-rb-fxs.config` | No | Yes + `rtkfxs-selftest` | Yes + `rtkfxs.so` | Yes (`fw4` `input=REJECT` + `ppp` + `dnsmasq`) | Route/Bridge |
| **`headless-rb-nofxs`** | `gr6011-headless-rb-nofxs.config` | No | No | No | Yes (`fw4` `input=REJECT` + `ppp` + `dnsmasq`) | Route/Bridge |
| **`headless-rb-voip`** | `gr6011-headless-rb-voip.config` | No | No | Yes (SIP only) | Yes (`fw4` `input=REJECT` + `ppp` + `dnsmasq`) | Route/Bridge |

*Note on firewalls:* `aio-gui-*` and `headless-bridge-*` omit `firewall4`/`nftables` to maximize RAM/flash for bridge/ONT use; use `headless-rb-*` (or install `firewall4`) before terminating a direct PPPoE public IP on the GR6011.

### Common CLI Tools in All 7 Editions
- **`pon-track`** (`pon-track`, `pon-track -w [SEC]`, `pon-track -c`): standalone C11 utility (`chronyc tracking`-style aligned EPON optical/OAM/FEC/IRQ/RAM status; zero external libs, zero `libm`, zero forks).
- **`gr6011-setup`**: interactive EPON-only onboarding wizard prompting for WAN PPPoE MAC, PPPoE username/password (blank = L2 bridge), Internet VLAN ID + 802.1p priority, optional VoIP (phone user, password, VLAN ID + priority, SIP host, port on VoIP builds), and explicit laser TX opt-in (`0600` configs, no logged secrets). Configures `network.lan.ip6assign='60'`, removes static `network.wan6` so PPPoE `ipv6='auto'` owns dynamic `wan_6`, enables `odhcpd` RA/SLAAC/DHCPv6, and enforces `firewall.@defaults[0].input='REJECT'` when `fw4` is present.

---

## Verified Phase 6 Builds (`feat/phase6-7editions-slim` @ `7de4179`, GH `51412710629`)

Pre-IPv6 Phase 6 (`59bc0fa`, GH `51402765859`) trimmed `-6.1%` to `-8.7%` vs Phase 5 via `-Os` + `SLUB_TINY` + dropping `uboot-envtools`; adding full dual-stack IPv4/IPv6 (`odhcpd-ipv6only` on all 7, plus `odhcp6c` on `headless-bridge-*`) added only `+48–52 KiB` (`+80 KiB` on bridge editions):

| Edition | Size (Bytes / MiB) | Pkgs | Pre-IPv6 (`59bc0fa`) | SHA-256 (`7de4179`) |
|---|---:|---:|---:|---|
| **`aio-gui-fxs`** | `6,312,207 B` (`6.02 MiB`) | `100` | `6,258,959 B` | `84681c473ecffa1a9dac5c93cacaea6dbcde929b8f90e6267d5c7fd2ab854bce` |
| **`aio-gui-nofxs`** | `6,304,015 B` (`6.01 MiB`) | `97` | `6,250,767 B` | `6490c3105e32bac571f1d18a94808cd1ba09a1ff5b24d9bd862237f274b68a41` |
| **`headless-bridge-fxs`** | `5,497,103 B` (`5.24 MiB`) | `63` | `5,415,183 B` | `47e7981221968ef19a429a5b2f60dfce60b96dff54d2ea59defefba9c7de785a` |
| **`headless-bridge-bare`** | `4,632,847 B` (`4.42 MiB`) | `55` | `4,550,927 B` | `72d089474311efde7e85caaa955cdb5141455c70b434372075a746f9a5b46090` |
| **`headless-rb-fxs`** | `6,267,151 B` (`5.98 MiB`) | `87` | `6,217,999 B` | `852fd2f73bd279869ef3fb538b9e992532319f4999e163901f5cfcfabfb81232` |
| **`headless-rb-nofxs`** | `5,402,895 B` (`5.15 MiB`) | `79` | `5,349,647 B` | `4c87214d7134d6c97237c1f9125bbbec84dec47aceb5651b9c02f444f05c50f3` |
| **`headless-rb-voip`** | `6,258,959 B` (`5.97 MiB`) | `84` | `6,205,711 B` | `2f30e6cec489afcb527a61dee53b60f66802e7066344a0de6159e1fbcb91a6e3` |

- **Manifest audit (7/7):** Zero `libopenssl`, `openssl`, `libcrypto`, `libssl`, `uboot-envtools`, `ubi-utils`, `ustp`, or `python3`. `libmbedtls21` (`3.6.8-r2`) on all 7; `odhcp6c` + `odhcpd-ipv6only` on all 7; `firewall4` + `nftables-json` + `kmod-nf-nat` only on `headless-rb-*`; `rtkfxs-selftest` + `baresip-mod-rtkfxs` only on `*-fxs`; `libre2` + `baresip` on the 5 VoIP editions; `luci-app-onu` only on `aio-gui-*`.
- **Live silicon (`headless-rb-fxs` @ `7de4179`, JFFS2 `/overlay`):**
  - `MemTotal 53,776 kB`, `MemFree 28,912 kB` (`29,268 kB` with `oamd`), **`MemAvailable 32,008–32,556 kB`**, `/overlay` `8.5M` (`472.0K` used, **`8.1M` free**), `lsmod=37`.
  - `table inet fw4` active (`input=REJECT`), jailed `odhcpd` + `dnsmasq` (`filter_aaaa='0'`), `br-lan` ULA `/60` with `odhcpd.pio.br-lan` SLAAC `/64` prefix active.
  - `green:wan` `[netdev]` `dev=pon0`, `eth0` IRQ `26` auto-pinned `smp_affinity=2`, `0600` on `/dev/rtkfxs0`, `/etc/config/gr6011`, `/etc/config/dropbear`, `/etc/baresip/config`, and `/etc/baresip/accounts`.
  - `ldd` on `baresip` and `rtkfxs.so`: `libmbedcrypto.so.16` only (zero OpenSSL).
  - DXS calibration (`fw_ver=0x02010300`, `fw_mode=2`, `bbd_cal standby` 6 TLVs / 21 chunks) + `dxs_loop=0` / `lf_state=active`: **`rtkfxs_selftest --loopback` `PASS` (`997/1000`, `raw_peak=5120`, `byteswap_rec=0`, `0/0/0` errors)**; `oamd restart` (x2, `laser=0`) passed cleanly.
  - *Follow-up fix merged alongside this release doc:* `99-gr6011` now scans `network.@device[0..3]` for `name='lan1'` (instead of reading empty `@device[0].macaddr`) so `gr6011.pon.epon_mac` populates automatically on fresh boots (`laser='0'` still OFF by default).

---

## Weekly Monday Auto-Build & GitHub Releases (`.github/workflows/weekly-release.yml`)
- **Schedule:** Every **Monday at 03:00 UTC** (`cron: '0 3 * * 1'`) plus manual `workflow_dispatch` (`publish_release` toggle, `openwrt_ref` defaulting to `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`).
- **Why `/releases` was empty prior to Phase 6 merge:** `build-openwrt.yml` only uploads Actions artifacts, and `weekly-release.yml` had only been manually dispatched with `publish_release=false` on a feature branch before merging to `master`. Publishing from `master` with `publish_release=true` (and the Monday cron) creates **`weekly-YYYY-MM-DD`** on the GitHub Releases page containing all 7 `.bin` images, `.manifest` files, combined `sha256sums`, and `profiles.json`.
- **On failure:** Retries single-threaded with `V=s`, appends the last 120 lines to the workflow summary, and uploads **`build-verbose-<edition>-<run>.log`** (`30`-day retention).
- **Branch policy:** Stay on OpenWrt snapshot (`b4e9ce1`, `Linux 6.18.68`) until an OpenWrt stable release includes `realtek/rtl960x`.

---

## Historical Verified Baselines
- **Phase 5 (`master` @ `be3ec8b`, OpenSSL-free MbedTLS 4-edition):** `aio-gui-fxs` `6,668,559 B` (`baresip VmRSS 1,924 kB`, `998/1000`), `aio-gui-nofxs` `6,660,367 B` (`1,892 kB`), `headless-bridge-fxs` `5,849,359 B` (`997/1000`, `MemAvailable 32,532 kB`), `headless-bridge-bare` `4,985,103 B` (`55` pkgs, `MemAvailable 34,048 kB`).
- **Pass 2 (`master` @ `4d9f224`):** `full-fxs` `5,808,399 B`, `pon-only` `5,804,303 B` (`RX 256 / TX 512`, `eth0` IRQ `26` on `CPU1`).
- **Legacy config files:** `gr6011-full-fxs.config`, `gr6011-full-fxs-voip.config`, `gr6011-pon-only.config`, `gr6011-squashfs.config`, and `gr6011-initramfs.config` remain in `openwrt-port/config/` for reference/bench debugging (`initramfs` keeps `CONFIG_DEVMEM`).
