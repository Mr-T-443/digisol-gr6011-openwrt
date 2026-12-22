# Worker 3 (Round 2): Phase 3 FXS/DUSLIC XS Blocker Resolution & Safe Probe

> **Environment:** You are an **API-only LLM worker** with NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-fxs-dxs/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Write full analysis + update summary to `~/gr6011-workers/w3-fxs-dxs/REPORT.md`. Push changes to branch **`feat/phase3-fxs-pcm`** (existing head: `f517e9c0133924a9e2ea131924206c5a95028e3e`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- Branch `origin/feat/phase3-fxs-pcm @ f517e9c` already delivered:
  - 57-register PCM map (`0x18008000..0x180080e0`, GISR `17`).
  - `docs/analysis/08-phase3-fxs-pcm-map.md`.
  - Read-only `rtl9603d_pcm.c` skeleton (`lizard` max CCN 7, `cppcheck` clean, `gcc`/`clang -Werror` pass).
- User wants Phase 3 (FXS / VoIP — MaxLinear DUSLIC XS) ready to test the moment Phase 2 (BSNL EPON) finishes.
- **3 open hardware blockers from Round 1** need resolution before any active PCM/SLIC write is allowed.

## Your Tasks
1. **Resolve the 3 Round 1 Blockers (read-only analysis):**
   - **Blocker A:** Stock `0x801bea30` touches **`0x1b000200`** (`SDS_CFG`!!). Determine exact bitfield/mask it writes and whether it conflicts with EPON (`0x0c`) / GPON (`0x08`) or is gated by chip ID (`0x96030003` vs `RTL9607C`).
   - **Blocker B:** Stock `0x8042274c` pulses **GPIO `35`** (`gpio1-3` = `green:power` LED on GR6011!) whereas `0x801be940` pulses **global GPIO `5`** (`gpio0-5`). Determine which one actually resets DUSLIC XS on GR6011 (`RTL9603CVD`) and verify `gpio0-5` is free on GR6011!
   - **Blocker C:** Confirm **`IO_MODE_EN` (`0x1b023014`)**: `BIT(14)` (`SLIC_PCM_EN`) vs `BIT(16)` (`SLIC_ZSI_EN`) vs `BIT(15)` (`SLIC_ISI_EN`) on `RTL9603CVD` (`0x96030003`). Check interaction with `BIT(12)` (`i2c_mst1` for `GN25L95` — MUST NOT clobber!).
2. **Design & Document Safe Userspace/Kernel FXS Bring-Up Plan:**
   - Specify SPI/ZSI/PCM bus wiring, clock rate, `fw_dxs-2.1.3.bin` + `IBB12_R600.BIN` runtime loading path (userspace/local `/lib/firmware/`, **NEVER committed to git**), and minimal safe handset test (hook-state + ring + dialtone check).
   - Check Linux 6.18 / OpenWrt VoIP options (`asterisk` / `pjsip` / `baresip` / `rtp` / custom userspace DXS loader vs kernel PCM char dev) and recommend the simplest, lowest-risk maintainable architecture.
3. **Update `docs/analysis/08-phase3-fxs-pcm-map.md`** (and `rtl9603d_pcm.c` read-only debugfs/guards if helpful, keeping CC ≤ 10 and zero active writes by default). Verify with `gcc`/`clang -Werror` and `lizard`/`cppcheck` if installed.
4. **Do NOT** commit `fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`, dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`.
