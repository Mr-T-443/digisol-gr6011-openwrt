# Phase 3 Live Silicon Bench Record (`v28`–`v31`) — FXS / `DUSLIC XS`

Factual record of live-silicon results for the **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, chip ID `0x96032000`, `Linux 6.18.68`, `mips_24kc_musl` BE, `64 MiB` DDR2 SiP) on branch `feat/phase3-fxs-pcm` through `v31` (`694fb7a`), plus the offline bring-up sequence and remaining checklist to full FXS calling.

> **Privacy & Legal Boundary:** Zero vendor firmware bytes (`fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`), zero device-specific MACs, zero LLIDs, zero public IPs, zero hostnames, and zero SIP credentials are stored here. Users extract firmware locally from their own stock `mtd5`/`mtd6` backup into `/lib/firmware/dxs/`.

Related docs:
- PCM register map & blocker proofs: [`analysis/08-phase3-fxs-pcm-map.md`](analysis/08-phase3-fxs-pcm-map.md)
- Stage 0–7 bring-up runbook: [`analysis/09-phase3-dxs-bringup-plan.md`](analysis/09-phase3-dxs-bringup-plan.md)
- VoIP HW SPI (`0x18009000`) protocol: [`analysis/10-phase3-dxs-spi-protocol.md`](analysis/10-phase3-dxs-spi-protocol.md)
- `/dev/rtkfxs0` integration contract: [`analysis/11-phase3-integration-contract.md`](analysis/11-phase3-integration-contract.md)
- Low-RAM `baresip` SIP template: [`BSNL-FXS-BARESIP.md`](BSNL-FXS-BARESIP.md)

---

## 1. Verified Live Silicon Results (`v28`–`v31`)

| Build | Commit | Live Result Summary |
|---|---|---|
| **`v28`** | `a83a81c` | Read-only probe verified (`ip_en_rst_boot=0xf000ffff`). `IO_MODE_EN` (`0x1b023014`) RMW updated `0x10d0 -> 0x50d0` with `BIT(12)=1` (`i2c_mst1` / `GN25L95`) and `SDS_CFG=0x0c` preserved. |
| **`v29`** | `adb770f` | `CH0TXBSA`/`CH0RXBSA` `OWN` bits `[1:0]` unlocked `100 Hz` TX and clean `isr_after_stop=0x00000000`. Dedicated VoIP HW SPI (`0x18009000..0x1800901c`) returned first non-blank `DUSLIC XS` reads. |
| **`v30`** | `9801c8c` | Bidirectional `DUSLIC XS` SPI verified (`framed` == `per_byte`: `0x06=0x0004`, `0x18=0x0610`, `0x24=0x0012`, `0x48=0x0202`; **`echo_test wr=0x0006 -> skip1_rd=0x0006 pass=1`**). `fw_load` reached `validated-staged` (`20168 B` patch + `514 B` BBD extracted locally to `/lib/firmware/dxs/`). Phase 2 EPON showed zero regression (`state up`, `5.43 ms` ping, `0` deregs, `0` errors). |
| **`v31`** | `694fb7a` | Tested offline with **optical laser OFF**: PCM controller verified across NB linear, A-law, μ-law, wideband `16 kHz`, and stock IMR `0x3f000000` (details below). DXS mailbox safety latch verified (`5.021 s` timeout -> `POWER_DOWN` + `fault_latched=1`, `-EPERM` interlocks; soft reboot recovered `IC3` cleanly). |

### 1.1 `v31` PCM Controller Verification (`0x18008000..0x180080e0`, GISR `17`)

| Preset / Test | `tx_ok` / `rx_ok` | `tx_ua` / `rx_ua` | Measured Rate | Observed `rx` Sample / Finding |
|---|---|---|---|---|
| `1khz_nb_lin` | `108/108` / `108/108` | `0` / `0` | `tx_hz=100`, `rx_hz=100` | `rx=0000` (NB 8 kHz 16-bit linear idle without external loop) |
| `1khz_alaw` | `215/214` / `215/214` | `0` / `0` | `tx_hz=100`, `rx_hz=100` | `rx=ea80` (matches `alaw2lin(0x00) == -5504`) |
| `1khz_ulaw` | `322/321` / `322/321` | `0` / `0` | `tx_hz=100`, `rx_hz=100` | `rx=8284` (matches `ulaw2lin(0x00) == -32124`) |
| `1khz_wb` (`BIT(27)=1`) | `+214 TX` vs `+107 RX` (2 s) | — | TX `~200 Hz` | Confirms `PCMCHCNR03 BIT(27)` selects Wideband `16 kHz` (`320 B` / `10 ms`) |
| `imr_stock` (`0x3f000000`) | 1:1 clean | `0` / `0` | `100 Hz` | `isr_after_stop=0x00000000` |

### 1.2 `v31` `DUSLIC XS` Mailbox Safety Latch Verification (`0x18009000..0x1800901c`)
- `fw_dl` timed out at **`5.021 s`** (matching the `5000 ms` calibration/mailbox deadline).
- On timeout, the driver forced **`POWER_DOWN`** and latched **`fault_latched=1` (`code=3`)**, blocking subsequent `bbd_cal` and `pcm_cfg` commands with **`-EPERM`**.
- During the failed `fw_dl` attempt, SPI reads wedged to **`0xf1f1`**; a **soft reboot** cleanly recovered `IC3` back to `echo_test pass=1`, `0x18=0x0610`, and `0x24=0x0012`.

---

## 2. Offline FXS Bring-Up Sequence (Zero Fiber TX Required)

FXS bench tests do not require optical fiber TX. Keep the laser OFF and stop WAN daemons before running mailbox or calibration experiments:

```sh
# 1. Confirm optical laser is OFF and stop WAN daemons for clean offline isolation
/etc/init.d/oamd stop
ifdown wan 2>/dev/null || true
gr6011-fxs-check

# 2. Ungate VoIP/PCM block & apply guarded IO_MODE_EN RMW (preserves BIT(12) & SDS_CFG)
echo iomode > /sys/kernel/debug/rtl9603d-pcm/enable
echo pcm_on > /sys/kernel/debug/rtl9603d-pcm/enable
cat /sys/kernel/debug/rtl9603d-pcm/status

# 3. Verify PCM 100 Hz NB linear / G.711 modes & clean teardown
echo 1khz_nb_lin > /sys/kernel/debug/rtl9603d-pcm/loopback
sleep 2
cat /sys/kernel/debug/rtl9603d-pcm/status
echo off > /sys/kernel/debug/rtl9603d-pcm/loopback

# 4. Verify DUSLIC XS SPI reads and echo_test (0x06 = 0x0006)
echo 1 > /sys/kernel/debug/rtl9603d-dxs/identify
echo 1 > /sys/kernel/debug/rtl9603d-dxs/echo_test
cat /sys/kernel/debug/rtl9603d-dxs/status

# 5. Stage/validate local firmware (requires user-extracted /lib/firmware/dxs/*)
echo 1 > /sys/kernel/debug/rtl9603d-dxs/fw_load
cat /sys/kernel/debug/rtl9603d-dxs/telemetry
```

*(If a mailbox test latches `fault_latched=1` or wedges SPI to `0xf1f1`, reboot cleanly before retrying.)*

---

## 3. Hard Safety Boundaries

- **Calibration / mailbox timeout:** `5000 ms` -> forced `POWER_DOWN` + `fault_latched=1` (`-EPERM` interlocks on `bbd_cal`/`pcm_cfg`).
- **Ring burst hard cap:** Kernel enforces `<= 10000 ms` (`RTKFXS_MAX_RING_BURST_MS`); `rtkfxs_selftest --ring-test` caps at `<= 3000 ms` (`25 Hz`, `1 s ON / 2 s OFF`, single burst, stops on `OFF_HOOK`, `FAULT`, `RING_DONE`, or signal).
- **Protected GPIOs & registers:**
  - `gpio0-2` (global `2`): owned by `&pon` (`tx-disable-gpios`, HIGH = laser OFF).
  - `gpio1-3` (global `35`): `green:power` LED.
  - `gpio1-5` (global `37`): `btn,reset`.
  - `IO_MODE_EN` (`0x1b023014`): RMW `[14:13] -> BIT(14)` only; preserve `BIT(12)` (`i2c_mst1` / `GN25L95`).
  - `SDS_CFG` (`0x1b000200`): read-only in FXS code; preserve `0x0c` (EPON) / `0x08` (GPON).
- **Default-off builds:** `CONFIG_REALTEK_RTL9603D_RTKFXS` defaults to `n` (`phase1.patch`). Optional CLI `rtkfxs-selftest` is staged by `scripts/build-local.sh` and built only when `CONFIG_PACKAGE_rtkfxs-selftest=y` is added to the build config.
- **Electrical caution:** Keep hands clear of exposed RJ11 tip/ring pins, `IC3`, `Q2`, and inductor `470` whenever DC/DC or ringing is active.

---

## 4. Optional `rtkfxs-selftest` Package Enablement

`scripts/build-local.sh` stages `openwrt-port/package/utils/rtkfxs-selftest/` along with `tools/rtkfxs_selftest.c` and `openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h` into the OpenWrt build tree (verified with `cmp -s`). It is not auto-forced in `gr6011-squashfs.config`.

To include `/usr/sbin/rtkfxs_selftest` in an image, add one line to your build `.config` fragment (e.g., a local copy of `gr6011-squashfs.config`):
```kconfig
CONFIG_PACKAGE_rtkfxs-selftest=y
```

---

## 5. Remaining Checklist to Complete FXS

- [ ] **`mbx_probe`**: identify exact `DUSLIC XS` mailbox command/response sequence causing `fw_dl` to wedge reads to `0xf1f1` (compare framing/checksum against `drv_tapi_dxs-1.0.0.0`).
- [ ] **`fw_dl`**: complete `fw_dxs-2.1.3.bin` PRAM patch upload without SPI wedge and confirm updated FW version readback.
- [ ] **`bbd_cal safe`**: upload `IBB12_R600.BIN`, calibrate DC/DC within `< 5 s`, confirm `STANDBY` / `on-hook` / zero faults.
- [ ] **`dxs_loop` `1 kHz pass=1`**: close `DUSLIC XS` 8 kHz digital loop and confirm `raw_1khz_pm >= 995` (or byte-swap setting) over `rtl9603d_pcm`.
- [ ] **`/dev/rtkfxs0` bind**: wire `rtl9603d_pcm` + `rtl9603d_dxs` callbacks into `rtl9603d_rtkfxs` (`CONFIG_REALTEK_RTL9603D_RTKFXS=y`) and pass `rtkfxs_selftest --status` and `--loopback`.
- [ ] **Handset + `baresip`**: verify hook/flash, India/BSNL `400 Hz` dial tone + DTMF, `25 Hz` ring + ring-trip (`<= 3 s` test burst), and LAN -> SIP 2-way call within the `64 MiB` DDR2 budget.
