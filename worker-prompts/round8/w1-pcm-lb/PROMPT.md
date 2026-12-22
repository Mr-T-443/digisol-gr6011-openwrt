# Worker 1 (Round 8 — Phase 3 `v30`): Fix `v29` `PCMCR` Loopback (`rx_ok=0`, `tx_ua=209`, `rx_ua=208`)

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-pcm-lb/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Full root cause + fix in `~/gr6011-workers/w1-pcm-lb/REPORT.md`. Push to branch **`feat/phase3-v30-pcm-lb`** (branched from `origin/feat/phase3-fxs-pcm @ adb770f`). Never push to `master`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, passwords, or blobs in any committed file.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Live `v29` (`adb770f`) Evidence — HUGE Progress!
- **`tx_ok` HIT EXACT `100 Hz`!!** (`108/107` in 2 seconds = 215 TX pages, ~10 ms/page!)
- **`CH0TXBSA` `OWN=11` worked**, `CH0RXBSA` `active=0x026d2002` (`P0` bit cleared once, never completed!):
```text
echo pcm_on_lb > /sys/kernel/debug/rtl9603d-pcm/enable   # OK
echo 1khz_int > /sys/kernel/debug/rtl9603d-pcm/loopback  # OK
sleep 2
irq_cnt=631 tx_ok=108/107 rx_ok=0/0 tx_ua=209 rx_ua=208
tx_bsa_active=0x02763003 rx_bsa_active=0x026d2002 isr_after_stop=0x00000000
loopback_frames=0 pass=0 byteswap_rec=0
raw_peak=0 raw_1khz_pm=0 swap_peak=0 swap_1khz_pm=0
```
- **Non-zero `regs` snapshot (before & after `pcm_off`):**
```text
offset name          boot       active     live
0x00   PCMCR         0x00000000 0x0000181d 0x00000006   (earlier live=0x00000064 -> bits [7:0] tick!)
0x04   PCMCHCNR03    0x00000000 0x03000000 0x00000000
0x08   PCMTSR03      0x00000000 0x00020406 0x00000000
0x0c   PCMBSIZE03    0x00000000 0x27000000 0x00000000
0x10   CH0TXBSA      0x00000000 0x02763003 0x02763000
0x20   CH0RXBSA      0x00000000 0x026d2002 0x026d2000
0x30   PCMIMR03      0x00000000 0xff000000 0x00000000
0x34   PCMISR03      0x00000000 0x00000000 0x08000000
```

## Your Tasks
1. **Why did `rx_ok=0/0`, `tx_ua=209`, `rx_ua=208`, and `PCMCR active=0x0000181d` (missing `BIT(13)=0x2000`!) happen?**
   - Check `rtl9603d_pcm.c` AND disassemble stock `0x803e7000..0x803ea200` (`PCMCR` write/bitfields, **`0x803ea0b8` loopback helper**, `CH0RXBSA` `OWN` init & `PCMISR03` RX handler `0x803e8518`, `PCMCHCNR03` `BIT(27)` linear mode `0x803e9110`!).
   - Look closely at two concrete clues:
     - **Clue A:** `0x00 PCMCR active=0x0000181d` — `BIT(13)` (`0x2000`) is **0**! Either `pcm_on_lb` never set `BIT(13)` (or cleared it), OR `BIT(13)` is in a **different register** / **gets overwritten by `PCMCR = 0x1800`**, OR `active_regs` was captured before `1khz_int` ran!
     - **Clue B:** `tx_ua=209` and `rx_ua=208` are **1-to-1 with `tx_ok=215` (100 Hz)**, while `rx_ok=0/0` and `rx_bsa_active=0x026d2002` (`BIT(0)` = 0, `BIT(1)` = 1)! That means **`OWN` bit re-arming or `TX_OK`/`RX_OK` vs `UA` bit assignment or `BIT(2)`/`BIT(24..31)` polarity** on `RTL9603CVD` differs from our mock assumption — verify **exact** `read`/`write` order in stock ISR `0x803e8350`/`0x803e8518` and start `0x803e9450`!
2. **Fix `rtl9603d_pcm.c` on `feat/phase3-v30-pcm-lb`:**
   - Fix `PCMCR` internal loopback + `RX_OK` completion + eliminate `tx_ua`/`rx_ua` storm (target: **`tx_ok ~100/100`, `rx_ok ~100/100`, `tx_ua=0`, `rx_ua=0`, `pass=1`, `raw_1khz_pm >= 995` in 2 s!**).
   - Also check `0x00 PCMCR` bits `[7:0]` (frame counter?) and add `rx_sample_hex` (first 8 `s16` samples of RX ch0) + `active_regs` refreshed on `loopback` stop so we see exact live loopback bytes in one shot!
   - Keep ALL guards (`BIT(12)`, read-only `SDS_CFG`, forbidden GPIOs, zero writes at probe, clean `remove()`).
3. **Verify:** `lizard -C 10`, `cppcheck`, `gcc`/`clang -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` + ASan/UBSan (`test_rtl9603d_pcm_isr.c`).
4. **Do NOT** touch `rtl9603d_dxs.c` (`w2`), `master`, or commit any blobs/dumps/secrets.
