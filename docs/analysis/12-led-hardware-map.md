# Stock Firmware 6-LED Hardware Map — DIGISOL DG-GR6011 (`RTL9603CVD`)

Status: **static reverse engineering of stock firmware `240813` only** (no live hardware probing performed by W1; items marked `UNVERIFIED` are queued for W3 live probe).
Sources (read-only, gitignored): `firmware/240813/` (`uImage.kernel`, `dtb.dts`, `rootfs_tree/`, `custconf_tree/`) and `dumps/stock-240813/` (`root-hw-probe.txt`, `uboot-info.txt`).
Cross-checked against: [03-hardware-map-static.md](03-hardware-map-static.md), [04-live-silicon-facts.md](04-live-silicon-facts.md), and [08-phase3-fxs-pcm-map.md](08-phase3-fxs-pcm-map.md).

Verification tags:
- `[verified]` — directly observed in disassembly (`llvm-objdump`), kernel `ksymtab`/`rtk_reg_t` tables, `librtk.so`/`libmib.so` `DT_SYMTAB`, `dtb.dts`, scripts, or existing stock probe logs.
- `[inferred]` — deduced from SDK conventions or neighboring code; confirm on hardware.
- `UNVERIFIED` — not provable from static artifacts alone; queued for W3 live probe.

---

## 1. Master 6-LED Hardware Map (Front Panel, Left → Right)

Front-panel LED order per [04-live-silicon-facts.md](04-live-silicon-facts.md) (L→R): `PHONE`, `LAN`, `WAN`, `LOS`, `PON`, `POWER`.

| # | Front-Panel LED | Mechanism | Bank / Pin (Global GPIO) or HW-LED Index | Polarity | Pinmux / Control Registers | Stock Trigger / Blink / Solid / Off Behavior | Confidence / W3 Live Probe |
|---|---|---|---|---|---|---|---|
| 1 | **`PHONE`** (`FXS`) | SoC GPIO (`gpio-leds` candidate) via kernel VoIP FXS LED driver | **`gpio1` pin 6** (global GPIO **`38`**) | **Active-HIGH** in kernel table (`polarity[0..1] = {0, 0}` @ `0x805e2878`) — `UNVERIFIED` on PCB | `IO_GPIO_EN` (`0x1b00003c`, `reg_id 0x14`) — exact pinmux bit `UNVERIFIED` | `g_fxs_led_gpio[2] = {38, 38}` (`0x805e2870`), `g_fxs_led_gpio_en = 1` (`0x807162c0`). Kernel `VOIP_MGR_SET_LED_DISPLAY` (`0x803d7a10`) → `0x803e1304` → `0x804214e8`; `mainctrl` imports `rtk_SetLedDisplay` (`voip UpdateLed`). Exact off-hook / ring / SIP-reg blink mapping `UNVERIFIED`. | `[verified]` table in kernel; **physical binding, PCB polarity, & userspace blink states `UNVERIFIED` (W3)** |
| 2 | **`LAN`** | `RTL9603CVD` switch HW parallel LED **`pled5`** | `pled5` = **`gpio0` pin 12** (global GPIO **`12`**) | Switch HW controlled (`0x1b01e04c` / `parallelMode_set`) — active level `UNVERIFIED` | `IO_LED_EN` (`0x1b023010`) **`BIT(5)`** (`fid 0x40`); `0x1b01e068` **`BIT(6)`** (`fid 0x1b1`); `DATA_LED_CFG[5]` (**`0x1b01e018`**) | `hg322g_led_hw_init` (`0x801a5040`): `rtk_led_operation_set(0)` (parallel), `rtk_led_parallelEnable_set(5, 1)`, `rtk_led_config_set(5, 3 /* LED_TYPE_UTP3 */, &cfg)` with `SPD10/100/500/1000` link + act enabled; `rtk_led_blinkRate_set(3, 3)` (`LED_BLINK_GROUP_FORCE_MODE`). Matches live single RJ45 LAN port = switch port 3 / PHY 3. | `[verified]` code & port 3 match; **PCB polarity & blink rate ms `UNVERIFIED` (W3)** |
| 3 | **`WAN`** (`LED_INTERNET_GREEN` / `led_ppp_g`) | `gpio-leds` (DT node `/leds/led_ppp_g`) | **`gpio1` pin 7** (global GPIO **`39`**) | **Active-LOW** (`<0x04 0x07 0x01>` in `dtb.dts`) | `IO_GPIO_EN` (`0x1b00003c`). Overlaps unused `board_setting.pci1_gpio_rst = <0x04 0x07 0x00>` in `dtb.dts` (never read by kernel). | Default **`off`** in `dtb.dts`. Hardcoded in kernel `rtk_led` (`0x801a4a40`, `"LED_INTERNET_GREEN"` @ `0x805fd758`) and `board_hg322g` (`led_id = 6`, `0x801a50b8`). Driven by `bin/systemd` (`check_InternetLED`) via `/proc/internet_flag`: `'0'`=off, `'1'`=on, `'2'`=alt `led_id=7` (no-op on `board_hg322g`). | `[verified]` |
| 4 | **`LOS`** | `RTL9603CVD` switch HW parallel LED **`pled14`** | `pled14` = **`gpio0` pin 21** (global GPIO **`21`**) | Switch HW controlled (`LED_FORCE_VALUE_CFG` @ `0x1b01e054`) — physical active level `UNVERIFIED` | `IO_LED_EN` (`0x1b023010`) **`BIT(14)`** (`fid 0x37`); `0x1b01e068` **`BIT(15)`** (`fid 0x1a8`); `DATA_LED_CFG[14]` (**`0x1b01e03c`**) | Hardcoded in `pon_led.c` @ `0x806bb278 = 14`. `DATA_LED_CFG[14]` set to `type = 9` (`LED_TYPE_NONE`? / force-mode slot) with `FORCE_MODE = 1`. Kernel `led_swblink` kthread (`0x8022772c`) polls `rtk_ponmac_losState_get` (`0x8021c3e4`) and calls `rtk_pon_led_status_set(2, ...)`: **`los==1`** → status `0x13` → `modeForce(14, 0)` (HW `2` = **BLINK**, `blinkRate(3, 3)`); **`los==0`** → status `0x14` → `modeForce(14, 1)` (HW `0` = **OFF**). `libmib.so:set_los_led_state(0\|1\|2)` sends `0x15\|0x16\|0x17`. | `[verified]` code; **physical LED color/polarity & live LOS toggle `UNVERIFIED` (W3)** |
| 5 | **`PON`** | `RTL9603CVD` switch HW parallel LED **`pled4`** | `pled4` = **`gpio0` pin 10** (global GPIO **`10`**) | Switch HW controlled (`LED_FORCE_VALUE_CFG` @ `0x1b01e054`) — physical active level `UNVERIFIED` | `IO_LED_EN` (`0x1b023010`) **`BIT(4)`** (`fid 0x41`); `0x1b01e068` **`BIT(5)`** (`fid 0x1b2`); `DATA_LED_CFG[4]` (**`0x1b01e014`**) | Hardcoded in `pon_led.c` @ `0x806bb27c = 4`. `DATA_LED_CFG[4]` set to `type = 9`, `FORCE_MODE = 1`. Under stock `PON_LED_SPEC = 0` + `PON_MODE = 2` (EPON, `root-hw-probe.txt`), `libmib.so:set_pon_led_state` calls `rtk_pon_led_status_set(1, ...)` (`0x80226db4..0x80226e68`): status `0, 2` → `modeForce(4, 2)` (HW `1` = **ON**); status `1, 4` → `modeForce(4, 1)` (HW `0` = **OFF**); status `3` → `modeForce(4, 0)` (HW `2` = **BLINK**, `blinkRate(3, 4)`). `eponoamd` drives status + silent mode. Exact EPON OAM state-to-status mapping `UNVERIFIED`. | `[verified]` code; **exact OAM phase labels & live blink/solid polarity `UNVERIFIED` (W3)** |
| 6 | **`POWER`** (`LED_PWR_G`) | `gpio-leds` (DT node `/leds/led_pwr_g`) | **`gpio1` pin 3** (global GPIO **`35`**) | **Active-LOW** (`<0x04 0x03 0x01>` in `dtb.dts`) | `IO_GPIO_EN` (`0x1b00003c`). **Never claim/pulse for SLIC reset** ([08-phase3-fxs-pcm-map.md](08-phase3-fxs-pcm-map.md)). | Default **`on`** in `dtb.dts`. Also exposed via `rtk_led` `/proc/power_flag` (`0x805fd5cc`) and referenced by `bin/startup`. | `[verified]` |

---

## 2. Corrections & Reconciliation With Existing Docs

1. **`hg322g_led_hw_init` (`0x801a50a4`) calls `rtk_led_blinkRate_set(3, 3)`, NOT `rtk_led_modeForce_set(3, 3)`** `[verified]`
   - [03-hardware-map-static.md](03-hardware-map-static.md) line 20 listed `rtk_led_modeForce_set(3, 3)` at `0x8021f4a0`.
   - Kernel `ksymtab` proves:
     - `rtk_led_blinkRate_set` = `0x8021f4a0` (`ksymtab @ 0x8065f8f0`, mapper `+0xd2c/+0xd30`)
     - `rtk_led_modeForce_set` = `0x8021f544` (`ksymtab @ 0x8065f918`, mapper `+0xd40`)
   - Disassembly of `0x801a50a0..0x801a50a8`:
     ```text
     801a50a0: addiu $4, $zero, 0x3   # group = 3 (LED_BLINK_GROUP_FORCE_MODE)
     801a50a4: jal   0x8021f4a0       # rtk_led_blinkRate_set
     801a50a8: addiu $5, $zero, 0x3   # rate enum = 3
     ```
2. **`PHONE` / `FXS` LED is NOT absent from the stock kernel** `[verified]`
   - [03-hardware-map-static.md](03-hardware-map-static.md) stated no string or DTB node existed for `FXS / Phone`.
   - While absent from `dtb.dts`, `uImage.kernel` contains the complete FXS GPIO LED table and handlers (`"FXS LED GPIO setting error\n"` @ `0x8064d6d4`, `g_fxs_led_gpio[2] = {38, 38}` @ `0x805e2870`, `polarity[2] = {0, 0}` @ `0x805e2878`, `g_fxs_led_gpio_en = 1` @ `0x807162c0`).
3. **`IO_LED_EN` (`0x1b023010`) vs `IO_MODE_EN` (`0x1b023014`) on `RTL9603CVD` are cleanly disjoint** `[verified]`
   - Confirmed directly from the aligned 1-based `rtk_reg_t` table in both `uImage.kernel` (`base = 0x806a5878`, entry size `0x18`, struct `{offset, nf, default, w3, w4, fields_ptr}`) and `rootfs_tree/lib/librtk.so` (`base = 0x116454`).
   - There is **no conflict** between `IO_LED_EN` (`0x1b023010`, used by `dal_rtl9603cvd_led_parallelEnable_set`), `IO_MODE_EN` (`0x1b023014`, used by `i2c_mst1` `BIT(12)` and VoIP PCM `BIT(14)`), and `IO_GPIO_EN` (`0x1b00003c`).
   - U-Boot baseline (`dumps/stock-240813/uboot-info.txt`): `0xbb023010 = 0x00000000` (no parallel LEDs enabled by bootloader), `0xbb023014 = 0x000000c0`.

---

## 3. Verified `RTL9603CVD` LED & Pinmux Register Map

Source: `uImage.kernel` `rtk_reg_t` (`0x806a59f8..0x806a6684`), `rootfs_tree/lib/librtk.so` (`reg_id` 1-based from `0x116454`), and disassembly of `dal_rtl9603cvd_led_*` / `dal_rtl9603cvd_i2c_enable_set` / `dal_rtl9603cvd_gpio_state_set`.

| `reg_id` | Phys Addr | Name | `nf` | Default | Verified Fields / Bits | Used By |
|---|---|---|---|---|---|---|
| `0x11` | `0x1b023010` | **`IO_LED_EN`** | 21 | `0x00000000` | `fid 0x33` `[23]` (`SERI_LED_EN`/op mode); `fid 0x34..0x45` `[17:0]` (**`pled17..pled0`**, i.e. `pledN` = `BIT(N)`) | `dal_rtl9603cvd_led_parallelEnable_set` (`0x890ec`), `operation_set` (`0x882b4`) |
| `0x12` | `0x1b023014` | **`IO_MODE_EN`** | 17 | `0x00000000` | `fid 0x4b` `[14]` (VoIP PCM on `0x96030003`), `fid 0x4d` `[12:11]` (`I2C_EN[1:0]`; live `BIT(12)` = `i2c_mst1`) | `dal_rtl9603cvd_i2c_enable_set` (`0x86330`), kernel `0x801beaf4` |
| `0x13` | `0x1b000038` | `IO_UART_SEL` / mux | 15 | `0x00000000` | `fid 0x56..0x63` `[24:0]` | — |
| `0x14` | `0x1b00003c` | **`IO_GPIO_EN`** | 1 | `0x00010000` | `fid 0x64` `[0]` (array/pin-indexed in `dal_rtl9603cvd_gpio_state_set`) | `dal_rtl9603cvd_gpio_state_set` (`0x897b8`, passes `a0=0x14`) |
| `0x8d` | `0x1b01e000` | `LED_LED` (op mode) | 2 | `0x00000000` | `fid 0x18e` `[0]` (`0`=parallel, `1`=serial) | `dal_rtl9603cvd_led_operation_set` (`0x882b4`) |
| `0x8e` | `0x1b01e004` | **`DATA_LED_CFG[0..17]`** | 18 | `0x00200000` | Array stride `4` (`0x1b01e004 + 4*ledIdx`); `fid 0x18f` `[20:16]` (`LED_TYPE`), `fid 0x190..0x19e` (15 config bits) | `dal_rtl9603cvd_led_config_set` (`0x886ec`) |
| `0x8f` | `0x1b01e04c` | `LED_PAR_POLARITY` / active-low | 1 | `0x00010000` | `fid 0x19f` `[0]` | `dal_rtl9603cvd_led_parallelMode_set` (`0x89684`) |
| `0x90` | `0x1b01e050` | `LED_` (serial cfg) | 2 | `0x00000000` | `fid 0x1a0` `[0]` | — |
| `0x91` | `0x1b01e054` | **`LED_FORCE_VALUE_CFG[0..17]`** | 1 | `0x00020000` | `fid 0x1a1` `[1:0]`: `0`=`FORCE_OFF`, `1`=`FORCE_ON`, `2`=`FORCE_BLINK` (per `0x88f08`) | `dal_rtl9603cvd_led_modeForce_set` (`0x88f08`) |
| `0x92` | `0x1b01e05c` | **`LED_BLINK_RATE_CFG`** | 3 | `0x00000000` | `fid 0x1a2` `[5:3]` (group `3` = force-mode), `fid 0x1a3` `[2:0]` (group `0` = port) | `dal_rtl9603cvd_led_blinkRate_set` (`0x885f4`) |
| `0x93` | `0x1b01e068` | **`LED_PAR_EN` / `PON_LED_CFG`** | 22 | `0x00000000` | `fid 0x1a4` `[25]` (op mode), `fid 0x1a5..0x1b6` `[18:1]` (**`pled17..pled0`**, i.e. `pledN` = `BIT(N+1)`) | `dal_rtl9603cvd_led_parallelEnable_set` (`0x890ec`), `operation_set` (`0x882b4`) |
| `0x94` | `0x1b01e06c` | `LED_` (misc) | 2 | `0x00000000` | `fid 0x1b7` `[1:0]` | — |
| `0x95` | `0x1b01e070` | `LED_` (misc) | 2 | `0x00000000` | `fid 0x1b8` `[1:0]` | — |
| `0x96` | `0x1b01e078` | `LED_` (misc) | 3 | `0x00000000` | `fid 0x1b9` `[1]`, `fid 0x1ba` `[0]` | — |

### `pledN` Bit Mapping (`dal_rtl9603cvd_led_parallelEnable_set` @ `0x890ec`) `[verified]`

All 18 parallel LEDs follow the exact linear formula (`ledIdx = 0..17`):
- `reg 0x11` (`IO_LED_EN`, `0x1b023010`): `fid = 0x45 - ledIdx`, **`BIT(ledIdx)`**
- `reg 0x93` (`0x1b01e068`): `fid = 0x1b6 - ledIdx`, **`BIT(ledIdx + 1)`**
- `reg 0x8e` (`DATA_LED_CFG`, `0x1b01e004`): **`0x1b01e004 + 4 * ledIdx`**

For the 3 HW-LEDs used by DG-GR6011:
- **`pled4` (`PON`)**: `0x1b023010 BIT(4)`, `0x1b01e068 BIT(5)`, `DATA_LED_CFG[4] = 0x1b01e014`
- **`pled5` (`LAN`)**: `0x1b023010 BIT(5)`, `0x1b01e068 BIT(6)`, `DATA_LED_CFG[5] = 0x1b01e018`
- **`pled14` (`LOS`)**: `0x1b023010 BIT(14)`, `0x1b01e068 BIT(15)`, `DATA_LED_CFG[14] = 0x1b01e03c`

### `rtk_led_modeForce_set(ledIdx, mode)` Encoding (`0x88f08`) `[verified]`

| `rtk_led_force_mode_t` (`$5`) | Value written to `LED_FORCE_VALUE_CFG` (`0x1b01e054`, `fid 0x1a1`) | Effect (confirmed by `pon_led.c`) |
|---|---|---|
| `0` | **`2`** | **BLINK** (always paired with `rtk_led_blinkRate_set(3, rate)`) |
| `1` | **`0`** | **OFF** (`los_state == 0` → `0x14` → `modeForce(14, 1)`) |
| `2` | **`1`** | **ON** (`set_pon_led_state(1)` → `0x16` → `modeForce(4, 2)`) |

### `rtk_led_blinkRate_set(group, rate)` Encoding (`0x885f4`) `[verified]`

- `group = 0` (`PORT`): `0x1b01e05c` `fid 0x1a3` (`bits [2:0]`)
- `group = 3` (`FORCE_MODE`): `0x1b01e05c` `fid 0x1a2` (`bits [5:3]`)
- `rate` enum `1..7` writes HW value `1..7`; enum `0` writes `0` (verify visually against `bin/diag` strings `blink-32, blink-48, blink-64, blink-96, blink-128, blink-256, blink-512, blink-1024`).

---

## 4. Detailed Evidence by Script / Binary

### 4.1 Stock DTB & Scripts (`firmware/240813/`) `[verified]`
- **`dtb.dts` (`/leds`, `compatible = "gpio-leds"`):**
  - `led_ppp_g`: `label = "LED_INTERNET_GREEN"`, `gpios = <0x04 0x07 0x01>` (`gpio1-7`, active-low), `default-state = "off"`.
  - `led_pwr_g`: `label = "LED_PWR_G"`, `gpios = <0x04 0x03 0x01>` (`gpio1-3`, active-low), `default-state = "on"`.
  - No `/rtk_gpio_led` or `/leds_gpio_number` node exists in `dtb.dts` or `uImage.kernel`.
- **`rootfs_tree/etc/scripts/mpctl_led_label_trigger.sh`:** scans `/proc/device-tree/rtk_gpio_led/*/label` and writes match to `/sys/class/leds/$1/trigger`. Called by `etc/init.d/rc35` with `LED_PPP_G`; exits `1` on DG-GR6011 because `/proc/device-tree/rtk_gpio_led` is absent (SDK boilerplate).
- **`rootfs_tree/etc/scripts/board_init.sh`:** writes `"1-1,2-1"` to `/sys/class/leds/LED_USB0/device_name` (unused USB LED stub).
- **`rootfs_tree/etc/scripts/wlan_led_set.sh`:** runs `ifconfig $1 $2; echo $3 > /proc/$1/led` (unused Wi-Fi LED stub).
- **`rootfs_tree/etc/scripts/PON_serdes_disable.sh`:** toggles GPIO **`21`** (`pled14`, `LOS`) and GPIO **`10`** (`pled4`, `PON`) alongside switch reg `0x270`.
- **`custconf_tree/config_default.xml` (XOR key `tecomtec`, 14,378 B):** decoded in memory — contains **no** LED or GPIO pin definitions (only `CF_HW_RSTBTN_BLOCK=0`, `NTP_ENABLED=1`, `DNSDisabled=0`, default WAN/VoIP parameters). `config_default_hs.xml` (133 B, XOR `tecomtec`) also contains no LED/GPIO entries.

### 4.2 Userspace Binaries & Shared Libraries `[verified]`
- **`bin/mpctl`:** generic SDK test tool referencing `LED_EPHY1..4`, `LED_LOS`, `LED_PON`, `LED_PPP_G`, `LED_PWR_G`, `LED_SYSTEM_G`, `LED_USB`, `LED_VPN`, `LED_MGMT`, `/proc/internet_flag`, `/var/run/systemd.fifo` (`led_test 0|1`), and importing `set_pon_led_state`, `set_los_led_state`, `rtk_SetLedDisplay`.
- **`bin/startup`:** reads `MIB_PON_LED_SPEC` (default `0`), calls `rtk_pon_led_SpecType_set`, references `/proc/power_flag`.
- **`bin/systemd`:** `check_InternetLED` writes `echo %d > /proc/internet_flag`; handles `led_test` and `rtk_sys_pushbtn_ledpwr_action`.
- **`bin/eponoamd`:** imports `rtk_pon_led_SpecType_set` and `rtk_pon_led_status_set`, reads `PON_LED_SPEC`, logs `"in silent mode pon led %s"` (string @ `0x496644`, ref @ `0x40622c`).
- **`bin/pondetect`:** long-laser monitor calls `/bin/diag debug gpio set pin %d databit 1` (TX disable, not a front-panel LED).
- **`bin/omci_app`:** GPON OMCI daemon (unused in EPON mode `PON_MODE=2`); no direct LED/GPIO definitions found.
- **`bin/voip_gwdt`:** watchdog launcher for `/etc/app.gwdt` (`/bin/mainctrl`, `/bin/voipnetlink`); no LED logic itself.
- **`bin/mainctrl` + `lib/libvoip_manager.so`:** `mainctrl` calls `rtk_SetLedDisplay` (`0x1a8e4`, 460 B, `chid=%u LED_ID=%u mode=%d`) and logs `"voip UpdateLed"` (`0x1ada94`, `0x1adbb4`). `libvoip_manager.so` also exports `rtk_GpioControl` (`0x1a668`) and `rtk_GetLEDStatus` (`0x1aab0`).
- **`lib/libmib.so`:**
  - `set_pon_led_state(state)` (`0x000a8bf8`, 296 B): reads MIB `0x948` (`PON_MODE`: `1`→arg `$4=0` GPON, `2`→arg `$4=1` EPON), maps `state = 0|1|2` → `rtk_pon_led_status_set(mode, 0x15|0x16|0x17)`.
  - `set_los_led_state(state)` (`0x000a8d20`, 212 B): calls `rtk_pon_led_status_set(2, 0x15|0x16|0x17)` for `state = 0|1|2`.

### 4.3 Kernel `pon_led.c` (`0x802255f4..0x802277e0`) `[verified]`
- Global LED indices: **`0x806bb278 = 14`** (`pled14` = `LOS`, 40 refs), **`0x806bb27c = 4`** (`pled4` = `PON`, 99 refs), `0x806bb280 = 3` (0 refs).
- `rtk_pon_led_SpecType_set(spec)` (`0x80225664`): stores `spec` (`0..10`) at `0x80920560`, spawns kernel thread **`led_swblink`** (`0x8022772c`).
- `led_swblink` (`0x8022772c`): polls `rtk_ponmac_losState_get` (`0x8021c3e4`) every 5 ticks; on state change calls `rtk_pon_led_status_set(2, los==1 ? 0x13 : 0x14)`.
- `rtk_pon_led_status_set(ledType, status)` (`0x8022576c`):
  - `ledType = 0` (GPON) → `pled4` (`0x806bb27c`); `specType = 0` dispatches @ `0x80226130`.
  - `ledType = 1` (EPON) → `pled4` (`0x806bb27c`); `specType = 0` dispatches via jump table `0x8059e78c` (`status 0..9`):
    - `0, 2` → `0x80226de8`: `modeForce(4, 2)` (HW `1` = ON)
    - `1, 4` → `0x80226db4`: `modeForce(4, 1)` (HW `0` = OFF)
    - `3` → `0x80226e1c`: `modeForce(4, 0)` (HW `2` = BLINK) + `blinkRate(3, 4)`
    - `7, 8, 9` → `0x80226d14/38/5c` (force ON/BLINK/restore)
  - `ledType = 2` (`LOS`) → `pled14` (`0x806bb278`); `specType = 0` dispatches via jump table `0x8059e84c` (`status 0x13..0x17`):
    - `0x13` (LOS alarm) → `0x80227690`: `modeForce(14, 0)` (HW `2` = BLINK) + `blinkRate(3, 3)`
    - `0x14` (LOS clear) → `0x802276d8`: `modeForce(14, 1)` (HW `0` = OFF)
    - `0x15` → `0x802275fc`: `modeForce(14, 1)` (HW `0` = OFF)
    - `0x16` → `0x8022761c`: `modeForce(14, 2)` (HW `1` = ON)
    - `0x17` → `0x8022763c`: restore saved mode
- `0x802255f4`: initializes `pled14` with `rtk_led_parallelEnable_set(14, 1)`, `rtk_led_config_set(14, 9, &cfg)` (`cfg.FORCE_MODE = 1` @ `+0x30`), `rtk_led_modeForce_set(14, 1)`.

### 4.4 Kernel FXS / `PHONE` LED Driver (`0x803d7a10`, `0x803e1304`, `0x80421a80..0x80421f0c`) `[verified]`
- `VOIP_MGR_SET_LED_DISPLAY` (`0x803d7a10`, jump table @ `0x805dec64`, states `0..6`) → `0x803e1304(chid, led_id, mode, flag)` → `ctx->+0x34` (`led_id=0`) or `ctx->+0x38` (`led_id=1`) → `0x804214e8`.
- `g_fxs_led_gpio_en @ 0x807162c0` defaults to **`1`** (set/cleared by `0x803dbeac`/`0x803dbec0`).
- `g_fxs_led_gpio[2] @ 0x805e2870 = { 38, 38 }` (**`gpio1` pin 6**).
- `g_fxs_led_polarity[2] @ 0x805e2878 = { 0, 0 }` (`0` = active-HIGH: `state==1` calls `gpiod_set_value(38, 1)`; `state==0` calls `gpiod_set_value(38, 0)`).
- Ops table @ `0x805e2884` points to `0x80421bec` (set) and `0x80421d4c`.
- **Negative check:** `0x80421b08` (init) and `0x805e2884` have no direct `jal`/literal hits outside their table — confirm live in W3 that GPIO `38` actually drives the physical `PHONE` LED and verify its true active polarity.

---

## 5. OpenWrt Verification Checklist for W3 (Live Probe)

1. Read live baseline: `devmem 0x1b023010 32`, `devmem 0x1b023014 32`, `devmem 0x1b00003c 32`, `devmem 0x1b01e000 32`, `devmem 0x1b01e014 32`, `devmem 0x1b01e018 32`, `devmem 0x1b01e03c 32`, `devmem 0x1b01e04c 32`, `devmem 0x1b01e054 32`, `devmem 0x1b01e05c 32`, `devmem 0x1b01e068 32`.
2. **`PHONE` (`gpio1-6`, global `38`):** export/toggle GPIO `38` (`0` vs `1`), confirm physical `PHONE` LED lights and verify active-high vs active-low polarity.
3. **`PON` (`pled4`, `0x1b023010 BIT(4)`):** force `LED_FORCE_VALUE_CFG[4]` (`0x1b01e054` array) through `0`, `1`, `2`; confirm physical `PON` LED off/on/blink polarity and LED color.
4. **`LOS` (`pled14`, `0x1b023010 BIT(14)`):** force `LED_FORCE_VALUE_CFG[14]` through `0`, `1`, `2`; confirm physical `LOS` LED off/on/blink polarity (especially whether `los_state==1` blinks red/amber or solid red).
5. **`LAN` (`pled5`, `0x1b023010 BIT(5)`):** confirm `DATA_LED_CFG[5]` (`0x1b01e018`) drives physical `LAN` LED on RJ45 link/activity and verify `parallelMode_set` (`0x1b01e04c`) polarity.
6. **`WAN` (`gpio1-7`, `39`) & `POWER` (`gpio1-3`, `35`):** already active in OpenWrt DTS (`green:wan`, `green:power`); visually re-confirm both match front-panel silkscreen labels.
7. Confirm `blinkRate` enum `0..7` → `32..1024 ms` mapping visually with a forced blink test.
