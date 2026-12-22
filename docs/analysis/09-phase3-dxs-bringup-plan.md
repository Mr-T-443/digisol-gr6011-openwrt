# Phase 3 FXS / `DUSLIC XS` Bring-Up Runbook (Stage 0 → Stage 7)

Copy-paste-ready bench runbook for enabling the **DIGISOL DG-GR6011** FXS RJ11 port (MaxLinear `DUSLIC XS` / `PEF32001`, `IBB12`, standard PCM, GISR `17`) once **Phase 2 EPON + PPPoE** is stable.

Related docs & files on `feat/phase3-fxs-pcm`:
- Hardware map & blocker proofs: [`08-phase3-fxs-pcm-map.md`](08-phase3-fxs-pcm-map.md)
- Read-only skeleton driver: `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_pcm.c`
- Standalone Kconfig/Makefile hook (`default n`, leaves `phase1.patch` untouched): `openwrt-port/phase3-fxs.patch`

---

> **Live status (`v28` / `a83a81c`):** Phase 1 & Phase 2 EPON are complete (`2.5 h` soak, `0` deregs, `0` FEC, `ERR: 0`). Stage 0 and Stage 2 passed live on `v28`; `v29` (PCM IRQ fix + `0x18009000` DXS HW SPI probe) is in progress. Keep `reset-gpios` commented out until PCB continuity confirms `gpio0-5`.

## 0. Hard Safety Limits & Non-Clobber Guards

Stop immediately and disable SLIC linefeed / unload the module if **any** limit or guard below is violated.

| Guard / Limit | Rule / Threshold | Why |
|---|---|---|
| **`IO_MODE_EN` `BIT(12)` (`i2c_mst1`)** | Only ever run `regmap_update_bits(rm, 0x23014, GENMASK(14, 13), BIT(14))` (`0x000010c0 -> 0x000050c0`). Confirm `BIT(12)=1` and re-run `i2cdetect -y -r 0` (`50: UU`, `0` phantoms). | Clobbering `BIT(12)` drops Semtech `GN25L95` DDM / laser telemetry. |
| **`SDS_CFG` (`0x1b000200`)** | Never write `CFG_SDS_MODE=0x04` (stock `aipc_module_voip_clock(0)`). Must stay `0x0c` (EPON) or `0x08` (GPON). | Overwriting `0x1b000200` with `0x04` (`Fiber 1G`) drops the BSNL optical link. |
| **`gpio1-3` (global `35`)** | Never claim, pulse, or drive. | Wired to `green:power` LED on DG-GR6011; stock `0x8042274c` is dead EVB code. |
| **`gpio0-2` (global `2`)** | Never claim, pulse, or drive from FXS code. | Live-owned by `&pon` (`tx-disable-gpios`, HIGH = laser OFF, `v24`/`84f36cc`). |
| **`gpio1-5` (global `37`)** | Do not confuse with `gpio0-5` (global `5`). | `gpio1-5` is `btn,reset` (`KEY_RESTART`); `gpio0-5` is the candidate `DUSLIC XS` `RST#`. |
| **`IO_GPIO_EN` (`0x1b00003c`)** | Require `compatible = "realtek,rtl9603d-pinctrl"` (`v24`+) before requesting `gpio0-5`. | `RTL9603CVD` places `IO_GPIO_EN` at `0x3c`, not `RTL9607C`'s `0x38`. |
| **Ring voltage (electrical safety)** | Standard FXS ringing is typically ~`50–70 Vrms` AC over ~`-48 V` DC battery. **Never touch** exposed RJ11 tip/ring conductors, `IC3` (`SLD3`), `Q2` (`FZT955`), or inductor `470` while DC/DC or ringing is active. | Shock/short hazard; keep initial ring tests on a single intact handset (`REN <= 1`). |
| **DC/DC calibration timeout** | Abort if `IBB12` calibration does not complete within `~5 s` or raises any fault bit; force linefeed `DISABLED`. | Prevents runaway boost/flyback stress on `Q2` / `470`. |
| **Ring burst cap** | Max `3` cycles of `1 s ON / 2 s OFF` (or stock `2 s ON / 4 s OFF`, total `<= 10 s`) during bench verification. | Limits thermal load until steady-state `IBB12` current is verified. |
| **Thermal limit** | Idle baseline `IC4` is `~40 °C`. Abort and power off if `hwmon0` jumps abnormally or `IC3`/`Q2`/`470` feels hot (IR thermometer, or touch only after power-off). | Catches misconfigured `IBB12` polarity, short circuits, or wrong `DCDC` coefficients. |
| **Vendor binary rule** | Never commit `fw_dxs-2.1.3.bin` or `IBB12_R600.BIN` to git or embed them in published images. Keep strictly in local `/lib/firmware/dxs/`. | Redistribution / licensing boundary. |
| **Default-off config rule** | Keep `CONFIG_REALTEK_RTL9603D_PCM` out of default squashfs builds (`# CONFIG_REALTEK_RTL9603D_PCM is not set` in `config-6.18`, **not** `gr6011-squashfs.config`). | Zero risk to Phase 2 production images. |

---

## Pre-Stage Wiring (Only When Ready to Build a Phase 3 Bench Image)

1. Hook the read-only skeleton driver into a temporary OpenWrt build branch (leaving `phase1.patch` untouched):
   ```sh
   cp openwrt-port/phase3-fxs.patch \
      openwrt-port/target/linux/realtek/patches-6.18/834-misc-add-rtl9603d-pcm.patch
   # In target/linux/realtek/rtl960x/config-6.18:
   #   default builds:  # CONFIG_REALTEK_RTL9603D_PCM is not set
   #   Stage 0 audit:   CONFIG_REALTEK_RTL9603D_PCM=m
   ```
2. Add the disabled/read-only DTS node to a bench-only copy of `rtl9607_digisol_dg-gr6011.dts` (do **not** uncomment `reset-gpios` until Stage 0 PCB continuity passes; keep `status = "okay"` only for Stage 0 `rtl9603d_pcm.ko` read-only probe):
   ```dts
   pcm0: pcm@18008000 {
       compatible = "realtek,rtl9603d-pcm";
       reg = <0x18008000 0x100>;
       interrupt-parent = <&intc>;
       interrupts = <17>;
       realtek,switch = <&switch0>;
       /* reset-gpios = <&gpio0 5 GPIO_ACTIVE_LOW>; */
       status = "disabled"; /* switch to "okay" only on bench build */
   };
   ```
3. Note on `/dev/mem`: `gr6011-squashfs.config` omits `CONFIG_KERNEL_DEVMEM` and `CONFIG_BUSYBOX_CONFIG_DEVMEM`, so use **debugfs** in Stage 0 on squashfs. Use an `initramfs` RAM-boot (which enables both `DEVMEM` options) or U-Boot `md.l` only if you need to read `0x18000600` (`ip_en_rst`).

---

## Stage 0 — Live Read-Only Register & GPIO Audit (Zero Writes, No Handset)

### 0a. On booted OpenWrt squashfs (no `/dev/mem` required)
```sh
insmod /lib/modules/$(uname -r)/rtl9603d_pcm.ko
dmesg | grep -i rtl9603d-pcm | tail -n 10

echo "=== PCM STATUS (IO_MODE_EN + SDS_CFG) ==="
cat /sys/kernel/debug/rtl9603d-pcm/status

echo "=== PCM REGS (0x18008000..0x180080e0) ==="
cat /sys/kernel/debug/rtl9603d-pcm/regs

echo "=== PON / GPIO REGS (0x1b00003c, 0x1b000038, 0x1b023014) ==="
cat /sys/kernel/debug/rtl9603d-pon/status
cat /sys/kernel/debug/rtl9603d-pon/epon_status

echo "=== GPIO ALLOCATIONS (verify gpio0-5 unclaimed, gpio0-2=pon, gpio1-3=power) ==="
cat /sys/kernel/debug/gpio

echo "=== I2C-0 & PON BASELINE ==="
i2cdetect -y -r 0
gr6011-pon-check
```

### 0b. Reading `0x18000600` (`ip_en_rst`) and raw MMIO (optional `initramfs` RAM-boot ONLY)
> **Bus-hang caution:** Always read `0x18000600` **first**. Confirm PCM/clock gating bits are powered before reading `0x18008000..0x180080e0` via `devmem`.
```sh
# Run on initramfs RAM-boot (has CONFIG_KERNEL_DEVMEM=y + busybox devmem):
printf "0x18000600 = %s\n" "$(devmem 0x18000600 32)"
printf "0x1b00003c = %s\n" "$(devmem 0x1b00003c 32)"
printf "0x1b000200 = %s\n" "$(devmem 0x1b000200 32)"
printf "0x1b023014 = %s\n" "$(devmem 0x1b023014 32)"
for off in $(seq 0 4 224); do
    addr=$(printf "0x%08x" $((0x18008000 + off)))
    printf "%s = %s\n" "$addr" "$(devmem "$addr" 32)"
done
```
*(In U-Boot `9603CVD# `, the equivalent read-only commands are: `md.l 0xb8000600 2`, `md.l 0xbb00003c 1`, `md.l 0xbb000200 1`, `md.l 0xbb023014 1`, `md.l 0xb8008000 0x39`.)*

### 0c. Power-off PCB continuity check (`M12.210005`, multimeter diode/continuity mode)
With **12 V power disconnected**, trace `IC3` (`SLD3` / `RNTSA-09`, `PEF32001`) back to `IC4` (`RTL9601D` LQFP-128):
- [ ] `RST#` → confirm `gpio0-5` (and check pull-up resistor state)
- [ ] Control bus: confirm `CS#`, `SCLK`, `MOSI`, `MISO` (confirm true `CS#` is **not** `gpio1-3` / `gpio0-2`)
- [ ] Audio bus: confirm `DCL`, `FS`, `PCM_TX`, `PCM_RX`
- [ ] DC/DC stage: verify `Q2` (`FZT955`) + `470` inductor matches `IBB12` topology
- [ ] Front-panel `Phone` LED: identify GPIO pin (optional)

**Stage 0 pass gate:** Zero bus hangs, `i2c-0` shows `50: UU` with `0` phantoms, `sds_cfg_live` reads `0x0c` (EPON) or `0x08` (GPON), `gpio0-5` unclaimed, PCB pins logged.

---

## Stage 1 — Local Firmware Extraction to `/lib/firmware/dxs/` (Never Commit)

Run on your **local workstation** against your own backed-up stock rootfs (`mtd5.bin` `V1.0.00-240813` or `mtd6.bin` `V1.1.00-250121` — both are SquashFS 4.0 LE, XZ-compressed, containing identical filenames and sizes):

```sh
# 1. Extract ONLY image/ from your local backup (use a private directory outside git!)
UNSQUASHFS=unsquashfs   # or path to local squashfs-tools 4.6.1 built with XZ support
OUT="$HOME/private-dxs-fw"
mkdir -p "$OUT"
"$UNSQUASHFS" -f -d "$OUT" /path/to/your/mtd5.bin image/fw_dxs-2.1.3.bin image/IBB12_R600.BIN

# 2. Verify exact sizes and SHA-256 checksums before copying anywhere
ls -l "$OUT/image/"
sha256sum "$OUT/image/fw_dxs-2.1.3.bin" "$OUT/image/IBB12_R600.BIN"
# Expected (verified on V1.0.00-240813):
#   779afa0255e079319ccb264acba714816505c7bcda60c73b967b0c2259dae824  fw_dxs-2.1.3.bin  (20168 B)
#   4069017d3ae0c516fc593598d73b98ee7ce71822535223be2d4a4cb5d066b63b  IBB12_R600.BIN    (514 B)

# 3. Copy onto the router (runtime only; never commit to git)
ssh root@192.168.3.1 'mkdir -p /lib/firmware/dxs /lib/upgrade/keep.d && echo "/lib/firmware/dxs/" > /lib/upgrade/keep.d/dxs'
scp "$OUT/image/fw_dxs-2.1.3.bin" "$OUT/image/IBB12_R600.BIN" root@192.168.3.1:/lib/firmware/dxs/
ssh root@192.168.3.1 'chmod 0644 /lib/firmware/dxs/* && sha256sum /lib/firmware/dxs/*'
```
*(Note: `fw_dxs-2.1.3.bin` is optional for ROM-based `identify` mode; `IBB12_R600.BIN` is **required** before DC/DC calibration in Stage 3.)*

---

## Stage 2 — SPI Identity Check (No Firmware, No DC/DC Voltage)

*(Requires the future active PCM/SPI bridge driver + `drv_tapi_dxs-1.0.0.0` built as `=m`, no `AUTOLOAD`.)*

1. Apply **only** the verified `IO_MODE_EN` RMW (`regmap_update_bits(rm, 0x23014, GENMASK(14, 13), BIT(14))`), then immediately verify non-clobber guards:
   ```sh
   cat /sys/kernel/debug/rtl9603d-pcm/status
   # Expect: io_mode_en_live=0x000050c0 (BIT(12)=1, BIT(14)=1, BIT(13)=0)
   # Expect: sds_cfg_live=0x0000000c (epon) or 0x00000008 (gpon) — unchanged!
   i2cdetect -y -r 0        # Expect: 50: UU, 0 phantoms
   gr6011-pon-check         # Expect: optical RX/link intact
   ```
2. Release/pulse verified `gpio0-5` reset (`HIGH -> 200 ms -> LOW -> 200 ms -> HIGH`) — **not** `gpio1-3` or `gpio0-2`.
3. Load `drv_tapi_dxs` in `identify` mode (read-only chip access test; no firmware download, no DC/DC start, no line voltage):
   ```sh
   # Example mode flag matching g2425g-openwrt/airoha_voip convention:
   # insmod drv_tapi_dxs.ko && insmod rtl9603d_slic_dxs.ko mode=identify
   dmesg | grep -iE "dxs|duslic|pef32001|access test|hw " | tail -n 20
   ```
   **Stage 2 pass gate:** Access test passes, chip HW/ROM version prints cleanly (note whether `FXSPORT_FLAG=0` has any effect — expected none).

---

## Stage 3 — Firmware Download + `IBB12` DC/DC Calibration (Open RJ11, No Handset)

> **Electrical check:** Keep the RJ11 jack **unplugged** (open line) and hands clear of `IC3` / `Q2` / `470` / RJ11 pins.

1. Sequence in driver: `request_firmware("dxs/fw_dxs-2.1.3.bin")` (optional PRAM patch) → `IFX_TAPI_DEV_START` → `request_firmware("dxs/IBB12_R600.BIN")` → `IBB12` DC/DC start & calibration (enforce `5 s` timeout).
2. Confirm status & zero faults:
   ```sh
   dmesg | grep -iE "dxs|bbd|calibrat|dcdc|fault|rtkfxs" | tail -n 25
   cat /sys/class/hwmon/hwmon0/temp1_input   # sanity-check board thermal
   ```
   **Stage 3 pass gate:** BBD accepted (`514 B`, `IBB12`), calibration finishes `< 5 s`, linefeed = `STANDBY`, hook = `on-hook`, `faults = 0x0`, `IC3`/`Q2`/`470` cool after power-off check.
   **Abort action:** On timeout or any fault bit, set linefeed `DISABLED`, unload `rtl9603d_slic_dxs` / `drv_tapi_dxs`, check `gpio0-5` and `IBB12_R600.BIN` SHA-256.

---

## Stage 4 — PCM `1 kHz` Digital Loopback (No Handset Required)

1. Allocate DMA-coherent ping-pong ch0 buffers via `dma_alloc_coherent()` (`160 B` = `80` samples × `2 B` = `10 ms` @ `8 kHz` 16-bit linear, `PCMBSIZE = (160 >> 2) - 1 = 0x27`, default `PCMTSR = 0x00020406`).
2. Pin `pcm0` (GISR `17`) strictly to **`CPU0`** so `CPU1` stays dedicated to `eth0` (GISR `26`):
   ```sh
   PCM_IRQ=$(awk -F: '/pcm0|18008000/ {gsub(/ /,"",$1); print $1; exit}' /proc/interrupts)
   echo 1 > "/proc/irq/${PCM_IRQ}/smp_affinity"
   # Confirm ~100 IRQs/sec (10 ms DMA page cadence):
   grep -E "CPU|${PCM_IRQ}:" /proc/interrupts; sleep 2; grep -E "CPU|${PCM_IRQ}:" /proc/interrupts
   ```
3. Enable `DUSLIC XS` 8 kHz digital loop (`test_loop=1`), inject a `1 kHz` sine (`peak = 8192`, `16-bit` linear signed), capture RX frames, and check both byte orders (`as-is` vs `rx_byteswap=1`) across candidate slot pairs (`0/0`, `2/2`, `4/4`, `4/3`).
   ```sh
   # Measure 1 kHz tone purity using python3/micro-tool on captured raw S16 frames (ch0):
   # Expect energy_share(1000 Hz) >= 0.995, peak ~= 8192, rx_overruns=0, tx_underruns=0, dma_errors=0
   ```
   **Stage 4 pass gate:** Steady `~100 Hz` IRQ cadence on `CPU0`, `>= 0.995` energy share at `1 kHz`, exact amplitude, `0` DMA errors, byte-swap & slot pairing recorded permanently for DTS.

---

## Stage 5 — Hook-State & Flash Detect (RJ11 Handset Connected)

Plug in a single known-good analog handset (`REN <= 1`, disable `test_loop=0`):
1. Confirm idle line reports **`on-hook`**, `linefeed=STANDBY`, `faults=0x0`.
2. Lift handset → confirm **`off-hook`** event appears immediately (`< 50 ms`).
3. Replace handset → confirm **`on-hook`** event.
4. Lift, briefly tap hook switch (`~100–600 ms`) → confirm **hook-flash** event (distinct from full hangup).

**Stage 5 pass gate:** Clean, bounce-free `on-hook` / `off-hook` / `flash` transitions with zero DC/DC faults.

---

## Stage 6 — India/BSNL `400 Hz` Dial Tone & DTMF Decode (Handset Connected)

Typical India/BSNL PSTN/FTTH FXS tone profile (matches `VOIP_TBL.TONE_OF_COUNTRY=13` in stock config):
- **Dial tone:** `400 Hz` continuous
- **Ringback tone:** `400 Hz`, `0.4 s ON / 0.2 s OFF / 0.4 s ON / 2.0 s OFF`
- **Busy tone:** `400 Hz`, `0.75 s ON / 0.75 s OFF`

Test steps:
1. Lift handset → drive `400 Hz` sine (e.g., `-10` to `-13 dBm0`) via DXS tone generator (or TX DMA on `/dev/rtkfxs0`). Confirm clear, hum-free audible tone with zero clipping/buzz.
2. Press every keypad key `0–9`, `*`, `#` → confirm `drv_tapi_dxs` / userspace logs exact DTMF digit for each press (and zero double-detects or false triggers from dial tone).

**Stage 6 pass gate:** Clear `400 Hz` dial tone + `12/12` DTMF keys decoded accurately.

---

## Stage 7 — `25 Hz` Ring Generation, Ring-Trip & `baresip` SIP Call Test

### 7a. Ring & Ring-Trip Safety Test (Handset Connected)
> **Reminder:** High-voltage AC ringing (`~50–70 Vrms`, stock XML `RING_VOLTAGE_FREQ=70` — verify peak/RMS matches `IBB12_R600.BIN` limit). Keep `<= 3` short cycles (`1 s ON / 2 s OFF`, total `<= 10 s`), single handset (`REN <= 1`). Never touch exposed pins while ringing.

1. Trigger a `25 Hz` ring burst (`1 s ON / 2 s OFF`, max 3 cycles) while handset is on-hook. Confirm clear audible ring and **zero** DC/DC brownout or fault events.
2. Repeat once and lift the handset **mid-ring**: confirm **immediate ring-trip** (ring stops cleanly within ~`100–200 ms`, cutover to active voice state without pop/fault).

### 7b. `baresip` SIP Call Test & Soak (LAN First, Then BSNL)
Preferred lightweight stack on `64 MiB` DDR2: **`baresip`** (C SIP UA, ~1–2 MiB RSS) talking directly to `/dev/rtkfxs0` (`PCMU`/`PCMA` G.711 @ `8 kHz`; optional `=m` Asterisk `chan_pjsip` + `chan_rtkfxs` only if PBX dialplans are needed).

```sh
# 1. Start baresip against a LAN softphone/test peer first (no WAN dependency)
#    Account: sip:fxs@192.168.3.1 (or local LAN SIP peer on 192.168.3.x)
#    Codec:   PCMA (G.711 A-law, standard in India/BSNL) / PCMU
# 2. Verify bidirectional speech (echo check, latency, volume; adjust SLIC TX/RX gain if needed).
# 3. Verify zero regression on Phase 1/2:
gr6011-pon-check                    # EPON link & DDM steady, temp normal
cat /proc/interrupts | grep -E "eth0|pcm0"   # eth0 on CPU1, pcm0 on CPU0
# Run quick LAN iperf3 check (~645 Mbps RX / ~468 Mbps TX baseline on CPU1).
```

### Rollback / Safe Shutdown
```sh
killall baresip 2>/dev/null || true
# Set linefeed DISABLED via /dev/rtkfxs0 or module exit
rmmod rtl9603d_slic_dxs drv_tapi_dxs rtl9603d_pcm 2>/dev/null || true
i2cdetect -y -r 0     # confirm 50: UU still healthy
gr6011-pon-check      # confirm EPON still healthy
```
