# Worker 3 (Round 13 — Phase 3 `v35`): Fix Host Test Harness & Dry-Verify `834+835+836` + `RTKFXS=n/y` Build Matrix

> **Priority rule:** Make it **WORK FIRST** — fix real compile/test gaps, zero optimization fluff.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-rtkfxs-check/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w3-rtkfxs-check/REPORT.md`. Push to branch **`feat/phase3-v35-rtkfxs-check`** (branched from `origin/feat/phase3-fxs-pcm @ add0b3c`). Never push to `master`.
> **File ownership:** ONLY `tools/test_rtkfxs_baresip_e2e.c` and `tools/test_baresip_rtkfxs.c` (plus `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_rtkfxs.h` ONLY if a missing include guard / `#ifdef __KERNEL__` is found). Do NOT touch `rtl9603d_dxs.c`, `dxs_proto.*`, `rtl9603d_pcm.c`, `phase1.patch`, `Makefile`, or `docs/`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, SIP creds, passwords, hostnames, usernames, or blobs.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Context
When the coordinator ran host checks on `d6650fc`, two tests needed special compile invocations not obvious from a quick `gcc` call:
1. `tools/test_rtkfxs_baresip_e2e.c` failed with missing `uapi/linux/rtkfxs.h` / `s16` / `u32` / `u8` when compiled with plain `-I` paths (verify self-contained kshim or exact documented 1-line command!).
2. `tools/test_baresip_rtkfxs.c` aborted at line 148 (`Assertion 'fd == MOCK_FD' failed`) without `-Wl,--wrap=...`!

## Tasks
1. **Verify & make both tests trivially runnable with a single clean documented command** (or minimal self-contained header fix, zero behavior weakening!). Add the exact 1-line compile+run comment at the top of each test file if special flags are required.
2. **Dry-check OpenWrt patch series `834 + 835 + 836` + `phase1.patch` (read-only!):**
   - Confirm all 4 patches apply cleanly in order on `Linux 6.18` `Kconfig`/`Makefile` (and verify `CONFIG_REALTEK_RTL9603D_RTKFXS` stays `is not set` until live `bbd_cal` + `dxs_loop` pass).
   - Run call-before-definition scan across `rtl9603d_pcm.c`, `rtl9603d_rtkfxs.c`, and `fxs_fsm.c` (matching the catch that fixed `v34`!).
3. **Run `lizard -C 10`, `cppcheck`, `gcc` & `clang` (`-Werror -Wformat=2 -Wframe-larger-than=256`, ASan+UBSan)** on both tests + confirm zero privacy leaks.
4. Push **`feat/phase3-v35-rtkfxs-check`** and write `~/gr6011-workers/w3-rtkfxs-check/REPORT.md`.
