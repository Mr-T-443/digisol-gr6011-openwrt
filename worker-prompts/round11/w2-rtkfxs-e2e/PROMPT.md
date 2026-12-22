# Worker 2 (Round 11 — Phase 3 `v33`): BSNL/India Tone & Ring Cadence + `/dev/rtkfxs0` E2E Test Suite

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-rtkfxs-e2e/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w2-rtkfxs-e2e/REPORT.md`. Push to branch **`feat/phase3-v33-rtkfxs-e2e`** (branched from `origin/feat/phase3-fxs-pcm @ 83f57d4`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/fxs_fsm.{h,c}`, `tools/test_fxs_fsm.c`, `tools/rtkfxs_selftest.c`, `tools/test_rtkfxs_selftest.c`, and NEW `docs/BSNL-FXS-TONES.md` (do NOT touch `rtl9603d_dxs.c`, `dxs_proto.*`, `rtl9603d_pcm.c`, `rtl9603d_rtkfxs.c`, or `phase1.patch`).
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, SIP credentials, passwords, or firmware blobs.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Your Tasks
Prepare the clean, telecom-spec **India/BSNL FXS tone & ring cadence profiles** and end-to-end selftest verification so the moment `DUSLIC XS` `fw_dl` + `bbd_cal` pass live, handset testing works immediately with authentic Indian tones:

1. **India/BSNL Tone & Ring Cadence Reference (`docs/BSNL-FXS-TONES.md`):**
   - Research/verify standard **TEC / ITU-T E.180 India** PSTN tones (continuous `400 Hz` ± 25 Hz dial tone, `400 Hz` 400/200/400/2000 ms double-ringback cadence, `400 Hz` 750/750 ms busy tone, `400 Hz` 250/250 ms congestion/reorder, `25 Hz` ringing 400/200/400/2000 ms burst cadence) and document exact `rtkfxs_ring_req` parameters.
2. **Add clean India/BSNL cadence validation helpers to `fxs_fsm.{h,c}` (zero breaking changes to existing API!):**
   - Keep `RTKFXS_MAX_RING_BURST_MS = 10000`, `RTKFXS_CAL_TIMEOUT_MS = 5000`, and all existing transitions untouched.
   - Add pure `const` preset descriptors (e.g., `fxs_cadence_india_ring`, `fxs_tone_india_dial`, `fxs_tone_india_busy`, `fxs_tone_india_ringback`) and a tiny pure `fxs_pcm_gen_tone_s16()` helper (Q14 fixed-point dual/single sine for `1000 Hz` loopback, `400 Hz` dial tone, `400 Hz` busy/ringback, zero `libm` float dependency!) so `/dev/rtkfxs0` and `rtkfxs_selftest` can play a real BSNL dial tone right after `active` linefeed comes up!
3. **Enhance `tools/rtkfxs_selftest.c` (and `tools/test_rtkfxs_selftest.c`):**
   - Add `--tone dial|busy|ringback|1khz --ms <100..5000>` flag using the exact fixed-point generator (capped `<= 5000 ms`, stops cleanly on `SIGINT`/`SIGTERM`).
   - Add `--ring-test` default India cadence (`400/200/400/2000` capped `<= 3000 ms` single burst, explicit warning banner before energizing RJ11!).
4. **Verification:**
   - Extend `tools/test_fxs_fsm.c` (verify `400 Hz` Q14 DFT energy `>= 990‰`, `1000 Hz` `>= 995‰`, silence on off-cadence, zero overflow across `1,000,000` samples!) and `tools/test_rtkfxs_selftest.c`.
   - Pass `lizard -C 10`, `cppcheck`, `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), and privacy scan.
   - Verify `openwrt-port/package/utils/rtkfxs-selftest/Makefile` staged build still passes with the updated `rtkfxs_selftest.c`!
5. Push **`feat/phase3-v33-rtkfxs-e2e`** and write `~/gr6011-workers/w2-rtkfxs-e2e/REPORT.md`.
