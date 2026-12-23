# Worker 1 (`w1-v38-docs`) — Update Docs for `v36`–`v38`

**Isolation:** Work ONLY in `~/gr6011-workers/w1-v38-docs/repo/` (clone/checkout `origin/feat/phase3-fxs-pcm` @ `c49e9ef` into new branch `feat/phase3-v38-docs`). Do NOT edit `~/routerv1`, do NOT push to `master` or `feat/phase3-fxs-pcm`, do NOT compile OpenWrt, do NOT touch live hardware.

**Owned files (edit ONLY these):**
- `docs/PHASE3-LIVE-BENCH.md`
- `docs/CHANGELOG-AND-NEXT-STEPS.md`
- `docs/analysis/10-phase3-dxs-spi-protocol.md`

**Task:** Record verified live `v36`–`v37` results and `v38` (`4c19249`) stock wire fixes cleanly (zero secrets, zero local `/home/` paths, zero MACs/IPs/LLIDs, zero proprietary coeff bytes):
1. **`v36` (`624d4e4`) live (`laser=0`, empty RJ11):**
   - `echo_test=OK`, `fw_dl=OK` (`fw_ver=0x02010300`, `fw_mode=2`, `fw_sec=3768`, `fw_chunks=942`), `bbd_cal safe=OK` (all 6 TLVs, `21` frames, `bus_wedged=0`).
   - `bbd_cal standby`: uploaded all 6 TLVs cleanly without wedge, timed out after 5 s in provisional `wait_outbox_timeout` (`r18=0x0010`, latched `POWER_DOWN`).
   - Async `CAP0` printed `09 00 e2 08 00 00 00 01 80 81 00 00` but `read_caps()` wrongly polled `0x86000304`.
2. **`v37` (`1b87183`) live (`laser=0`, empty RJ11):**
   - Fixed `SYS_CFG` (`06 00 e8 04 00 00 00 4c`), `PCM_IF` (`06 00 00 04 c7 01 00 00`), `PCM_CH` (`06 00 01 04 80 00 <rx> <tx>`), `PCM_LOOP` (`06 00 04 04 00 00 00 01`), linefeed (`01 00 07 04 00 <opmode> 00 00`), SDD cal poll (`09 00 24 04 ... 05`), and async `CAP0` (`cap0=0x00000001 cap1=0x80810000`, `hw_rev=0x0001`, fixed!).
   - `bbd_cal safe=OK`, `dxs_loop` in `POWER_DOWN` stayed `raw_peak=0`; `bbd_cal standby` timed out (`cal_sdd_timeout`, `sdd_opmode=0x00`, `reg18=0x0010`).
   - Confirmed `pcm_off` triggers the `0xf1f1` wedge (`bus_wedged=0` while `pcm_on` stays active; turning `pcm_on` back on shifted to `0x0000`).
3. **`v38` (`4c19249`) changes (CI build running via GitHub Actions `c49e9ef`, pending live flash):**
   - `0x1005` RMW (`0x81000414 -> 0x01000414`) with exact stock nibble/bit merge.
   - `0x1003` skips `out[20..21]=0x00,0x00`, maps `p[18..19]->out[22..23]`.
   - `0x1008`/`0x1009` RMW (`0x81000608`/`0x81000c08` before write), stock tag order (`1001,1020,1003,1005,1008,1009`).
   - Added `mbx_raw` (`0600`, ring opcode `0x01` blocked) for live mailbox inspection without rebuilds.
   - CI switched back to GitHub Actions (`c49e9ef`, auto-pruned within 10 GB cap, FXS packages staged, stamp mtime alignment).
   - Add concise `v38` live checklist + next step (`CONFIG_REALTEK_RTL9603D_RTKFXS=y` once `dxs_loop` `1 kHz` passes).

**Checks:** Verify internal markdown links exist, run privacy grep (no `/home/`, full MAC, public IP, password, or coeff hex dumps), commit and push `feat/phase3-v38-docs`. Write report to `~/gr6011-workers/w1-v38-docs/REPORT.md`.

**Reply rule:** Respond in **MAX 3 short lines**: `STATUS`, `BRANCH` + SHA, `REPORT` path.
