# Worker 2 (Round 8 — Phase 3 `v30`): Validate Live `DUSLIC XS` SPI Response & Add Opt-In FW/`IBB12` Loader

> **Environment:** API-only Gemini-Helium worker with MCP tool access — NO OpenWrt compile on this machine.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-dxs-fw/`. Never touch `~/routerv1`, other worker folders, or live hardware.
> **Output:** Full analysis + design in `~/gr6011-workers/w2-dxs-fw/REPORT.md`. Push to branch **`feat/phase3-v30-dxs-fw`** (branched from `origin/feat/phase3-fxs-pcm @ adb770f`). Never push to `master`.
> **Privacy rule:** ZERO device-specific MACs, public IPs, LLIDs, hostnames, passwords, or proprietary firmware bytes (`fw_dxs*`/`IBB12*`) in any committed file.
> **Chat reply:** MAXIMUM **3 short lines** (`STATUS`, `BRANCH`, `REPORT` path + blocker if any).

## Live `v29` (`adb770f`) Evidence — FIRST-TRY NON-BLANK SPI RESPONSE OVER `0x18009000`!!
```text
# Before init (zero writes at probe):
0x00 SPICNR    0x00000000  |  0x10 SPITCR    0x00e004ff
0x04 SPISTR    0x00000000  |  0x14 SPICDTCR0 0xffffffff
0x08 SPICKDIV  0xff000000  |  0x18 SPICDTCR1 0xffff0000
0x0c SPIDATA   0x00000000  |  0x1c SPITCALR  0x00000000

# echo 1 > /sys/kernel/debug/rtl9603d-dxs/identify  (NO reset pulse yet!):
DXS rd 0x06 framed=00 00 04 00 w=0000/0400
DXS rd 0x18 framed=00 06 10 06 w=0006/1006
DXS rd 0x24 framed=00 00 12 00 w=0000/1200
DXS rd 0x48 framed=00 02 02 02 w=0002/0202
```
- **WAIT — inspect those bytes critically!** Notice `rx[0]` is `00` on ALL 4 reads, `reg_0x06`→`04 00`, `reg_0x18`→`06 10 06`, `reg_0x24`→`12 00`, `reg_0x48`→`02 02 02`! That is DEFINITELY real electrical activity (not floating `00`/`ff`!), **verify whether it is genuine `DUSLIC XS` bytes OR 1-byte/1-bit shifted / wrong SPI mode (`CPOL/CPHA`) / missing `0x80421ec4` CS helper!**

## Your Tasks
1. **Verify the exact 4 live register reads (`0x06`, `0x18`, `0x24`, `0x48`) against stock `uImage.kernel` (`drv_dxs_linux` v1.3.1.0):**
   - Check what `0x804134a4` (read), `0x804135d4`, `0x80421ec4` (CS helper), and `0x804228a0` (`SPITCR`/`SPICKDIV`/`SPITCALR`) do bit-by-bit (is `rx` byte-shifted, dummy-byte padded, or valid `w0/w1`?).
   - Check whether **valid `DUSLIC XS` (`PEF32001`) chip ID / ROM ID** lives at another register (`0x18`/`0x24`/`0x48` vs indirect mailbox command) and document exact expected bitfields!
   - Also check `0x804137dc` (write `0x7e`) + **exact `fw_dxs-2.1.3.bin` PRAM download & `IBB12_R600.BIN` DC/DC calibration sequence** in stock `drv_dxs` (`0x80400000..0x80420000`), verifying every safety check (timeout, checksum/ack, fault bits).
2. **Update `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c` on `feat/phase3-v30-dxs-fw`:**
   - Fix any SPI byte-shift/CS/mode bug found in Task 1 (and expose a read-only `rd_hex` or `identify` with `framed` + `per_byte` + `cs_helper` probe if needed so one `v30` run confirms 100% clean `PEF32001` ID!).
   - Add **explicit opt-in** (OFF at probe, NEVER auto-run at boot!) `fw_load` debugfs trigger using `request_firmware("dxs/fw_dxs-2.1.3.bin")` + `request_firmware("dxs/IBB12_R600.BIN")` (strict `5000 ms` DC/DC cal timeout → safe `POWER_DOWN`, **zero proprietary bytes in code**!).
   - Note: keep `reset-gpios` **commented out** in production DTS until user confirms `gpio0-5` PCB continuity, and keep forbidden-GPIO checks (`gpio0-2`, `gpio1-3`, `gpio1-5`) intact.
3. **Verify:** `lizard -C 10`, `cppcheck`, `gcc`/`clang -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` + ASan/UBSan mock-SPI test covering `identify` + `fw_load` (valid mock framing, truncated/bad magic rejection, `5 s` cal timeout → `POWER_DOWN`).
4. **Do NOT** touch `rtl9603d_pcm.c` (`w1`), `master`, or commit any firmware blobs/dumps/secrets.
