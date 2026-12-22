# Worker 3 (Round 10 — Phase 3 `v32`): Wire `rtkfxs-selftest` Package + Live Bench Docs (`v28`–`v31`)

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w3-pkg-docs/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Changes + verification in `~/gr6011-workers/w3-pkg-docs/REPORT.md`. Push to branch **`feat/phase3-v32-pkg-docs`** (branched from `origin/feat/phase3-fxs-pcm @ 694fb7a`). Never push to `master`.
> **File ownership:**
> - `scripts/build-local.sh`
> - `openwrt-port/package/utils/rtkfxs-selftest/Makefile` (and tiny `src/` sync rule ONLY if needed, or copy in `build-local.sh`)
> - NEW `docs/PHASE3-LIVE-BENCH.md`
> - `docs/CHANGELOG-AND-NEXT-STEPS.md` (concise `v28`–`v31` status update only — keep existing history intact!)
> - **Do NOT touch** `rtl9603d_pcm.c`, `rtl9603d_dxs.c`, `dxs_proto.*`, `rtl9603d_rtkfxs.*`, or `phase1.patch`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, SIP credentials, passwords, or firmware blobs in any committed file.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Verified Live Silicon Facts (`v28`–`v31`, for `docs/PHASE3-LIVE-BENCH.md`)
- **`v28`:** Read-only probe verified (`ip_en_rst_boot=0xf000ffff`), `IO_MODE_EN` RMW `0x10d0 -> 0x50d0` (`BIT(12)=1`, `SDS_CFG=0x0c` preserved).
- **`v29`:** `CH0TXBSA`/`CH0RXBSA` `OWN` bits `[1:0]` unlocked `100 Hz` TX and clean `isr_after_stop=0x00000000`; dedicated VoIP HW SPI (`0x18009000..0x1800901c`) got first non-blank `DUSLIC XS` reads.
- **`v30`:** Bidirectional `DUSLIC XS` SPI **PROVEN** (`framed` == `per_byte`: `0x06=0x0004`, `0x18=0x0610`, `0x24=0x0012`, `0x48=0x0202`, **`echo_test wr=0x0006 -> skip1_rd=0x0006 pass=1`**), `fw_load validated-staged` (`20168 B` patch + `514 B` BBD extracted locally to `/lib/firmware/dxs/`). Phase 2 zero regression (`state up`, `5.43 ms` ping, `0` deregs, `0` errors).
- **`v31` (`694fb7a`, tested 100% offline with laser OFF):**
  - **PCM controller 100% proven on silicon:**
    - `1khz_nb_lin`: `tx_ok=108/108 rx_ok=108/108 tx_ua=0 rx_ua=0 tx_hz=100 rx_hz=100`, `rx=0000`
    - `1khz_alaw`: `tx_ok=215/214 rx_ok=215/214 tx_ua=0 rx_ua=0 tx_hz=100 rx_hz=100`, `rx=ea80` (`alaw2lin(0x00) == -5504`)
    - `1khz_ulaw`: `tx_ok=322/321 rx_ok=322/321 tx_ua=0 rx_ua=0 tx_hz=100 rx_hz=100`, `rx=8284` (`ulaw2lin(0x00) == -32124`)
    - `1khz_wb` (`BIT(27)=1`): TX jumps to `~200 Hz` (`+214 TX` vs `+107 RX` in 2 s), confirming `BIT(27)` = Wideband `16 kHz`
    - `imr_stock` (`0x3f000000`): clean 1:1 `0` UA, `isr_after_stop=0x00000000`
  - **DXS mailbox safety latch proven:** `fw_dl` timed out at exact `5.021 s` → forced `POWER_DOWN` + `fault_latched=1` (`code=3`), blocked `bbd_cal`/`pcm_cfg` with `-EPERM`, and `fw_dl` wedged SPI reads to `0xf1f1` (soft reboot recovered `IC3` cleanly to `echo_test pass=1`, `0x18=0x0610`, `0x24=0x0012`).

## Your Tasks
1. **Wire `rtkfxs-selftest` into `scripts/build-local.sh`:**
   - Copy `openwrt-port/package/utils/rtkfxs-selftest` into `${OW}/package/utils/rtkfxs-selftest`, staging `tools/rtkfxs_selftest.c` and `include/uapi/linux/rtkfxs.h` (with `cmp -s` sanity check matching the `oamd` pattern — note `rtkfxs-selftest` stays optional / not auto-forced in `gr6011-squashfs.config` unless enabled, OR document the single `CONFIG_PACKAGE_rtkfxs-selftest=y` line cleanly!).
   - Verify `bash -n scripts/build-local.sh` and dry-check that all referenced paths exist.
   - Do NOT alter `OPENWRT_COMMIT` or break `oamd` build steps.
2. **Add `docs/PHASE3-LIVE-BENCH.md`:**
   - Concise, factual record of verified `v28`–`v31` live silicon results, exact offline bring-up sequence (optical laser OFF, `oamd`/`pppoe-wan` stopped — zero fiber TX needed for FXS bring-up!), safety boundaries (`5 s` cal timeout, `<= 10 s` ring cap, `gpio0-2`/`gpio1-3`/`gpio1-5`/`IO_MODE_EN BIT(12)`/`SDS_CFG`), and clear "Remaining to 100% FXS" checklist (`mbx_probe` -> `fw_dl` -> `bbd_cal safe` -> `dxs_loop` `1 kHz pass=1` -> `/dev/rtkfxs0` -> handset + `baresip`).
3. **Update `docs/CHANGELOG-AND-NEXT-STEPS.md`:**
   - Append concise `v28`–`v31` entries matching existing format (zero sensitive strings!).
4. **Verification:**
   - `bash -n scripts/build-local.sh`, privacy scan across all modified/added files (0 MACs, IPs, LLIDs, hostnames, usernames, creds, blobs), markdown link check.
5. Push **`feat/phase3-v32-pkg-docs`** and write `~/gr6011-workers/w3-pkg-docs/REPORT.md`.
