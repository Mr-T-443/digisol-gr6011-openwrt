# Phase 3 Live Silicon Bench Record (`v28`–`v42`) — FXS / `DUSLIC XS`

Factual record of live-silicon results for the **DIGISOL DG-GR6011** (`RTL9603CVD` / `RTL9601D-VD`, chip ID `0x96032000`, `Linux 6.18.68`, `mips_24kc_musl` BE, `64 MiB` DDR2 SiP) on branch `feat/phase3-fxs-pcm` through `v42` (`5fce301`, GH Actions `51314758695`) and Round 20 release editions (`15eb3a4`, `full-fxs` `51322530087` / `pon-only` `51322537116`), plus the offline bring-up sequence and remaining checklist to full release.

> **Privacy & Legal Boundary:** Zero vendor firmware bytes (`fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`), zero device-specific MACs, zero LLIDs, zero public IPs, zero hostnames, and zero SIP credentials are stored here. Users extract firmware locally from their own stock `mtd5`/`mtd6` backup into `/lib/firmware/dxs/`.

Related docs:
- PCM register map & blocker proofs: [`analysis/08-phase3-fxs-pcm-map.md`](analysis/08-phase3-fxs-pcm-map.md)
- Stage 0–7 bring-up runbook: [`analysis/09-phase3-dxs-bringup-plan.md`](analysis/09-phase3-dxs-bringup-plan.md)
- VoIP HW SPI (`0x18009000`) protocol: [`analysis/10-phase3-dxs-spi-protocol.md`](analysis/10-phase3-dxs-spi-protocol.md)
- `/dev/rtkfxs0` integration contract: [`analysis/11-phase3-integration-contract.md`](analysis/11-phase3-integration-contract.md)
- India / BSNL tone & ring cadence spec: [`BSNL-FXS-TONES.md`](BSNL-FXS-TONES.md)
- Low-RAM `baresip` SIP template: [`BSNL-FXS-BARESIP.md`](BSNL-FXS-BARESIP.md)

---

## 1. Verified Live Silicon Results (`v28`–`v42`)

| Build | Commit | Live Result Summary |
|---|---|---|
| **`v28`** | `a83a81c` | Read-only probe verified (`ip_en_rst_boot=0xf000ffff`). `IO_MODE_EN` (`0x1b023014`) RMW updated `0x10d0 -> 0x50d0` with `BIT(12)=1` (`i2c_mst1` / `GN25L95`) and `SDS_CFG=0x0c` preserved. |
| **`v29`** | `adb770f` | `CH0TXBSA`/`CH0RXBSA` `OWN` bits `[1:0]` unlocked `100 Hz` TX and clean `isr_after_stop=0x00000000`. Dedicated VoIP HW SPI (`0x18009000..0x1800901c`) returned first non-blank `DUSLIC XS` reads. |
| **`v30`** | `9801c8c` | Bidirectional `DUSLIC XS` SPI verified (`framed` == `per_byte`: `0x06=0x0004`, `0x18=0x0610`, `0x24=0x0012`, `0x48=0x0202`; **`echo_test wr=0x0006 -> skip1_rd=0x0006 pass=1`**). `fw_load` reached `validated-staged` (`20168 B` patch + `514 B` BBD extracted locally to `/lib/firmware/dxs/`). Phase 2 EPON showed zero regression (`state up`, `5.43 ms` ping, `0` deregs, `0` errors). |
| **`v31`** | `694fb7a` | Tested offline with **optical laser OFF**: PCM controller verified across NB linear, A-law, μ-law, wideband `16 kHz`, and stock IMR `0x3f000000`. DXS mailbox safety latch verified (`5.021 s` timeout -> `POWER_DOWN` + `fault_latched=1`, `-EPERM` interlocks; soft reboot recovered `IC3`). |
| **`v32`** | `83f57d4` | Tested offline (`laser=0`): PCM per-window rates exact (**`NB 100/100 Hz`**, **`WB 200/100 Hz`**, **`NB 100/100 Hz`**, `0` UA, `isr_after_stop=0`). `DUSLIC XS` `mbx_probe drain` read real **`12 B` boot events** (`09 00 e0 00` + `09 00 24 04 00 00 00 05`, `r18: 0610 -> 0010`). |
| **`v33`** | `4178f9b` | Tested offline (`laser=0`): live bidirectional mailbox replies confirmed (`ch0`/`ch1` -> `r18: 0010 -> 0610`, `cap0` -> `r18: 060c -> 0c10`, real `12 B` reply header **`09 00 e2 08`**). Writing `reg 0x06=0x0084` while `reg 0x20=0x0003` dropped `r24: 0012 -> 0001`. |
| **`v34`** | `add0b3c` | Tested offline (`laser=0`): **software recovery proven** (`w20 0000` + `w06 0084` restored `IC3` from `r24=0001 -> 0012` without power unplug!). **`fw_dl=OK` in `57 ms`!** (`fw_state=pram-loaded`, `fw_ver=0x02010300`, `fw_mode=2`, `fw_sec=3768 B`, `fw_chunks=942`, `fw_mode_rd resp(16 B)=86 00 e6 0c 1d 58 ad 8c 02 00 00 00 56 a7 75 de`, `boot_ready=1`, `sdd_events=1 (0x05)`, `reg10=0x0001 reg12=0x0100 reg24=0x0012`). Next blocker isolated: `bbd_cal safe` sent 18 chunks (`514 B`), then `reg 0x18` returned `0x0000` and the `5 s` timeout latched `fault-power-down` (`code=6`, safe). |
| **`v35`** | `2058719` | Tested offline (`laser=0`): **`echo_test=OK`** (`pass=1`), **`fw_dl=OK`** (`pram-loaded`, `fw_ver=0x02010300`, `fw_mode=2`, `fw_sec=3768`, `fw_chunks=942`, `boot_ready=1`, `sdd=0x05`, `ev(cap_resp)=09 00 e2 08 00 00 00 01 80 81 00 00`), **`bbd_cal_safe=OK`** (validated `514 B`, stopped at `off=16` due to 4 B header before first `0x1001` TLV at `0x14`), **`pcm_cfg=OK`**, **`dxs_loop=OK`** (no fault/wedge), `1khz_nb_lin (2s)` exact `tx_hz=100 rx_hz=100` (`raw_peak=0`, `rx=0000`). |
| **`v36`** | `624d4e4` | Tested offline (`laser=0`, empty RJ11): **`echo_test=OK`**, **`fw_dl=OK`** (`fw_ver=0x02010300`, `fw_mode=2`, `fw_sec=3768`, `fw_chunks=942`), **`bbd_cal safe=OK`** (all 6 TLVs, `21` frames, `bus_wedged=0`). `bbd_cal standby` uploaded all 6 TLVs cleanly without wedge, timed out after 5 s in provisional `wait_outbox_timeout` (`r18=0x0010`, latched `POWER_DOWN`). Async `CAP0` printed `09 00 e2 08 00 00 00 01 80 81 00 00`, but `read_caps()` wrongly polled `0x86000304`. |
| **`v37`** | `1b87183` | Tested offline (`laser=0`, empty RJ11): fixed `SYS_CFG` (`06 00 e8 04 00 00 00 4c`), `PCM_IF` (`06 00 00 04 c7 01 00 00`), `PCM_CH` (`06 00 01 04 80 00 <rx> <tx>`), `PCM_LOOP` (`06 00 04 04 00 00 00 01`), linefeed (`01 00 07 04 00 <opmode> 00 00`), SDD cal poll (`09 00 24 04 ... 05`), and async `CAP0` (`cap0=0x00000001 cap1=0x80810000`, `hw_rev=0x0001`, fixed!). `bbd_cal safe=OK`, `dxs_loop` in `POWER_DOWN` stayed `raw_peak=0`; `bbd_cal standby` timed out (`cal_sdd_timeout`, `sdd_opmode=0x00`, `reg18=0x0010`). Confirmed **`pcm_off` triggers the `0xf1f1` wedge** (`bus_wedged=0` while `pcm_on` stays active; turning `pcm_on` back on shifted to `0x0000`). |
| **`v38`** | `c49e9ef` | Built via GitHub Actions `51281208195` (`93.11%` ccache hit, `3.73 GB` active cache, `tools`/`toolchain` skipped). Offline (`laser=0`, empty RJ11, `pcm_on` active): **`mbx_raw` works 100% before `bbd_cal`** (`8600e60c`, `8600e704=0x7b`, `81000414`, `81000c08`, `81000608`, `81000514` all returned live defaults); `0600e804`/`06000004`/`06000104`/`06000404` read back identically (`1khz_nb_lin` stayed `raw_peak=0` in `POWER_DOWN`). **`bbd_cal standby` hung the DSP mailbox during `TLV[0..2]`** (`0x1001`/`0x1020`/`0x1003`) before `TLV[3]` `0x1005` RMW (`0x81000414` `-145`), and `r 8600e60c` also timed out afterward. Flagged `IBB12_R600.BIN` structural anomaly (`TLV[5]` `0x1008` payload at `0x1f2` overlaps `0x55553333` end-marker bytes). |
| **`v39`** | `9ca320c` | Built via GitHub Actions `51290930746` in **`15m23s`** (down from `26m58s`; `__KERNEL__` guard fix in `fxs_fsm.{h,c}`). **`/dev/rtkfxs0`** (`0600`, single-open, `pcm=1 dxs=1`) registered cleanly on first boot; **`rtkfxs_selftest --status` passed passively** (zero DMA churn). Isolated `v38` hang root cause: **`fw_dl` left `0x8600e60c` dead (`POST_FW_ALIVE=FAIL`)**; skipping `fw_dl` (`w20 0000` + `w06 0084`) made **all 6 BBD TLVs (`1001`,`1020`,`1003`,`1005`,`1008`,`1009`) + RMW readbacks pass** (`ALIVE_AFTER_*=OK`). **`bbd_cal standby` PASSED in `198 ms`!** SDD transitions `0x06 -> 0x00 -> 0x02` (`fw_state=cal-done`, `linefeed=standby`, `cal_done=1`, `dcdc_ok=1`, `dcdc_fault=0`, `fault_latched=0`, `bus_wedged=0`). `ACTIVE` (`sdd_opmode=0x03`) delivered live non-zero PCM RX (`raw_peak=255`, `0x00ff/0x0000` 1-LSB idle floor across `edge`/`xof`/`rof`/`ch` sweeps). |
| **`v40`** | `5ef60c6` | Built via GitHub Actions `51297292119` in **`12m56s`** (down from `26m58s`). `fw_dl` auto-skipped ROM `mode=2` (`POST_FW_ALIVE=OK`); **`bbd_cal standby` PASSED in `190 ms`** (`cal_done=1`, `dcdc_ok=1`, `sdd_opmode=0x02`). **LIVE `1 kHz` AUDIO `pass=1` (`998/1000` purity)!** `ACTIVE`, `PCM_IF=c701`, `PCM_CH=80` (`tx=0, rx=0`), `LOOP=0`: `swap_1khz_pm=998/1000`, `swap_peak=5120`, `raw_peak=250`, `byteswap_rec=1` (`rx_sample_hex=0012 0011 0006 00f6 00ec 00ee 00f9 0009`). Slot sweep: `s=0001` gave `swap_peak=17664` (RX caught low byte on slot 1); `rx=01` gave all `0x0000`. Minor cosmetic `mbx_cap0=0x7b` regression from `DEV_CAP_RD`. |
| **`v41`** | `c5d48f1` | CI cache slimmed `4.80 GB -> 1.80 GB` (`tc-v3`/`dl-v2`/`feeds`/`ccache`, C-only `/usr/sbin/i2cdetect`, zero Python 3/BlueZ/GLib2/OpenSSL; one-time cold `tc-v3` rebuild `44m28s`). **`rx_byteswap=1` fixed lane alignment:** `1khz_nb_lin` **`pass=1`**, `byteswap_rec=0`, `raw_peak=5120`, `raw_1khz_pm=998/1000` (`1200 1100 0600 f600 ec00 ee00 f900 0900`), zero manual `mbx_raw` pokes. **`rtkfxs_selftest --loopback`: `PASS`** (`tone_hz=1000 peak_amp=8192 energy_share_pm=998 threshold_pm=995`); `--rx-probe`: `rx_frames=8 raw_peak=5120`. **Real 2012 analog phone base plugged in (`laser=0`, `STANDBY`, `dcdc_ok=1`):** live **`hook_events: 0 -> 2 -> 15`** (`reg10=0x0801`, `last_sdd=0x11`); **`rtkfxs_selftest --tone dial`** (`freq_hz=400 ms=2000 frames=200 peak_amp=4096 status=DONE`). |
| **`v42`** | `5fce301` | Built via GH Actions `51314758695` in **`5m28s`** (5× speedup from `26m58s`). **`rtkfxs_selftest --status` synced live DXS telemetry** (`state=IDLE (3) fw_loaded=1 linefeed=STANDBY (1) hook=on-hook fault=NONE (0) fw_ver=0x02010300`), **`rx_overruns=0 tx_underruns=0 dma_errors=0`**. Live logs confirmed `DXS hook FLASH`, `ON_HOOK`, and `SDD 0x11`. **`2500 ms` capped `25 Hz` `ring_test`** auto-stopped cleanly back to `STANDBY`; 2012 analog phone base displayed **`LINE IN USE`** on screen (loaded loopback `829/1000` vs `998/1000` unloaded). |
| **`r20` (`full-fxs` / `pon-only`)** | `15eb3a4` | Both lean release editions built green on first attempt: `full-fxs` `6.2M` (GH `51322530087`) and `pon-only` `6.2M` (GH `51322537116`, `17m15s` first LuCI build). Live `full-fxs` boot: `50.8 MiB` total RAM, **`17.2 MiB` free** + `11.1 MiB` buff/cache (`uhttpd` + `rpcd` + `luci-light` + `luci-app-onu` + FXS running). `ubus call luci.onu status` returned `"backend": "native", "online": true` with `gn25l95` DDM (`28.1 °C`, `3.245 V`, `rx=5 uW`), `pon0 up`, and live FXS card (`BBD_CAL=PASS`, `IDLE`, `STANDBY`, `on-hook`, `fw_ver=0x02010300`, `0/0/0` errors). |

### 1.1 `v31`–`v32` PCM Controller Verification (`0x18008000..0x180080e0`, GISR `17`)

| Preset / Test | `tx_ok` / `rx_ok` | `tx_ua` / `rx_ua` | Measured Rate | Observed `rx` Sample / Finding |
|---|---|---|---|---|
| `1khz_nb_lin` | `108/108` / `108/108` | `0` / `0` | `tx_hz=100`, `rx_hz=100` | `rx=0000` (NB 8 kHz 16-bit linear idle without external loop) |
| `1khz_alaw` | `215/214` / `215/214` | `0` / `0` | `tx_hz=100`, `rx_hz=100` | `rx=ea80` (matches `alaw2lin(0x00) == -5504`) |
| `1khz_ulaw` | `322/321` / `322/321` | `0` / `0` | `tx_hz=100`, `rx_hz=100` | `rx=8284` (matches `ulaw2lin(0x00) == -32124`) |
| `1khz_wb` (`BIT(27)=1`) | `+214 TX` vs `+107 RX` (2 s) | `0` / `0` | `TX 200 / RX 100 Hz` | Confirms `PCMCHCNR03 BIT(27)` selects Wideband `16 kHz` (`320 B` / `10 ms`) |
| `imr_stock` (`0x3f000000`) | 1:1 clean | `0` / `0` | `100 Hz` | `isr_after_stop=0x00000000` |

### 1.2 `v34` `fw_dl=OK` Capture & `v36`–`v38` Stock Wire Findings (`0x18009000..0x1800901c`)
- **`w20 0000` + `w06 0084` recovery:** Writing `reg 0x20 = 0x0000` then `reg 0x06 = 0x0084` via `mbx_step` exited the sticky `r24=0x0001` download state back to `r24=0x0012` cleanly without power unplugging.
- **PRAM download (`57 ms`):** `fw_mode_rd` returned `fw_mode=2`, `fw_dl` streamed `942` raw 4-byte writes (`3768 B` section), `fw_reg20_run` returned `r18=0608->0608 r24=0012->0012`, `fw_reg08_0a` succeeded, leaving `fw_state=pram-loaded`, `reg10=0x0001`, `reg12=0x0100`, `reg24=0x0012`.
- **Two remaining details caught in `v34`:**
  1. `09 00 e2 08 00 00 00 01 80 81 00 00` arrived before `read_caps()` completed (and stray tail bytes `00 00 00 01 01` could trigger a false `ev(fault code=0x01)`).
  2. `bbd_cal safe` used provisional `ecmd=0x06` chunking for `IBB12_R600.BIN` (`514 B`, 18 chunks), after which `reg 0x18` returned `0x0000` and the `5 s` timeout safely latched `fault-power-down` (`code=6`, `step=wait_inbox_timeout`).
- **`v36` (`624d4e4`) live:** 6-TLV `IBB12` upload (`21` frames) succeeded cleanly in `safe` mode (`bus_wedged=0`); `standby` uploaded without wedging and hit `wait_outbox_timeout` (`r18=0x0010`) because `read_caps()` wrongly polled `0x86000304` and cal/PCM/LF used provisional opcodes.
- **`v37` (`1b87183`) live:** Stock `SYS_CFG`, `PCM_IF`, `PCM_CH`, `PCM_LOOP`, linefeed (`01 00 07 04 00 <opmode> 00 00`), SDD opmode poll (`09 00 24 04 ... 05`), and async `CAP0` (`cap0=0x00000001 cap1=0x80810000`, `hw_rev=0x0001`) all worked; `bbd_cal standby` timed out (`cal_sdd_timeout`, `sdd_opmode=0x00`, `reg18=0x0010`). Also isolated that **`pcm_off` causes the `0xf1f1` SPI wedge** (`bus_wedged=0` while `pcm_on` stays active; re-enabling `pcm_on` shifted reads to `0x0000`).
- **`v38` (`4c19249`) stock BBD RMW + CI (`c49e9ef`):** Fixed `0x1005` RMW (`0x81000414 -> 0x01000414`), `0x1003` skip (`out[20..21]=0x00,0x00`, `p[18..19] -> out[22..23]`), `0x1008`/`0x1009` RMW (`0x81000608`/`0x81000c08` before write), and stock tag order (`1001,1020,1003,1005,1008,1009`). Added `mbx_raw` (`0600`, ring opcode `0x01` blocked). CI switched back to GitHub Actions (`c49e9ef`, auto-pruned within 10 GB cap, FXS packages staged, stamp mtime alignment).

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

# 3. Verify DUSLIC XS SPI echo_test; if r24=0x0001, recover in software first
echo 1 > /sys/kernel/debug/rtl9603d-dxs/echo_test
echo "w20 0000" > /sys/kernel/debug/rtl9603d-dxs/mbx_step
echo "w06 0084" > /sys/kernel/debug/rtl9603d-dxs/mbx_step
echo regs > /sys/kernel/debug/rtl9603d-dxs/mbx_step        # expect r24=0012

# 4. Run PRAM download (low-voltage, stays POWER_DOWN)
echo 1 > /sys/kernel/debug/rtl9603d-dxs/fw_dl
cat /sys/kernel/debug/rtl9603d-dxs/status
cat /sys/kernel/debug/rtl9603d-dxs/telemetry

# 5. Keep pcm_on active (do NOT run pcm_off during DXS tests — causes 0xf1f1 wedge).
#    v38 live checklist (laser=0, empty RJ11, hands clear of tip/ring):
echo safe > /sys/kernel/debug/rtl9603d-dxs/bbd_cal
echo standby > /sys/kernel/debug/rtl9603d-dxs/bbd_cal   # verify cal_done=1, sdd_opmode!=0x00
cat /sys/kernel/debug/rtl9603d-dxs/telemetry            # confirm bus_wedged=0, fault_latched=0
echo 2048 > /sys/kernel/debug/rtl9603d-dxs/pcm_cfg
echo active > /sys/kernel/debug/rtl9603d-dxs/lf_state
echo 0 > /sys/kernel/debug/rtl9603d-dxs/dxs_loop   # proven v40-p6 voice loopback (dxs_loop=1 yields idle floor on ROM mode=2)
echo 1khz_nb_lin > /sys/kernel/debug/rtl9603d-pcm/loopback
sleep 2
cat /sys/kernel/debug/rtl9603d-pcm/status
echo off > /sys/kernel/debug/rtl9603d-pcm/loopback
echo 0 > /sys/kernel/debug/rtl9603d-dxs/dxs_loop
```

---

## 3. Hard Safety Boundaries

- **Calibration / mailbox timeout:** `5000 ms` -> forced `POWER_DOWN` + `fault_latched=1` (`-EPERM` interlocks on `bbd_cal`/`pcm_cfg`).
- **Ring burst hard cap:** Kernel enforces `<= 10000 ms` (`RTKFXS_MAX_RING_BURST_MS`); `rtkfxs_selftest --ring-test` caps at `<= 3000 ms` (`25 Hz`, India cadence `400/200/400/2000 ms`, single burst, stops on `OFF_HOOK`, `FAULT`, `RING_DONE`, or signal).
- **Protected GPIOs & registers:**
  - `gpio0-2` (global `2`): owned by `&pon` (`tx-disable-gpios`, HIGH = laser OFF).
  - `gpio1-3` (global `35`): `green:power` LED.
  - `gpio1-5` (global `37`): `btn,reset`.
  - `IO_MODE_EN` (`0x1b023014`): RMW `[14:13] -> BIT(14)` only; preserve `BIT(12)` (`i2c_mst1` / `GN25L95`).
  - `SDS_CFG` (`0x1b000200`): read-only in FXS code; preserve `0x0c` (EPON) / `0x08` (GPON).
- **Default-off builds:** `CONFIG_REALTEK_RTL9603D_RTKFXS` defaults to `n` (`phase1.patch`). Optional `rtkfxs-selftest` and `baresip-mod-rtkfxs` are staged opt-in by `scripts/build-local.sh`.
- **Electrical caution:** Keep hands clear of exposed RJ11 tip/ring pins, `IC3`, `Q2`, and inductor `470` whenever DC/DC or ringing is active.

---

## 4. Remaining Checklist to Complete FXS

- [x] **`mbx_probe` + boot/SDD events** (`v32`–`v33`): confirmed live `09 00 e0 00`, `09 00 24 04 00 00 00 05`, and `09 00 e2 08`.
- [x] **`w20 0000` + `w06 0084` software recovery** (`v34`): cleared sticky `r24=0x0001 -> 0x0012` without power cycle.
- [x] **`fw_dl` PRAM upload** (`v34`): `fw_dl=OK` in `57 ms` (`fw_mode=2`, `3768 B`, `942` chunks, `reg24=0x0012`).
- [x] **`bbd_cal safe` dry-validate + `pcm_cfg` + `dxs_loop` non-wedge** (`v35`): `514 B` validated cleanly with zero `r18=0x0000` wedge; exact 6-TLV layout starts at `0x14` (after `0x010` 4 B header).
- [x] **`bbd_cal safe` 6-TLV upload & async `CAP0`** (`v36`–`v37`): `21` frames uploaded cleanly (`bus_wedged=0`); `cap0=0x00000001 cap1=0x80810000`, `hw_rev=0x0001`; `pcm_off` isolated as `0xf1f1` wedge trigger.
- [x] **`v38` live run (`c49e9ef`, GH Actions `51281208195`):** `mbx_raw` & digital PCM readbacks passed before `bbd_cal`; `bbd_cal standby` hung the DSP mailbox in `TLV[0..2]` before `0x1005` RMW (`-145`).
- [x] **`v39` live silicon milestone (`9ca320c`, GH Actions `51290930746`, `15m23s`):** `/dev/rtkfxs0` (`0600`, `pcm=1 dxs=1`) + passive `--status` OK; `fw_dl` isolated as `0x8600e60c` hang (`POST_FW_ALIVE=FAIL`); skipping `fw_dl` passed all 6 BBD TLVs + RMW readbacks (`ALIVE_AFTER_*=OK`); **`bbd_cal standby` PASSED in `198 ms`** (`0x06 -> 0x00 -> 0x02`, `cal_done=1`, `dcdc_ok=1`, `bus_wedged=0`); `ACTIVE` delivered non-zero PCM RX (`raw_peak=255`, `0x00ff/0x0000` idle floor).
- [x] **`v40` live `1 kHz` audio `pass=1` (`5ef60c6`, GH Actions `51297292119`, `12m56s`):** `fw_dl` auto-skipped ROM `mode=2` (`POST_FW_ALIVE=OK`); `bbd_cal standby` in `190 ms`; **`swap_1khz_pm=998/1000`**, `swap_peak=5120`, `raw_peak=250`, `byteswap_rec=1` (`PCM_IF=c701`, `PCM_CH=80`, `tx=0, rx=0`, `LOOP=0`).
- [x] **`v41` lane alignment, `/dev/rtkfxs0` loopback, 400 Hz dial tone & CI slimming (`c5d48f1`):** cache `4.80 GB -> 1.80 GB` (C-only `/usr/sbin/i2cdetect`, cold `tc-v3` `44m28s`); **`1khz_nb_lin` `pass=1` (`998/1000`, `byteswap_rec=0`, `raw_peak=5120`)**; **`rtkfxs_selftest --loopback`: `PASS` (`998/1000`)**; `--rx-probe` `rx_frames=8 raw_peak=5120`; real 2012 analog phone **`hook_events: 0 -> 2 -> 15`** + **`--tone dial` `400 Hz` `DONE`**.
- [x] **`v42` live telemetry, zero idle errors & `2500 ms` ring burst (`5fce301`, `5m28s` build):** `--status` showed `IDLE`/`STANDBY`/`fw_ver=0x02010300` + `0/0/0` counters; `DXS hook FLASH`/`ON_HOOK`/`SDD 0x11` logged; `ring_test` auto-stopped to `STANDBY`; phone showed `LINE IN USE` (loaded loopback `829/1000` vs `998/1000` unloaded).
- [x] **Round 20 release editions (`15eb3a4`, both `6.2M`, first-attempt green):** `gr6011-full-fxs-squashfs-sysupgrade.bin` (`51322530087`) & `gr6011-pon-only-squashfs-sysupgrade.bin` (`51322537116`, `17m15s` first LuCI build); live `full-fxs` boot (`50.8 MiB` total, `17.2 MiB` free + `11.1 MiB` buff/cache) and `ubus call luci.onu status` (`"backend": "native", "online": true`, `gn25l95` DDM `28.1 °C`/`3.245 V`/`rx=5 uW`, `pon0 up`, FXS `BBD_CAL=PASS`/`IDLE`/`STANDBY`/`on-hook`/`fw_ver=0x02010300`/`0/0/0`).
- [x] **Round 21 `luci-app-onu` native UI overhaul (`5496a79`, GH Actions `51329324418` `full-fxs` `047e2855...` & `51337157706` `pon-only` `951bd984...`):** both `6.2M` builds green; live native dashboard verified (SFP Cages hidden, dark KPI/table layout, clean single-token FXS fields in `ubus call luci.onu status`).
- [x] **Final `laser=1` Phase 2 + Phase 3 coexistence test (2026-12-23, `full-fxs` `51329324418`):**
  - `oamd` `state up` in `6 s` (`registered 1`, `oam_complete 1`, `ctc_version 0x30`, `auth ok`, `olt_vlan_mode transparent`, `pbo_sidvalid0=0x000001ff`, `dereg=1` initial join only, `los=0`, `oam_lost=0`, `driver_errors=0`).
  - `gn25l95` DDM: `28.08–28.43 °C`, `3.244–3.245 V`, TX bias `11.65 mA`, TX `1625–1630.8 uW`, RX `4.8–5 uW`.
  - VLAN `202` PPPoE IPv4 (`egress_qos_mapping='0:0'`, distinct `epon_mac` and `wan_mac`) up in `6–12 s`: `ping 1.1.1.1` `4.603/5.596/6.393 ms` (`0%` loss), Cloudflare `5.771/6.853/7.652 ms` (`0%` loss), 1-stream HTTPS `~12.5 Mbps`, 4-stream HTTP `~38.0 Mbps` (`38.57 MB / 8.12 s`).
  - VLAN `202` IPv6 (`wan6` DHCPv6 PD): `up: true`, prefix delegated, `ping6` `4/4` (`0%` loss, `37.828/38.464/39.071 ms`). *(Unfirewalled `wan`/`wan6` parked back to `auto='0'` immediately after testing.)*
  - VLAN `1831` VoIP DHCP: `up: true` in `2 s`, `/20` lease (`lease time 5400`); temporary probe interface removed cleanly.
  - FXS coexistence under 4-stream load: `IDLE (3) / fw_loaded=1 / STANDBY (1) / on-hook / NONE (0) / fw_ver=0x02010300`, `0/0/0` errors, `tx_hz=99 rx_hz=99`, `tx_ua`/`rx_ua` `3 -> 3` (`0` new), `pcm0` IRQ `17` on `CPU0`, `eth0` IRQ `26` on `CPU1`, `fec_corr=0`, `fec_uncorr=0`, `crc8=0`, `oam_rx_drop=0`, `oam_tx_drop=0`, `ERR: 1` unchanged.
  - Live RAM/STP finding: stopping `ustpd` while `br-lan` had `stp='1'` triggered `failed to stop/start userspace STP (1024)` and dropped `lan1`; setting `stp='0'` + disabling `ustpd` restored `lan1` cleanly (`0.499 ms` avg `rps_cpus=1` vs `0.513 ms` `rps_cpus=0`, `10/10` pings on `100M` test cable). Together with `vm.min_free_kbytes=2048` (RAM-only), `MemAvailable` rose `7,232 kB -> 19,552–21,592 kB` (`MemFree 16.9–19.1 MiB`).
- [ ] **Post-merge Optimization Pass 1:** see [`OPTIMIZATION-BACKLOG.md`](OPTIMIZATION-BACKLOG.md) (staying on OpenWrt snapshot `b4e9ce1` until stable supports `realtek/rtl960x`).
- [ ] **Handset + `baresip`**: verify optional SIP calling (LAN -> SIP 2-way call within the `64 MiB` DDR2 budget; see [`RELEASES.md`](RELEASES.md)).

- [x] **Phase 6 live `headless-rb-fxs` verification (`7de4179`, GH `51412710629`, 2026-12-23):**
  - `fw_dl=OK` (`fw_ver=0x02010300`, `fw_mode=2`, `bbd_cal standby` 6 TLVs / 21 chunks), `lf_state=active` + `dxs_loop=0` (confirmed `dxs_loop=1` yields `0` / `256` 1-LSB idle floor on ROM `mode=2`, whereas `dxs_loop=0` + `active` passes immediately).
  - `1khz_nb_lin`: **`pass=1` (`997/1000`, `raw_peak=5120`, `byteswap_rec=0`)**; **`rtkfxs_selftest --loopback`: `PASS` (`997/1000`)**; `--rx-probe`: `rx_frames=8 raw_peak=5120`; `0/0/0` errors; `oamd` restarted cleanly twice (`laser=0`).
  - Cosmetic note: `prod_id=0x0000 hw_rev=0x0000` persists in ROM `mode=2` when `DEV_CAP_RD` returns an 8 B `0x7b` reply instead of a 12 B async `CAP0` (`09 00 e2 08`); audio/hook/ring/SIP are unaffected.
