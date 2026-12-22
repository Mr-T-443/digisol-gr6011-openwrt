# Worker 1 (Round 12 — Phase 3 `v34`): Fix `0x06=0x0084` / `r24=0x0001` & Decode `09 00 e2 08` (`CAP0`/`CAP1`)

> **Priority rule:** Make it **WORK FIRST** — simple, boring, direct fix. ZERO premature optimization.
> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-dxs-v34/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Root cause + fix in `~/gr6011-workers/w1-dxs-v34/REPORT.md`. Push to branch **`feat/phase3-v34-dxs-fw-go`** (branched from `origin/feat/phase3-fxs-pcm @ 8493112`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c`, `dxs_proto.{h,c}`, `tools/test_dxs_proto.c`, and `tools/test_rtl9603d_dxs_spi.c`.
> **Privacy & IP rule:** ZERO proprietary firmware bytes in git, ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, or passwords.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Live `v33` (`4178f9b`) Silicon Proof — WE HAVE FULL MAILBOX RX/TX!
```text
step cfg  (0x08=0x0801, 0x0a=0x0300): rc=0 r18=0010->0010 r24=0012->0012
step ch0  (0x01000704):               rc=0 r18=0610->060c r24=0012->0012   (12B BOOT_READY+SDD!)
step ch1  (0x01010704):               rc=0 r18=0610->060c r24=0012->0012
mbx_step resp(8 B):                   09 00 e0 00  09 00 24 04
step cap0 (0x86000204):               rc=0 r18=0c10->0810 r24=0012->0012   (24B queued!)
mbx_step resp(8 B):                   00 00 00 05  09 00 e2 08             <-- REAL 12B REPLY!
step cap1 (0x86000304):               rc=0 r18=0810->0410 r24=0012->0012
step fw_reg20_dl (0x20=0x0003):       rc=0 r18=0410->0410 r24=0012->0012   <-- ZERO WEDGE!
step fw_reg06_84 (0x06=0x0084):       rc=0 r18=0410->0010 r24=0012->0001   <-- DROPPED r24 0012->0001!
step fw_mode_rd  (0x8600e60c):        rc=-145 r18=0010->0010 r24=0001->0001 <-- TIMEOUT!
```
**AND `r24=0x0001` persisted even across soft `reboot`!** (When `r24=0x0001`, `ch0`/`ch1`/`cap0`/`cap1` all give `r18=0010->0010` and `echo_test` still passes `0x0006`!)

## Your Tasks (Exact Stock Disassembly!)
1. **Check stock `drv_dxs` (`0x80415ac0..0x80416200` and reset helpers):**
   - **Q1:** After stock writes `reg 0x06 = 0x0084`, what **exact** register write/poll/delay happens next? (Why did `r24` drop `0012 -> 0001` — is `0x0084` (`BIT(7)=1`) supposed to be followed by `0x06=0x0004` (`BIT(7)=0`), or `gpio` `RST#`, or does stock poll `r24` / stream raw PRAM while `r24=0x0001`, or was `0x06=0x0084` in stock a **different register offset**?!)
   - **Q2:** How does `IC3` return from `r24=0x0001` back to `r24=0x0012` in software (without power unplugging)? Remember `reboot` alone left `r24=0x0001`! Check stock soft-reset / `reg 0x06` / `reg 0x20` / `gpio0-5` `RST#`!
   - **Q3:** Decode **`09 00 e2 08`** (live `CAP0` response header with 8 B payload!) in `dxs_proto.c`, and fix `mbx_step cap0`/`cap1` to **drain stale bytes first** and print the **entire** reply (12+ B, not just first 8 B)!
   - **Q4:** Fix `fw_dl` so it runs cleanly past `fw_mode_rd` into PRAM streaming → `reg 0x20=0x0000` (RUN) → `CAP0`/`CAP1` readback! Keep `fw_dl` safe (`POWER_DOWN`, zero RJ11 voltage!).
   - **Q5:** Add `w06 <4hex>` and `w20 <4hex>` to `mbx_step` (root-only debugfs, strictly limited to `0x06` and `0x20` — NO arbitrary register writes!) so live `v34` can test exiting `r24=0x0001` immediately without needing a physical power unplug!
   - **Q6:** Check `dxs_loop` uses the exact verified mailbox framing (no `0xf1f1`!) so right after `fw_dl` + `pcm_cfg 2048` we can hit `1khz_nb_lin pass=1`!
2. **Keep safety guards:** zero writes at `probe()`, `0xf1f1`/`0xffff` immediate abort, `bbd_cal safe` stays `POWER_DOWN`, ring blocked (`-EPERM`), `5000 ms` cal timeout, `IO_MODE_EN BIT(12)` / `SDS_CFG` / forbidden GPIOs untouched.
3. **Tests:** Update `tools/test_dxs_proto.c` & `tools/test_rtl9603d_dxs_spi.c` (verify `09 00 e2 08`, fixed `0x06` sequence, `cap0`/`cap1` full-frame capture, `w06`/`w20`). Pass `lizard -C 10`, `cppcheck`, `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE `dxs_proto.c`, privacy scan.
4. Push **`feat/phase3-v34-dxs-fw-go`** and write `~/gr6011-workers/w1-dxs-v34/REPORT.md`.
