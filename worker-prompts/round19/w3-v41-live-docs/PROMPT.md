# Worker 3 (`w3-v41-live-docs`) — Record `v41` `loopback=PASS (998/1000)` & Phone Test Results

**Isolation:** Work ONLY in `~/gr6011-workers/w3-v41-live-docs/repo/` (branch `feat/phase3-v41-live-docs` from `origin/feat/phase3-fxs-pcm @ c5d48f1`). Do NOT edit `~/routerv1`, do NOT push to `master`/`feat/phase3-fxs-pcm`, do NOT compile OpenWrt.

**PRIVACY RULE (STRICT):** Public repo! Never mention private repos, self-hosted runners, internal hostnames, proxy IPs, `/home/` paths, full MACs, public IPs, or proprietary coeff bytes.

**Owned files:**
- `docs/PHASE3-LIVE-BENCH.md`
- `docs/CHANGELOG-AND-NEXT-STEPS.md`

**Task:** Record verified live **`v41` (`c5d48f1`)** results cleanly:
- CI cache slimmed from `4.80 GB` → `1.80 GB` (`tc-v3`/`dl-v2`/`feeds`/`ccache`, C-only `i2cdetect` verified at `/usr/sbin/i2cdetect`, zero Python 3/BlueZ/GLib2/OpenSSL!). Note `v41` was the one-time cold `tc-v3` rebuild (`44m28s`).
- `rx_byteswap=1` fixed lane alignment: **`1khz_nb_lin` `pass=1`, `byteswap_rec=0`, `raw_peak=5120`, `raw_1khz_pm=998/1000`** (`1200 1100 0600 f600 ec00 ee00 f900 0900`), zero manual `mbx_raw` pokes.
- **`rtkfxs_selftest --loopback` via `/dev/rtkfxs0`: `PASS`** (`tone_hz=1000 peak_amp=8192 energy_share_pm=998 threshold_pm=995`).
- **`rtkfxs_selftest --rx-probe`**: `rx_frames=8 raw_peak=5120`.
- **Real 2012 analog phone base plugged in (`laser=0`, safe DC `STANDBY`, `dcdc_ok=1`):**
  - Live **`hook_events: 0 → 2 → 15`** (detected real hook/button presses, `reg10=0x0801`, `last_sdd=0x11`).
  - **`rtkfxs_selftest --tone dial`**: `freq_hz=400 ms=2000 frames=200 peak_amp=4096 status=DONE`.
- Track remaining `v42` items: `cap0` display preservation, `<= 2.5 s` capped `25 Hz` ring burst, `rtkfxs_selftest --status` live telemetry sync, idle overrun counter fix, `baresip` opt-in LAN call, and final `laser=1` coexistence test.

**Checks:** Internal link check, privacy grep, commit & push `feat/phase3-v41-live-docs`. Write report to `~/gr6011-workers/w3-v41-live-docs/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
