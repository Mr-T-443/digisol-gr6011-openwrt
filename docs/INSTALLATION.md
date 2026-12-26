# Installation Guide — Stock Firmware to OpenWrt (`DIGISOL DG-GR6011`)

Step-by-step installation, flash layout, upgrade, and rollback instructions for the **DIGISOL DG-GR6011** (`RTL9603CVD`, chip ID `0x96032000`, `64 MiB` DDR2 SiP, `16 MiB` `FM25Q128A` SPI NOR, Semtech `GN25L95` BOSA).

> **Safety first:**
> - Back up the entire `16 MiB` stock SPI NOR flash (`mtd0..mtd7`) before erasing anything.
> - **Never** write to `boot`, `env`, `env2`, `config` (`mtd3`), or `opt3`, and never run `saveenv` over UART.
> - Keep the optical fiber unplugged until after OpenWrt boots and you explicitly opt in to `laser=1` inside `gr6011-setup`.
> - For UART, use a **3.3 V** TTL USB-UART adapter on header `XS3` (connect **TX, RX, and GND only** — leave VCC disconnected).

---

## 1. Flash Usage (`14.5 MiB` of `16 MiB` Used)

OpenWrt merges the stock A/B layout (`k0` `2.5 MiB` + `r0` `6 MiB` + `r1` `6 MiB`) into a single `14.5 MiB` writable `firmware` partition (`~90.6%` of the `16 MiB` chip), reclaiming the unused second stock rootfs slot as writable JFFS2 `/overlay`.

| Partition | Offset | Size | Access | Purpose |
|---|---:|---:|---|---|
| `mtd0` `boot` | `0x000000` | `160 KiB` (`0x028000`) | Read-only | Preloader Bismarck3.5 + U-Boot `2011.12.NA` |
| `mtd1` `env` | `0x028000` | `8 KiB` (`0x002000`) | Read-only | Redundant U-Boot env #1 |
| `mtd2` `env2` | `0x02a000` | `8 KiB` (`0x002000`) | Read-only | Redundant U-Boot env #2 |
| `mtd3` `config` | `0x02c000` | `848 KiB` (`0x0d4000`) | Read-only | Stock JFFS2 `/var/config` (`config_hs.xml` factory LAN MAC — plaintext XML on `V1.0.00-231212` or `tecomtec` XOR on `V1.0.00-240813`, both auto-detected by `02_network` — plus `rtkbosa_k.bin` `GN25L95` cold-boot calibration) |
| **`mtd4` `firmware`** | **`0x100000`** | **`14.5 MiB` (`0xe80000`)** | **Writable** | Single-bank OpenWrt `denx,uimage` — splits into `mtd5 kernel`, `mtd6 rootfs` (SquashFS), and `mtd7 rootfs_data` (JFFS2 `/overlay`) |
| `mtd8` `opt3` | `0xf80000` | `512 KiB` (`0x080000`) | Read-only | Stock `/custconf` SquashFS (`config_default.xml`) |

The first `1.0 MiB` stays read-only because U-Boot, the factory LAN MAC, and the `GN25L95` optical calibration table live there. The last `512 KiB` (`opt3`) stays untouched to preserve the stock boundary for clean rollback. Editions typically leave **`~7.7–9.7 MiB` free** on `/overlay` (`8.5M` total / `8.1M` free measured on `headless-rb-fxs`; **`9.7 MiB` free** measured on `hl-mc` `4.4 MiB`).

---

## 2. Which Install Method Should You Pick?

| Method | Status | Open Case / UART? | Risk & Trade-offs |
|---|---|---|---|
| **UART + U-Boot TFTP** (Section 3) | **Live-verified** | Yes (3.3 V TTL on `XS3`) | Safest: lets you RAM-boot `initramfs` first with zero flash writes and recover immediately if anything goes wrong. |
| **Zero-UART WebUI `.tar` Installer** ([Section 4A](#4a-method-b1-recommended-zero-uart-live-verified-on-unit-2-stock-webui-tar-installer)) | **Live-verified on Unit #2 stock `V1.0.00-231212` (`fwu_starter.sh` chain, `INSTALL_RC=0`, cold boot OK)** | No | Best beginner path: single `.tar` (`tools/gr6011_make_webui_tar.py`) uploaded in stock WebUI — zero UART, zero Telnet, zero case opening. Checks `mtd4/5/6`, `img0_kernel`, RAM, stream MD5s, writes `mtd5` first + padded readback MD5, then `mtd4` + 3x retry. |
| **Stock Telnet Slot-1 (`r1`) Pivot** (Section 4) | **Automated via `tools/gr6011_install.py`; slot-1 chain verified live on Unit #2 (`V1.0.00-231212`)** | No | Convenient CLI path over LAN using stock `nv`, `nc`, `md5sum`, `flash_erase`, `cp`, `sync`. Higher risk only if power is lost mid-`mtd4` write. |
| **Tiny `<= 2.5 MiB` Bootstrap Kernel** (Section 6) | **Untested concept (superseded by Section 4A)** | No | Not needed now that the `fwu_starter.sh` / slot-1 installer handles the full `<= 8.5 MiB` image safely. |

---

## 3. Method A (Recommended & Verified): UART + U-Boot TFTP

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
- **`aio-gui-nofxs` (`gui-v-nofxs`, recommended):** Lean LuCI (`luci-app-onu`, `luci-app-firewall`) + `firewall4` (`input=REJECT`) + **`siproxd`** SIP/UDP proxy (no FXS).
- **`aio-gui-fxs` (`gui-fxs`, experimental):** Same plus experimental onboard RJ11 FXS (`/dev/rtkfxs0` + `baresip` MbedTLS).
- **`headless-bridge-fxs` / `headless-bridge-bare`:** Headless L2 bridge default *(no `fw4`/GUI/`ppp`/`dnsmasq`; keeps `odhcp6c` + `odhcpd-ipv6only` — do not terminate a direct PPPoE public IP on these)*.
- **`headless-rb-voip` (`rb-v-nofxs`, recommended headless) / `headless-rb-nofxs` (`rb-nofxs`) / `headless-rb-fxs` (`rb-fxs`, experimental):** Headless route/bridge with `firewall4` (`input=REJECT`), `ppp`, and `dnsmasq` (`headless-rb-voip` ships **`siproxd`** SIP/UDP proxy; `headless-rb-fxs` ships experimental FXS + `baresip`).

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

| Release `weekly-2026-12-23` (`0dba90f`, `siproxd`) Edition | Exact Size (Hex) | `sf erase` Length (`4 KiB` Rounded Up) | Tail Written to `mtd5` (Telnet Path) |
|---|---:|---:|---:|
| `aio-gui-fxs` | `6,836,495` (`0x68510f`) | `0x686000` | `4,215,055` (`0x40510f`) |
| `aio-gui-nofxs` | `6,070,543` (`0x5ca10f`) | `0x5cb000` | `3,449,103` (`0x34a10f`) |
| `headless-bridge-fxs` | `5,501,199` (`0x53f10f`) | `0x540000` | `2,879,759` (`0x2bf10f`) |
| `headless-bridge-bare` | `4,636,943` (`0x46c10f`) | `0x46d000` | `2,015,503` (`0x1ec10f`) |
| `headless-rb-fxs` | `6,271,247` (`0x5fb10f`) | `0x5fc000` | `3,649,807` (`0x37b10f`) |
| `headless-rb-nofxs` | `5,406,991` (`0x52810f`) | `0x529000` | `2,785,551` (`0x2a810f`) |
| `headless-rb-voip` | `5,501,199` (`0x53f10f`) | `0x540000` | `2,879,759` (`0x2bf10f`) |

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
2. *(FXS editions only)* Extract proprietary `fw_dxs-2.1.3.bin` and `IBB12_R600.BIN` locally from your own stock `mtd5`/`mtd6` backup and place them in `/lib/firmware/dxs/`. See [`VOIP-SIP-FXS-GUIDE.md`](VOIP-SIP-FXS-GUIDE.md) for VoIP/SIP/FXS setup.
3. Attach the optical fiber and run **`gr6011-setup`** (prompts for WAN MAC clone, PPPoE credentials or blank for L2 bridge, VLAN ID + 802.1p priority, optional VoIP settings, and explicit `laser=1` opt-in).
- *Verify:* Run `pon-track` and confirm `Optical TX: ON`, `State: OPERATIONAL (oamd up, CTC 0x30, auth ok)`, `0` unexpected errors, and (on `aio-gui-*`) `http://192.168.3.1` displays the `PON / ONU` dashboard.

---

## 4A. Method B1 (Recommended Zero-UART, Live-Verified on Unit #2): Stock WebUI `.tar` Installer

> **Unit #2 Stock `V1.0.00-231212` Zero-UART Proof Note:**
> - **Verified end-to-end without UART or case opening:** Built with `tools/gr6011_make_webui_tar.py` (covered by 7/7 host mock tests in `tools/test_gr6011_installer.py`) and executed live on **Unit #2 running stock `V1.0.00-231212`** via stock `/etc/scripts/fwu_starter.sh 0 /var/tmp/owrt.tar`.
> - **Flash & boot verification:** Pre-flight checks passed (`mtd4/5/6`, `img0_kernel=b4100000`, `sw_valid1=1`, free RAM `>= 10240 KiB`, stream MD5s), `mtd5` (`r0`) passed full `6 MiB` `0xff`-padded `READBACK MD5 OK` before touching `mtd4`, `mtd4` (`k0`) passed `READBACK MD5 OK` with `INSTALL_RC=0`, and the unit cold-booted cleanly into OpenWrt `Linux 6.18.68` with writable JFFS2 `/overlay` on `mtd7` while `mtd0` (`boot`), `mtd1`/`mtd2` (`env`/`env2`), `mtd3` (`config`), and `mtd8` (`opt3`) stayed completely untouched.
> - **Plaintext `config_hs.xml` support (`36e4643`):** Stock `V1.0.00-231212` (Unit #2) stores `mtd3/config_hs.xml` as **plaintext XML** (`Config_Information_File_HS`), whereas newer `V1.0.00-240813` XOR-encodes it with `tecomtec`. `02_network` (`openwrt-port/phase1.patch`) detects plaintext XML first and falls back to `tecomtec` XOR decoding automatically, so the factory `ELAN_MAC_ADDR` is preserved across both stock firmware generations.

### Quick Build & Upload Steps

1. Back up the stock `16 MiB` flash first (Section 3 Step 2) and unplug the optical fiber.
2. Build the installer `.tar` from your verified OpenWrt `squashfs-sysupgrade.bin` (`<= 8.5 MiB`):
   ```sh
   # Optional read-only probe archive (zero flash writes, zero nv writes, zero reboot):
   python3 tools/gr6011_make_webui_tar.py --probe-only -o gr6011-probe.tar

   # Real zero-UART installer archive:
   python3 tools/gr6011_make_webui_tar.py <openwrt-squashfs-sysupgrade.bin> -o gr6011-openwrt.tar
   ```
3. Upload `gr6011-openwrt.tar` via the stock WebUI firmware upgrade page:
   - **Pass 1 (if booted on slot 0 / `r0`, `root=31:5`):** `fwu.sh` refuses to overwrite mounted `r0`, sets `sw_commit=1`, `sw_active=1`, `sw_tryactive=2`, and reboots into stock slot 1 (`r1`). Wait `~45 s` and upload the **same `.tar`** again.
   - **Pass 2 (on slot 1 / `r1`, `root=31:6`):** `fwu.sh` validates hardware/env/RAM/MD5, flashes `mtd5` first (3x readback retry), flashes `mtd4` (3x readback retry), resets `sw_commit=0`, `sw_active=0`, `sw_tryactive=2`, and reboots into OpenWrt. Wait `~45–60 s` for first-boot JFFS2 `/overlay` formatting, SSH to `root@192.168.3.1`, and finish with Section 3 Step 7 (or [`MEDIA-CONVERTER-GUIDE.md`](MEDIA-CONVERTER-GUIDE.md) for `hl-mc`).

---

## 4. Method B2 (No UART — Slot-1 Chain Live-Verified on Unit #2): Stock Telnet Slot-1 (`r1`) Pivot

> **Status & warning:** The underlying slot-1 (`r1`) `mtd5`-first / `mtd4`-second flash chain was verified live on Unit #2 (`V1.0.00-231212`) via Section 4A (`fwu_starter.sh`), and every command/partition offset was verified against stock `V1.0.00-240813`. `tools/gr6011_install.py install-telnet` automates this Telnet sequence over LAN (see [`MEDIA-CONVERTER-GUIDE.md`](MEDIA-CONVERTER-GUIDE.md) Section 2). Because Step 4.6 overwrites the single shared stock kernel (`mtd4` `k0`), losing power mid-write requires UART or a SOIC-8 clip on `IC1` to recover — keep a reliable UPS/power cable plugged in and unplug the optical fiber before starting.

### Why It Works
- Stock U-Boot runs `bootm ${img0_kernel}` with `img0_kernel=b4100000` (XIP SPI NOR). It reads the OpenWrt kernel's own `uImage` length header instead of capping at `2,560 KiB`, so OpenWrt's `2.70–2.74 MiB` kernel boots cleanly past `0x380000`.
- When stock boots from **slot 1 (`r1`)**, `mtdparts1` mounts `mtd6` (`r1`) read-only and leaves **both `mtd4` (`k0`, `2,560 KiB`) and `mtd5` (`r0`, `6 MiB`) writable** — **`8.5 MiB` contiguous** from `0x100000..0x980000`, which fits every Phase 6 edition (`4.42–6.02 MiB`).
- Stock `V1.0.00-240813` includes `nv`, `nc` (BusyBox), `md5sum`, `flash_erase` (with `mtd_unlock`), `cp`, `sync`, and `reboot` — **it does NOT include `dd`, `sha256sum`, `head`, `tail`, `cmp`, `wget`, or BusyBox `tftp -g`**, so all splitting and `SHA-256` checks happen on your PC.
- Writing **`mtd5` (`r0`) first** while booted from `r1` keeps stock slot 1 intact until the very last step.

### Step 4.1 — Enable Telnet, Back Up `16 MiB`, and Verify Hardware & Env
Enable Telnet in the stock Web UI (**Security → Login Privilege → Telnet on LAN**), unplug the optical fiber, and dump `mtd0..mtd7` first (same `gr6011_stock_collect.py dump` command as Section 3 Step 2). Then log into Telnet, run `enterlinuxshell`, and verify:

```sh
cat /proc/cmdline
cat /proc/mtd
cat /proc/mounts
nv getenv img0_kernel
nv getenv bootcmd
nv getenv boot_by_commit
nv getenv sw_active
nv getenv sw_commit
nv getenv sw_tryactive
nv getenv sw_valid1
nv getenv mtdparts1
free
ls -l /dev/mtd4 /dev/mtd5 /bin/flash_erase /bin/nc /bin/md5sum /bin/nv
```

- *Verify before continuing (STOP and use UART if ANY check differs!):*
  - `img0_kernel=b4100000`, `sw_valid1=1`, `sw_tryactive=2` (do **not** set `sw_tryactive=0/1` — `boot_by_tryactive` enables `en_wdt`!).
  - `mtdparts1` shows `2560K(k0),6M(r0),6M(r1)ro,512K(opt3)` with `root=31:6` (never touch alias partitions `mtd8`/`mtd9`).
  - `cat /proc/mtd` matches `mtd4: 00280000 ... "k0"` and `mtd5: 00600000 ... "r0"` (erasesize `00001000`).
  - All four tools (`flash_erase`, `nc`, `md5sum`, `nv`) and `/dev/mtd4`, `/dev/mtd5` exist.
  - `MemAvailable` is comfortably above `12 MiB` (stock baseline measured `~30 MiB` available; `/var/tmp` is in `ramfs`).

### Step 4.2 — Pivot Stock Boot to Slot 1 (`r1`)
If `cat /proc/cmdline` already shows `root=31:6`, **skip to Step 4.3**. Otherwise switch cleanly via `sw_commit` (matches stock `vsproduct.sh`, leaves `sw_tryactive=2`):

```sh
nv setenv sw_commit 1
nv setenv sw_active 1
nv setenv sw_tryactive 2
sync
reboot
```

Wait for stock firmware to reboot, reconnect via Telnet, run `enterlinuxshell`, and re-check tools (in case slot 1 runs a slightly newer stock build like `V1.1.00-250121`):
```sh
cat /proc/cmdline
cat /proc/mtd
ls -l /dev/mtd4 /dev/mtd5 /bin/flash_erase /bin/nc /bin/md5sum /bin/nv
```
- *Verify:* `/proc/cmdline` contains `root=31:6` and `6M(r0),6M(r1)ro` (meaning `r0` is now **writable** and `r1` is the active read-only rootfs).

### Step 4.3 — Split the Verified `.bin` and Compute Expected MD5s on Your PC
First verify `sha256sum -c sha256sums` on the downloaded edition `.bin` (`<= 8,912,896` bytes / `8.5 MiB`), then split at exact `mtd4` boundary (`2,621,440` B = `0x280000`):

```sh
python3 - <<'PY'
import hashlib, pathlib, sys
src = pathlib.Path(sys.argv[1])  # e.g. openwrt-...-headless-rb-fxs-squashfs-sysupgrade.bin
data = src.read_bytes()
k0_sz, r0_sz = 0x280000, 0x600000  # 2,621,440 B and 6,291,456 B
assert k0_sz < len(data) <= k0_sz + r0_sz, f"unexpected size {len(data)}"
k0, r0 = data[:k0_sz], data[k0_sz:]
r0_pad = r0 + b"\xff" * (r0_sz - len(r0))
pathlib.Path("part_k0.bin").write_bytes(k0)
pathlib.Path("part_r0.bin").write_bytes(r0)
print("part_k0.bin size=", len(k0), "md5=", hashlib.md5(k0).hexdigest())
print("part_r0.bin size=", len(r0), "md5=", hashlib.md5(r0).hexdigest())
print("mtd5_full_6M_0xff_padded md5=", hashlib.md5(r0_pad).hexdigest())
PY
```
- *Verify:* `part_k0.bin` is exactly `2,621,440` bytes and `part_r0.bin` matches the tail column in Section 3 Step 6. Keep all three MD5 values open.

### Step 4.4 — Check Free RAM, Transfer & Flash `mtd5` (`r0`) FIRST
On your PC (connected to `lan1`, e.g. `192.168.3.2` — temporarily disable host firewall on port `9000` if needed):
```sh
nc -l -p 9000 -q 1 < part_r0.bin    # GNU/openbsd nc: use `nc -l 9000 < part_r0.bin` if -q unsupported
```
On the GR6011 Telnet shell (`<PC_IP>` is your PC's LAN IP):
```sh
nc <PC_IP> 9000 > /tmp/part_r0.bin
ls -l /tmp/part_r0.bin
md5sum /tmp/part_r0.bin
```
- *Verify:* Size and `md5sum` match `part_r0.bin` from Step 4.3 **exactly** (if not, re-transfer; nothing has been erased yet).

Only after `part_r0.bin` matches, erase and write **`/dev/mtd5` (`r0`)** (same `flash_erase` + `cp` sequence used by stock `/etc/scripts/fwu.sh`):
```sh
flash_erase /dev/mtd5 0 0
cp /tmp/part_r0.bin /dev/mtd5
sync
md5sum /dev/mtd5
rm -f /tmp/part_r0.bin
```
- *Verify:* `md5sum /dev/mtd5` matches `mtd5_full_6M_0xff_padded md5=` from Step 4.3 **exactly**. *(If it mismatches, do NOT continue to Step 4.5 — retry writing `/dev/mtd5` while stock slot 1 is still intact.)*

### Step 4.5 — Transfer & Verify `part_k0.bin` in `/tmp` (Before Touching `mtd4`)
On your PC:
```sh
nc -l -p 9001 -q 1 < part_k0.bin
```
On the GR6011 Telnet shell:
```sh
nc <PC_IP> 9001 > /tmp/part_k0.bin
ls -l /tmp/part_k0.bin
md5sum /tmp/part_k0.bin
```
- *Verify:* Size is **exactly `2621440`** and `md5sum` matches `part_k0.bin` from Step 4.3 **exactly**.

### Step 4.6 — Flash `/dev/mtd4` (`k0`), Verify Readback, and Reboot into OpenWrt
> **Point of no return without UART:** Once `flash_erase /dev/mtd4 0 0` starts, do **not** unplug power until `md5sum /dev/mtd4` matches. If `md5sum /dev/mtd4` fails, **do NOT reboot** — the old stock kernel is still running in RAM, so re-run `flash_erase /dev/mtd4 0 0 && cp /tmp/part_k0.bin /dev/mtd4 && sync` until it matches.

```sh
flash_erase /dev/mtd4 0 0
cp /tmp/part_k0.bin /dev/mtd4
sync
md5sum /dev/mtd4
```
- *Verify:* `md5sum /dev/mtd4` matches `part_k0.bin` MD5 **exactly**. Only then run:
```sh
reboot
```

Wait **`~45–60 s`** on first boot for OpenWrt to format JFFS2 `/overlay` on `mtd7`, then connect via SSH at `root@192.168.3.1` (default LAN IP is `192.168.3.1/24`), verify `df -h /overlay` shows `/dev/mtdblock7`, run `reboot` once, and finish with **Section 3 Step 7** (`passwd`, optional `/lib/firmware/dxs/`, and `gr6011-setup`).

*(Optional note: If `flash_erase` complains about an error or write-protect, stop immediately — do not reboot — and switch to UART or SOIC-8 recovery.)*

---

## 5. Future Upgrades & Rollback to Stock

- **Upgrading OpenWrt (no UART needed):** Copy the verified `.bin` to `/tmp/fw.bin`, check `sha256sum /tmp/fw.bin`, test with `sysupgrade -T /tmp/fw.bin`, then run `sysupgrade -n /tmp/fw.bin`. Wait `~45–60 s` for first-boot JFFS2 formatting, then reboot once. *(Note: `sysupgrade -n` wipes `/lib/firmware/dxs/` and `/overlay`; re-stage local DXS files if using FXS.)*
- **Returning to stock firmware:** Write your backed-up `mtd4.bin` (`0x100000`, `2.5 MiB`), `mtd5.bin` (`0x380000`, `6 MiB`), and `mtd6.bin` (`0x980000`, `6 MiB`) back into OpenWrt's `firmware` region (`0x100000..0xf80000`), verify SHA-256 readback, and reboot.
- **Recovery:** Re-flash via U-Boot `9603CVD# ` over UART, or clip-program your full `16 MiB` backup directly to `IC1` (`FM25Q128A`).

---

## 6. Other No-UART Notes & Superseded Concepts

- **Stock Web UI `.tar` installer (promoted to [Section 4A](#4a-method-b1-recommended-zero-uart-live-verified-on-unit-2-stock-webui-tar-installer)):** Live-verified on Unit #2 stock `V1.0.00-231212` via `fwu_starter.sh 0 /var/tmp/owrt.tar` (`INSTALL_RC=0`, `READBACK MD5 OK` on `mtd5` and `mtd4`, clean cold boot into OpenWrt `6.18.68` with `mtd7` JFFS2 `/overlay`, `mtd0`/`mtd3`/`opt3` untouched, and plaintext `config_hs.xml` factory MAC preserved by `02_network` since `36e4643`).
- **Tiny `<= 2,560 KiB` bootstrap kernel (untested / superseded):** Optional alternative concept no longer needed now that the Section 4A `fwu.sh` slot-1 installer flashes full `<= 8.5 MiB` images safely.
