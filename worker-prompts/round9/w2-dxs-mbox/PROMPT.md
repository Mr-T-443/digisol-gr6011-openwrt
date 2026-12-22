# Worker 2 (Round 9 — Phase 3 `v31`): Real `DUSLIC XS` Mailbox FW Download + `IBB12` Cal + Hook/Linefeed

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-dxs-mbox/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Implementation + verification in `~/gr6011-workers/w2-dxs-mbox/REPORT.md`. Push to branch **`feat/phase3-v31-dxs-mbox`** (branched from `origin/feat/phase3-fxs-pcm @ 9801c8c`). Never push to `master`.
> **File ownership:** ONLY `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c`, `dxs_proto.{h,c}`, `tools/test_dxs_proto.c`, and `tools/test_rtl9603d_dxs_spi.c` (do NOT touch `rtl9603d_pcm.c`, `rtkfxs.h`, or `fxs_fsm.*`).
> **Privacy & IP rule:** ZERO proprietary firmware bytes in git (never commit `fw_dxs-2.1.3.bin` or `IBB12_R600.BIN`), ZERO device-specific MACs, public IPs, LLIDs, hostnames, usernames, or passwords.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Live `v30` (`9801c8c`) Milestone — Bidirectional `DUSLIC XS` SPI PROVEN 100%!
On live hardware (`IC3`, dedicated VoIP HW SPI `0x18009000..0x1800901c`, CS0 polling):
```text
ip_en_rst_boot=0xf000ffff ip_en_rst_live=0xf400ffff powered=1
io_mode_en=0x000050d0 i2c_mst1_bit12=1 slic_bit14=1
spi_inited=1 reset_pulsed=0 echo_valid=1 echo_rd=0x0006 echo_pass=1
fw_state=validated-staged fw_size=20168 fw_ver=0x02010300 bbd_size=514 power_down_safe=0

probe_framed_blank=0  (identical to per_byte!)
  0x06 -> skip1=0x0004/0x0004
  0x10 -> skip1=0x0000/0x0000
  0x12 -> skip1=0x0000/0x0000
  0x18 -> skip1=0x0610/0x0610
  0x24 -> skip1=0x0012/0x0012   (18 free inbox words >= 16!)
  0x48 -> skip1=0x0202/0x0202
DXS echo_test (perbyte): wr=0x0006 skip1_rd=0x0006 pass=1
DXS fw validated & staged (fw=20168 B ver=0x02010300 bbd=514 B; inbox ready, mailbox opcodes await drv_tapi_dxs)
```
Note: `framed` and `per_byte` CS0 reads are **byte-for-byte identical**, `reg 0x24 = 0x0012` confirms inbox free space, and `echo_test` returned `wr=0x0006 -> skip1_rd=0x0006 pass=1`!

## Your Tasks
Implement the real, clean-room `DUSLIC XS` (`PEF32001`) mailbox protocol in `dxs_proto.{h,c}` + `rtl9603d_dxs.c`, strictly **opt-in** via debugfs triggers (zero SPI writes at `probe()`!):

1. **Verify exact `DUSLIC XS` wire protocol from stock / public `drv_tapi_dxs` / `docs/analysis/10-phase3-dxs-spi-protocol.md`:**
   - Exact command header framing (word order, length, cmd/subcmd/channel bits, endianness on MIPS32 BE, dummy RX byte skip-1).
   - **PRAM download** (`fw_dxs-2.1.3.bin` sections 1/2/3 via mailbox or bootloader SRAM write, CRC/version readback, **chip ID / hw_rev** mailbox readback).
   - **`IBB12_R600.BIN` BBD download & DC/DC calibration trigger** — note the exact sequence (send BBD blocks, enable DC/DC, poll cal status/fault bits).
   - **PCM timeslot & 16-bit linear setup** (ch0 timeslot 0, 16-bit linear matching `rtl9603d_pcm.c`, safe gain defaults).
   - **Read-only hook/linefeed telemetry** (`OFF_HOOK`/`ON_HOOK`, linefeed state, DC/DC voltage/fault status, DTMF event inbox readout if present).
2. **Safety guards (NON-NEGOTIABLE):**
   - **Zero active SPI writes at `probe()`** — keep `probe()` read-only!
   - **Strict `5000 ms` DC/DC calibration timeout** using wrap-safe monotonic time (`time_after()` / `ktime_get_boottime_ns()`): on timeout OR any DC/DC/thermal/SPI fault bit, immediately command **`POWER_DOWN`**, latch `fault` state, and require explicit recover trigger before retrying.
   - **Do NOT energize RJ11 or start ringing on `fw_load` alone** — split opt-in debugfs commands cleanly:
     - `fw_dl`: downloads `fw_dxs-2.1.3.bin` PRAM patch + reads back firmware version / chip ID via mailbox (safe, low-voltage).
     - `bbd_cal`: downloads `IBB12_R600.BIN` + runs DC/DC cal with `5 s` timeout (leaves line in `STANDBY` or `POWER_DOWN` — warn clearly in logs/docs!).
     - `pcm_cfg`: configures `DUSLIC XS` PCM ch0 timeslot 0 / 16-bit linear.
     - `lf_state`: opt-in write (`power_down`, `standby`, `active` — **NO ring voltage trigger yet** or strictly separate capped `<= 3000 ms` safe test only after `standby`/`active` are live-proven).
     - `telemetry` (read-only): dumps hook state, linefeed state, DC/DC status/fault bits, mailbox version/chip ID, inbox free (`0x24`), and event counters.
   - Always `release_firmware()` right after transfer so `~21 KiB` is freed immediately.
   - Never touch `IO_MODE_EN BIT(12)`, `SDS_CFG`, `gpio0-2`, `gpio1-3`, or `gpio1-5`.
   - Keep `reset_pulsed=0` safe (do NOT require `gpio0-5` reset if `echo_test` works without it; validate `of_args` strictly if DT ever enables `reset-gpios`).
3. **Code quality & tests:**
   - Pure protocol framing/parsing helpers in `dxs_proto.{h,c}`; MMIO/SPI glue in `rtl9603d_dxs.c`.
   - Note: avoid duplicate `DEFINE_SHOW_ATTRIBUTE` + manual `*_open` definitions (that broke `v30` compile once).
   - Expand `tools/test_dxs_proto.c` and `tools/test_rtl9603d_dxs_spi.c` with: PRAM chunking + boundary sizes, BBD framing + malformed/truncated rejection, DC/DC cal timeout -> `POWER_DOWN` latch, chip ID/version mailbox decode, hook/DTMF/fault event decode, and full endianness verification.
   - Keep CC ≤ 10 per function (`lizard -C 10`), zero warnings under `gcc`/`clang -Werror -Wformat=2 -Wframe-larger-than=256` + ASan/UBSan + `cppcheck`.
4. Push **`feat/phase3-v31-dxs-mbox`** and write `~/gr6011-workers/w2-dxs-mbox/REPORT.md`.
