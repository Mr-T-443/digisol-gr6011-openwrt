# Worker 3 (`w3-v39-live-docs`) — Record `v39` Milestone (`bbd_cal standby=PASS`, `/dev/rtkfxs0`)

**Isolation:** Work ONLY in `~/gr6011-workers/w3-v39-live-docs/repo/` (branch `feat/phase3-v39-live-docs` from `origin/feat/phase3-fxs-pcm @ 9ca320c`). Do NOT edit `~/routerv1`, do NOT push to `master`/`feat/phase3-fxs-pcm`, do NOT compile OpenWrt.

**PRIVACY RULE (STRICT):** Public repo! **NEVER** mention private backup repo, self-hosted runner details, proxy IPs, hostnames, usernames, passwords, `/home/` paths, full MACs, public IPs, or proprietary firmware/coeff bytes!

**Owned files:**
- `docs/PHASE3-LIVE-BENCH.md`
- `docs/CHANGELOG-AND-NEXT-STEPS.md`
- `docs/analysis/10-phase3-dxs-spi-protocol.md`

**Task:** Record the **`v39` (`9ca320c`) live silicon milestone** (concise, accurate, public-safe):
- Built on GitHub Actions `51290930746` in **`15m23s`** (down from `26m58s`; `fxs_fsm.{h,c}` `__KERNEL__` guard fix in `9ca320c`).
- `/dev/rtkfxs0` (`0600`, single-open, `pcm=1 dxs=1`) registered cleanly on first boot; `rtkfxs_selftest --status` passed passively with zero DMA churn.
- Root cause of `v38` hang isolated: `fw_dl` left `0x8600e60c` dead (`POST_FW_ALIVE=FAIL`). Skipping `fw_dl` (`w20 0000` + `w06 0084`) made ALL 6 BBD TLVs (`1001`, `1020`, `1003`, `1005`, `1008`, `1009`) + RMW readbacks pass with `ALIVE_AFTER_*=OK`.
- **`bbd_cal standby` PASSED in `198 ms` on live silicon!** SDD transitions `0x06 -> 0x00 -> 0x02` (`fw_state=cal-done`, `linefeed=standby`, `cal_done=1`, `dcdc_ok=1`, `dcdc_fault=0`, `fault_latched=0`, `bus_wedged=0`).
- `ACTIVE` (`sdd_opmode=0x03`) delivered live non-zero PCM RX samples (`raw_peak=255`, `0x00ff/0x0000` 1-LSB idle floor across `edge`/`xof`/`rof`/`ch` sweeps); `v40` fixes `fw_dl` & `1 kHz` loopback direction/framing.

**Checks:** Internal link check, privacy grep, commit & push `feat/phase3-v39-live-docs`. Write report to `~/gr6011-workers/w3-v39-live-docs/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
