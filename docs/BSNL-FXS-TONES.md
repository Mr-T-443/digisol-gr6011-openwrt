# India / BSNL FXS Tone & Ring Cadence Specification (`TEC` / `ITU-T E.180`)

Reference profile for the **DIGISOL DG-GR6011** `/dev/rtkfxs0` FXS port (`8 kHz` mono, `16-bit` signed linear PCM, `160 B` / `10 ms` frames). Presets are implemented with zero floating-point math in `drivers/misc/fxs_fsm.{h,c}` and mirrored (with bit-exact unit-test parity) in standalone `tools/rtkfxs_selftest.c`.

> **Safety reminder:** Ringing energizes the RJ11 tip/ring pair with high-voltage AC (`~50–70 Vrms`, single handset `REN <= 1`). Kernel `fxs_fsm` enforces a hard `RTKFXS_MAX_RING_BURST_MS = 10000 ms` cap; `rtkfxs_selftest --ring-test` caps a single burst to `<= 3000 ms`, refuses non-`IDLE` states, prints a warning banner, and sends `enable=0` on `OFF_HOOK`, `FAULT`, `RING_DONE`, or `SIGINT`/`SIGTERM`.

---

## 1. India / BSNL Call-Progress Tones (`ITU-T E.180` / `TEC` / `TONE_OF_COUNTRY=13`)

| Tone / Preset | `fxs_fsm.h` Symbol | Frequency | Cadence (`ON1 / OFF1 / ON2 / OFF2`) | Cycle | Notes |
|---|---|---|---|---:|---|
| **Dial tone** | `fxs_tone_india_dial` | `400 Hz` (`±25 Hz` tol.) | Continuous (`0 / 0 / 0 / 0 ms`) | — | Single-tone `400 Hz` per India `E.180` / stock `rtkfxs.h` (`RTKFXS_IN_DIAL_TONE_HZ`). Default `-18 dBFS` (`peak = 4096`). |
| **Ringback (Ringing tone)** | `fxs_tone_india_ringback` | `400 Hz` (`±25 Hz` tol.) | `400 / 200 / 400 / 2000 ms` | `3000 ms` | Classic double-pulse Indian ringback cadence. |
| **Busy tone** | `fxs_tone_india_busy` | `400 Hz` (`±25 Hz` tol.) | `750 / 750 / 0 / 0 ms` | `1500 ms` | Equal on/off cadence (`RTKFXS_IN_BUSY_ON_MS` / `OFF_MS`). |
| **Congestion / Reorder** | `fxs_tone_india_congestion` | `400 Hz` (`±25 Hz` tol.) | `250 / 250 / 0 / 0 ms` | `500 ms` | Fast busy / network congestion per `TEC` / `E.180` India profile. |
| **Bench loopback** | `fxs_tone_bench_1khz` | `1000 Hz` | Continuous (`0 / 0 / 0 / 0 ms`) | — | Matches `rtl9603d_pcm` `1 kHz` loopback (`peak = 8192`). |

*Note on ITU-T E.180 legacy variants:* Older Indian crossbar/analog exchanges occasionally used `400 Hz` amplitude-modulated at `25 Hz` or `400 Hz` `375/375 ms` busy; modern BSNL NGN/FTTH (`VOIP_TBL.TONE_OF_COUNTRY=13`, matching `uapi/linux/rtkfxs.h`) uses plain `400 Hz` with the cadences above.

---

## 2. India / BSNL Ring Signal & `struct rtkfxs_ring_req` Mapping

| Parameter | `fxs_cadence_india_ring` (Full Double-Burst) | `uapi/linux/rtkfxs.h` Macros | `rtkfxs_selftest --ring-test` Default |
|---|---|---|---|
| Frequency | **`25 Hz`** (`RTKFXS_MIN..MAX` = `16..50 Hz`) | `RTKFXS_IN_RING_FREQ_HZ = 25` | `25 Hz` |
| Double-burst cadence | **`400 ms ON / 200 ms OFF / 400 ms ON / 2000 ms OFF`** | `ON=1000, OFF=2000` (single-pair fallback) | `duration_ms = 3000`, `cadence_on_ms = 400`, `cadence_off_ms = 200` |
| Cycle length | `3000 ms` | `3000 ms` | `<= 3000 ms` hard-capped single burst |

Because `struct rtkfxs_ring_req` (`24 B` frozen ABI) exposes a single `(cadence_on_ms, cadence_off_ms)` pair, `rtkfxs_selftest --ring-test` sends:

```c
struct rtkfxs_ring_req req = {
	.enable = 1U,
	.duration_ms = 3000U,    /* hard cap <= 3000 ms (kernel cap: 10000 ms) */
	.freq_hz = 25U,          /* India / BSNL 25 Hz */
	.cadence_on_ms = 400U,   /* 400/200/400/2000 ms double-burst cycle */
	.cadence_off_ms = 200U,
	.reserved = 0U,
};
```

When full 4-phase ringing is wired in the kernel `DUSLIC XS` backend (`v34+`), use `fxs_cadence_india_ring` directly so the second `OFF` interval lasts `2000 ms` rather than repeating `400/200 ms`.

---

## 3. Q14 Fixed-Point PCM Tone Generator (`libm`-Free)

At `8000 Hz` sample rate, both target frequencies divide evenly into integer periods with zero phase drift:

- **`400 Hz`**: exact period = **`20` samples** (`8000 / 400 = 20`).
- **`1000 Hz`**: exact period = **`8` samples** (`8000 / 1000 = 8`).

Each sample uses truncated Q14 scaling (`((int32_t)q14 * (int32_t)peak_amp) / 16384`):
- Peak output never exceeds `peak_amp` (safe up to `32767`, zero `int16_t` / `int32_t` overflow).
- Dual-tone requests average `(s1 + s2) / 2` before scaling so combined amplitude stays bounded by `peak_amp`.
- Verified DFT tone purity: `~1000‰` for both `400 Hz` and `1000 Hz` (`tools/test_fxs_fsm.c` asserts `>= 990‰` for `400 Hz`, `>= 995‰` for `1000 Hz`, exact `0` on off-cadence intervals, and zero overflow across `1,000,000` samples).

---

## 4. End-to-End Handset Selftest Commands

```sh
# 1. Status & read-only checks
rtkfxs_selftest --status
rtkfxs_selftest --loopback

# 2. Audible tone checks (after linefeed=ACTIVE; 100..5000 ms, Ctrl-C safe)
rtkfxs_selftest --tone dial --ms 2000
rtkfxs_selftest --tone ringback --ms 3000
rtkfxs_selftest --tone busy --ms 3000
rtkfxs_selftest --tone congestion --ms 2000
rtkfxs_selftest --tone 1khz --ms 1000

# 3. Single capped RJ11 ring burst (state must be IDLE; REN <= 1)
rtkfxs_selftest --ring-test

# 4. Monitor hook / flash / DTMF / fault events
rtkfxs_selftest --watch
```

Zero SIP credentials, zero firmware blobs, and zero device-specific identifiers are stored in this document or in `rtkfxs_selftest`.
