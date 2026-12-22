# Worker 2 (Round 6 — Phase 3 `v29`): Dedicated VoIP HW SPI Master (`0x18009000`) + Read-Only `DUSLIC XS` Probe

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-dxs-hwspi/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Full report in `~/gr6011-workers/w2-dxs-hwspi/REPORT.md`. Push to branch **`feat/phase3-v29-dxs-hwspi`** (branched from `origin/feat/phase3-fxs-pcm @ a83a81c`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Context
- `v28` (`a83a81c`) is LIVE on GR6011 alongside BSNL FTTH EPON (`state up`, `LLID <ASSIGNED_LLID>`, `dereg=0`):
  - `io_mode_en` RMW `0x000010d0 -> 0x000050d0` (`BIT(12)` `i2c_mst1` intact, `50: UU UU`, `SDS_CFG=0x0c`).
  - `ip_en_rst` `0xf000ffff -> 0xf400ffff` (`BIT(26)` un-gated PCM cleanly, zero bus hang).
- Round 5 `w2-dxs-spi` (`47eede2`, merged) discovered **the dedicated VoIP HW SPI Master at `0x18009000..0x1800901c`** (completely separate from SPI NOR `0x18001200` `FM25Q128A`!), HW CS0, **polling mode (`nIrqNum = -1`)**, `gpio0-5` `RST#`.
- Now we want **`v29`** to read the **real `DUSLIC XS` (`PEF32001`) chip ID / revision** live on GR6011!

## Your Tasks
1. **Verify `0x18009000..0x1800901c` clock/reset gating & exact SPI byte-transfer sequence** in `/tmp/gr6011_stock_kernel.bin`:
   - Confirm whether `ip_en_rst` (`0x18000600`) `BIT(26)` or another bit gates `0x18009000` (so we never hang the bus!).
   - Disassemble the exact byte-TX/RX + CS assert/deassert + `SPICNR` start/busy poll + `SPIRDR`/`SPITDR` shift logic from `0x804228d8` / `0x80420e50` (and confirm whether `IO_MODE_EN` `BIT(14)` also muxes the VoIP SPI pins or another bit does!).
   - Disassemble the **exact read-only `DUSLIC XS` chip-ID / ROM-ID SPI command sequence** (address bytes, command byte, read length, expected `PEF32001` ID/rev!).
2. **Write a minimal, clean, opt-in kernel driver `openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_dxs.c`** (wired via standalone `patches-6.18/835-misc-add-rtl9603d-dxs.patch` + DTS node `dxs0: dxs@18009000`, `status = "okay"`, **`CONFIG_REALTEK_RTL9603D_DXS=y`** on `feat/phase3-v29-dxs-hwspi` ONLY — keep `master` untouched!):
   - **Zero writes at `probe()`!** Only maps `0x18009000..0x1800901c` and reads `ip_en_rst` (`0x18000600`).
   - Debugfs `/sys/kernel/debug/rtl9603d-dxs/`:
     - `status` / `regs` (read-only `ip_en_rst`, `IO_MODE_EN`, `0x18009000..0x1800901c`).
     - `identify` (explicit opt-in: initializes HW SPI CS0 with `SPICKDIV`/`SPITCR`/`SPITCALR`, runs ONLY the read-only `DUSLIC XS` ID/revision probe, logs raw RX hex bytes + decoded ID!).
     - Optional `reset` ONLY if `reset-gpios` present (keep `reset-gpios` **commented out** in DTS until PCB continuity check, and enforce forbidden-GPIO checks against `gpio0-2`, `gpio1-3`, `gpio1-5`!).
   - **No firmware/DC-DC writes yet!** (That comes in `v30` right after live `identify` returns the real `PEF32001` ID!)
   - Strict `u32` casts for ALL `0x%08x` format strings (zero `-Werror=format=` errors on 32-bit MIPS!).
3. **Verify:** `lizard -C 10`, `cppcheck`, `gcc`/`clang -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256` (NO `-Wno-format`!) + ASan/UBSan mock-SPI unit tests, and `patch --dry-run`/`git apply --check` on `835-misc-add-rtl9603d-dxs.patch`.
4. **Do NOT** commit `fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`, dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`. Never modify `master` or `rtl9603d_pcm.c` (`w1-pcm-fix` owns `rtl9603d_pcm.c`).
