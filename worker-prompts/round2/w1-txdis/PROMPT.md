# Worker 1 (Round 2): `TX_DISABLE` / `gpio0-2` / `A2h[0x6e]=0x82` Root Cause & Fix

> **Environment:** You are an **API-only LLM worker** with NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-txdis/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Write full findings + patch summary to `~/gr6011-workers/w1-txdis/REPORT.md`. Push code changes to branch **`fix/v24-tx-disable`** (branched from `origin/feat/v24-epon-oamd-dsa @ b2c498fc2d3ca0bbd3f8962fd0bfee489186722f`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Live Evidence Already Captured (v23, `347aecf`, BSNL EPON Fiber Connected)
- `v23` flashed cleanly (`SHA256 = 20e9b100eae5379dc5dd5bcb31bb85bee265f34eece0b7575d54f1fc62d4f09e`), RX locked (`rx_state=0x00000111`, `rx power = 4.9 uW`, `disc=543`, `fec_corr=0`, `crc8=0`, `reg_req=408`).
- **`tx_bias = 0 uA`, `tx_power = 0.0 uW`, `reg_ack = 0`, `llid 0 valid 0`.**
- **`GN25L95` `A2h[0x6e]` remained `0x82` (`TX_DISABLE=1`, `RX_LOS=0`) in ALL `WSDS_DIG_18` (`0x040090`) modes:**
  - baseline: `dig18=0x000000c0`, `ana00=0x00002808` (`tx_dis_optic=1`)
  - `force0`: `dig18=0x00009880`, `tx_dis_optic=1`, `A2h[0x6e]=0x82`
  - `force0_inv`: `dig18=0x00009980`, `tx_dis_optic=1`, `A2h[0x6e]=0x82`
  - `auto`: `dig18=0x00009000`, `tx_dis_optic=1`, `A2h[0x6e]=0x82`
  - off: `dig18=0x000080c0`, `tx_dis_optic=1`, `A2h[0x6e]=0x82`
- **Stock kernel disassembly already found (`/tmp/gr6011_stock_kernel.bin`, load base `0x80010000`, `dal_rtl9603cvd_mapper = 0x806b99b0`):**
  - `rtk_ponmac_txDisableGpio_set` (`0x8021cb8c`) → `mapper+0x720` = **`dal_rtl9603cvd_ponmac_txDisableGpio_set` (`0x801ec73c`)**.
  - `0x801ec73c` calls **`rtk_gpio_databit_set(2, state)`** (`0x80220500` → `mapper+0xe8c` = `0x8020e444`), which targets **`gpio_id = 2` = `gpio0` pin `2` (`0xb800330c`, `BIT(2)`)**!
  - Known callers of `0x80220500` / `0x8021cb8c`: `0x802504b8` (`-> rtk_ponmac_txDisableGpio_set`), `0x8026d364` (`addiu $a0,$zero,2 -> rtk_gpio_databit_set`), `0x801a351c`, `0x801a396c`.
- **Live `v23` test of `gpio514` (`gpiochip512` = `18003300.gpio-controller`, pin 2):**
  ```
  BEFORE dir=in val=1
  echo low > /sys/class/gpio/gpio514/direction
  AFTER_LOW dir=out val=1   <-- STILL 1!!
  A2h[0x6e] remained 0x82, tx_bias=0 uA
  ```
- Note: `v23` `serdes` dump showed `0x000: 0x00002808` (`WSDS_ANA_00` bit 13 = `1` -> `tx_dis_optic=1`).

## Your Tasks
1. **Why did `gpio514` (`gpio0-2`) stay `val=1` when set `dir=out low`?**
   - Check the OpenWrt `18003300.gpio-controller` DTS binding and `realtek` `rtl960x` GPIO driver (check `openwrt-port/` and `research2/open-dfp-34x-2c/` / `research/odi-oss/`): endianness, `GPIO_EN` (`0xbb003300`), `GPIO_CTRL` (`0xbb003304`), `GPIO_DIR` (`0xbb003308`), `GPIO_DAT` (`0xbb00330c`), `reg-names`, or pin-mux override!
   - Disassemble stock `0x8020e444` (full), `0x8020e560`/`0x8020e8ec` (direction/state/ctrl), `0x802504b8`, and `0x8026d364` in `/tmp/gr6011_stock_kernel.bin` (if accessible; else use `~/routerv1` repo read-only references and note if `/tmp/gr6011_stock_kernel.bin` is absent).
2. **Check ALL paths that can hold `TX_DISABLE` HIGH (`A2h[0x6e]=0x82`) on `RTL9603CVD` + `GN25L95`:**
   - SoC `gpio0-2` (`0x18003300..0x1800330c` `BIT(2)` — `GPIO_EN`, `GPIO_DIR`, `GPIO_DAT`, `IO_MODE_EN` `0x1b023014`, `0x1b023018`).
   - `WSDS_ANA_00` (`0x1b040000` `BIT(13)`) & `WSDS_DIG_18` (`0x1b040090` bits `[15,12,11,8,7:6]`) — verify in stock whether `0x040000` bit 13 is read-only status vs writable!
   - `GN25L95` `T2` / `A2h[0x6e]` bit 6 (`SOFT_TX_DISABLE`) vs bit 7 (hard pin `TX_DISABLE_STATE`) and `init_from_bin` (`gn25l95.c`).
   - Also check `GPIO 13` (just in case, compare with `odi-oss` `DFP-34X-2C2`).
3. **Verify `gpio0` pin 2 safety:** confirm from stock disassembly that `gpio0-2` is truly `TX_DISABLE` and NOT a power/reset/LED pin on GR6011.
4. **Produce minimal, clean patch on branch `fix/v24-tx-disable`:**
   - Fix `rtl9603d_pon.c` / DTS (`tx-disable` GPIO + proper `GPIO_EN` / `GPIO_DIR` handling, strictly **laser OFF by default** at boot!) and add a tiny read-only `gpio_regs` line to `epon_status` or `status` debugfs (`0x18003300/04/08/0c` and `0x1b023014`) so one boot proves the pin state definitively.
   - Verify patch applies cleanly with `git apply --check` and compile-check any edited `.c` file with host `gcc` / `clang` if available (do NOT clone/compile OpenWrt).
5. **Do NOT** commit dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`. Write exact findings, evidence, and patch notes to `~/gr6011-workers/w1-txdis/REPORT.md`.
