# Worker 3 (Round 6 — Phase 3 `v29/v30`): `dxs_proto` + `fxs_fsm` + `/dev/rtkfxs0` Integration Spec & Stage 4–7 Harness

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-rtkfxs-plan/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Full report in `~/gr6011-workers/w3-rtkfxs-plan/REPORT.md`. Push to branch **`feat/phase3-v29-rtkfxs-plan`** (branched from `origin/feat/phase3-fxs-pcm @ a83a81c`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- `v28` (`a83a81c`) is LIVE on GR6011 alongside BSNL FTTH EPON (`state up`, `LLID <ASSIGNED_LLID>`, `dereg=0`).
- `w1-pcm-fix` owns `rtl9603d_pcm.c` (fixing the `rx_ok=8683`/`tx_ok=0` PCM IRQ storm).
- `w2-dxs-hwspi` owns `rtl9603d_dxs.c` (dedicated `0x18009000` VoIP HW SPI master + read-only `DUSLIC XS` ID probe).
- We need the **glue + userspace self-test tool** ready so the moment `v29` passes PCM loopback + `DUSLIC XS` chip ID, **`v30`** jumps straight to `fw_dxs-2.1.3.bin` + `IBB12_R600.BIN` + hook/dialtone/ring/`baresip`!

## Your Tasks
1. **Write a tiny, dependency-free userspace test tool `tools/rtkfxs_selftest.c`:**
   - Opens `/dev/rtkfxs0`, queries `RTKFXS_IOC_GET_STATUS`, verifies `fw_loaded` / linefeed / fault state.
   - Modes: `--status`, `--loopback` (1 kHz self-test), `--watch` (prints hook/flash/DTMF/fault events via `poll()`), `--ring-test` (single safe `1 s ON / 2 s OFF`, capped at `3000 ms`, immediately aborts on `OFFHOOK`!).
   - Clean error reporting on missing device / `-ENODEV` / `-EBUSY` / `-EPERM`.
   - Zero hardcoded SIP creds, zero blobs.
2. **Write `docs/analysis/11-phase3-integration-contract.md`:**
   - Exact clean contract linking `rtl9603d_pcm` (`w1`) ↔ `rtl9603d_dxs` (`w2`) ↔ `fxs_fsm` ↔ `/dev/rtkfxs0` char dev (`rtkfxs.h`).
   - Specify locking order (no deadlock between `pcm` ISR, `dxs` SPI mutex, and `fxs_fsm` lock), `request_firmware("dxs/fw_dxs-2.1.3.bin")` + `request_firmware("dxs/IBB12_R600.BIN")` staging/SHA-256 checks, `5 s` cal timeout → `FAULT`, and `10 s` ring cap → `IDLE`.
   - Confirm **`baresip` RAM budget** on live `v28` numbers (`21.8 MiB` free / `14.0 MiB` available out of `50.9 MiB` usable on `64 MiB` DDR2).
3. **Verify:** `gcc`/`clang -Wall -Wextra -Werror -Wformat=2 -Wconversion -Wshadow -std=c11 -fsanitize=address,undefined` on `tools/rtkfxs_selftest.c`, `lizard -C 10`, `cppcheck`.
4. **Do NOT** commit `fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`, dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`. Never modify `master`, `rtl9603d_pcm.c`, or `rtl9603d_dxs.c`.
