# Worker 1 (Round 11 — Phase 3 `v33`): Nail `DUSLIC XS` Mailbox Reply & Eliminate `0xf1f1` on `fw_mode_rd`

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-dxs-mbx-v33/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Root cause + fix in `~/gr6011-workers/w1-dxs-mbx-v33/REPORT.md`. Push to branch **`feat/phase3-v33-dxs-mbx`** (branched from `origin/feat/phase3-fxs-pcm @ 83f57d4`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c`, `dxs_proto.{h,c}`, `tools/test_dxs_proto.c`, and `tools/test_rtl9603d_dxs_spi.c` (do NOT touch `rtl9603d_pcm.c`, `rtl9603d_rtkfxs.*`, or `docs/`).
> **Privacy & IP rule:** ZERO proprietary firmware bytes in git, ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, or passwords.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## HUGE Live `v32` (`83f57d4`) Silicon Breakthrough!
1. **`mbx_probe drain` WORKED 100% ON REAL SILICON!!**
```text
[   67.582689] DXS echo_test (perbyte): wr=0x0006 skip1_rd=0x0006 pass=1
[   67.594498] DXS mbx_probe drain(12 B)=09 00 e0 00 09 00 24 04 00 00 00 05
[   67.605025] DXS mbx_probe drain-ok: r18=0610->0010 r24=0012->0012 cap0= cap1=
[   68.130104] DXS mbx_probe fail: r18=0010->0010 r24=0012->0012 cap0= cap1=
[   68.780104] DXS fault (code=3 step=fw_mode_rd): forced POWER_DOWN and latched
fail_step=fw_mode_rd last_tx=7e 14 00 00 00 00 last_rx=00 06 10 06 10 00 00 00 00 00
```
   - Boot event 1 (`4 B`): **`09 00 e0 00`**
   - Boot event 2 (`8 B`): **`09 00 24 04  00 00 00 05`**
   - `r18` drained cleanly **`0610 -> 0010`**, `r24` stayed **`0012`** (32 B inbox free!).
2. **`mbx_probe 1` (`0x86000204`) did NOT wedge `IC3`** — `r18` stayed `0010 -> 0010`, `r24` stayed `0012 -> 0012` (zero reply!).
3. **`fw_dl` ran `fw_init_ch0` + `fw_init_ch1` + `msleep(100)` + `fw_reg20_halt` (`0x20=0`) → `fw_mode_rd` failed**, AND *after* `fw_dl`, `reg10`/`reg12`/`reg24` read **`0xf1f1`** again (whereas right after `mbx_probe 1`, `IC3` was totally healthy)!
   - Notice `last_tx` was `7e 14 00 00 00 00` (from `init1`, NOT `86 00 e6 0c`!), and `last_rx` was `00 06 10 06 10` (stale from before `drain`? Check `note_tx`/`note_rx`!).

## Your Tasks
1. **Disassemble stock `drv_dxs` (`0x80413400..0x80416200`) with extreme care — answer these 4 exact questions:**
   - **Q1:** Decode **`09 00 e0 00`** and **`09 00 24 04 00 00 00 05`** (actual boot events from our live `IC3` silicon!). Add decoding for them in `dxs_proto.c`!
   - **Q2:** Why did sending `[0x7e, 0x14, 0x86, 0x00, 0x02, 0x04]` (`mbx_probe 1`) produce **NO reply** (`r18=0010 -> 0010`)? Check **exact** stock `0x80413778` / `0x80413e00` write sequence:
     - Is `0x14` written via `0x7e` or a **different SPI cmd byte** (check `0x804137a0` — e.g., `0x80` / `0xfe` / `0x04` / `reg | 0x80` / `cmd` byte)?
     - Does `read_mbx` require **CS deassert** or **extra dummy/padding bytes**, **word/halfword swap**, **mailbox doorbell register** (`0x18`, `0x1c`, `0x20`, `0x10`, `0x12`), or writing `init` (`0x01000704`) **before** `CAP0` works?
     - Why did `fw_dl` leave **`last_tx=7e 14 00 00 00 00`** (never logging `7e 14 86 00 e6 0c`) AND wedge `IC3` to `0xf1f1`? Check whether `reg 0x20 = 0x0000` (halt) puts `IC3` into a state expecting a different SPI speed/cmd/word, OR if `rtl9603d_dxs_write_reg16_dup(0x20, 0x0000)` itself uses wrong framing vs stock `0x80415ac0`!
   - **Q3:** Check `echo_test` (`0x7e 0x06 0x00 0x06 0x00 0x06` → worked!) vs `0x14` (`mbx_write_bytes`) vs `0x20` (`write_reg16_dup`) in stock `0x80413778` & `0x80413694` — compare **every single byte, CS toggle, delay, and register**.
   - **Q4:** Add **step-by-step live trace** inside `fw_dl` (`fw_init_ch0`, `fw_init_ch1`, `fw_reg20_halt`, `fw_mode_rd`) logging `r18` and `r24` **before AND after every single step**, and add a tiny **`mbx_step`** debugfs trigger (`ch0`, `ch1`, `halt`, `mode`, `cap0`, `cap1`, `drain`, `regs`) so live `v33` can execute each step one at a time without triggering `0xf1f1` blindly!
2. **Keep every safety guard:** zero writes at `probe()`, `0xf1f1`/`0xffff` immediate abort, `bbd_cal safe` stays `POWER_DOWN`, `lf_state` blocks ringing (`-EPERM`), `5000 ms` cal timeout, `IO_MODE_EN BIT(12)` / `SDS_CFG` / forbidden GPIOs untouched.
3. **Update `dxs_proto.{h,c}` + `tools/test_dxs_proto.c` + `tools/test_rtl9603d_dxs_spi.c`:**
   - Test decoding real live bytes `09 00 e0 00` and `09 00 24 04 00 00 00 05`.
   - Test fixed mailbox write/read + `mbx_step` + immediate `0xf1f1` abort + `note_tx`/`note_rx` accuracy.
   - Pass `lizard -C 10`, `cppcheck`, `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` (+ ASan/UBSan), MIPS32r2 BE freestanding `dxs_proto.c`, and privacy scan.
4. Push **`feat/phase3-v33-dxs-mbx`** and write `~/gr6011-workers/w1-dxs-mbx-v33/REPORT.md`.
