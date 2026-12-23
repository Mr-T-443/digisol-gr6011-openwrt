# DIGISOL DG-GR6011 OpenWrt Port

From-scratch OpenWrt (`Linux 6.18.68`, `realtek/rtl960x`) port for the **DIGISOL DG-GR6011** single-LAN + FXS ONU (rebranded VSOL HG322G, `HW_PRIVATE_HWVER=HG-R14010G`, `HW_HWVER=V1.3`, PCB `M12.210005`, SoC silkscreen `RTL9601D`, chip id `0x96032000` / `RTL9603CVD`).

Every device-specific value (factory LAN MAC, BOSA calibration table, EPON MAC clone, WAN VLAN credentials, and optional FXS firmware) is read at runtime from the device's own stock `mtd3:config` partition, UCI, or user-supplied `/lib/firmware/dxs/` files — no personal identifiers, ISP credentials, or vendor blobs are stored in this repository.

---

## Feature Support & Status (through `v28` / `a83a81c`)

| Area | Status | Verified Details |
|---|---|---|
| **Boot, Flash & Overlay** | **DONE (`v14`+)** | Cold-boots directly from `0xb4100000` (no TFTP). Dynamic `firmware` (`0x100000..0xf80000`, `14.5 MiB`) with writable JFFS2 `/overlay` (`~8.5 MiB` free after `v27`). Stock `boot`/`env`/`env2`/`config`/`opt3` stay read-only. |
| **CPU, L2 Cache & SMP** | **DONE (`v15`)** | 128 KiB L2 cache enabled (`Config2 80001307 -> 80000347`). Dual-VPE MIPS MT SMP (`697.95 BogoMIPS` x 2 VPEs) via custom dual-bank `irq-rtl9603d-gisr.c` (`0x18003000`/`0x18003040`, `.irq_set_affinity`, `STATUSF_IP2` on `CPU1`). |
| **LAN GbE (`lan1`)** | **DONE (`v15`)** | Switch port 3 / internal PHY 3, factory MAC read dynamically from stock `mtd3:config_hs.xml`, `eth0` IRQ 26 pinned to `CPU1` by `gr6011-tune`. Peak `iperf3`: **`645 Mbps` RX / `468 Mbps` TX / `591 Mbps` bidir**, `0` drops/errors, steady `~40 °C`. |
| **BOSA I2C & DDM (`GN25L95`)** | **DONE (`v12`/`v20`)** | Native zero-phantom `i2c-0` (`mst1`, `IO_MODE_EN` `BIT(12)`, `50: UU`), Semtech `GN25L95` `hwmon0` DDM, cold-boot calibration loaded read-only from `mtd3:rtkbosa_k.bin` by `gr6011-bosa`. |
| **Native EPON + CTC OAM + PPPoE** | **DONE (`v27`)** | `SDS_CFG=0x0c`, `IO_GPIO_EN=0x3c`, `gpio0-2` `tx-disable-gpios` (HIGH = laser OFF by default), `PBO_US` scheduler (`T-CONT 0`, `QMAP`, `SID2QID`), `oamd` (`state up`, `oam_complete=1`, `ctc_version 0x30`), isolated `pon0`, VLAN `202` PPPoE (IPv4 + IPv6). Live-tested at `101 Mbps` (4-stream HTTP, `~5.7–7.2 ms` ping, `2.5 h` soak with `0` deregs, `0` FEC errors, `ERR: 0`, `22.9 MiB` free RAM). |
| **Native GPON (`O1 -> O5`)** | Partial (`v18`) | GPON MAC wakes (`O1_INITIAL`), PBO US/DS reach `INIT_DONE=1`, `/sys/class/pon/pon0` & `/dev/pon0omci0` live. Full `O1 -> O5` OMCI/PLOAM activation is not yet completed. |
| **FXS / VoIP (`DUSLIC XS`)** | In progress (`v28`/`v29`) | PCM register map (`0x18008000..0xe0`, GISR `17`), `IO_MODE_EN` `BIT(14)`, VoIP SPI (`0x18009000`), `/dev/rtkfxs0` UAPI + safety FSM + `baresip` template ready. **Stage 0 & 2 passed live on `v28`** (zero writes at probe); active PCM DMA + `0x18009000` DXS SPI probe (`v29`) are in progress. |
| **Release Hardening** | Planned | Final `CONFIG_DEVMEM` audit (already omitted from squashfs), LED mapping (`pon`/`los`/`phone`), and `sysupgrade -n` soak. |

---

## Hardware Compatibility & Revision Identification

**Verify your hardware before flashing.** Different revisions or sibling ONUs (such as `RTL9607C`-based boards) use different register offsets and pinmux layouts.

- **SoC:** Silkscreen `RTL9601D` (LQFP-128, integrated `64 MiB` DDR2 SiP @ `525 MHz`); chip ID **`0x96032000`** (`RTL9603CVD`, dual-VPE MIPS interAptiv V2.0 @ `1050 MHz`, no MIPS CM/GIC/CPC).
- **SPI NOR Flash:** `16 MiB` SOIC-8 **`FM25Q128A`** (`FMSH/A14018`, `4 KiB` erase sectors; uses SFDP on Linux 6.18).
- **Bootloader:** Preloader Bismarck3.5 + U-Boot `2011.12.NA` (prompt `9603CVD# `, load address `0x81000000`, XIP `0xb4000000`).
- **Switch / LAN:** 6-port `RTL9603CVD` switch core (`port 3` / PHY 3 = RJ45 `lan1`, `port 4` = PON, `port 5` = CPU / GMAC0).
- **Optics / BOSA:** Semtech **`GN25L95`** on `i2c_mst1` (`IO_MODE_EN` `BIT(12)` at `0x1b023014`, `I2C_CONFIG` `0x23008`). Hard `TX_DISABLE` is on **`gpio0-2`** (`IO_GPIO_EN` at **`0x1b00003c`**, **not** `RTL9607C`'s `0x38`).
- **FXS / SLIC:** MaxLinear **`DUSLIC XS`** (`PEF32001`, `IBB12`, silkscreen `SLD3` / `RNTSA-09`). Standard PCM (`0x18008000..0xe0`, GISR `17`, `IO_MODE_EN` `[14:13] -> BIT(14)`), dedicated VoIP HW SPI (`0x18009000..0x1c`), polling mode (`nIrqNum = -1`), reset candidate `gpio0-5` (never `gpio1-3` = `green:power` or `gpio0-2` = `TX_DISABLE`).
- **How to confirm before flashing:**
  1. Over UART (`115200 8N1`), confirm U-Boot prints `9603CVD# `, `DRAM size=0x4000000` (`64 MiB`), and `FMSH/A14018` (`16 MiB` SPI NOR).
  2. Under stock Linux, confirm `chip Id 0x00009603, 0x96032000`, `GIC isn't present!`, `BOSA_PART_NUMBER=GN25L95`, and `mtd0..mtd7` layout matches `docs/analysis/04-live-silicon-facts.md`.

---

---

## Release Editions & Weekly Builds

Two lean SquashFS editions ship with dual-mode [`luci-app-onu`](https://github.com/Mr-T-443/luci-app-onu) (auto-detects native `rtl9603d-pon` telemetry on DG-GR6011 and preserves SFP ONU support):

- **Full (`gr6011-full-fxs.config`)** — PON (`oamd`) + FXS (`/dev/rtkfxs0`, `rtkfxs-selftest`) + lean LuCI (`luci-light`, `luci-app-onu`). Optional `baresip` + `baresip-mod-rtkfxs` opt-in snippet documented in [`docs/RELEASES.md`](docs/RELEASES.md).
- **PON-Only (`gr6011-pon-only.config`)** — PON (`oamd`) + lean LuCI, no FXS drivers/packages (use Zoiper/Linphone over LAN/WAN).
- **Weekly Monday Auto-Build (`weekly-release.yml`)** — Builds both editions every Monday (`03:00 UTC`), publishes `weekly-YYYY-MM-DD` with `sha256sums` and `profiles.json`, and uploads verbose `V=s` logs on failure.

## Building from Scratch

Pinned OpenWrt commit: **`b4e9ce1383970bbc50b59e082eefb453ff5f34e3`** (`Linux 6.18.68`, `mips_24kc_musl` big-endian).

### Option 1 — Local / Build Server (`scripts/build-local.sh`)
Install Debian/Ubuntu build dependencies (see [`docs/BUILD-SERVER.md`](docs/BUILD-SERVER.md)), then run:
```sh
git clone https://github.com/Mr-T-443/digisol-gr6011-openwrt.git
cd digisol-gr6011-openwrt
./scripts/build-local.sh gr6011-squashfs.config
# Optional RAM-boot diagnostic image (enables devmem):
# ./scripts/build-local.sh gr6011-initramfs.config
```
Artifacts appear in `build-openwrt/openwrt/bin/targets/realtek/rtl960x/` alongside `sha256sums`. Subsequent builds reuse `build-openwrt/openwrt/{dl,staging_dir,build_dir,.ccache}` and typically finish in a few minutes.

### Option 2 — GitHub Actions (`workflow_dispatch`)
Automatic builds on push are disabled to avoid wasted runner minutes. Trigger **Build OpenWrt (DG-GR6011)** manually from the **Actions** tab and pick `config_file=gr6011-squashfs.config` (or `gr6011-initramfs.config`). The workflow uses `ccache`, `dl/`, and toolchain caches.

---

## Backup, Installation & First Boot

> **Safety first:** Back up the entire `16 MiB` SPI NOR flash (`mtd0..mtd7` / full dump) **before** erasing anything. Never modify `boot`, `env`, `env2`, `config`, or `opt3`. Never deassert optical TX without fiber or an attenuator attached.

1. **Back up stock flash** over UART/telnet or a SOIC-8 clip (`tools/gr6011_stock_collect.py` dumps MTDs read-only; prompt or set `ONT_PASSWORD`). Verify sizes and SHA-256 checksums locally.
2. **RAM-boot first (zero flash risk):** Interrupt U-Boot (`9603CVD# `) over UART (`115200 8N1`), set `serverip`/`ipaddr` in RAM only (do **not** run `saveenv`), serve `openwrt-*-initramfs-kernel.bin` over TFTP at `192.168.3.2`:
   ```text
   tftp 0x81000000 openwrt-realtek-rtl960x-digisol_dg-gr6011-initramfs-kernel.bin
   bootm 0x81000000
   ```
3. **Flash persistent squashfs** only after RAM-boot checks pass (`eth0`, `i2cdetect`, `hwmon0`):
   ```text
   tftp 0x81000000 openwrt-realtek-rtl960x-digisol_dg-gr6011-squashfs-sysupgrade.bin
   sf probe 0
   sf erase 0x100000 <filesize_rounded_up_to_4KiB>
   sf write 0x81000000 0x100000 ${filesize}
   ```
   Wait on first boot for JFFS2 `/overlay` formatting (`~30–40 s` before full steady state), then verify `free`, `df -h`, `gr6011-pon-check`, and reboot persistence.

---

## Configuration (Generic UCI)

Default LAN IP is **`192.168.3.1/24`** (with DHCP enabled via `dnsmasq`) so it avoids colliding with common `192.168.1.1` routers. Optical TX (`gr6011.pon.laser`) defaults to **`0` (OFF)** until explicitly enabled.

```sh
# 1. Inspect / configure PON mode and optional MAC cloning (no MAC_KEY needed)
uci set gr6011.pon.mode='epon'                   # 'epon' or 'gpon'
uci set gr6011.pon.epon_mac='<CLONED_EPON_MAC>'  # optional; defaults to factory lan_mac
uci set gr6011.pon.wan_mac='<CLONED_WAN_MAC>'    # optional; distinct from lan1
uci set gr6011.pon.laser='1'                     # ONLY with fiber or attenuator attached!
uci commit gr6011
/etc/init.d/gr6011-tune start && /etc/init.d/oamd restart

# 2. Check optical DDM, LLID, CTC OAM, and isolated pon0 status
gr6011-pon-check
```

For VLAN PPPoE (direct `pon0.202` or transparent VLAN bridge to a downstream router, plus optional RFC 4638 baby-jumbo MTU `1508`), see [`docs/BSNL-EPON-PPPOE.md`](docs/BSNL-EPON-PPPOE.md) and the full L2 bridge guide in [`docs/BRIDGE-MODE.md`](docs/BRIDGE-MODE.md). Replace VLAN ID and ISP credentials with your own provider's values.

---

## Recovery & Rollback

- **Return to stock firmware:** Write your backed-up stock `mtd4.bin` (`0x100000`, `2.5 MiB`), `mtd5.bin` (`0x380000`, `6 MiB`), and `mtd6.bin` (`0x980000`, `6 MiB`) back into OpenWrt's `firmware` partition (`0x100000..0xf80000`), verify SHA-256 readback, then reboot.
- **Bad flash recovery:** Use U-Boot `9603CVD# ` over UART (`115200 8N1`) + TFTP to RAM-boot `initramfs` or re-flash `squashfs` as shown above.
- **Hard-brick fallback:** `IC1` is an accessible SOIC-8 `FM25Q128A` beside UART header `XS3`. Flash your full `16 MiB` backup image with a clip programmer and verify readback.

---

## Troubleshooting & Known Limitations

- **PPPoE authenticates or fails on `pon0.<VLAN>`:** Some ISPs bind PPPoE sessions to the original ONU's WAN MAC rather than the EPON LLID0 MAC. Set `gr6011.pon.wan_mac` separately from `gr6011.pon.epon_mac` and restart `gr6011-tune`.
- **Laser stays OFF / `tx_bias = 0`:** Intentional safety default. Confirm `gr6011.pon.laser='1'` is set and `gpio0-2` is driven LOW (requires `realtek,rtl9603d-pinctrl` with `IO_GPIO_EN=0x3c`, included from `v24` onward).
- **`devmem: not found` on squashfs:** `CONFIG_KERNEL_DEVMEM` and `CONFIG_BUSYBOX_CONFIG_DEVMEM` are intentionally omitted from `gr6011-squashfs.config`. Use debugfs (`/sys/kernel/debug/rtl9603d-pon/`, `/sys/kernel/debug/rtl9603d-pcm/`) or RAM-boot `gr6011-initramfs.config`.
- **Phase 3 FXS status:** `fw_dxs-2.1.3.bin` and `IBB12_R600.BIN` are proprietary and **must never be committed**. Users extract them locally from their own stock `mtd5`/`mtd6` backup to `/lib/firmware/dxs/`. Active PCM DMA and `0x18009000` DXS SPI integration (`v29`) are still in bench bring-up; `v28` performs zero active writes at probe.
- **Firewall note:** Minimal `gr6011-squashfs.config` omits `firewall4`/`nftables-json`. If terminating PPPoE directly on the DG-GR6011 instead of bridging VLAN traffic to a downstream router, install `firewall4` before exposing a public IP.
- **GPON limitation:** Full `O1 -> O5` OMCI activation is not yet implemented; EPON is the production-verified mode.

---

## Documentation Index

- [`docs/RELEASES.md`](docs/RELEASES.md) — Two release editions (`full-fxs` / `pon-only`) & weekly Monday auto-builds
- [`docs/CHANGELOG-AND-NEXT-STEPS.md`](docs/CHANGELOG-AND-NEXT-STEPS.md) — `v1`→`v28` changelog, recovery & roadmap
- [`docs/BUILD-SERVER.md`](docs/BUILD-SERVER.md) — Reproducible local / external server build guide
- [`docs/BSNL-EPON-PPPOE.md`](docs/BSNL-EPON-PPPOE.md) — Standalone `pon0` VLAN PPPoE & transparent bridge guide
- [`docs/BRIDGE-MODE.md`](docs/BRIDGE-MODE.md) — Transparent L2 bridge mode guide (upstream router handoff, MACs, MTU, FXS coexistence)
- [`docs/BSNL-FXS-BARESIP.md`](docs/BSNL-FXS-BARESIP.md) — Low-RAM `baresip` SIP template for `64 MiB` DDR2
- [`docs/OPTIMIZATION-BACKLOG.md`](docs/OPTIMIZATION-BACKLOG.md) — Profiling plan, benchmark commands & before/after tracker
- [`docs/analysis/04-live-silicon-facts.md`](docs/analysis/04-live-silicon-facts.md) — Verified silicon facts, switch map & `v6`→`v15` benchmarks
- [`docs/analysis/05-phase2-pon-map.md`](docs/analysis/05-phase2-pon-map.md) — GPON/PBO/SerDes & `GN25L95` register audit
- [`docs/analysis/06-phase2d-epon-and-phase3-fxs.md`](docs/analysis/06-phase2d-epon-and-phase3-fxs.md) — EPON `0x036000` map & `rtkbosa_k.bin` init sequence
- [`docs/analysis/07-v24-epon-oamd-design.md`](docs/analysis/07-v24-epon-oamd-design.md) — `oamd` + `/dev/pon0epon` + `PORT_PON=4` design
- [`docs/analysis/08-phase3-fxs-pcm-map.md`](docs/analysis/08-phase3-fxs-pcm-map.md) — `0x18008000..0xe0` PCM map & blocker proofs
- [`docs/analysis/09-phase3-dxs-bringup-plan.md`](docs/analysis/09-phase3-dxs-bringup-plan.md) — Copy-paste Stage 0 → Stage 7 FXS bring-up runbook
- [`docs/analysis/10-phase3-dxs-spi-protocol.md`](docs/analysis/10-phase3-dxs-spi-protocol.md) — Dedicated `0x18009000` VoIP SPI & `DUSLIC XS` framing
