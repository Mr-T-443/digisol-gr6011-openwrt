# Worker 3 (Round 9 — Phase 3 `v31`): `/dev/rtkfxs0` Glue + `_IOWR` Fix + `rtkfxs_selftest`/`baresip` Package

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-rtkfxs-chardev/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Implementation + verification in `~/gr6011-workers/w3-rtkfxs-chardev/REPORT.md`. Push to branch **`feat/phase3-v31-rtkfxs-drv`** (branched from `origin/feat/phase3-fxs-pcm @ 9801c8c`). Never push to `master`.
> **File ownership:**
> - `openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h`
> - `tools/rtkfxs_selftest.c` and `tools/test_rtkfxs_selftest.c`
> - NEW `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_rtkfxs.c`
> - NEW `openwrt-port/target/linux/realtek/patches-6.18/836-misc-add-rtl9603d-rtkfxs.patch`
> - Minimal OpenWrt package Makefile for `rtkfxs-selftest` (under `openwrt-port/package/utils/rtkfxs-selftest/`) + concise `docs/BSNL-FXS-BARESIP.md` update if needed.
> - **Do NOT touch** `rtl9603d_pcm.c`, `rtl9603d_dxs.c`, or `dxs_proto.{h,c}` (owned by `w1`/`w2`). Define the exact weak/registration hooks per `docs/analysis/11-phase3-integration-contract.md` so the coordinator can bind `w1`+`w2` cleanly in one pass!
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, SIP credentials, passwords, or blobs in any committed file.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Reference Contract
Read `docs/analysis/11-phase3-integration-contract.md` first — follow its exact locking order, callbacks, firmware loading rules, safety timeouts, and `64 MiB` DDR2 RAM budget.

## Your Tasks
1. **Fix `RTKFXS_IOC_SELF_TEST` direction bit (`_IOW` -> `_IOWR`):**
   - Update `include/uapi/linux/rtkfxs.h:185` (`_IOW` -> `_IOWR`).
   - Verify `tools/rtkfxs_selftest.c` and `tools/test_rtkfxs_selftest.c` compile and pass with the new encoded cmd number (`sizeof(struct rtkfxs_selftest) == 16` unchanged).
   - Also check MIPS32r2 BE freestanding ABI (`clang --target=mips-linux-gnu` if available, plus `static_assert` size/offset checks).
2. **Write `drivers/misc/rtl9603d_rtkfxs.c` + `patches-6.18/836-misc-add-rtl9603d-rtkfxs.patch`:**
   - Single-open misc char device **`/dev/rtkfxs0`** (`MISC_DYNAMIC_MINOR`, mode `0600` or root-only).
   - **Export clean registration API** (`rtl9603d_rtkfxs_register_pcm()` / `unregister_pcm()` and `rtl9603d_rtkfxs_register_dxs()` / `unregister_dxs()`, plus a clean shared header `drivers/misc/rtl9603d_rtkfxs.h`) matching `struct rtl9603d_pcm_ops` and `struct rtl9603d_dxs_ops` in `11-phase3-integration-contract.md` — **zero** symbol cycles and builds cleanly even before `w1`/`w2` bind (returns `-ENODEV` gracefully when unbound!).
   - **Strict 6-level lock hierarchy** (`ioctl_mutex` → `dxs->lock` → `pcm->lock` → `fsm_lock` → `dma_lock` → `wq.lock`):
     - Zero `copy_from_user()`/`copy_to_user()`, `request_firmware()`, or sleeping calls under `fsm_lock`/`dma_lock`.
     - Snapshot structs to stack before `copy_to_user()`.
   - **All 6 fixed-size ioctls (`'F'` `0x01..0x06`)** wired through `fxs_fsm_step()`:
     - Single-open (`-EBUSY` on 2nd open).
     - `read()`/`write()` `160 B` (`10 ms` @ `8 kHz` S16 linear mono), non-blocking + blocking + `poll()` (`POLLIN`/`POLLOUT`/`POLLPRI`).
     - Polled `delayed_work` (`20–50 ms`) for DXS event/cal-timeout tick (`5000 ms` -> `FAULT` + `LF_DISABLED` + `POLLPRI`).
     - Hard ring cap (`<= 10000 ms`), off-hook ring-trip (`RINGING -> CONNECTED`), and `release()` always forces ring OFF & loopback OFF if userspace exits/crashes mid-ring!
     - `remove()` follows exact safe teardown order (`removing=true`, `cancel_delayed_work_sync` outside `ioctl_mutex`, force `LF_DISABLED`, stop PCM, `misc_deregister`).
   - Add `CONFIG_REALTEK_RTL9603D_RTKFXS` (`default n`, or `depends on REALTEK_RTL9603D_PCM && REALTEK_RTL9603D_DXS`) in `836-misc-add-rtl9603d-rtkfxs.patch`. Keep `834 + 835 + 836` applying cleanly in order via `git apply --check`!
3. **Add OpenWrt package Makefile for `rtkfxs-selftest`:**
   - Clean, minimal `openwrt-port/package/utils/rtkfxs-selftest/Makefile` building `tools/rtkfxs_selftest.c` against `uapi/linux/rtkfxs.h` (zero external deps beyond libc).
   - Provide a short snippet for minimal `baresip` config options (`g711`, `account`, `menu`, `stdio`, no video/ALSA/TLS/SRTP) fitting the `64 MiB` RAM budget in `docs/BSNL-FXS-BARESIP.md` (no hardcoded creds!).
4. **Host verification & tests:**
   - Write a small host unit test (`tools/test_rtkfxs_chardev_logic.c`) verifying single-open/refcount, ioctl validation (bad size, bad state, ring cap `0`/`10001`), `release()` cleanup mid-ring, unbound `-ENODEV`, and `POLLPRI` fault/timeout paths.
   - Keep CC ≤ 10 per function (`lizard -C 10`), zero warnings under `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (note kernel functions specifically!) + ASan/UBSan + `cppcheck`.
   - Verify zero duplicate `DEFINE_SHOW_ATTRIBUTE` / `*_open` symbols and valid MIPS32 format specifiers (`%zu`, `%u`, `(u32)` casts).
5. Push **`feat/phase3-v31-rtkfxs-drv`** and write `~/gr6011-workers/w3-rtkfxs-chardev/REPORT.md`.
