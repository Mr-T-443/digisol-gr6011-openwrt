# Worker 3 (Round 5 — Phase 3): `/dev/rtkfxs0` UAPI, Safety FSM & `gr6011-fxs-check` + VoIP Stack Plan

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-voip-pkg/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Full report in `~/gr6011-workers/w3-voip-pkg/REPORT.md`. Push changes to branch **`feat/phase3-fxs-uapi`** (branched from `origin/feat/phase3-fxs-pcm @ cebf39c`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- Phase 1 & Phase 2 are 100% DONE (`v27` live on BSNL FTTH EPON, `101 Mbps`, `ERR: 0`, `22.9 MiB` free RAM on `64 MiB` DDR2).
- `w1-pcm-dma` owns `rtl9603d_pcm.c` (PCM DMA + `IO_MODE_EN` + `gpio0-5`).
- `w2-dxs-spi` owns the `DUSLIC XS` SPI/mailbox protocol & `request_firmware()` loader.
- You own the **shared `/dev/rtkfxs0` UAPI contract**, the **explicit safety state machine** (`DISABLED -> PROBING -> CALIBRATING -> IDLE -> OFFHOOK -> DIALTONE -> CONNECTED -> RINGING -> FAULT`), **India/BSNL tone definitions (`400 Hz` dial tone, `400 Hz` ringback/busy, `25 Hz` ring)**, and the **`gr6011-fxs-check` bench script + `baresip` config template**.

## Your Tasks
1. **Create `openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h`:**
   - Minimal, clean, ABI-checked (`_Static_assert`s for MIPS32r2 BE + x86_64 host) interface for `/dev/rtkfxs0`:
     - `read`/`write`: 160-byte 10 ms 8 kHz 16-bit linear PCM frames (single channel).
     - `poll`: `POLLIN`/`POLLOUT`/`POLLPRI` (hook/DTMF/fault events).
     - `ioctl`: `RTKFXS_IOC_GET_STATUS`, `SET_LINEFEED` (safe enum), `SET_RING` (with hard kernel-enforced max burst ms cap `<= 10000`!), `GET_EVENT` (on-hook, off-hook, hook-flash, DTMF `0-9*#ABCD`, fault), `SET_PCM_FMT`, `SELF_TEST` (1 kHz loopback).
2. **Create a clean, reusable `fxs_fsm.h`/`fxs_fsm.c` + comprehensive adversarial unit tests:**
   - Explicit state enum (`RTKFXS_ST_*`) + deterministic transition table (no scattered booleans!).
   - Enforces every safety limit:
     - Never enters `RINGING` if `OFFHOOK` (instant ring-trip back to `CONNECTED`!).
     - Hard `5000 ms` `CALIBRATING` timeout → `FAULT` (`LINEFEED_DISABLED`).
     - Hard `10000 ms` `RINGING` total burst cap → `IDLE`.
     - Invalid events/transitions rejected cleanly without changing state or crashing.
     - 32-bit monotonic `ms` wraparound torture test (`UINT32_MAX - 5` → rollover across `0`!).
   - Generate randomized state-machine fuzz sequences (≥100,000 iterations, deterministic seed) verifying zero invalid states, zero deadlocks, and safe recovery from `FAULT`.
3. **Create `openwrt-port/target/linux/realtek/base-files/usr/sbin/gr6011-fxs-check` & `docs/BSNL-FXS-BARESIP.md`:**
   - Read-only `gr6011-fxs-check` summary (PCM debugfs `status`/`regs`, `IO_MODE_EN` `BIT(12)` check, `SDS_CFG` check, `gpio` conflict check, `/lib/firmware/dxs/` SHA-256 presence check, `i2cdetect` `GN25L95` check, `baresip` status).
   - Minimal **`baresip` config template** for `64 MiB` DDR2 (India `400 Hz` dial tone, `PCMA`/`PCMU` codec, **NO hardcoded SIP passwords/numbers**, note RAM budget vs `oamd` + `dnsmasq` + `pppd`!).
4. **Verify:** host `gcc`/`clang -Wall -Wextra -Werror`, `clang` MIPS32r2 BE `_Static_assert` ABI check if available, `lizard` (CC ≤ 10), `cppcheck`, `sh -n`.
5. **Do NOT** commit `fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`, dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`.
