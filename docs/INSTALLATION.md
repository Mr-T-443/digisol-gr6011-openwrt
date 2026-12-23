# Installation Guide — Stock Firmware to OpenWrt (`DIGISOL DG-GR6011`)

Step-by-step installation, flash layout, upgrade, and rollback instructions for the **DIGISOL DG-GR6011** (`RTL9603CVD`, chip ID `0x96032000`, `64 MiB` DDR2 SiP, `16 MiB` `FM25Q128A` SPI NOR, Semtech `GN25L95` BOSA).

> **Safety first:**
> - Back up the entire `16 MiB` stock SPI NOR flash (`mtd0..mtd7`) before erasing anything.
> - **Never** write to `boot`, `env`, `env2`, `config` (`mtd3`), or `opt3`, and do **not** run `saveenv`.
> - Use a **3.3 V** TTL USB-UART adapter on header `XS3` (connect **TX, RX, and GND only** — leave VCC disconnected).
> - Keep the optical fiber unplugged until after OpenWrt boots and you explicitly opt in to `laser=1` inside `gr6011-setup`.

---

## 1. Flash Usage (`14.5 MiB` of `16 MiB` Used)

OpenWrt merges the stock A/B layout (`k0` `2.5 MiB` + `r0` `6 MiB` + `r1` `6 MiB`) into a single `14.5 MiB` writable `firmware` partition (`~90.6%` of the `16 MiB` chip), reclaiming the unused second stock rootfs slot as writable JFFS2 `/overlay`.

| Partition | Offset | Size | Access | Purpose |
|---|---:|---:|---|---|
| `mtd0` `boot` | `0x000000` | `160 KiB` (`0x028000`) | Read-only | Preloader Bismarck3.5 + U-Boot `2011.12.NA` |
| `mtd1` `env` | `0x028000` | `8 KiB` (`0x002000`) | Read-only | Redundant U-Boot env #1 |
| `mtd2` `env2` | `0x02a000` | `8 KiB` (`0x002000`) | Read-only | Redundant U-Boot env #2 |
| `mtd3` `config` | `0x02c000` | `848 KiB` (`0x0d4000`) | Read-only | Stock JFFS2 `/var/config` (`config_hs.xml` factory LAN MAC + `rtkbosa_k.bin` `GN25L95` cold-boot calibration) |
| **`mtd4` `firmware`** | **`0x100000`** | **`14.5 MiB` (`0xe80000`)** | **Writable** | Single-bank OpenWrt `denx,uimage` — splits into `mtd5 kernel`, `mtd6 rootfs` (SquashFS), and `mtd7 rootfs_data` (JFFS2 `/overlay`) |
| `mtd8` `opt3` | `0xf80000` | `512 KiB` (`0x080000`) | Read-only | Stock `/custconf` SquashFS (`config_default.xml`) |

The first `1.0 MiB` stays read-only because U-Boot, the factory LAN MAC, and the `GN25L95` optical calibration table live there. The last `512 KiB` (`opt3`) stays untouched to keep the stock boundary intact for clean rollback. Editions typically have **`~7.7–9.3 MiB` free** on `/overlay` (`8.5M` total / `8.1M` free measured on `headless-rb-fxs`).

---

## 2. Recommended Method: UART + U-Boot TFTP (First-Time Install)

Once OpenWrt is flashed, all future upgrades use `sysupgrade -n` over SSH with no UART required.

### Step 1 — Confirm Hardware Revision
This port only targets `RTL9603CVD` (`0x96032000`) DG-GR6011 units. Sibling `RTL9607C` boards use different register offsets and pinmux layouts and will not boot these images.
- *Verify:* Over UART (`115200 8N1`), U-Boot prints `9603CVD# `, `DRAM size=0x4000000`, and `FMSH/A14018`. Under stock Linux, confirm `chip Id 0x00009603, 0x96032000`, `BOSA_PART_NUMBER=GN25L95`, and the `mtd0..mtd7` layout in [`analysis/04-live-silicon-facts.md`](analysis/04-live-silicon-facts.md).

### Step 2 — Back Up the Entire `16 MiB` Stock Flash
Enable Telnet in the stock Web UI (**Security → Login Privilege → Telnet on LAN**), then dump every MTD partition read-only from your PC:
```sh
python3 tools/gr6011_stock_collect.py dump 192.168.3.1 --user admin --password "$ONT_PASSWORD" --out dumps
```
*(Alternative: read SOIC-8 chip `IC1` beside UART header `XS3` using an external clip programmer.)* Save `mtd0..mtd7` offline — especially `mtd3` (calibration + MAC) and `mtd5`/`mtd6` (if you want to extract proprietary `fw_dxs-2.1.3.bin` and `IBB12_R600.BIN` later for onboard FXS).
- *Verify:* A full dump is exactly `16,777,216` bytes (`0x1000000`), or each `mtd*.bin` matches the sizes in [`analysis/04-live-silicon-facts.md`](analysis/04-live-silicon-facts.md). Save `sha256sum` output alongside the backup.

### Step 3 — Choose an Edition & Verify Checksums
Download your edition (`.bin` + `sha256sums`) from [GitHub Releases](https://github.com/Mr-T-443/digisol-gr6011-openwrt/releases), plus `gr6011-initramfs-kernel.bin` (built via `build-openwrt.yml` or `./scripts/build-local.sh gr6011-initramfs.config`) for the RAM-boot safety check:
- **`aio-gui-fxs` / `aio-gui-nofxs`:** Lean LuCI (`luci-app-onu`) + `baresip` (MbedTLS), with/without onboard FXS *(no `fw4` — use behind a router or in bridge mode)*.
- **`headless-bridge-fxs` / `headless-bridge-bare`:** Headless L2 bridge default *(no GUI/`ppp`/`dnsmasq`; keeps `odhcp6c` + `odhcpd-ipv6only`)*.
- **`headless-rb-fxs` / `headless-rb-nofxs` / `headless-rb-voip`:** Headless route/bridge with `firewall4` (`input=REJECT`), `ppp`, and `dnsmasq` *(use these when terminating PPPoE directly on the GR6011)*.

```sh
sha256sum -c sha256sums
```
- *Verify:* Every `.bin` file reports `OK`.

### Step 4 — Prepare UART and TFTP
Connect your PC Ethernet port to `lan1` with static IP **`192.168.3.2/24`**, place both `.bin` files in your TFTP server directory, unplug the optical fiber, and open a `115200 8N1` serial console (no hardware flow control) on `XS3`. *(See [`analysis/02-serial-login.md`](analysis/02-serial-login.md) for stock serial notes.)*
- *Verify:* Power-cycling the board shows U-Boot output and drops to `9603CVD# ` when you interrupt the short boot delay.

### Step 5 — RAM-Boot `initramfs` First (Zero Flash Writes)
Set temporary RAM-only variables at `9603CVD# ` (do **not** run `saveenv`) and boot `initramfs`:
```text
setenv ipaddr 192.168.3.1
setenv serverip 192.168.3.2
tftp 0x81000000 openwrt-realtek-rtl960x-digisol_dg-gr6011-initramfs-kernel.bin
bootm 0x81000000
```
- *Verify:* OpenWrt boots to a root shell, responds to `ping 192.168.3.1`, `i2cdetect -y -r 0` shows `50: UU` (no phantoms), and `/sys/class/hwmon/hwmon0/` (`gn25l95`) reports valid temperature and voltage.

### Step 6 — Flash SquashFS into `firmware` (`0x100000`)
Reboot back into `9603CVD# `, set `ipaddr`/`serverip` in RAM again, load your chosen `.bin`, and round `${filesize}` **up** to the next `4 KiB` (`0x1000`) boundary before erasing (never exceed `0xe80000`):

| Phase 6 (`7de4179`) Edition | Exact Size (Hex) | `sf erase` Length (`4 KiB` Rounded Up) |
|---|---:|---:|
| `aio-gui-fxs` | `6,312,207` (`0x60510f`) | `0x606000` |
| `aio-gui-nofxs` | `6,304,015` (`0x60310f`) | `0x604000` |
| `headless-bridge-fxs` | `5,497,103` (`0x53e10f`) | `0x53f000` |
| `headless-bridge-bare` | `4,632,847` (`0x46b10f`) | `0x46c000` |
| `headless-rb-fxs` | `6,267,151` (`0x5fa10f`) | `0x5fb000` |
| `headless-rb-nofxs` | `5,402,895` (`0x52710f`) | `0x528000` |
| `headless-rb-voip` | `6,258,959` (`0x5f810f`) | `0x5f9000` |

*(For newer weekly builds, compute `python3 -c 'import sys; s=int(sys.argv[1]); print(hex((s+0xfff)&~0xfff))' <bytes>`.)*

```text
setenv ipaddr 192.168.3.1
setenv serverip 192.168.3.2
tftp 0x81000000 openwrt-realtek-rtl960x-digisol_dg-gr6011-<edition>-squashfs-sysupgrade.bin
sf probe 0
sf erase 0x100000 <erase_len_hex>
sf write 0x81000000 0x100000 ${filesize}
reset
```
Wait **`~45–60 s`** on first boot while JFFS2 formats `/overlay` on `mtd7`, then run `reboot` once.
- *Verify:* The unit cold-boots without TFTP, SSH works at `root@192.168.3.1`, and `df -h /overlay` shows **`/dev/mtdblock7`** mounted (not `tmpfs`).

### Step 7 — First-Boot Security & EPON Setup
1. Run `passwd` to set a root password.
2. *(FXS editions only)* Extract proprietary `fw_dxs-2.1.3.bin` and `IBB12_R600.BIN` locally from your own stock `mtd5`/`mtd6` backup and place them in `/lib/firmware/dxs/`.
3. Attach the optical fiber and run **`gr6011-setup`** (prompts for WAN MAC clone, PPPoE credentials or blank for L2 bridge, VLAN ID + 802.1p priority, optional VoIP settings, and explicit `laser=1` opt-in).
- *Verify:* Run `pon-track` and confirm `Optical TX: ON`, `State: OPERATIONAL (oamd up, CTC 0x30, auth ok)`, `0` unexpected errors, and (on `aio-gui-*`) `http://192.168.3.1` displays the `PON / ONU` dashboard.

---

## 3. Future Upgrades & Rollback to Stock

- **Upgrading OpenWrt (no UART needed):** Copy the verified `.bin` to `/tmp/fw.bin`, check `sha256sum /tmp/fw.bin`, test with `sysupgrade -T /tmp/fw.bin`, then run `sysupgrade -n /tmp/fw.bin`. Wait `~45–60 s` for first-boot JFFS2 formatting, then reboot once. *(Note: `sysupgrade -n` wipes `/lib/firmware/dxs/` and `/overlay`; re-stage local DXS files if using FXS.)*
- **Returning to stock firmware:** Write your backed-up `mtd4.bin` (`0x100000`, `2.5 MiB`), `mtd5.bin` (`0x380000`, `6 MiB`), and `mtd6.bin` (`0x980000`, `6 MiB`) back into OpenWrt's `firmware` region (`0x100000..0xf80000`), verify SHA-256 readback, and reboot.
- **Recovery:** Re-flash via U-Boot `9603CVD# ` over UART, or clip-program your full `16 MiB` backup directly to `IC1` (`FM25Q128A`).

---

## 4. Can You Install via Stock Telnet or Web UI Without UART? (Status: Untested)

UART + U-Boot TFTP is the **only verified** first-time install method right now, because a flash error without UART requires a SOIC-8 clip programmer on `IC1` to recover. However, inspecting stock `V1.0.00-240813` shows both stock **Telnet** and **Web UI** paths are technically feasible as a future (untested) installer:

- **Why a raw `.bin` cannot be uploaded directly:** Stock `mtdparts` splits `0x100000..0xf80000` into `mtd4` (`k0`, `2,560 KiB` / `0x280000`), `mtd5` (`r0`, `6 MiB`), and `mtd6` (`r1`, `6 MiB`), with the active rootfs mounted read-only (`ro`). Current Phase 6 OpenWrt kernel `uImage` payloads alone are **`2,702,008–2,737,228 B`** (`~80–116 KiB` larger than `k0`), so they spill past `mtd4` into `mtd5` (`r0`).
- **Telnet (`enterlinuxshell`) — feasible in two ways (untested):**
  1. **Slot-1 (`r1`) pivot:** When booted from stock slot 1 (`mtdparts1`: `mtd6` `r1` is `ro`, `mtd4` `k0` + `mtd5` `r0` are both writable = **`8.5 MiB` contiguous** from `0x100000..0x980000`), every Phase 6 `.bin` (`4.42–6.02 MiB`) fits. `flash_erase` + writing the first `2.5 MiB` to `mtd4` and the remainder to `mtd5` overwrites the single shared kernel (`k0`) — risky without UART, because `env`/`env2` must point to `r1` (`sw_commit=1`) and any mid-write power loss stops boot.
  2. **Tiny `<= 2,560 KiB` bootstrap kernel:** Trimming `~100–150 KiB` from a dedicated OpenWrt flasher kernel lets it fit entirely inside `mtd4` (`k0`, `2,560 KiB`) without touching `mtd5`/`mtd6` or `env`/`env2`, then boots into RAM so you can flash any full edition safely over LAN.
- **Stock Web UI (`.tar` wrapper) — likely feasible, untested:** Stock `/etc/scripts/fwu_starter.sh` extracts `fwu.sh`, `md5.txt`, and `fwu_ver` from an uploaded `.tar`, checks `md5sum fwu.sh` against the archive's own `md5.txt` plus basic version/lock strings (`HW_PRIVATE_HWVER=HG-R14010G`), and executes `sh fwu.sh`. No RSA/public-key verification appears in `fwu_starter.sh` (the `Invalid signature!` string in `/bin/boa` sits alongside TR-069 certificate strings, not `UPGRADE_FLASH_START`), though exact `formUpload` handling in `boa` has not been disassembled or tested live.

**Bottom line:** Until a dedicated `<= 2.5 MiB` bootstrap image and rollback test are built, stick with **UART + U-Boot TFTP** for first-time installs, and keep a full `16 MiB` backup handy before attempting any Telnet/Web UI experiment.
