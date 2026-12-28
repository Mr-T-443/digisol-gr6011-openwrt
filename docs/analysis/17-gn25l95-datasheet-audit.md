# Semtech GN25L95 Datasheet Verification Audit & DDM Bounds Analysis

**Date:** 2026-12-28
**Target:** DIGISOL DG-GR6011 (`RTL9603D` + Semtech `GN25L95` optical front-end)
**Audited driver (read-only):** [`openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/gn25l95.c`](../../openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/gn25l95.c)
**Host audit suite:** [`tools/test_gn25l95_audit.c`](../../tools/test_gn25l95_audit.c)

> **Path note:** The GN25L95 driver resides under `drivers/net/pon/gn25l95.c` (1,537 lines) rather than `drivers/hwmon/gn25l95.c`; it registers both the `gn25l95` Linux `hwmon` device (`devm_hwmon_device_register_with_info`, line 438) and the `pon_optics` interface (`devm_pon_optics_register`, line 1509).

---

## 1. Executive Verdict

1. **SFF-8472 DDM scaling is compliant:** All five `A2h` diagnostic words (`0x60`–`0x69`) and all 20 alarm/warning thresholds (`0x00`–`0x27`) use atomic 2-byte SMBus word reads with MSB-first byte swap (`swab16`) under both driver and I2C segment locks (`gn25l95_lock()`), and convert to standard Linux `hwmon` units with `DIV_ROUND_CLOSEST`.
2. **Hard `gpio0-2` `TX_DISABLE` vs `A2h 0x6e` soft disable is intentionally and correctly designed:** `gn25l95.c` never writes SFF-8472 `A2h` byte `0x6e` (byte 110, bit 6) because `A2h` bytes `0x00`–`0x7f` are EEPROM-backed on GN25L95. Asserting the hard `tx-disable` GPIO at probe (`GPIOD_OUT_HIGH`, line 1493) enforces the `laser=0` default invariant and avoids EEPROM wear or persistent latch-off across power cycles.
3. **Live DG-GR6011 telemetry sits cleanly inside nominal envelopes:** Supply (`3.268–3.276 V`), bias (`9–11 mA`), TX power (`+2.3 dBm`), RX power (`-23.0 dBm`), and temperature (`32.7–40.1 °C`) show large operating margins.
4. **`GN25L95` is ruled out as a contributor to `1:1` vs `1:2` `MPCP_TIMEOUT_IMS`:** During the 68.22 GB / `rpt0/gate0 = 0.500` soak run, the optical front-end held `34.1–34.5 °C`, `11 mA`, `+2.3 dBm`, and `-23.0 dBm` rock-solid; during the flapping run (`rpt0/gate0 = 0.992`), optics remained clean (`RX -22.2 dBm`, `TX +2.3 dBm`, `0` FEC/CRC8). The `MPCP_TIMEOUT_IMS` divergence is upstream in the PON MAC/SerDes layer, not the GN25L95 analog front-end.

---

## 2. `A0h` / `A2h` SFF-8472 DDM Scaling Audit

The driver claims `A0h` (`0x50` 7-bit) and reserves `A2h` (`0x51` 7-bit) via `devm_i2c_new_dummy_device(dev, client->adapter, client->addr + 1)` (line 1498). Each diagnostic word is read atomically in one `I2C_SMBUS_WORD_DATA` transaction and converted from SFF-8472 big-endian order with `swab16()` (`gn25l95_a2_word()`, lines 257–273), preventing high/low byte tearing.

| Diagnostic | `A2h` Offset | SFF-8472 Format & LSB | `hwmon` Formula (`gn25l95.c` lines 341–354) | Output Unit | Range (Raw `0x0000`..`0xffff`) | Audit Status |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| Temperature | `0x60`–`0x61` (96–97) | Signed 16-bit two's complement, `1/256 °C` | `DIV_ROUND_CLOSEST((long)(s16)raw * 1000, 256)` | `m°C` | `-128.000 °C` (`0x8000`) to `+127.996 °C` (`0x7fff`) | **PASS** — matches `sfp.c`; negative sub-degree sign preserved in `gn25l95_a2_show()` (lines 988–990) |
| Supply (`VCC`) | `0x62`–`0x63` (98–99) | Unsigned 16-bit, `100 uV` | `DIV_ROUND_CLOSEST((long)raw, 10)` | `mV` | `0 mV` to `6554 mV` (`6.5535 V`) | **PASS** — note `gn25l95_a2_show()` line 991 truncates sub-mV (`w[1] / 10`), max `0.5 mV` cosmetic diff vs `hwmon` |
| TX Bias | `0x64`–`0x65` (100–101) | Unsigned 16-bit, `2 uA` | `DIV_ROUND_CLOSEST((long)raw, 500)` | `mA` | `0 mA` to `131 mA` (`131.070 mA`) | **PASS** — `gn25l95_a2_show()` line 992 prints exact `w[2] * 2 uA` |
| TX Power | `0x66`–`0x67` (102–103) | Unsigned 16-bit, `0.1 uW` | `DIV_ROUND_CLOSEST((long)raw, 10)` | `uW` | `0 uW` to `6554 uW` (`+8.165 dBm`) | **PASS** — `dBm = 10 * log10(P_uW / 1000)`; `0 uW` maps to `-99.9 dBm` (`-999`) sentinel in userspace |
| RX Power | `0x68`–`0x69` (104–105) | Unsigned 16-bit, `0.1 uW` | `DIV_ROUND_CLOSEST((long)raw, 10)` | `uW` | `0 uW` to `6554 uW` (`+8.165 dBm`) | **PASS** — same scaling as TX power |

### Internal Calibration Assumption & Threshold Mapping
- **Internal calibration:** `gn25l95.c` does not read `A0h` byte `92` (Diagnostic Monitoring Type) or apply external calibration slopes/offsets (`A2h` bytes `56`–`91`), because the GN25L95 provides an internally calibrated SFF-8472 DDMI interface (documented in lines 278–286).
- **Thresholds:** `A2h` bytes `0x00`–`0x27` (`GN25L95_A2_LIMIT(ddm, limit) = 8 * ddm + 2 * limit`, line 63) map High Alarm -> `crit`, Low Alarm -> `lcrit`, High Warn -> `max`, and Low Warn -> `min` in the exact same units as the live readings.

---

## 3. `A2h 0x6e` Soft Control vs Hard `gpio0-2` `TX_DISABLE` Latch

Per SFF-8472 and Semtech GN25L95 documentation (including PCN-000454), transmitter disable can be asserted either via the hardware `TX_DISABLE / TX_SLEEP` pin or via the soft `TX_DISABLE` control bit (`A2h` byte `0x6e` / decimal `110`, bit 6).

`gn25l95.c` **intentionally leaves `A2h 0x6e` untouched** across every code path (`probe`, `tx_disable`, `start`, `set_power_level`, `init_from_bin`):

1. **EEPROM persistence hazard:** On GN25L95, `A2h` bytes `0x00`–`0x7f` accept writes without a password and persist them into the external EEPROM across power cycles (lines 216–221, 929–931). Toggling `A2h 0x6e` during activation state transitions or anti-flap trips would wear the EEPROM and risk leaving soft `TX_DISABLE` latched across a cold boot.
2. **Initialization safety guard:** In `gn25l95_init_finish()` (lines 1386–1387), Step 9 of Realtek's reference `Semtech_GN25L95_GN28L95_Initialization_From_MCU()` (the soft `TX_DISABLE` toggle) is explicitly omitted so loading calibration tables never pulses the laser.
3. **Hard `gpio0-2` latch invariant:** `gn25l95_probe()` requests the `tx-disable` GPIO with `GPIOD_OUT_HIGH` (line 1493), asserting hard `TX_DISABLE` before the optics are registered with the PON MAC. `gn25l95_tx_disable()` drives only this GPIO (`gpiod_set_value_cansleep()`, line 940), which cleanly drops bias to `0 mA` and TX power to `0 uW` (verified live during `gr6011-antiflap` 3/3 hard-latch; see [`16-2026-12-28-ab-test-and-ctc-0061.md`](16-2026-12-28-ab-test-and-ctc-0061.md)).
4. **Volatile RAM Table 2 guard (`PERSIST_OFF`):** Before writing Table 2 (`ER_CTRL` `0xa5`, `APCSET` `0xa8`, or `init_from_bin`), `gn25l95_check_eectl()` (lines 597–604) fails closed with `-EIO` on bus-float `0xff` and `-EPERM` unless both `PERSIST_OFF` bits (`0x03`) are set in `0xc7`, ensuring runtime writes stay in volatile RAM. (Driver lines 463–469 also document a known GN25L95 datasheet discrepancy where prose placed upper-page access control at `0xcc` while the register map places it at `0xc4` and PW1 at `0xc9`–`0xcc`.)

---

## 4. Electrical, Optical & Thermal Envelope Audit

Figures verified directly from Semtech documentation/PCN or live DG-GR6011 telemetry are distinguished from datasheet table entries that could not be directly retrieved from the PDF (**UNVERIFIED**).

| Parameter | Live DG-GR6011 Observed | Raw `A2h` Word | Semtech GN25L95 / SFF-8472 Spec | Verification Status & Assessment |
| :--- | :--- | :--- | :--- | :--- |
| Supply Voltage (`VCC`) | `3.268–3.276 V` | `32680–32760` (`0x7fa8`–`0x7ff8`) | `3.3 V` nominal (IC supply); exact min/max tolerance (typically `3.3 V ±5%` = `3.135–3.465 V`) **UNVERIFIED** | Nominal `3.3 V` verified; exact tolerance **UNVERIFIED** from PDF table. Live rail is within `-0.97%` to `-0.73%` of `3.300 V` — well inside even strict `±5%` bounds. |
| TX Bias Current | `9–11 mA` | `4500–5500` (`0x1194`–`0x157c`) | Up to `100 mA` bias drive capability (GN25L95 datasheet overview); driver power-level ceiling `40 mA` (`GN25L95_LEVEL_BIAS_MAX`, line 496) | **VERIFIED** (`100 mA` IC max; `40 mA` driver guard). Live `9–11 mA` uses ~10% of IC capacity and ~25% of driver ceiling. |
| TX Optical Power | `+2.3 dBm` (`~1708 uW`) | `17080` (`0x42b8`) | Depends on paired BOSA TOSA + factory `APCSET`; exact DG-GR6011 BOSA min/max window **UNVERIFIED** (typical EPON PX20: `-1` to `+4 dBm`; GPON B+: `+0.5` to `+5 dBm`) | Live `+2.32 dBm` (`1708 uW`) verified; exact BOSA spec **UNVERIFIED**. Centered in standard PON launch window. |
| RX Optical Power | `-23.0 dBm` (`~5 uW`) | `50` (`0x0032`) | Depends on paired BOSA ROSA; exact DG-GR6011 ROSA sensitivity/overload **UNVERIFIED** (typical PON sensitivity `-27` to `-28 dBm`) | Live `-23.01 dBm` (`5 uW`) verified with `0` FEC/CRC8 errors; exact BOSA ROSA spec **UNVERIFIED**. |
| Temperature | `32.7–40.1 °C` | `0x20b3`–`0x281a` | IC package (28-pin QFN): `-40 °C to +95 °C` (verified from datasheet overview); SFF-8472 commercial `0..70 °C` / industrial `-40..85 °C` (exact DG-GR6011 module grade **UNVERIFIED**) | IC `-40..+95 °C` **VERIFIED**; module commercial/industrial grade **UNVERIFIED**. Live `32.7–40.1 °C` has `>= 29.9 °C` headroom to `70 °C` and `>= 54.9 °C` to IC `+95 °C`. |
| Silicon Revision Note | N/A | `A2h` `91h` `REV_ID` | Semtech PCN-000454 (`GN25L95C` A01 -> A02, 2017-10-10): fixed `Imod > 60 mA` eye-opening noise on long BoB BOSA leads; `REV_ID = 0xA2` | **VERIFIED** via PCN-000454. DG-GR6011 runs low bias (`9–11 mA`), well below the `Imod > 60 mA` A01 regime. |

---

## 5. Assessment: Could `GN25L95` Contribute to `1:1` vs `1:2` `MPCP_TIMEOUT_IMS`?

**Conclusion: No.** Both the chip architecture and live soak telemetry rule out the GN25L95 as a cause of the `1:1` (`rpt0/gate0 ≈ 0.992`) vs `1:2` (`rpt0/gate0 = 0.500`) `MPCP_TIMEOUT_IMS` behavior:

1. **Rock-solid 68.22 GB / `0.500` soak telemetry:** Across the full 68.22 GB transfer run at `rpt0/gate0 = 0.500`, GN25L95 DDM telemetry stayed completely flat:
   - Temperature: `34.1–34.5 °C` (`0.4 °C` peak-to-peak band)
   - TX Bias: `11 mA` (zero drift, no APC runaway)
   - TX Power: `+2.3 dBm` (steady)
   - RX Power: `-23.0 dBm` (steady)
2. **Clean optics during active flapping:** During the 2026-12-28 A/B flap run (`115` deregistrations, `88` `oam_lost`, `rpt0/gate0 = 0.992`), RX power (`-22.2 dBm`) and TX power (`+2.3 dBm`) remained stable with `0` FEC and `0` CRC8 errors ([`16-2026-12-28-ab-test-and-ctc-0061.md`](16-2026-12-28-ab-test-and-ctc-0061.md)).
3. **Architectural separation:** GN25L95 is a purely analog burst-mode laser driver and limiting post-amplifier with on-chip APC/Auto-ER loops and SFF-8472 I2C diagnostics. It has no EPON MPCP state machine, no GATE/REPORT framing logic, and no `MPCP_TIMEOUT_IMS` timer; burst timing is keyed directly by the RTL9603D PON MAC/SerDes.

---

## 6. Host Boundary Test Coverage

[`tools/test_gn25l95_audit.c`](../../tools/test_gn25l95_audit.c) was expanded with explicit SFF-8472 datasheet and live-envelope boundary checks (`test_sff8472_temp_vcc_bounds()` and `test_sff8472_bias_power_bounds()`):

- **Temperature:** `-40 °C` (`0xd800`), `0 °C` (`0x0000`), `+32.7 °C` (`0x20b3`/`0x20b4`), `+40.1 °C` (`0x281a`), `+85 °C` (`0x5500`), `+127.996 °C` (`0x7fff`), `-128.000 °C` (`0x8000`), plus formatted `a2_show` string checks.
- **VCC:** `0` (`0x0000`), live `3.268 V`–`3.276 V` (`32680`–`32760`), nominal `3.300 V` (`33000`), max `0xffff` (`6554 mV`).
- **TX Bias:** `0`, live `9–11 mA` (`4500`–`5500`), driver ceiling `40 mA` (`20000`), max `0xffff` (`131 mA`).
- **TX/RX Power:** `0 uW` (`-999` sentinel), `5 uW` (`raw = 50`, `-23.0 dBm` live RX), `1708 uW` (`raw = 17080`, `+2.3 dBm` live TX), `0xffff` raw (`6554 uW`, `+8.2 dBm`), and `0xffff uW` (`+18.2 dBm`).

---

## 7. References

- Semtech GN25L95 Product Page: <https://www.semtech.com/products/signal-integrity/laser-drivers-transceivers/gn25l95>
- Semtech PCN-000454 (`GN25L95C` A01 -> A02, 2017-10-10): <https://www.mouser.com/PCN/Semtech_Corporation_PCN_000454_GN25L95C_A02_061017.pdf>
- Semtech GN25L95 Datasheet (Datasheet4U listing): <https://datasheet4u.com/datasheets/SEMTECH/GN25L95/837145>
- Semtech GN25L95 Datasheet (Datasheet4U download page): <https://datasheet4u.com/download/837145/GN25L95.html>
- Semtech GN25L95 Datasheet (Datasheet4U PDF): <https://datasheet4u.com/pdf/837145/GN25L95.pdf>
- OpenXPON GN25L95 Datasheet Mirror (PDF): <https://openxpon.confiabits.com/chip/GN25L95/chip-gn25l95.pdf>
