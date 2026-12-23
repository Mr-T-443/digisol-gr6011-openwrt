# Worker 2 (`w2-v39-pcm-rtkfxs`) — Fix `rtl9603d_pcm_ops_start` Gaps & Verify `RTKFXS=y`

**Isolation:** Work ONLY in `~/gr6011-workers/w2-v39-pcm-rtkfxs/repo/` (branch `feat/phase3-v39-pcm-rtkfxs` from `origin/feat/phase3-v39-rtkfxs-prep @ 34e9fb8`). Do NOT edit `~/routerv1`, do NOT touch `rtl9603d_dxs.c` or `dxs_proto.{h,c}`, do NOT compile OpenWrt, do NOT push to `master`/`feat/phase3-fxs-pcm`.

**Goal:** Close the remaining PCM-side `RTKFXS=y` gaps noted in `~/gr6011-workers/w2-v39-rtkfxs-prep/REPORT.md` so `v39` binds `/dev/rtkfxs0` cleanly:
1. Inspect `rtl9603d_pcm_ops_start()` (`rtl9603d_pcm.c:1172`): honor `int_loopback` flag cleanly (don't silently drop it!) and verify whether `pcm_off` is ever called unexpectedly (remember live `v37` proved `pcm_off` triggers `0xf1f1` wedge on `IC3` — keep `PCMCR` running when stopping/restarting audio if safe, or document/guard cleanly!).
2. Inspect `rtkfxs_open()` vs `rtkfxs_selftest --status` (`tools/rtkfxs_selftest.c` / `rtl9603d_rtkfxs.c`): ensure `--status` does not unnecessarily spin up/tear down PCM DMA just to read status.
3. Also verify `openwrt-port/package/baresip-mod-rtkfxs/` compiles/passes host tests cleanly against the updated `rtkfxs` UAPI.

**Owned files:** `rtl9603d_pcm.c`, `rtl9603d_rtkfxs.c`, `tools/rtkfxs_selftest.c`, `tools/test_rtl9603d_pcm_isr.c`, `tools/test_rtkfxs_chardev_logic.c`, `tools/test_rtkfxs_selftest.c`.
**Gates:** `lizard -C 10 -w`, `cppcheck` (`IS_ENABLED=0/1`), unused-static scan, `gcc`/`clang -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), privacy grep. Simple boring code only — no premature optimization.

**Output:** Commit & push `feat/phase3-v39-pcm-rtkfxs`. Write report to `~/gr6011-workers/w2-v39-pcm-rtkfxs/REPORT.md`.
**Reply rule:** MAX 3 short lines (`STATUS`, `BRANCH`+SHA, `REPORT`).
