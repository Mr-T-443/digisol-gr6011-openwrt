# DG-GR6011 `hl-mc` Flash/RAM Pruning Plan (W5)

Safe userspace pruning pass for **`hl-mc`** (`openwrt-port/config/gr6011-media-converter.config`), the pure L2 EPON-to-Ethernet media converter profile on **DIGISOL DG-GR6011** (`realtek/rtl960x`, `Linux 6.18.68`, `mips_24kc_musl` BE, pinned OpenWrt `b4e9ce1`).

> **Scope & safety:** Branch `perf/hl-mc-kernel-trim` (from `master@6a08e5a`). Only `openwrt-port/config/gr6011-media-converter.config` and this document are modified. `openwrt-port/config/gr6011-kernel-slim.frag`, the other five edition configs, live hardware, UART, and CI are untouched. **`CONFIG_DEBUG_FS=y` remains enabled** until W4 merges and is live-tested.

---

## 1. Exact Diff Applied to `openwrt-port/config/gr6011-media-converter.config`

```diff
 # CONFIG_PACKAGE_mosquitto-nossl is not set
 # CONFIG_PACKAGE_mosquitto-ssl is not set
 # CONFIG_PACKAGE_libwebsockets-mbedtls is not set
 # CONFIG_PACKAGE_luci-app-mosquitto is not set
+
+# Strip runtime package manager & HTTPS client/CA stack for immutable SSH-managed appliance
+# (host-side CONFIG_USE_APK=y remains active for rootfs assembly; fwtool/usign/dropbear preserved).
+# CONFIG_PACKAGE_apk-mbedtls is not set
+# CONFIG_PACKAGE_uclient-fetch is not set
+# CONFIG_PACKAGE_libustream-mbedtls is not set
+# CONFIG_PACKAGE_ca-bundle is not set
```

### OpenWrt `b4e9ce1` Default & Dependency Interactions

- **`DEFAULT_PACKAGES` vs explicit unset:** OpenWrt `include/target.mk` (`DEFAULT_PACKAGES`) includes `ca-bundle`, `libustream-mbedtls`, and `uclient-fetch` by default; `target/linux/realtek/rtl960x/target.mk` sets `DEVICE_TYPE:=router` (adding router packages already unset earlier in `gr6011-media-converter.config`); `target/linux/realtek/Makefile` adds `ethtool`, `firewall4`, `kmod-gpio-button-hotplug`, `odhcp6c`, and `uboot-envtools`. Explicit `# CONFIG_PACKAGE_<pkg> is not set` lines override `DEFAULT_PACKAGES` during `make defconfig` unless another enabled package has a hard `DEPENDS:=+<pkg>`.
- **`apk-mbedtls` vs host `CONFIG_USE_APK=y`:** In OpenWrt `b4e9ce1`, `config/Config-build.in` declares `config USE_APK` with `imply PACKAGE_apk-mbedtls` (not `select`), and `package/system/apk/Makefile` sets `DEFAULT:=y if USE_APK` on `apk-mbedtls`. Rootfs assembly and manifest generation (`include/rootfs.mk`, `package/Makefile`) invoke the **host** binary `$(STAGING_DIR_HOST)/bin/apk`, not the target `apk-mbedtls` package. Setting `# CONFIG_PACKAGE_apk-mbedtls is not set` removes only the on-device runtime package manager while keeping `CONFIG_USE_APK=y` intact for building images.
- **`fwtool` / `sysupgrade` / `base-files` dependencies:**
  - `package/base-files/Makefile` has hard `DEPENDS` on `+netifd`, `+libc`, `+jsonfilter`, `+fstools`, `+fwtool`, `+procd` (or `procd-selinux`), `+busybox`, `+ucode`, `+ucode-mod-fs`, `+ucode-mod-digest`, and conditional `+SIGNED_PACKAGES:usign`, `+SIGNED_PACKAGES:openwrt-keyring`, `+USE_SECCOMP:procd-seccomp`, `+NAND_SUPPORT:ubi-utils`. None of the four dropped packages are depended on by `base-files`, `fwtool`, `netifd`, `procd`, `dropbear`, `oamd`, or `pon-track`.
  - `package/base-files/files/lib/upgrade/fwtool.sh` and `stage2` require `/usr/bin/fwtool` — kept.
  - `package/base-files/files/sbin/sysupgrade` only invokes `wget` when passed an `http://` or `https://` URL (line `401`). Local `scp`/SSH upgrades (`sysupgrade -T /tmp/fw.bin`, `sysupgrade -n /tmp/fw.bin`) do **not** use `uclient-fetch`, `libustream-mbedtls`, `ca-bundle`, or `apk-mbedtls`.
- **Cascading library dependencies (`libmbedtls`, `libuclient`, `zlib`):**
  - In base OpenWrt `b4e9ce1`, `libmbedtls` is depended on only by `apk-mbedtls`, `libustream-mbedtls`, `hostapd`/`wpad` `-mbedtls`, `px5g-mbedtls`, `ucode-mod-pkgen`, `uencrypt`, and `adb` — none of which are enabled on `hl-mc` (which also omits `baresip`, `https-dns-proxy`, and `mosquitto`/`libwebsockets-mbedtls`). Both `libmbedtls` and `libuclient` are intentionally **not** force-unset here so Kconfig drops them naturally without risking conflict.
  - `zlib` is **expected to remain** because `package/network/services/dropbear/Makefile` specifies `DEPENDS:=+DROPBEAR_ZLIB:zlib` (enabled by default).
- **`usign` and `ucode`:** Kept. `usign` supports signed firmware verification under `SIGNED_PACKAGES`; `ucode` (`+ucode-mod-fs`, `+ucode-mod-digest`, plus `netifd`'s `ubus`/`uloop`/`uci` modules) is a hard dependency of `base-files` and `netifd`.
- **`make defconfig` verification note:** Not executed in this worktree because no standalone OpenWrt build directory exists inside the repo checkout. On the first `hl-mc` build (`scripts/build-local.sh gr6011-media-converter.config` or CI), run `make defconfig` and verify in both `openwrt/.config` and the generated `.manifest` that:
  1. `apk-mbedtls`, `uclient-fetch`, `libustream-mbedtls`, and `ca-bundle` are absent (not re-selected).
  2. `libmbedtls` and `libuclient` cascade out (or identify any unexpected consumer via `apk info -r` / Kconfig reverse-deps).
  3. `CONFIG_USE_APK=y` remains set and host rootfs packaging completes cleanly.
  4. `fwtool`, `usign`, `mtd`, `dropbear`, `netifd`, `oamd`, `pon-track`, `procd`, `ubusd`, `urngd`, and `kmod-gpio-button-hotplug` are all present.

---

## 2. Dropped Package Risk Table & Verification Steps

| Package | Why Dropped on `hl-mc` | Risk | Impact / Trade-off | Verification Steps (First `hl-mc` Build & Live Bench) |
|---|---|---|---|---|
| `apk-mbedtls` | Pure immutable media-converter appliance; firmware updates use `sysupgrade -n` over SSH, not runtime `apk add`. | **Low–Med** | Removes runtime `apk add`/`apk update` on device. `package/system/apk/Makefile` pulls `+zlib +libuclient +libmbedtls`, so dropping it unblocks `libmbedtls`/`libuclient` cascade. | Confirm `make defconfig` keeps `# CONFIG_PACKAGE_apk-mbedtls is not set` while `CONFIG_USE_APK=y` succeeds in rootfs assembly; confirm `apk-mbedtls` absent from `.manifest`; verify `sysupgrade -T` and `sysupgrade -n` from `/tmp` succeed. |
| `uclient-fetch` | Firmware images are copied via `scp`/SSH; no HTTP(S) client needed on an L2 converter. | **Low** | Breaks `sysupgrade http(s)://...` URL fetching (`sbin/sysupgrade:401`) and ad-hoc `wget` calls unless BusyBox `wget` is separately enabled. | Confirm absent from `.manifest`; verify `libuclient` cascades out if unused; verify `scp` upload + `sysupgrade -T /tmp/<img.bin>` + `sysupgrade -n /tmp/<img.bin>` work cleanly. |
| `libustream-mbedtls` | TLS stream wrapper used only by `uclient-fetch` / `apk-mbedtls` on `hl-mc`. | **Low** | Breaks TLS in any remaining ustream consumer (none enabled on `hl-mc`). Paired drop with `apk-mbedtls` + `uclient-fetch` removes last `libmbedtls` consumers. | Confirm absent from `.manifest`; check whether `libmbedtls` drops out of `.config` and `.manifest`; verify SSH login (`dropbear` uses its own bundled crypto, not `libmbedtls`). |
| `ca-bundle` | Public X.509 CA trust store unneeded with no HTTPS client (`apk` repos / `uclient-fetch` HTTPS) or DoH/MQTT-TLS. | **Low** | Any manual script attempting TLS certificate verification would lack root CAs. Zero impact on L2 bridging, EPON, DDM, `oamd`, `pon-track`, `dropbear`, or local `sysupgrade`. | Confirm `/etc/ssl/certs/ca-certificates.crt` and `ca-bundle` absent from `.manifest`/rootfs; confirm cold boot, `oamd` `OPERATIONAL`, `pon-track --jsonl`, and SSH login clean. |

---

## 3. Preserved Critical Packages & Kernel Config Checklist

| Item | How Present in `hl-mc` | Role / Why Preserved | Status |
|---|---|---|---|
| `fwtool` | Inherited (`base-files` hard `DEPENDS`) | Image metadata validation (`supported_devices`, `COMPAT_VERSION`) for `sysupgrade -T` / `-n` | **KEPT** |
| `sysupgrade` / `mtd` | Inherited (`base-files` / `DEFAULT_PACKAGES`) | Safe flash upgrade and MTD partition operations | **KEPT** |
| `dropbear` | Inherited (`DEFAULT_PACKAGES`) | SSH management on `lan` only (zero LuCI/HTTP) | **KEPT** |
| `netifd` | Inherited (`DEFAULT_PACKAGES` + `base-files` `DEPENDS`) | Brings up `br-lan` (`lan1`), `pon0`, and hotplug events | **KEPT** |
| `oamd` | Explicit `CONFIG_PACKAGE_oamd=y` | IEEE 802.3ah EPON OAM daemon (`+libuci`) | **KEPT** |
| `pon-track` | Explicit `CONFIG_PACKAGE_pon-track=y` | Zero-lib JSONL/compact telemetry CLI | **KEPT** |
| `procd` | Inherited (`base-files` hard `DEPENDS`) | PID 1 init, `oamd` respawn, `sysupgrade` pivot | **KEPT** |
| `ubusd` | Inherited (`procd` / `netifd` IPC) | IPC bus required by `procd`, `netifd`, `ubus call system board`, `sysupgrade` | **KEPT** |
| `urngd` | Inherited (`DEFAULT_PACKAGES`) | Jitter-entropy daemon seeding `/dev/urandom` for `dropbear` hostkey/SSH | **KEPT** |
| `kmod-gpio-button-hotplug` | Explicit `CONFIG_PACKAGE_kmod-gpio-button-hotplug=y` | Hardware `reset` button (`gpio1-5`) for UART-less recovery | **KEPT** |
| `CONFIG_DEBUG_FS=y` | Inherited (`target/linux/generic/config-6.18:1402`; preserved in `gr6011-kernel-slim.frag:3`) | Required by active `gr6011-bosa`, `gr6011-tune`, `pon-track` consumers until W4 merges & is live-tested | **KEPT** |
| `ethtool` | Explicit `CONFIG_PACKAGE_ethtool=y` | Link/speed/duplex/stats inspection | **KEPT** |
| `usign` | Inherited (`base-files` under `SIGNED_PACKAGES`) | Ed25519 signature verifier for signed sysupgrade images | **KEPT** |
| `ucode` (`+mods`) | Inherited (`base-files` + `netifd` hard `DEPENDS`) | Core OpenWrt runtime required by `base-files`/`netifd` | **KEPT** |

---

## 4. RAM & Flash Savings (Measured Baseline vs Estimated Delta)

> **No fabricated measurements:** `hl-mc` has **not yet been built or flashed** in this W5 pass. All deltas below are grounded estimates from `docs/MEDIA-CONVERTER-OPTIMIZATION.md` and must be replaced with exact `.manifest`, image byte, `free`, `Slab`, and `df -h /overlay` numbers after the first build + live bench test.

| Metric | **Measured** Baseline (`v0.1.4` `headless-bridge-bare`, `docs/RELEASES.md:20`, `docs/MEDIA-CONVERTER-OPTIMIZATION.md:15-21`) | W5 `hl-mc` **Estimated** Delta (this trim only) | Notes |
|---|---:|---:|---|
| Image size (`squashfs-sysupgrade.bin`) | **`4,645,135 B` (`4.43 MiB`, `56` pkgs)** | **`-0.25 to -0.55 MiB` est.** (vs unpruned `hl-mc`) | Per `MC-PKG-04` (`docs/MEDIA-CONVERTER-OPTIMIZATION.md:63-66,77`): `ca-bundle` (`~120–200 KiB`), `uclient-fetch` (`~20–40 KiB`), `libustream-mbedtls` + `apk-mbedtls` + cascaded `libmbedtls` (`~150–300 KiB` if sole consumers). Stacked on top of existing `hl-mc` trims vs `headless-bridge-bare` (`-100..220 KiB` est.). **Unmeasured until first build.** |
| `MemTotal` | **`53,884 kB`** | `0 kB` (unchanged kernel/DTB/PBO) | Userspace package removal does not alter `MemTotal`. |
| `MemFree` / `MemAvailable` | **`40,120 kB` / `38,788 kB`** | **`~0 kB` idle RSS** from W5 packages | Dropped packages are non-resident when `apk add` / `uclient-fetch` are not running; `hl-mc` idle gains come primarily from earlier `odhcpd`/`sysntpd` trims (`~+0.3–1.0 MiB` est.) and next-stage `CONFIG_DEBUG_FS=n` / `logd`. |
| `Slab` | **`4,608 kB`** | **`~0 kB`** | Kernel slab is driven by `CONFIG_DEBUG_FS=y`, not these 4 userspace packages. |
| `/overlay` (`mtd7`, JFFS2) | **`10.1 MiB` total / `9.6 MiB` free** | **`+~0.25–0.55 MiB` total/free est.** | SquashFS shrinkage grows the trailing JFFS2 overlay partition correspondingly. |
| Die temp (`thermal_zone0`) | **`~40.0 °C`** | `0 °C` | Hardware thermal levers require separate PHY/clock audit. |

---

## 5. Next-Stage Candidates (One Variable per A/B Test)

All items below are intentionally **deferred** from W5 and tracked from `docs/MEDIA-CONVERTER-OPTIMIZATION.md` (with current repo state verified):

1. **`CONFIG_DEBUG_FS=n` (`MC-KRN-01`, gated on W4):** Wait until W4 migrates the active `debugfs` consumers (`rtl9603d_pon.c`, `gn25l95.c`, `pon_track.c`, `gr6011-bosa`, `gr6011-tune`, `99-gr6011`, `gr6011-pon-check`) to sysfs and is live-tested (cold power-cycle: non-zero `hwmon0` DDM, `oamd` `OPERATIONAL`, zero `null`s in `pon-track --jsonl`). Est. **`~0.5–1.5 MiB` RAM** + **`~80–180 KiB` kernel flash** (`docs/MEDIA-CONVERTER-OPTIMIZATION.md:75,99-103`). Keep `CONFIG_DEBUG_FS=y` on `gr6011-initramfs.config` / bench profiles.
2. **`logd` disable vs ring size `16` (`MC-PKG-01` & `MC-KRN-02`):**
   - `99-gr6011:324` currently only sets `system.@system[0].log_size='32'` while **`logd` remains enabled and running**. Test shrinking `log_size` `32 -> 16` vs disabling `/etc/init.d/log` (or dropping `logd`). Disabling `logd`: est. **`~300–500 KiB` RSS** + **`~30 KiB` flash** (trade-off: loses `logread` history; relies on `dmesg` + `pon-track --jsonl` + `oamd -s`).
   - Separately, `gr6011-kernel-slim.frag:5` sets `CONFIG_LOG_BUF_SHIFT=16` (`64 KiB`). Stepping `16 -> 15` (`32 KiB`) saves **`32 KiB`** static RAM safely; `16 -> 14` (`16 KiB`) saves **`48 KiB`** but leaves thin headroom against the measured `dmesg_bytes=12408` baseline — check `hl-mc` `dmesg | wc -c` first.
3. **`CONFIG_SLUB_TINY` A/B (`MC-KRN-03`):** `CONFIG_SLUB_TINY=y` (with `# CONFIG_SLUB_CPU_PARTIAL is not set`) is **already enabled** in `openwrt-port/config/gr6011-kernel-slim.frag:38-39`. Run a single-variable A/B against standard `SLUB` (trading **`~0.3–0.8 MiB` RAM**) to confirm whether `SLUB_TINY` constrains 1G L2 bridging throughput/softirq CPU.
4. **SquashFS compression & block size (`MC-KRN-04`):** Current `gr6011-media-converter.config:9-10` uses `xz` with `CONFIG_TARGET_SQUASHFS_BLOCK_SIZE=256` (`256K`). A/B `xz 512K` (est. **`~30–100 KiB` flash** smaller at **`+256 KiB`** decompression cache cost). Note OpenWrt `b4e9ce1` caveat: `include/image.mk` supports `gzip` and `xz`, **not `zstd`**, and `gr6011-kernel-slim.frag:30-33` unsets `CONFIG_CRYPTO_ZSTD`/`ZSTD_*` — `zstd` would require a build-system patch and trades larger flash for faster cold-read CPU.
5. **Additional verified candidates from `docs/MEDIA-CONVERTER-OPTIMIZATION.md`:**
   - **`procd-ujail` + `procd-seccomp` (`MC-PKG-05`):** Check `apk info -r` on first build (`oamd` runs unjailed; no `dnsmasq`/`odhcpd`/`siproxd`/`mosquitto` on `hl-mc`). Est. **`~30–60 KiB` flash**.
   - **`urngd` conditional A/B (`MC-PKG-05`):** Est. **`~250–400 KiB` RSS** + **`~15 KiB` flash**; **only** test if fresh-boot `dropbear` hostkey generation latency remains acceptable without `urngd`.
   - **GMAC rings (`MC-NET-01`), `RX_INT` coalescing & `txqueuelen` (`MC-NET-02`):** A/B `128/256` vs current `256/512` (est. **`~0.3–0.5 MiB` RAM**), `RX_INT` `8/12/16/24` pkts, and `txqueuelen` `256/500/1000` under 1G bidirectional `iperf3` + loaded ping (`0` drops, `ERR: 0`).
   - **`vm.min_free_kbytes`:** Current `2048` in `sysctl.d/99-gr6011.conf`; safe to A/B `1024..2048` for burst stability.
   - **Hardware power/thermal (`MC-PWR-01` / `MC-PWR-02`):** Probe unused internal GPHYs `0..2` via Clause 22 MDIO before considering `BMCR_PDOWN` (do **not** touch PHY 3), and audit `0x18000600` / `0x1800063c` (**never** clear `0x1800063c` `BIT(5)` `PKTBUF=1`!) only from a RAM-booted `initramfs` with UART recovery attached and an inline wall meter.
   - **CI matrix (`MC-CI-01`):** Add `hl-mc` (`gr6011-media-converter.config`) to `.github/workflows/weekly-release.yml` once the first build + manifest audit passes.
