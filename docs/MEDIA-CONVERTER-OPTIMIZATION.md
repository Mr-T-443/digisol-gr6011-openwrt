# DG-GR6011 `hl-mc` Media Converter Optimization Audit & Backlog

Quantified, one-variable-at-a-time optimization audit for **`hl-mc`** (`openwrt-port/config/gr6011-media-converter.config`), the pure L2 EPON-to-Ethernet media converter profile on **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, chip ID `0x96032000`, dual-VPE MIPS interAptiv @ `1050 MHz`, `128 KiB` L2, `64 MiB` DDR2 SiP, `16 MiB` SPI NOR, OpenWrt `Linux 6.18.68`, `mips_24kc_musl` BE).

> **Audit base:** `master@36e4643` (branch `docs/mc-optimization-audit`). No hardware, UART, or CI changes were executed for this audit; all proposed gains are grounded estimates pending isolated live A/B silicon tests.
>
> **A/B discipline:** Change **one variable per build/test**, capture `pon-track --jsonl`, `/proc/slabinfo`, `dmesg | wc -c`, `df -h /overlay`, `/proc/interrupts`, and `thermal_zone0` before and after, and require `ERR: 0`, `0` packet drops, `0` EPON deregs, and clean `sysupgrade -T` / `-n` before keeping any change.

---

## 1. Baseline Comparison (`v0.1.4` `headless-bridge-bare` vs `hl-mc`)

| Metric | Live `v0.1.4` `headless-bridge-bare` (`hl-pon-bridge`) | `hl-mc` (`gr6011-media-converter.config`) Status | Delta / Notes |
|---|---:|---|---|
| Image size (`squashfs-sysupgrade.bin`) | `4,645,135 B` (`4.43 MiB`, `56` pkgs, `docs/RELEASES.md:27`) | **Not yet built / unmeasured** | Expected `~4.40–4.50 MiB` (`-100..220 KiB` from dropping `i2c-tools`, `gr6011-tidy`, `odhcp6c`, `odhcpd-ipv6only`; exact `.manifest` TBD on first build) |
| `MemTotal` | `53,884 kB` | Unmeasured (same kernel/DTB + `RX 256 / TX 512`) | `2 x 1 MiB` PBO `no-map` carveouts (`dts:43-51`) keep physical floor fixed at `~62 MiB` pre-kernel |
| `MemFree` | `40,120 kB` | Unmeasured | Gains from stopping `odhcpd`/`sysntpd` (and `logd` if disabled) expected `~+0.3–1.0 MiB` |
| `MemAvailable` | `38,788 kB` | Unmeasured | Target **`>= 40,000 kB`** idle (`>= 41 MiB` with `DEBUG_FS=n`) |
| `Slab` | `4,608 kB` | Unmeasured | `DEBUG_FS=n` is the largest single remaining `Slab` / kernel-text lever |
| `/overlay` (`mtd7`, JFFS2) | `10.1 MiB` total / `9.6 MiB` free | Unmeasured | Expect `~10.2–10.3 MiB` total / `~9.8+ MiB` free after package trims |
| Idle die temp (`thermal_zone0`) | `~40.0 °C` (`docs/OPTIMIZATION-BACKLOG.md:25,183`) | Unmeasured | Target `< 40 °C` once unused PHYs `0..2` & clocks are audited |
| CI release matrix | Included (`.github/workflows/weekly-release.yml:184-196`) | **Not yet in release matrix** | Wired into `scripts/build-local.sh:8,116` and `.github/workflows/build-openwrt.yml:181` only |

### Verified State of `36e4643` (`hl-mc` Config & Init)

- **Already trimmed in `openwrt-port/config/gr6011-media-converter.config`:**
  - Unsets `gr6011-tidy` (line `22`), `i2c-tools` (line `23`), `uboot-envtools` (line `24`), `odhcp6c`/`odhcpd-ipv6only`/`dnsmasq`/`ppp*` (lines `27-33`), `firewall*`/`nftables-json`/`ustp`/`luci-*`/`uhttpd`/`rpcd`/`iperf3`/`libmnl` (lines `36-48`), `sqm-scripts`/`https-dns-proxy`/`chrony*`/`rtkfxs-selftest`/`REALTEK_RTL9603D_{RTKFXS,PCM,DXS}`/`baresip*`/`siproxd`/`mosquitto*`/`libwebsockets-mbedtls` (lines `51-65`).
  - Also disabled at kernel-config build time via `scripts/build-local.sh:116-122` and `.github/workflows/build-openwrt.yml:181` (`CONFIG_REALTEK_RTL9603D_{PCM,DXS,RTKFXS} is not set`).
- **Already trimmed in `openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011:314-332` (`36e4643`):**
  - Binds `dropbear` to `lan` only (lines `316-319`), deletes `network.lan.ip6assign` (line `320`), disables `sysntpd` (lines `322-323,326`), sets `net.ipv4.ip_forward=0` and IPv6 forwarding `0` in `/etc/sysctl.d/99-gr6011-mc.conf` (lines `327-331`).
  - **Discrepancy noted in `36e4643`:** The commit message states *"trim hl-mc sysntpd/logd"*, but `99-gr6011:324` **only shrinks `system.@system[0].log_size='32'`** (32 KiB ring buffer). **`logd` is NOT disabled** in `99-gr6011` and **NOT removed** in `gr6011-media-converter.config`.

---

## 2. Remaining Process & Package Justification Table (`hl-mc`)

> Note: Packages marked *inherited* are **not** explicitly listed in `gr6011-media-converter.config`; they enter via OpenWrt `realtek/rtl960x` `DEFAULT_PACKAGES` / `base-files` and must be confirmed in the generated `.manifest` during the first `hl-mc` build.

### 2.1 Resident Daemons / Processes

| Process / Service | Role on `hl-mc` | Required? | `sysupgrade` Impact | Action / Est. Gain |
|---|---|---|---|---|
| `procd` (PID 1) | Init, service supervision, `oamd` respawn, `sysupgrade` pivot | **Yes (mandatory)** | Required | Keep |
| `ubusd` | IPC bus required by `procd`, `netifd`, `ubus call system board` | **Yes (mandatory)** | Required (`sysupgrade` uses `ubus`) | Keep |
| `netifd` | Brings up `br-lan` (`lan1`), `pon0` L2 interface, hotplug events | **Yes** | Required for mgmt SSH | Keep |
| `oamd` (`package/oamd/Makefile:12-17`) | IEEE 802.3ah EPON OAM daemon (`DEPENDS:=+libuci`, `/dev/pon0epon`) | **Yes** | None | Keep (core function) |
| `dropbear` (`99-gr6011:316-318`) | Mgmt SSH on `lan` only (zero LuCI/HTTP) | **Yes** | Needed for remote `sysupgrade -n` | Keep (disable `scp`/sftp or client `dbclient` only if measuring flash; keep server!) |
| `urngd` | Jitter-entropy daemon seeding `/dev/urandom` (used by `dropbear` hostkey/SSH) | **Conditional** | None (first-boot SSH keygen benefits from entropy) | Keep by default on `hl-mc`; optional A/B test to drop (`~250–400 KiB` RSS, `~15 KiB` flash) **only** if kernel `jitterentropy`/timer CSPRNG satisfies SSH boot timing — **verify `dropbear` first-boot startup latency** |
| `logd` (`99-gr6011:324`) | In-memory syslog ring buffer (`log_size='32'`, already halved) | **Optional** | None | **Candidate (`MC-PKG-01`):** Disable `/etc/init.d/log` (or drop `logd` package) if SSH + `dmesg` + `pon-track --jsonl` suffice. Est. `~300–500 KiB` RSS + `~30 KiB` flash; trade-off: loses `logread` history for `oamd`/`gr6011-bosa`/`gr6011-tune` |

*(Non-resident / already absent on `hl-mc`: `gr6011-bosa` and `gr6011-tune` are one-shot boot scripts with `0 B` resident RSS; `pon-track` is CLI on-demand with zero external libs (`package/utils/pon-track/Makefile:22`); `sysntpd` is disabled at `99-gr6011:326`; `cron` / `gr6011-tidy` are excluded at `gr6011-media-converter.config:22`.)*

### 2.2 Selected Base / Inherited Packages & Explicit `hl-mc` Choices

| Package | State in `hl-mc` | Role | `sysupgrade` Safety | Recommendation & Est. Flash / RAM |
|---|---|---|---|---|
| `ethtool` | **Explicit `=y`** (`gr6011-media-converter.config:18`) | Link/speed/duplex/stats inspection | None | Keep (tiny CLI, `~30–60 KiB` flash, `0 B` RSS); optional drop if `pon-track` + `/sys/class/net/*` suffice |
| `kmod-gpio-button-hotplug` | **Explicit `=y`** (`gr6011-media-converter.config:19`) | Hardware `reset` button (`gpio1-5`, `dts:100-104`) | Recovery/factory-reset safety | **Keep** (tiny kernel module, needed for buttonless-UART recovery) |
| `oamd` | **Explicit `=y`** (`gr6011-media-converter.config:20`) | EPON OAM daemon (`+libuci`) | None | **Keep** |
| `pon-track` | **Explicit `=y`** (`gr6011-media-converter.config:21`) | Zero-lib JSONL/compact telemetry CLI | None | **Keep** (`~12–20 KiB` flash, `0 B` idle RSS) |
| **`fwtool`** | *Inherited* | Reads/validates OpenWrt image metadata JSON (`supported_devices`, `COMPAT_VERSION`) | **REQUIRED (`sysupgrade` safety)** | **KEEP.** Removing `fwtool` breaks standard `sysupgrade -T` / `sysupgrade -n` metadata verification and risks flashing an incompatible image |
| **`usign`** | *Inherited* | Ed25519 signature verifier for packages and signed sysupgrade images | **Recommended / conditionally required** | **Keep** unless verified in target `lib/upgrade/` that `sysupgrade -n` does not fail without it (note: `sha256sum` is manual; `usign` is tiny `~15–25 KiB` flash, `0 B` idle RSS) |
| **`ca-bundle`** | *Inherited (if pulled by TLS/apk)* | Public X.509 CA certificates | None (local SSH `sysupgrade`) | **High-value drop candidate (`MC-PKG-02`)** if no HTTPS client (`apk` HTTPS repos / `uclient-fetch` HTTPS) is used: est. **`~120–200 KiB` compressed / `~250 KiB` unpacked flash**, `0 B` RSS |
| **`uclient-fetch`** | *Inherited* | Lightweight HTTP(S) downloader | None (users copy `.bin` via `scp`/SSH) | **Drop candidate (`MC-PKG-03`)**: est. **`~20–40 KiB` flash** (plus `libuclient` if sole consumer), `0 B` RSS |
| **`libustream-mbedtls`** | *Inherited* | TLS stream wrapper for `uclient-fetch` / `apk-mbedtls` | None | **Drop only together with `uclient-fetch` + `apk-mbedtls` (`MC-PKG-04`)**. Note: verify `libmbedtls21` is not required by anything else on `hl-mc` (unlike VoIP/DoH editions, `hl-mc` has no `baresip`/`https-dns-proxy`/`mosquitto`!) — est. **`~150–300 KiB` flash** if `libmbedtls21` cascades out! |
| **`apk-mbedtls`** | *Inherited (OpenWrt main)* | Runtime package manager (`apk add`) | **Not required for `sysupgrade -n`** | **Drop candidate (`MC-PKG-04`)** on immutable firmware-only appliance: breaks `apk add` at runtime, so keep until `hl-mc` feature set stabilizes; then dropping `apk-mbedtls` + `libustream-mbedtls` + `ca-bundle` + `uclient-fetch` + (check `libmbedtls21`) yields largest userspace flash win |
| **`procd-ujail`** | *Inherited* | Service namespace/capability jail wrapper | None | **Drop candidate (`MC-PKG-05`)**: `hl-mc` has **no** jailed `odhcpd`, `dnsmasq`, `siproxd`, or `mosquitto` (`oamd` runs unjailed in `oamd.init:24-29`). Est. **`~20–35 KiB` flash**, minimal RSS (confirm `apk info -r procd-ujail` & init scripts before removing) |
| **`procd-seccomp`** | *Inherited* | Syscall seccomp filter helper used with `procd-ujail` | None | **Drop candidate (`MC-PKG-05`, paired after `procd-ujail`)**: check `libjson`/kernel `CONFIG_SECCOMP` separately; est. **`~10–25 KiB` flash**, `0 B` idle RSS |

*(Note: verify `apk-mbedtls` / `procd-ujail` / `procd-seccomp` / `ca-bundle` / `uclient-fetch` / `libustream-mbedtls` reverse-deps with `apk info -r <pkg>` on the first live `hl-mc` build before setting `# CONFIG_PACKAGE_<pkg> is not set`, so `base-files` / `sysupgrade` never breaks.)*

---

## 3. Ranked, Quantified Optimization Backlog (One Variable per A/B Test)

| Rank | ID | Single Variable / Change | Exact File / Line | Est. Gain | Risk | Gate / Verification |
|---:|---|---|---|---|---|---|
| 1 | **MC-KRN-01** | Migrate 3 active `debugfs` consumers and set `# CONFIG_DEBUG_FS is not set` (Section 4) | `gr6011-kernel-slim.frag:3`, `rtl9603d_pon.c:2697-2727`, `gn25l95.c:1330-1343`, `pon_track.c:852`, `gr6011-bosa:9-10`, `gr6011-tune:63,84-95`, `99-gr6011:395` | **`~0.5–1.5 MiB` RAM** + smaller kernel text/flash (`~80–180 KiB` est.) | Med (must keep `gr6011-bosa` cold-boot cal working!) | Cold power-cycle: `hwmon0` DDM valid (non-zero temp/Vcc), `oamd` `OPERATIONAL`, `pon-track --jsonl` zero `null`s in `pon.*` |
| 2 | **MC-PWR-01** | Power down unused internal PHYs `0..2` (`BMCR_PDOWN`) after live MDIO probe (Section 6) | `rtl960x_dsa.c` / `dts:260-268` (probe first; **do not** blindly touch PHY 3) | Est. `~0.2–0.6 W` / lower die temp (unmeasured — needs wall meter!) | Med | `lan1` 1G link/iperf3 clean, `ERR: 0`, `thermal_zone0` delta vs `40.0 °C` |
| 3 | **MC-PKG-04** | Remove `apk-mbedtls` + `uclient-fetch` + `libustream-mbedtls` + `ca-bundle` (check `libmbedtls21` cascade) | `gr6011-media-converter.config` (new `# CONFIG_PACKAGE_* is not set` lines after `.manifest` audit) | **`~0.25–0.55 MiB` flash** (`0 B` idle RSS; `~0` RAM unless `apk` ran) | Low–Med (immutable appliance; no `apk add`) | Verify `fwtool` + `usign` kept; `sysupgrade -T` + `-n` pass; SSH login OK |
| 4 | **MC-KRN-02** | Lower `CONFIG_LOG_BUF_SHIFT` from `16` (`64 KiB`) -> `15` (`32 KiB`), then A/B `14` (`16 KiB`) | `openwrt-port/config/gr6011-kernel-slim.frag:5` | **`32 KiB`** (`16->15`) or **`48 KiB`** (`16->14`) static RAM | Low (`15`) / Med (`14`, since FXS build measured `dmesg_bytes=12408` at `OPTIMIZATION-BACKLOG.md:183`) | Check `hl-mc` `dmesg \| wc -c` fits with `>= 25%` headroom and retains full boot log |
| 5 | **MC-PKG-01** | Disable `logd` on `hl-mc` (`/etc/init.d/log disable`, or unset package) — fixes gap left by `36e4643` | `99-gr6011:324` (currently only sets `log_size='32'`) / `gr6011-media-converter.config` | **`~300–500 KiB` RSS**, `~30 KiB` flash | Low | Confirm `dmesg`, `pon-track --jsonl`, `oamd -s` cover ops needs |
| 6 | **MC-NET-01** | A/B GMAC ring sizes: `128/256` vs `256/512` (current) vs `512/1024` vs `1024/2048` | `scripts/build-local.sh:109-111`, `.github/workflows/weekly-release.yml:335-340` (`GR6011_GMAC_{RX,TX}_RING`) | `128/256`: est. **`~0.3–0.5 MiB` RAM** vs `256/512`; `512/1024`: headroom test for 1G line rate | Med (drops under microburst if too small) | 1G `iperf3` bidir + loaded ping: `0` `rx_dropped`, `ERR: 0`, `0` OAM deregs |
| 7 | **MC-KRN-03** | A/B `CONFIG_SLUB_TINY=y` (current) vs standard `SLUB` (with `# CONFIG_SLUB_CPU_PARTIAL is not set`) | `gr6011-kernel-slim.frag:38-39` | Standard `SLUB` trades **`~0.3–0.8 MiB` RAM** for lower alloc latency / higher 1G forwarding ceiling | Low–Med | Compare `MemAvailable`, `Slab`, 1G `iperf3` throughput & CPU softirq |
| 8 | **MC-KRN-04** | A/B SquashFS block size `xz 256K` (current) vs `xz 512K` (and record `zstd` patch option) | `gr6011-media-converter.config:10` | `xz 512K`: est. **`~30–100 KiB` flash**; tradeoff: `+256 KiB` decompress window RAM/latency | Low | Compare image bytes, boot time to `oamd OPERATIONAL`, `MemAvailable` |
| 9 | **MC-PKG-05** | Drop `procd-ujail` + `procd-seccomp` (and optionally `urngd` if SSH entropy passes) | `gr6011-media-converter.config` (verify `apk info -r` first) | `ujail`/`seccomp`: `~30–60 KiB` flash; `urngd`: `~250–400 KiB` RSS + `~15 KiB` flash | Low (`ujail`/`seccomp`) / Med (`urngd`) | Cold boot + fresh hostkey `dropbear` SSH timing; `oamd` respawn check |
| 10 | **MC-NET-02** | A/B `RX_INT` coalescing (`8`/`12`/`16`/`24` pkts) and `txqueuelen` (`256`/`500`/`1000`) | Upstream `rtl960x_gmac.c` (`RX_INT_*`, not in `phase1.patch`); `gr6011-tune` for `txqueuelen` | Lower `CPU1` IRQ/s or tighter loaded p99 latency (`+2–8%` throughput ceiling est.) | Low–Med | 1G `iperf3` + `ping` under load, `eth0` IRQ/s in `/proc/interrupts`, `0` drops |
| 11 | **MC-PWR-02** | Audit & gate unused clock/IP bits in `0x18000600` (PCIe, USB, PCM, VoIP SPI) — **after** register probe! | `rtl9603d_pcm.c:60-65`, `rtl9603d_dxs.c:54-56`, `docs/analysis/05-phase2-pon-map.md:70,81` | Unquantified (wall meter + `thermal_zone0` delta; keep `0x1800063c` `BIT(5)` `PKTBUF=1`!) | **High (bus-hang risk!)** | UART/recovery attached; read-modify-write one bit at a time; cold boot + PON soak |
| 12 | **MC-CI-01** | Add `hl-mc` (`gr6011-media-converter.config`) to `.github/workflows/weekly-release.yml` matrix once verified | `.github/workflows/weekly-release.yml:130-197` | Reproducible CI builds + exact `.manifest` tracking | Low | Manifest audit confirms zero forbidden packages; SHA-256 recorded |

*(Note: `CONFIG_NO_HZ_IDLE=y` is already active at `gr6011-kernel-slim.frag:36-37`, cutting `timer@3200` to `~28.5 Hz` per `docs/OPTIMIZATION-BACKLOG.md:151`. `net.ipv4.tcp_mtu_probing=1` in `99-gr6011.conf:13` has zero L2 forwarding cost and can remain shared.)*

---

## 4. `CONFIG_DEBUG_FS=n` Migration Plan

### 4.1 Complete Inventory of Kernel `debugfs` Nodes (GR6011 Drivers)

| Driver | File / Lines | Created Nodes | Needed by `hl-mc`? |
|---|---|---|---|
| `rtl9603d-pon` | `drivers/net/pon/rtl9603d_pon.c:2697-2727` | `status`, `epon`, **`epon_status`**, **`mode`**, **`epon_mac`**, `laser`, `epon_cdr_reset`, `epon_init`, `tx_dis`, `serdes`, `epon_reg_req`, `oam_dump`, `oam_tx_cfg` (13 files, already guarded by `IS_ENABLED(CONFIG_DEBUG_FS)`) | Only **`epon_status`** (read), **`mode`** (rw/boot), **`epon_mac`** (rw/boot) |
| `gn25l95` | `drivers/net/pon/gn25l95.c:1330-1343` | `a2`, `eeblocks`, `tables`, **`init_from_bin`**, `t2write` (last gated by `CONFIG_PON_GN25L95_STORE=n`) | Only **`init_from_bin`** (write 1024 B once at boot) |
| `pon_core` | `drivers/net/pon/pon_core.c:886-891,1149` | `pon/<dev>/inject` (already gated by `CONFIG_PON_OMCI_INJECT=n`) | No |
| `rtl9603d-pcm` / `rtl9603d-dxs` | `drivers/misc/rtl9603d_pcm.c:1717-1725`, `rtl9603d_dxs.c:3270` | `regs`, `status`, `enable`, `loopback`, etc. | No (compiled out on `hl-mc`, `gr6011-media-converter.config:57-58`) |

### 4.2 Exact `hl-mc` Userspace / Boot-Script `debugfs` Dependencies & Sysfs Replacements

All non-PON telemetry in `pon-track` already uses **non-debugfs** paths (`/var/run/oamd.status`, `/sys/class/hwmon/hwmon0`, `/sys/class/thermal/thermal_zone0/temp`, `/sys/class/net/{pon0,lan1,eth0}`, `/proc/{interrupts,meminfo,uptime,loadavg,stat}` — `pon_track.c:851-865`). Only **four** scripts/tools touch `debugfs`:

| Consumer | Current `debugfs` Path | Mode | Fields / Purpose | Minimal Non-`debugfs` Replacement |
|---|---|---|---|---|
| **`pon-track`** (`pon_track.c:177-236,692-731,852`) | `/sys/kernel/debug/rtl9603d-pon/epon_status` | Read | Parses `mode`, `sds_cfg`, `laser`, `signal_detect`, `rx_sync`, `rx_state`, `oam_up`, `llid 0 valid 1 llid`, `cnt_032e80` (`disc`, `fec_corr`, `fec_uncorr`, `crc8`), `oam_rx`/`oam_rx_drop`/`oam_tx`/`oam_tx_drop`, `pbo_sidvalid0` -> JSONL `pon.*` (lines `692-731`) | Expose read-only `DEVICE_ATTR_RO(epon_status)` on platform device `/sys/devices/platform/1b700000.pon/epon_status` (smallest diff: reuses existing `rtl9603d_epon_status_show` logic, ~50 lines) **or** individual RO attrs (`mode`, `sds_cfg`, `llid0`, `pbo_sidvalid0`, `laser`, `signal_detect`, `rx_sync`, `rx_state`, `oam_up`, `fec_corr`, `fec_uncorr`, `crc8`, `disc`, `oam_rx`, `oam_rx_drop`, `oam_tx`, `oam_tx_drop`). `pon-track` falls back from sysfs to debugfs if bench image |
| **`gr6011-bosa`** (`init.d/gr6011-bosa:9-10,20-23`) | `/sys/kernel/debug/i2c/i2c-0/0-0050/init_from_bin` (fallback: `find /sys/kernel/debug -name init_from_bin`) | Write (`1024 B` binary) | Cold-boot loads `mtd3:rtkbosa_k.bin` into GN25L95 RAM (populates Table 2 `0xc7=0x03` and starts DDM ADC; laser untouched — `gn25l95.c:1222-1321`). **CRITICAL BLOCKER if missing!** | Expose `BIN_ATTR_WO(init_from_bin, 1024)` at `/sys/bus/i2c/devices/0-0050/init_from_bin` (keeps exact `1024 B` + `0xc7 & 0x03` validation from `gn25l95.c:1231-1243`, and requires zero `request_firmware` staging!) |
| **`gr6011-tune`** (`init.d/gr6011-tune:63,84-95`) | `/sys/kernel/debug/rtl9603d-pon/mode`, `/sys/kernel/debug/rtl9603d-pon/epon_mac` | Read/Write | Applies `gr6011.pon.mode` (`epon` default — already driver default at `rtl9603d_pon.c:2590`) and `gr6011.pon.epon_mac` (LLID0 MAC, no `MAC_KEY` lock) | Expose `0600` `DEVICE_ATTR_RW(mode)` and `DEVICE_ATTR_RW(epon_mac)` under `/sys/devices/platform/1b700000.pon/` (note: `oamd` already sets LLID0 via `/dev/pon0epon` `RTL9603D_EPON_IOC_LLID_SET`, `oamd/src/drv.c:125`, so `gr6011-tune` sysfs write stays as boot-time backup before `oamd` starts) |
| **`99-gr6011`** (`uci-defaults/99-gr6011:395`) | `[ -d /sys/kernel/debug/rtl9603d-pon ]` | Stat | Guard to disable SFP `onud` | Change to `[ -c /dev/pon0epon ] \|\| [ -d /sys/devices/platform/1b700000.pon ]` |
| **`gr6011-pon-check`** (`usr/sbin/gr6011-pon-check:19,23-25,36`) | `a2`, `epon_status`, `oam_dump` | Read | Human diagnostic dump only (not run by `hl-mc` boot/telemetry) | Switch `epon_status` to new sysfs path; leave `a2` / `oam_dump` gracefully printing `debugfs disabled` when absent |

### 4.3 Estimated Savings & Rollout Order

- **Step 1 (no behavior change, `DEBUG_FS=y`):** Add sysfs `epon_status` (RO), `mode` (`0600`), `epon_mac` (`0600`) to `rtl9603d_pon.c`, `BIN_ATTR_WO(init_from_bin, 1024)` to `gn25l95.c`, update `pon-track`, `gr6011-bosa`, `gr6011-tune`, `99-gr6011`, `gr6011-pon-check` to prefer sysfs and fall back to debugfs. Verify on bench image.
- **Step 2 (single variable A/B):** Add `# CONFIG_DEBUG_FS is not set` (keep `CONFIG_DEBUG_FS=y` in `gr6011-initramfs.config` / bench profiles!) and verify cold boot, DDM ADC non-zero, `oamd` `OPERATIONAL`, and `pon-track --jsonl`.
- **Est. savings:** **`~0.5–1.5 MiB` RAM** (`Slab` + kernel text/debugfs mount + `seq_file`/dentry overhead, consistent with `docs/OPTIMIZATION-BACKLOG.md:38`) and **`~80–180 KiB` compressed kernel flash**.
- **Not migrated (intentionally bench-only):** `oam_dump`, `serdes`, `status`, `epon`, `laser`, `tx_dis`, `epon_cdr_reset`, `epon_init`, `epon_reg_req`, `oam_tx_cfg`, `a2`, `eeblocks`, `tables`, `t2write`, `pon/*/inject`. Runtime laser control already uses `/dev/pon0epon` `RTL9603D_EPON_IOC_LASER_SET` with `RTL9603D_EPON_LASER_MAGIC` (`rtl9603d_epon.h:61,133`).

---

## 5. Kernel & SquashFS Tuning Matrix

| Knob | Current `hl-mc` State | Source Citation | Alternatives to A/B | Trade-off Summary |
|---|---|---|---|---|
| Allocator | `CONFIG_SLUB_TINY=y`, `# CONFIG_SLUB_CPU_PARTIAL is not set` | `gr6011-kernel-slim.frag:38-39` | Standard `SLUB` (unset `SLUB_TINY`) | `SLUB_TINY` saves `~0.3–0.8 MiB` RAM (`OPTIMIZATION-BACKLOG.md:42`); test 1G `iperf3` CPU/softirq ceiling to ensure L2 bridging isn't allocator-bound |
| Tickless idle | `CONFIG_NO_HZ_IDLE=y`, `# CONFIG_HZ_PERIODIC is not set` | `gr6011-kernel-slim.frag:36-37` | `HZ_PERIODIC` (control only) | Already verified cutting `timer@3200` to `~28.5 Hz` (`OPTIMIZATION-BACKLOG.md:151`) — **keep `NO_HZ_IDLE=y`** |
| SquashFS compression | `xz`, `CONFIG_TARGET_SQUASHFS_BLOCK_SIZE=256` | `gr6011-media-converter.config:9-10` | `xz 512K` · `zstd` (requires build patch!) | **OpenWrt `b4e9ce1` caveat:** `include/image.mk` supports `gzip` and `xz`, **not `zstd`** (`OPTIMIZATION-BACKLOG.md:173`), and `CONFIG_CRYPTO_ZSTD`/`ZSTD_*` are unset (`gr6011-kernel-slim.frag:30-33`). `xz 512K` shrinks flash slightly (`~30–100 KiB` est.) at `+256 KiB` decompression cache cost; `zstd` trades larger flash for faster cold-read CPU (only worth patching if boot time matters) |
| GMAC rings | `RX_RING_SIZE=256`, `TX_RING_SIZE=512` (patched from `1024/2048`) | `scripts/build-local.sh:109-111`, `weekly-release.yml:335-340` | `128/256` · `512/1024` · `1024/2048` | `256/512` saves `~1.5–1.8 MiB` pinned RX SKB RAM and shrinks descriptors `48 -> 12 KiB` (`OPTIMIZATION-BACKLOG.md:166-167`), already giving `> 3 ms` @ `1 Gbps` / `1500 B`. Note `phase1.patch:746-817` already added direct MMIO + `netdev_xmit_more()`. Verify 1G `iperf3` before dropping to `128/256` |
| `RX_INT` coalescing | Upstream default (cited as `RX_INT_12PKTS` in `OPTIMIZATION-BACKLOG.md:51`; **not modified in `phase1.patch`**) | Upstream `rtl960x_gmac.c` *(verify exact macro name in build tree)* | `8` / `12` / `16` / `24` pkts | Lower IRQ/s on `CPU1` vs burst latency; benchmark with `eth0` IRQ `26` pinned to `CPU1` (`gr6011-tune:66-70`) and RPS off (`rps_cpus=0`, line `72`) |
| `txqueuelen` | Kernel default (not overridden in `gr6011-tune` or `99-gr6011.conf`) | `init.d/gr6011-tune`, `sysctl.d/99-gr6011.conf` | `256` / `500` / `1000` on `eth0`/`pon0` | Smaller queues bound bufferbloat during saturation; check `tx_dropped` stays `0` under 1G burst |
| `CONFIG_LOG_BUF_SHIFT` | `16` (`64 KiB`) | `gr6011-kernel-slim.frag:5` | `15` (`32 KiB`), then `14` (`16 KiB`) | Live FXS build measured `dmesg_bytes=12408` (`OPTIMIZATION-BACKLOG.md:183`). `16 -> 15` saves **`32 KiB`** safely; `16 -> 14` saves **`48 KiB`** but leaves only `~3.5–5.5 KiB` margin on `hl-mc` — measure `hl-mc` `dmesg \| wc -c` before choosing `14` |
| `vm.min_free_kbytes` & socket buffers | `min_free_kbytes=2048`, `{r,w}mem_default=131072`, `{r,w}mem_max=524288` | `sysctl.d/99-gr6011.conf:3,8-11` | `min_free_kbytes=1024..2048` | `2048` lifted `MemAvailable` previously (`99-gr6011.conf:2`); pure L2 converter has minimal socket use, so `1024` is safe to A/B only if verifying burst stability |

---

## 6. Hardware Power & Thermal Audit (Verified vs Needs Probe)

Baseline idle die temperature is **`~40.0 °C`** (`thermal_zone0`, `CONFIG_REALTEK_THERMAL=y` intentionally kept in `gr6011-kernel-slim.frag:3`). Measure all power/thermal changes with both `thermal_zone0` and an inline AC wall meter (`PWR-01`, `docs/OPTIMIZATION-BACKLOG.md:79`).

### 6.1 Unused Internal GPHYs (Ports `0..2`)

- **Verified in repo & live silicon:**
  - Single RJ45 LAN port is **switch port 3, internal PHY 3** (`docs/analysis/04-live-silicon-facts.md:18,66`, `dts:260-262,295`).
  - Switch core exposes ports `0..3` (internal GPHYs), `4` (PON), `5` (CPU/GMAC0) (`dts:265-268`).
  - `rtl960x_dsa.c` (`phase1.patch:286-288`) sets `RTL960X_PHY_PATCH_DONE` in `wrap_gphy_misc=0x0ec`, and `&mdio_ctrl` only declares `PHY_C22(3, 3)` (`dts:260-262`). Unused PHYs `0..2` are **not** explicitly powered down by OpenWrt.
- **Needs register probe (NOT verified):**
  - Stock `diag` returned *"ports 0..2 out of range"* (`docs/analysis/04-live-silicon-facts.md:18`), so it is **unconfirmed** whether preloader/U-Boot leaves internal PHYs `0..2` powered up, fused off, or accessible over MDIO Clause 22 at PHYAD `0..2`.
  - **Safe probe plan:** From a bench build/driver hook, read Clause 22 `MII_BMCR` (`reg 0`) and `MII_BMSR` (`reg 1`) at PHYAD `0..2` and confirm non-`0xffff` IDs and current `BMCR_PDOWN` (`BIT(11)`, `0x0800`) state before writing `BMCR_PDOWN` one PHY at a time. Confirm PHY 3 link, `1 Gbps` `iperf3`, and `ERR: 0` remain unaffected (shared analog/bias check).

### 6.2 Unused Clock / IP Gating (`0x18000600` & `0x1800063c`)

| Block / Register | Verified in Repo / Live Silicon | Needs Datasheet / Register Probe |
|---|---|---|
| **DT / Kernel driver pruning** | **Verified:** `dts:14-19` deletes `&cpc`, `&gic`, `&pcie0`, `&pcie1`, `&pcie0_phy`, `&pcie1_phy`; `dts:194-202` disables `&ecc0`, `&snand`; `gr6011-kernel-slim.frag:7-16` unsets `PCI`, `PCIE_REALTEK`, `PHY_RTK_PCIEPHY`, `SPI_NAND`, `SNAND`, `UBI`, `UBIFS`; `hl-mc` unsets `PCM`, `DXS`, `RTKFXS`. | Deleting DT nodes prevents Linux probing only; it **does not** prove hardware clock gates or analog PHYs are powered off. |
| **`0x1800063c`** (`SYSCTL_BLOCK_EN`) | **Verified (`docs/analysis/05-phase2-pon-map.md:70,81`):** Live `v12` value is **`0x065C07F0`**. **`BIT(5)` (`PKTBUF`) = `1` MUST remain enabled** (reading `0x1bf00000` PBO with `BIT(5)=0` hangs the bus). | **Unverified:** Bit definitions for all other bits in `0x065C07F0` (e.g., whether PCIe, USB, or NAND controllers are mapped here) are **not** documented in this repo. Do **not** clear blindly. |
| **`0x18000600`** (`ip_en_rst` / `RTL9603D_IP_EN_RST_PHYS`) | **Verified (`rtl9603d_pcm.c:60-65`, `rtl9603d_dxs.c:54-56`, `docs/analysis/08-phase3-fxs-pcm-map.md:117`):** Stock PCM/VoIP enable sequence touches `BIT(26) \| 0x00001805` (`BIT(26)`, `BIT(12)`, `BIT(11)`, `BIT(2)`, `BIT(0)`). U-Boot read `0xf000ffff` (`BIT(26)=0`, `0x1805` already `1`). | **Unverified:** Exact mapping of **PCIe**, **USB**, **PCM-only** (isolated from VoIP SPI / other shared SoC blocks), and **VoIP SPI** bits in `0x18000600` is **not** documented in this repo. Even `0x1805` overlaps VoIP SPI (`0x18009000`, `rtl9603d_dxs.c:54-56`) and possibly non-VoIP peripherals — requires live `initramfs` (`DEVMEM` enabled) read + RTL9603CVD/RTL9602C register confirmation with UART recovery attached (`docs/analysis/09-phase3-dxs-bringup-plan.md:57,86-90`). |

> **Safety rule:** Never clear an unverified bit in `0x18000600` or `0x1800063c` on a flashed production `hl-mc` image. Always read both registers first from a RAM-booted `initramfs` with UART attached, toggle **one bit at a time**, confirm zero bus hang, and verify cold boot + PON `OPERATIONAL` + `lan1` 1G traffic + wall-meter delta.
