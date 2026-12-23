# Worker 3 (`w3-v40-live-docs`) — Record `v40` `pass=1` (`998/1000`) & Handset Test Guide

**Isolation:** Work ONLY in `~/gr6011-workers/w3-v40-live-docs/repo/` (branch `feat/phase3-v40-live-docs` from `origin/feat/phase3-fxs-pcm @ 5ef60c6`). Do NOT edit `~/routerv1`, do NOT push to `master`/`feat/phase3-fxs-pcm`, do NOT compile OpenWrt.

**PRIVACY RULE (STRICT):** Public repo! Never mention private repos, self-hosted runners, internal hostnames, proxy IPs, `/home/` paths, full MACs, public IPs, or proprietary coeff bytes.

**Owned files:**
- `docs/PHASE3-LIVE-BENCH.md`
- `docs/CHANGELOG-AND-NEXT-STEPS.md`
- `docs/BSNL-FXS-BARESIP.md`

**Task:**
1. Record live **`v40` (`5ef60c6`)** bench results (CI `51297292119`, **`12m56s`**, down from `26m58s`):
   - `fw_dl` auto-skipped ROM `mode=2` (`POST_FW_ALIVE=OK`), **`bbd_cal standby` passed in `190 ms`** (`cal_done=1`, `dcdc_ok=1`, `sdd_opmode=0x02`).
   - **LIVE `1 kHz` AUDIO `pass=1`!** `ACTIVE`, `PCM_IF=c701`, `PCM_CH=80` (`tx=0, rx=0`), `LOOP=0`: `swap_1khz_pm=998/1000`, `swap_peak=5120`, `raw_peak=250`, `byteswap_rec=1` (`rx_sample_hex=0012 0011 0006 00f6 00ec 00ee 00f9 0009`).
   - `s=0001` gave `swap_peak=17664` (RX caught low byte on slot 1); `rx=01` gave all `0x0000`.
   - Note minor cosmetic `mbx_cap0=0x7b` regression + `v41` fixes (`byteswap_rec=1` lane shift, `cb=80` default, CI `i2c-tools` Python/BlueZ bloat removal).
2. Add a short, clear **1-Minute Analog Handset Test Checklist** in `docs/BSNL-FXS-BARESIP.md` (plug RJ11 phone -> `rtkfxs_selftest --status`, `--rx-probe`, hook/flash detect, `400 Hz` BSNL dial tone, DTMF `0-9 * #`, `<= 3 s` `25 Hz` ring test + ring-trip, `gr6011-voip-setup --lan-test` offline SIP call, then final `laser=1` coexistence check).

**Checks:** Internal link check, privacy grep, commit & push `feat/phase3-v40-live-docs`. Write report to `~/gr6011-workers/w3-v40-live-docs/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
