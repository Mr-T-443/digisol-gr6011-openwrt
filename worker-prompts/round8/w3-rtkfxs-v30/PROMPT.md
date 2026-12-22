# Worker 3 (Round 8 — Phase 3 `v30`): `tools/rtkfxs_selftest.c` + `/dev/rtkfxs0` Integration Contract

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-rtkfxs-v30/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Full report in `~/gr6011-workers/w3-rtkfxs-v30/REPORT.md`. Push to branch **`feat/phase3-v30-rtkfxs`** (branched from `origin/feat/phase3-fxs-pcm @ adb770f`). Never push to `master`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, passwords, or blobs in any committed file.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Context
- `v29` (`adb770f`) is LIVE: `rtl9603d_pcm` hit `100 Hz` TX (fixing RX loopback in `w1`) and `rtl9603d_dxs` got first-try non-blank SPI reads over `0x18009000` (validating + adding opt-in `fw_load` in `w2`).
- Existing building blocks already on `feat/phase3-fxs-pcm`:
  - `include/uapi/linux/rtkfxs.h` (ABI-checked for x86_64 + MIPS32r2 BE).
  - `drivers/misc/fxs_fsm.{h,c}` (200k-fuzz verified safety FSM).
  - `usr/sbin/gr6011-fxs-check` & `docs/BSNL-FXS-BARESIP.md`.

## Your Tasks
1. **Write `tools/rtkfxs_selftest.c`:**
   - Tiny, dependency-free C11 userspace CLI for `/dev/rtkfxs0`:
     - `--status`: `RTKFXS_IOC_GET_STATUS` (state, fw_loaded, linefeed, hook, last_fault, counters).
     - `--loopback`: triggers `RTKFXS_IOC_SELF_TEST` (1 kHz loopback) and prints PASS/FAIL + metrics.
     - `--watch`: `poll()` (`POLLPRI`) event printer for hook/flash/DTMF/fault with clean `SIGINT`/`SIGTERM` exit.
     - `--ring-test`: single safe `1 s ON / 2 s OFF` burst, **hard-capped `<= 3000 ms`**, immediately stops on `OFFHOOK` or `FAULT`!
   - Clean error messages for missing `/dev/rtkfxs0`, `-ENODEV`, `-EBUSY`, `-EPERM`.
   - Zero hardcoded SIP creds, zero blobs.
2. **Write `docs/analysis/11-phase3-integration-contract.md`:**
   - Exact clean glue contract linking `rtl9603d_pcm` (`w1`) ↔ `rtl9603d_dxs` (`w2`) ↔ `fxs_fsm` ↔ `/dev/rtkfxs0` (`rtkfxs.h`).
   - Specify strict **locking hierarchy** (no deadlock across `pcm` ISR spinlock, `dxs` SPI mutex, `fxs_fsm` lock, and char-dev waitqueue), `request_firmware("dxs/fw_dxs-2.1.3.bin")` + `request_firmware("dxs/IBB12_R600.BIN")` runtime checks, `5 s` cal timeout → `FAULT`, `10 s` ring cap → `IDLE`, and exact OpenWrt RAM budget (`~22 MiB` free / `~14 MiB` available out of `~51 MiB` usable on `64 MiB` DDR2).
   - Include a concise `baresip` package build/install snippet (generic, zero creds).
3. **Verify:** `lizard -C 10`, `cppcheck`, `gcc`/`clang -Wall -Wextra -Werror -Wformat=2 -Wconversion -Wshadow -std=c11 -fsanitize=address,undefined` on `tools/rtkfxs_selftest.c` (plus mock-ioctl smoke test or unit test).
4. **Do NOT** touch `rtl9603d_pcm.c` (`w1`), `rtl9603d_dxs.c` (`w2`), `master`, or commit any blobs/dumps/secrets.
