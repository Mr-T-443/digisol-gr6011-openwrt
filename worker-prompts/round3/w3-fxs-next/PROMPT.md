# Worker 3 (Round 3): Phase 3 FXS/PCM Next Increment (Read-Only Kconfig + DTS Draft)

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-fxs-next/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Full report in `~/gr6011-workers/w3-fxs-next/REPORT.md`. Push changes to branch **`feat/phase3-fxs-pcm`** (existing head: `1bd41a6`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- `feat/phase3-fxs-pcm @ 1bd41a6` already resolved all 3 Round 1 FXS blockers (`SDS_CFG` conflict, GPIO `35` dead EVB vs `gpio0-5` reset, `IO_MODE_EN` `BIT(14)` disjoint from `i2c_mst1` `BIT(12)`).
- Phase 2 EPON (`v25` @ `7eb33e2`) already registered `LLID <ASSIGNED_LLID>` on live BSNL fiber and is wrapping up `oam_tx`/`state operational` + PPPoE.
- Keep Phase 3 strictly **read-only and separate from `master`** until Phase 2 finishes.

## Your Tasks
1. **Add Kconfig/Makefile + commented/safe DTS wiring for `rtl9603d_pcm.c`** (strictly `default n` / disabled in `gr6011-squashfs.config`, ZERO active writes at probe):
   - Add `drivers/misc/rtl9603d_pcm.c` build hook (`Kconfig` + `Makefile` entry as a clean standalone patch file `openwrt-port/phase3-fxs.patch`, do **NOT** modify `phase1.patch`!).
   - Draft the exact GR6011 DTS node (`pcm@18008000`, `gisr` IRQ `17`, `reset-gpios` commented out pending PCB continuity) in `docs/analysis/08-phase3-fxs-pcm-map.md` (and/or in `phase3-fxs.patch`).
2. **Write `docs/analysis/09-phase3-dxs-bringup-plan.md`:**
   - Clean, copy-paste-ready Stage 0 → Stage 7 bring-up runbook for when the user is ready to plug in a landline handset:
     - Stage 0: live read-only register dump command (`0x1b023014`, `0x1b000200`, `0x18000600`, `0x18008000..0xe0`, `/sys/kernel/debug/gpio`).
     - Stage 1: how user extracts `fw_dxs-2.1.3.bin` + `IBB12_R600.BIN` locally to `/lib/firmware/dxs/` (never committed to git).
     - Stage 2–7: SPI ID check → DC/DC `IBB12` cal → PCM 1 kHz loopback → hook-state → India/BSNL `400 Hz` dial tone + DTMF → `25 Hz` ring + ring-trip → `baresip` SIP call test.
   - Include safety limits (ring voltage / DC/DC timeout / thermal / `BIT(12)` `i2c_mst1` non-clobber guard / `gpio1-3` power LED non-clobber guard / `SDS_CFG` non-clobber guard).
3. **Verify** `rtl9603d_pcm.c` (if touched) with `gcc`/`clang -Werror`, `lizard` (CC ≤ 10), `cppcheck`, and confirm `phase3-fxs.patch` syntax.
4. **Do NOT** commit `fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`, dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`.
