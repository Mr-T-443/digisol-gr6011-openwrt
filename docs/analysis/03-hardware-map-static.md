# Static Hardware Map — DIGISOL DG-GR6011 / VSOL HG322G (RTL9607C)

Status: **static analysis of stock firmware `240813` only** (pending live verification on UART/shell).
Source tree (read-only): `/home/shuhaib/routerv1/firmware/240813/` (`uImage.kernel`, `dtb.dts`, `rootfs_tree/`, `custconf_tree/`).
Builds on [01-stock-firmware-240813.md](file:///home/shuhaib/routerv1/docs/analysis/01-stock-firmware-240813.md) and [02-boot-bringup.md](file:///home/shuhaib/routerv1/docs/research/02-boot-bringup.md) without repeating flash/boot basics.

Verification tags:
- `[verified]` — directly observed in firmware file, strings, decrypted XML, or MIPS32r2 disassembly (`llvm-objdump`).
- `[inferred]` — deduced from SDK naming, sibling boards, or incomplete clues; must be confirmed on live hardware.

---

## Executive Summary Table

| Subsystem | Finding | Primary Evidence | Confidence | Live Test to Confirm |
|---|---|---|---|---|
| **Kernel board ID** | Built-in `board_hg322g` LED ops driver (`0x806a3c90`) initialized at `0x808c63a0` | `uImage.kernel` @ `0x5ed878`, `0x693c90`, `0x808c63a0` | `[verified]` | `dmesg \| grep -iE "hg322\|rtk led\|rtk gpio"` |
| **Power LED** | `LED_PWR_G` on **bank1 pin 3** (global GPIO **35**), active-low, default `on`; also `/proc/power_flag` | `dtb.dts` (`led_pwr_g`), `uImage.kernel` `0x5ed5cc`, `0x5ed824` | `[verified]` in DTB | Toggle GPIO 35 or check `/sys/class/leds/` |
| **Internet LED** | `LED_INTERNET_GREEN` on **bank1 pin 7** (global GPIO **39**), active-low, default `off`; hardcoded in kernel `rtk_led` + `board_hg322g` (`led_id=6`), driven via `/proc/internet_flag` (`0`/`1`/`2`) | `dtb.dts` (`led_ppp_g`), `uImage.kernel` `0x801a4a40`, `0x801a50b8`, `0x801a4874`, `systemd` `0x10110` | `[verified]` | `echo 1 > /proc/internet_flag`; observe LED |
| **LAN HW LED (`pled5`)** | `hg322g_led_hw_init` (`0x801a5040`) enables **parallel LED index 5** (`pled5` = **bank0 pin 12**, global GPIO **12**) mapped to **`LED_TYPE_UTP3` (type 3)** with 10/100/500/1000M link+act; also calls `rtk_led_modeForce_set(3, 3)` | `uImage.kernel` `0x801a5040`, `bin/diag` `LED_TYPE_*` & `LED_CONFIG_*`, `pinctrl-rtl9607c.c` | `[verified]` code; physical LED label `[inferred]` | `diag led get config led 5`; plug/unplug RJ45 |
| **PON / LOS LEDs** | Not in DTB; `mpctl` references `LED_PON`, `LED_LOS`, `LED_EPHY1..4`, `LED_MGMT`, `LED_USB`, `LED_VPN`, `LED_SYSTEM_G`. `startup` calls `rtk_pon_led_SpecType_set` from `PON_LED_SPEC` (default `0`). `PON_serdes_disable.sh` touches **GPIO 10** (`pled4`, `LED_PON` in engboard) and **GPIO 21** (`pled14`, `LED_LOS` in engboard) | `bin/mpctl`, `bin/startup`, `bin/configd`, `PON_serdes_disable.sh`, `rtl9607c_engboard.dts` | `[inferred]` | `ls /sys/class/leds/`; `diag led get parallel-state`; `diag debug gpio get pin 10/21` |
| **Reset button** | `btn,reset` on **bank1 pin 5** (global GPIO **37**), active-low, `KEY_RESTART` (`0x198`). `systemd` runs `setup_pushbtn_thread` / `rtk_sys_pushbtn_reset_action` | `dtb.dts`, `bin/systemd` `0x106d0..0x10884` | `[verified]` | Press reset; check `cat /proc/interrupts` & `evtest` / `dmesg` |
| **Wi-Fi button (template)** | `btn,wifi` on **bank1 pin 2** (global GPIO **34**), active-low, `KEY_WLAN` (`0xee`). Likely unused SDK leftover (no Wi-Fi on GR6011) | `dtb.dts`, `bin/systemd` | `[verified]` in DTB; unused `[inferred]` | Physical PCB inspection |
| **Ethernet switch / LAN port** | Single RJ45 LAN port. **Two conflicting clues:** (1) `dtb.dts` has `ext_gphy { port_mapping_phyAddr = <0 0>; }` — **never referenced by kernel code** (DTB-only leftover); (2) `hg322g_led_hw_init` sets `pled5` to **`LED_TYPE_UTP3`**, hinting **port 3**! `WAN_PHY_PORT=5` in `custconf`. `PORT_REMAPPING` default is identity `00..0a`. CPU port is `port@9` (`gmac0`) | `dtb.dts`, `custconf_tree/config_default_hs.xml`, `uImage.kernel` `0x801a5040`, `bin/configd` | `[inferred]` — test **port 3** & **port 0** first! | `diag port get link-status port all` & `diag port get phy-reg` while cable plugged in |
| **Optical / BOSA** | `rtkbosa` supports RTL8290B, RTL8290C, Semtech GN25L95/98, GN28L95/96/97(B), UXFASTIC UX3320/3320S/3360/3361. Only calls `insert_europa.sh` (8290B: `I2C_PORT=1 INTR_PIN=4 TXDIS_PIN=2 TXPWR_PIN=4`) and `insert_europa_8290c.sh` (8290C: `I2C_PORT=1`). Calibration in `/var/config/rtkbosa_*.bin` (`var/config_static/` is empty in rootfs) | `bin/rtkbosa`, `etc/scripts/rtkbosa.sh`, `insert_europa*.sh`, `europa_8290{b,c}_drv.ko` | `[verified]` drivers; installed IC `[inferred]` | `cat /var/config/rtkbosa_*` (md5/backup), `dmesg \| grep -i bosa`, `flash get BOSA_VENDOR_NAME` |
| **FXS / SLIC / VoIP** | Built-in **DUSLIC XS** (`drv_dxs_linux` v1.3.1.0), fw `/image/fw_dxs-2.1.3.bin` + `/image/IBB12_R600.BIN`. Kernel `0x801beb1c` sets `IO_MODE_EN` (`0x1b023014`) to **`IO_MODE_SLIC_ZSI` (bit 16)**; kernel `0x801be940` pulses **global GPIO 5** (`gpio0` pin 5) H→L→H (200 ms each) | `uImage.kernel` `0x5d2274`, `0x801be940`, `0x801beb1c`, `/image/`, `pinctrl-rtl9607c.c` | `[verified]` | `dmesg \| grep -iE "slic\|dxs\|GPIO 5"`; PCB SLIC chip marking |
| **RAM / Flash** | Auto-detected DRAM (`DEBUG_MEM_AUTO` + PBO carveout in `prom.c`); **128 MB** per gist/product spec. SPI NOR uses `Luna SPI NOR FLASH G3 driver` with standard JEDEC table (`w25q128`, `gd25q128`, `mx25l12805d`, `mx25l12855e`, `en25qh128`, `n25q128a11/13`, `s25fl128s`, etc.) | `uImage.kernel` `0x5d9c94`, `0x5f0690..0x5f0cb4`, `0x600d64` | `[verified]` driver; exact chip/size pending | `cat /proc/mtd`, `cat /proc/meminfo`, `dmesg \| grep -iE "nor\|jedec\|mem_size"` |
| **UART0 / Clocks / WDT** | `uart0` @ `0x18002000`, `clock-frequency = 0xbc19200` (197,235,200 Hz → div `107.01` @ 115200). `luna_watchdog` enabled in `rc34` (`/proc/luna_watchdog/watchdog_flag`). Thermal via `rtk_switch_thermal_get`. `ictl@1f000000` present in stock DTB | `dtb.dts`, `rc34`, `uImage.kernel` `0x5da6d0`, `0x669d93` | `[verified]` | UART bootlog + `cat /proc/luna_watchdog/registers` |
| **PCIe reset conflict** | `board_setting` maps `pci0_gpio_rst = gpio1 8`, `pci1_gpio_rst = gpio1 7` (overlaps `LED_INTERNET_GREEN`). Kernel only reads `pci0_gpio_rst` (`0x801a4ef0`); `pci1_gpio_rst` is DTB-only | `dtb.dts`, `uImage.kernel` `0x801a4ef0` | `[verified]` | Leave PCIe disabled (no Wi-Fi on GR6011) |

---

## 0. Bonus Discovery: Decrypted `custconf_tree/config_default.xml`

`custconf_tree/config_default.xml` (14,378 bytes) is **XOR-obfuscated with the repeating 8-byte ASCII key `tecomtec`** `[verified]`.
Decrypting it yields standard `<Config_Information_File_8671>` XML (189 lines) containing default UI/management settings (no GPIO/PHY pin definitions), including:
- `DEVICE_TYPE=1`, `LAN_IP_ADDR=192.168.3.1`, `CF_HW_RSTBTN_BLOCK=0` (hardware reset button enabled), `VOIP_TBL.TONE_OF_COUNTRY=13`, `TONE_SUB_ID=1`.
- Default credentials present in stock XML (`USER_NAME=user`, `SUSER_NAME=admin`, `TELNET_USER=admin` — omitted here from repeating passwords beyond existing docs; note `TELNET_PASSWD` is set).
- `custconf_tree/config_default_hs.xml` is plaintext `[verified]`:
  ```xml
  <Config_Information_File_HS>
  <Value Name="WAN_PHY_PORT" Value="5"/>
  <Value Name="PON_MODE" Value="1"/>
  </Config_Information_File_HS>
  ```
- Note: `rootfs_tree/etc/config_default.xml` is a symlink to `/custconf/config_default.xml`, and `custconf_tree/custname` is `Digisolver` `[verified]`.

Factory defaults extracted from the `bin/configd` MIB table (entry stride `0x48` bytes; `size`, `def_ptr`, `mib_id`, `type` at offset `+0x38` from entry name) `[verified]`:

| MIB Name | ID | Size | Default in `configd` | Override in `custconf` |
|---|---|---|---|---|
| `WAN_PHY_PORT` | `0x07e1` | 4 | `"4"` | **`"5"`** (`config_default_hs.xml`) |
| `PON_MODE` | `0x0949` | 4 | `"0"` (Ethernet/AE) | **`"1"`** (GPON, `config_default_hs.xml`) |
| `PON_SPEED` | `0x0a8e` | 4 | `"0"` (1G/2.5G) | — |
| `PON_LED_SPEC` | `0x094b` | 4 | `"0"` | — |
| `PORT_REMAPPING` | `0x0a9f` | 32 | `"00 01 02 03 04 05 06 07 08 09 0a"` | — |
| `VS_PORT_REMAPPING` | `0x0158` | 32 | `"00 00 00 00 00 00 00 00 00 00 00"` | — |
| `LAN_PHY_RECOVERY` | `0x0151` | 1 | `"0"` | — |
| `HW_WLAN_LED_TYPE` | `0x083c` | 1 | `"7"` | — |
| `ELAN_MAC_ADDR` | `0x07d3` | 6 | `"00E04C867001"` | Per-unit in `config` JFFS2 |
| `BOSA_CUSTOMER_CONFIG_MODE` | `0x0181` | 1 | `"0"` | — |
| `BOSA_VENDOR_NAME` | `0x0182` | 16 | `"Realtek"` | Updated by `rtkbosa` |
| `BOSA_PART_NUMBER` | `0x0195` | 16 | `""` | Updated by `rtkbosa` |
| `HW_HWVER` | `0x07d9` | 32 | `"RTL960x"` | — |
| `HW_PRIVATE_HWVER` | `0x0a95` | 33 | `"-"` | `HG-R14010G` (`fwu_ver`) |
| `HW_CWMP_PRODUCTCLASS` | `0x07d8` | 64 | `"IGD"` | `DG-GR6011` (`fwu.sh`) |

---

## 1. LEDs

### 1.1 Stock DTB LED Nodes (`firmware/240813/dtb.dts`) `[verified]`

The stock DTB contains **only** `/leds` (`compatible = "gpio-leds"`), with two LEDs referencing `&bank1` (phandle `0x04`):
- `led_ppp_g`: `label = "LED_INTERNET_GREEN"`, `gpios = <0x04 0x07 0x01>` (`&gpio1 7 GPIO_ACTIVE_LOW`, global GPIO `32 + 7 = 39`), `default-state = "off"`.
- `led_pwr_g`: `label = "LED_PWR_G"`, `gpios = <0x04 0x03 0x01>` (`&gpio1 3 GPIO_ACTIVE_LOW`, global GPIO `32 + 3 = 35`), `default-state = "on"`.

**Neither `/rtk_gpio_led` nor `/leds_gpio_number` exists anywhere in `dtb.dts` or `uImage.kernel`** `[verified]` (byte-searched across the full kernel + DTB blob).

### 1.2 Why `rc35` calls `mpctl_led_label_trigger.sh LED_PPP_G` vs `LED_INTERNET_GREEN` `[verified]`

- `etc/init.d/rc35` runs:
  ```sh
  /bin/sh /etc/scripts/mpctl_led_label_trigger.sh LED_PPP_G
  ```
- `etc/scripts/mpctl_led_label_trigger.sh` scans `/proc/device-tree/rtk_gpio_led/*/label` for `$1` (`LED_PPP_G`) and writes the matching child node name to `/sys/class/leds/$1/trigger`. Because `/proc/device-tree/rtk_gpio_led` does **not** exist in GR6011's DTB, this script exits 1 (`echo $DIR_PRFIX_PATH not directory!`) — it is generic SDK boilerplate for other boards (e.g., G3/CA/RTL9607C boards that use `rtk_gpio_led`).
- Meanwhile, `LED_INTERNET_GREEN` **is** both the DTB label under `/leds/led_ppp_g` and hardcoded in the kernel's `rtk_led` driver (`0x801a4a40` compares DT child `label` property against `"LED_INTERNET_GREEN"` at `0x805fd758`).
- `bin/mpctl` also references generic SDK LED names and paths `[verified]`:
  - Labels: `LED_EPHY`, `LED_EPHY1`..`LED_EPHY4`, `LED_LOS`, `LED_PON`, `LED_PPP_G`, `LED_PWR_G`, `LED_SYSTEM_G`, `LED_USB`, `LED_VPN`, `LED_MGMT`.
  - Paths: `/proc/device-tree/leds_gpio_number/%s/linux,led_gpio`, `/sys/class/leds/%s/{brightness,max_brightness,trigger}`, `/sys/class/leds/LED_MGMT/{trigger,device_name}`, `/proc/internet_flag`, `/var/run/systemd.fifo` (`echo led_test 0|1`), triggers `none`, `netdev`, `usbdev`.
  - Functions imported from `libmib.so`: `set_pon_led_state`, `set_los_led_state`, `rtk_SetLedDisplay`.
- `etc/scripts/board_init.sh` writes `echo "1-1,2-1" > /sys/class/leds/LED_USB0/device_name` (generic USB LED stub — GR6011 has no USB `[inferred]`).
- `etc/scripts/wlan_led_set.sh` runs `ifconfig $1 $2; echo $3 > /proc/$1/led` (generic Wi-Fi stub).
- `bin/systemd` drives Internet LED via `check_InternetLED` → `echo %d > /proc/internet_flag` (`0x10110`) `[verified]`.

### 1.3 Built-in Kernel Drivers: `rtk_led` + `board_hg322g` (`uImage.kernel`) `[verified]`

Disassembly of `uImage.kernel` (load `0x80010000`) reveals **three** closely related platform components:

1. **`rtk_led` driver** (driver struct @ `0x806a3bb4`, `of_match` @ `0x805999c0` containing `"realtek,g3hgu-led"` / `"realtek,g3lite-led"`):
   - Probe @ `0x801a4a40`: iterates DT child nodes, checks `label` (`0x8065618c`) == `"LED_INTERNET_GREEN"` (`0x805fd758`), reads `gpios` (`0x805fcc20`), stores GPIO number at `0x806a3c5c` (`0x806a3c44 + 0x18`) and active-low flag at `0x806a3c14` (`0x806a3bfc + 6*4`).
   - Logs: `"RTK LED Driver : LED_POWER_GREEN:LED(%d), LED_WPS_GREEN:LED(%d), LED_INTERNET_GREEN:LED(%d)\n "` (`0x805fd76c`) using slots `+0x08` (`0x806a3c4c`), `+0x34` (`0x806a3c78`), `+0x18` (`0x806a3c5c`) — all initialized to `-1` until matched.
   - Creates proc entries (`0x805fd5cc..0x805fd624`): `power_flag`, `internet_flag`, `load_default`, `load_ah_default`, `load_reboot`, `factory_mode`, `catv_control`.
     - `internet_flag` write handler (`0x801a4874`): accepts `'0'` (both off), `'1'` (LED ID 6 on, 7 off), `'2'` (LED ID 6 off, 7 on) via registered `led_on_cb`/`led_off_cb` (`0x801a4bb4`/`0x801a4bdc`).
     - `catv_control` write handler (`0x801a4e40`): accepts `'0'`/`'1'` and toggles **LED ID 2** (not populated on GR6011 `[inferred]`).

2. **`board_hg322g` board LED driver** (struct @ `0x806a3c90`, string `"board_hg322g"` @ `0x805fd878`, registered by initcall @ `0x808c63a0`) `[verified]`:
   - `0x808c63a0` init sequence:
     ```c
     rtk_switch_init();            // 0x80217f20
     rtk_gpio_init(0);             // 0x802205d0 (mapper +0xea0)
     rtk_led_init();               // 0x8021f3b0 (mapper +0xd18)
     hg322g_led_hw_init();         // 0x801a5040
     register_led_ops(&board_hg322g); // 0x801a4b54(0x806a3c90)
     ```
   - `board_hg322g` callbacks:
     - `+0x04` = `0x801a5118`: configures GPIO `*(0x806a3c5c)` (`LED_INTERNET_GREEN`) as output (`mapper +0xe78`, mode `1`) and sets databit `1` (`mapper +0xe80`, value `1`).
     - `+0x08` = `0x801a50b8(led_id, val)`: applies polarity table `*(0x806a3bfc + led_id*4)`; **if `led_id == 6`**, drives `*(0x806a3c5c)` (`LED_INTERNET_GREEN`) via `gpio_to_desc`/`gpiod_set_value` (`0x801a0a14`/`0x8019fd88`). All other `led_id` values are no-ops.
   - **`hg322g_led_hw_init` (`0x801a5040`) — CRITICAL HARDWARE CLUE**:
     ```c
     rtk_led_config_t cfg = { 0 }; // size 0x44 = 17 uint32s (exact match to bin/diag LED_CONFIG_*)
     cfg.SPD10ACT    = 1; // +0x0c
     cfg.SPD100ACT   = 1; // +0x10
     cfg.SPD500ACT   = 1; // +0x14
     cfg.SPD1000ACT  = 1; // +0x18
     cfg.SPD10       = 1; // +0x20
     cfg.SPD100      = 1; // +0x24
     cfg.SPD500      = 1; // +0x28
     cfg.SPD1000     = 1; // +0x2c

     rtk_led_operation_set(0);          // 0x8021f400 (+0xd20): 0 = LED_OP_PARALLEL
     rtk_led_parallelEnable_set(5, 1);  // 0x8021f594 (+0xd48): parallel LED index 5 = ENABLED
     rtk_led_config_set(5, 3, &cfg);    // 0x8021f4cc (+0xd34): ledIdx=5, type=3 (LED_TYPE_UTP3!)
     rtk_led_modeForce_set(3, 3);       // 0x8021f4a0 (+0xd30): ledIdx=3, mode=3
     ```
     - Per `bin/diag` (`LED_TYPE_UTP0`..`LED_TYPE_NONE` at offset `0x00, 0x10, ...`), **`type = 3` is `LED_TYPE_UTP3`** `[verified]`.
     - Per `pinctrl-rtl9607c.c` (`pled5_pins[] = { 12 }`), **parallel LED index 5 is global GPIO 12 (`gpio0` pin 12)** `[verified]`.
     - `LED_CONFIG_*` struct layout confirmed by `bin/diag` (`0x1cdce8..0x1cdea8`): 17 fields × 4 bytes = `0x44` bytes (`COL, TX_ACT, RX_ACT, SPD10ACT, SPD100ACT, SPD500ACT, SPD1000ACT, DUP, SPD10, SPD100, SPD500, SPD1000, FORCE_MODE, PON_LINK, PON_WARNING, PON_ALARM, SOC_LINK_ACK`).
     - What `rtk_led_modeForce_set(3, 3)` sets (likely force-off/normal on LED 3) is `[inferred]` — confirm via `diag led get mode`.
   - `bin/startup` also invokes `rtk_pon_led_SpecType_set` using `MIB_PON_LED_SPEC` (default `0`), and `libmib.so` provides `rtk_pon_led_status_set` / `set_pon_led_state` / `set_los_led_state` `[verified]`.

### 1.4 Consolidated Candidate LED Table

| LED Function | GPIO / Mux | Polarity | Source | Status |
|---|---|---|---|---|
| Power (`LED_PWR_G`) | `gpio1` pin **3** (global **35**) | Active-low, default `on` | `dtb.dts` | `[verified]` |
| Internet (`LED_INTERNET_GREEN`) | `gpio1` pin **7** (global **39**) | Active-low, default `off` | `dtb.dts` + `rtk_led` + `board_hg322g` | `[verified]` |
| LAN (HW parallel LED 5) | `pled5` = `gpio0` pin **12** (global **12**), `LED_TYPE_UTP3` | Switch HW controlled | `board_hg322g` (`0x801a5040`) | `[verified]` code; physical mapping `[inferred]` |
| PON (candidate) | `pled4` = `gpio0` pin **10** (global **10**) | Switch HW / GPIO? | `PON_serdes_disable.sh` + `rtl9607c_engboard.dts` | `[inferred]` |
| LOS (candidate) | `pled14` = `gpio0` pin **21** (global **21**) | Switch HW / GPIO? | `PON_serdes_disable.sh` + `rtl9607c_engboard.dts` | `[inferred]` |
| FXS / Phone | Unknown — no string or DTB node found | — | — | `[inferred: check PCB/live GPIO]` |

---

## 2. Buttons / Keys

### 2.1 Stock DTB (`dtb.dts`) `[verified]`
```dts
gpio-keys {
    compatible = "gpio-keys";
    autorepeat;

    btn_reset {
        label = "btn,reset";
        gpios = <0x04 0x05 0x01>;   /* &gpio1 pin 5, global GPIO 37, GPIO_ACTIVE_LOW */
        linux,code = <0x198>;       /* KEY_RESTART */
    };

    btn_wifi {
        label = "btn,wifi";
        gpios = <0x04 0x02 0x01>;   /* &gpio1 pin 2, global GPIO 34, GPIO_ACTIVE_LOW */
        linux,code = <0xee>;        /* KEY_WLAN */
    };
};
```
Note: `btn_reset` (`&gpio1 5`, active-low) is identical across all known RTL9607C reference-derived ONUs (BT-G711AX, ASEE-1447, `rtl9607c_engboard.dts`). `btn_wifi` (`&gpio1 2`) is almost certainly a shared template entry since GR6011 has no Wi-Fi `[inferred]`.

### 2.2 Kernel `rtk_gpio` Driver & Userspace `bin/systemd` `[verified]`
- Kernel `rtk_gpio` driver (`0x806a3b4c`, probe @ `0x801a46ec`, `of_match` @ `0x80599768` containing `"realtek,g3hgu-gpio"` / `"realtek,g3lite-gpio"`) looks up `wps-gpio`, `wifi-gpio`, and `reset-gpio` and sets them to input mode (`gpiod_direction_input`).
- `etc/init.d/rc18` spawns `/bin/systemd&` (Realtek vendor daemon, not systemd). Strings in `bin/systemd` (`0x106a0..0x10884`):
  - Creates pushbtn thread (`setup_pushbtn_thread`, logs `Create new theread for pushbtn`).
  - Actions: `rtk_sys_pushbtn_reset_action`, `rtk_sys_pushbtn_wifi_action`, `rtk_sys_pushbtn_wps_action`, `rtk_sys_pushbtn_ledpwr_action`.
  - Factory test hooks: `reset button [btn_factorymode]` / `RSTPUSH`, `wifi button [btn_factorymode]` / `WIFIPUSH`, `wps button [btn_factorymode]` / `WPSPUSH`, `btn_test` / `led_test` via `/var/run/systemd.fifo`.
  - Reads evdev events (`%d (%s), code %d , value %d`).
  - `CF_HW_RSTBTN_BLOCK` is `"0"` (not blocked) in decrypted `custconf_tree/config_default.xml`.
- `etc/scripts/reset_default.sh` checks `/proc/cmdline` for `rst2dfl=1` (removes `/etc/config/lastgood.xml`); `etc/scripts/check_province.sh` also checks `nv getenv rst2dfl` and runs `flash default cs`.
- **Debounce / hold-time:** Not stored as readable strings in `bin/systemd` or `dtb.dts` (no `debounce-interval` property in `dtb.dts`) — default Linux `gpio-keys` debounce applies in kernel; userspace hold threshold is `[unknown — confirm by live test]`.

---

## 3. Ethernet / Switch Topology

### 3.1 Stock DTB vs Actual Kernel Usage `[verified]`
- `dtb.dts`:
  - `switch@0`: `compatible = "rtk,switch"`, GIC IRQ `15`.
  - `ethernet@0`: `compatible = "rtk,gmac"`:
    - `gmac0`: `0x18012000` (size `0x2000`), GIC IRQ `36`, `rx-ring-size = <0x200 0x40 0x40 0x40 0x40 0x40>`, `rx-buff-size = <0x640>` (1600 B).
    - `gmac1`: `0x18014000` (size `0x2000`), GIC IRQ `38`, `rx-ring-size = <0x100 0x20 0x20 0x20 0x40 0x20>`, `rx-buff-size = <0x640>`.
    - `gmac2`: `0x18016000` (size `0x2000`), GIC IRQ `40`, `rx-ring-size = <0x100 0x20 0x20 0x20 0x40 0x20>`, `rx-buff-size = <0x640>`.
  - `ext_gphy`: `compatible = "realtek,ext-gphy"`, `num-cells = <2>`, `port_mapping_phyAddr = <0 0>`.
- **Critical negative result:** Byte-searching `uImage.kernel` *outside* the appended DTB (`0..0x8ce160`) returns **zero** references to `ext_gphy`, `realtek,ext-gphy`, or `port_mapping_phyAddr` `[verified]`. So `ext_gphy` is **unused DTB boilerplate** from a reference DTS, **not** proof that GR6011 has an external GPHY or uses port 0!
- Kernel NIC driver is `drivers/net/ethernet/realtek/rtl86900/nicDriver/re8686_rtl9607c.c` (`uImage.kernel` @ `0x5f8ee4`) with netdevs `eth0` and VLAN/port interfaces `eth0.2`..`eth0.9` (`0x6aba20..0x6abb20`), `nas0` (`0x6abb40`), `rtl8686gmac`/`1`/`2` (`0x5f990c..0x5f9928`), and proc entry `dev_port_mapping` (`0x5f9870`).
- `etc/scripts/modutils.sh` checks for `extGphy.ko`, `rtl8221b.ko`, `rtl8226b.ko`, `rtl8367.ko`, `rtk-ms-phyOnly.ko`, `ext_phy_polling.ko` — **none of these `.ko` files exist in `rootfs_tree/lib/modules/`** `[verified]`, strongly indicating the LAN port uses an **internal RTL9607C GPHY** (not an external PHY) `[inferred]`.

### 3.2 Which Switch Port Is the Single RJ45 LAN Port?
Stock firmware leaves **two competing clues** (plus the `WAN_PHY_PORT=5` confirmation):
1. **Strongest board-specific clue — `board_hg322g` (`0x801a5040`) `[verified]`:** configures parallel LED 5 (`pled5`, GPIO 12) as **`LED_TYPE_UTP3` (type 3)** with 10/100/500/1000M link+act. Why would a 1-LAN-port board's dedicated `board_hg322g` driver configure `LED_TYPE_UTP3` specifically instead of `UTP0`? Most likely either:
   - The single RJ45 jack is wired to **switch port 3 / internal PHY 3** (and its LED to `pled5` / GPIO 12) `[inferred]`, **or**
   - It is a copy-paste from a 4-port board configuring port 3's LED `[inferred]`.
2. **DTB clue — `ext_gphy { port_mapping_phyAddr = <0 0>; }`:** unused by kernel code, likely SDK template, though **switch port 0 / internal PHY 0** is still the #2 candidate because every other RTL9607C ONU starts LAN ports at port 0 (`0..3`).
3. **Other scripts (generic, not board-specific):**
   - `etc/scripts/set_lan_ge_to_fe.sh` & `low_power.sh`: write indirect PHY regs `0x60a412`..`0x63a412` (all 4 internal GPHYs 0–3, generic stub).
   - `etc/scripts/rps.sh`: loops over `eth0.2`, `eth0.3`, `eth0.4`, `eth0.5`, `nas0` (generic 4-LAN stub).
   - `etc/scripts/lan_recovery.sh`: reads `LAN_PHY_RECOVERY` (default `"0"` in `configd`), writes `0` to `/proc/phy_recovery/stop_recovery` if enabled.
   - `etc/runsdk.sh`: brings up `eth0` in GPON mode when `pf_rt_fc.ko` exists (`ifconfig eth0 up`).
   - `lib/libmib.so` & `bin/startup`: call `rtk_port_get_lan_phyID`, `rtk_port_get_wan_phyID`, `rtk_port_remap_sync_from_phy_pmap`, `vs_handle_port_remapping`. With `PORT_REMAPPING` = identity (`00..0a`), `VS_PORT_REMAPPING` = zeros, and `WAN_PHY_PORT` = `5` (`custconf`), PON MAC is **port 5** and the CPU port in upstream OpenWrt `rtl960x.dtsi` is **`port@9` (`gmac0`)**.
   - `etc/scripts/modutils.sh`: loads `ca-ne`, `ca-plat-kernel`, `ca-sdk-cb`, `libscfg` from `/etc/modules-load.d/` (actually built-in, no `.ko` files), then `etc/insdrv.sh` loads `omcidrv.ko` + `pf_rt_fc.ko` (GPON), then `etc/runsdk.sh` starts `omci_app` and `pondetect`.

Note: `lib/libmib.so` and `bin/diag` use `dal_rtl9603cvd_*` symbols because Realtek's Luna SDK shares the `rtl9603cvd` DAL layer across RTL9603CVD and RTL9607C `[verified]`.

---

## 4. PON / Optical / BOSA

- **Built-in kernel laser/I2C APIs `[verified]`:** `uImage.kernel` exports `rtk_ldd_*` (e.g., `rtk_ldd_rxlosHystSel2_*`, `rtk_ldd_rxlosRefDac2_*`), `rtk_i2c_*` (`init`, `enable`, `width`, `addrWidth`, `dataWidth`, `clock`, `read`, `write`, `seq_read`, `seq_write`, `eepMirror_*`), `rtk_ponmac_txDisableGpio_*`, `rtk_ponmac_txDisGpioId_get`, `rtk_ponmac_transceiver_get`, and `/proc/ca_rtk/ponmisc` (`rt_ponmisc_rxlosPolarityReverse_*`, `rt_ponmisc_transceiver_get`, `modSpd`).
- **Loadable optical modules in `rootfs_tree/lib/modules/` `[verified]`:**
  - `europa_8290b_drv.ko` (176,496 B, proprietary): modparams `loopmode`, `I2C_PORT`, `INTR_PIN`, `TXDIS_PIN`, `TXPWR_PIN`, `PON_MODE`, `W6932` (byte). Loads `/var/config/europa.data` and `/var/config/rtl8290b.data`. Uses `rtk_i2c_*` and `rtk_gpio_*`.
  - `europa_8290c_drv.ko` (86,594 B, proprietary): modparams `loopmode`, `I2C_PORT`, `PON_MODE` (byte). Uses `rt_i2c_*` / `rtk_i2c_*` and DDMI polling task. Loads `/var/config/rtl8290c_dev0.data`.
- **Userspace `bin/rtkbosa` (`etc/scripts/rtkbosa.sh`, called in `rc3`) `[verified]`:**
  - Checks calibration file order:
    1. If `PON_MODE=1` and `/var/config/rtkbosa_gpon_k.bin` exists → use it.
    2. Else if `PON_MODE=2` and `/var/config/rtkbosa_epon_k.bin` exists → use it.
    3. Else check MD5 of `/var/config/rtkbosa_k.bin` vs `/var/config/rtkbosa_k_checksum`; if valid (or checksum empty) use `/var/config/rtkbosa_k.bin`, else fallback to `/var/config_static/rtkbosa_k.bin`.
    - Note: `rootfs_tree/var/config_static/` is **empty** in this rootfs `[verified]` — all real calibration lives in the JFFS2 `config` MTD (`mtd3`).
  - Supported chips (runtime auto-detected via I2C): **RTL8290B**, **RTL8290C**, **Semtech GN25L95**, **GN25L98**, **GN28L95**, **GN28L96**, **GN28L97(B)**, **UXFASTIC UX3320**, **UX3320_S**, **UX3360**, **UX3361**.
  - Calls only two insert scripts:
    - `/etc/scripts/insert_europa.sh` (RTL8290B): generates `/var/config/europa.data` and `/var/config/rtl8290b.data` via `/bin/europacli init flash europa|8290b`, then `insmod europa_8290b_drv.ko PON_MODE=$MIBPONMODE I2C_PORT=1 INTR_PIN=4 TXDIS_PIN=2 TXPWR_PIN=4`.
    - `/etc/scripts/insert_europa_8290c.sh` (RTL8290C): generates `/var/config/rtl8290c_dev0.data` via `/bin/europacli init flash 8290c`, then `insmod europa_8290c_drv.ko PON_MODE=$MIBPONMODE I2C_PORT=1`.
  - Updates MIB `BOSA_VENDOR_NAME`, `BOSA_PART_NUMBER` (and serial) if empty.
  - Which exact BOSA IC is soldered on GR6011 is `[unknown — confirm via dmesg, /var/config/rtkbosa_*.bin, or PCB]`.
  - **I2C bus mapping:** `insert_europa*.sh` passes **`I2C_PORT=1`**. In `pinctrl-rtl9607c.c`, `i2c0` (`i2c_mst1` @ `0x1b0000b4`) uses pins **0, 1** and `i2c1` (`i2c_mst2` @ `0x1b0000b8`) uses pins **8, 9**. Note Realtek SDK `rtk_i2c` port numbering (`0` vs `1`) may match `i2c_mst1` (`1`-based? or `i2c1` = pins 8, 9) — confirm on hardware! (Also note pin 8/9 overlap `pled2`/`pled3` in `pinctrl-rtl9607c.c`.)
- **Other optical scripts/binaries `[verified]`:**
  - `etc/scripts/PON_serdes_disable.sh`: `1` enables GPIO **21** state, sets switch reg **`0x270`** = `0x1f`, drives GPIO **10** output `0` (enable); `0` reverses (`reg 0x270 = 0x8`). Note typo `mode inupt` in stock script.
  - `bin/pondetect`: auto-detects GPON vs EPON using `rtk_ponmac_serdesCdr_reset`, `rtk_ponmac_linkState_get`, `rt_ponmisc_forcePRBS_rx_get`, `rtk_i2c_read/write`; sets `flash set PON_MODE %d` and calls `reboot -f`. Also spawns `longlaser_check_thread` (`opticalPowerRange`), printing `"Onu longlaser! close tx power!!!"` and calling `/bin/diag debug gpio set pin %d databit 1`.
  - `etc/scripts/modutils.sh`: writes `scfg.txt` (`CFG_ID_PON_MAC_MODE`, `CFG_ID_PON_LASER_BURST_POLARITY`, etc.) if `ca-rtk.ko` exists, and executes `echo "modSpd $rt_pon_mode $rt_pon_speed" > /proc/ca_rtk/ponmisc` (`rxLosRvsPol`, `bstPolRvs`). On GR6011 `ca-rtk.ko` is not present as a module (built-in), so `rtk_pon_set_scfg` runs (`echo "RTL Chip............"`).

---

## 5. FXS / SLIC / VoIP (Phase 3 Awareness)

- **SLIC IC & driver `[verified]`:** Built-in **`@(#)DUSLIC XS device driver, version 1.3.1.0`** (`drv_dxs_linux`, parameters `dcdc_type`, `debug_level`, `devName`, `minorBase`, `major`) inside `rtk_voip` DSP/TAPI kernel code (`uImage.kernel` @ `0x5d2274..0x5d2848`).
- **Firmware files `[verified]`:**
  - `/image/fw_dxs-2.1.3.bin` (20,168 bytes)
  - `/image/IBB12_R600.BIN` (514 bytes)
  - Loaded via `/bin/voip_def_init` (strings: `argc %d, slicinitpower %d`, `/image/fw_dxs-2.1.3.bin`, `/image/IBB12_R600.BIN`) and `/proc/dxsfirmware`.
- **Pinmux & reset (kernel disassembly `[verified]`):**
  - `0x801beac8` / `0x801beb1c` (for chip ID `0x96070001` = RTL9607C):
    - Clears bits `[17:15]` (`IO_MODE_SLIC_ISI | IO_MODE_SLIC_ZSI | IO_MODE_SLIC_PCM`) in `RTL9607C_IO_MODE_EN` (`0xbb023014`, i.e., `switch0 + 0x23014`) and sets **bit 16 (`0x00010000` = `IO_MODE_SLIC_ZSI`)**!
    - Also enables bit 26 (`0x04000000`) in `0xb8000600` (clock/IP control) at `0x801beb8c`.
    - Sets byte flag at `0x8091f1e4` = `1` (skips `gpio_request(5, ...)`? — skips `0x801a1c28(5, 0, 0)` in `0x801be940`).
  - `0x801be940` (called twice from `0x803f841c`/`0x803f8424` and `0x803f8668`/`0x803f8670`):
    - Logs `"Start SLIC init....\n"`, `"Pull high GPIO %d \n"`, `"Pull low GPIO %d \n"`.
    - Pulses **global GPIO 5 (`gpio0` pin 5)**: `1` → 200 ms → `0` → 200 ms → `1`.
  - *(Note on generic SDK scripts: `disableSlic.sh` uses GPIOs **28** and **38** (`gpio1` pin 6); `disableSlic_vb.sh` and `low_power.sh` use GPIO **28** and `slic_reset 0` — these are generic reference scripts, not confirmed for GR6011.)*
  - `0x801bea30` (when chip is `0x96070001`): writes `0xbb000270`: clears bits `[4:0]`, sets `0x4` (shared switch/top pinmux register also touched by `PON_serdes_disable.sh`).
- **Userspace launch `[verified]`:**
  - `rc3`: `etc/scripts/rc_dev_voip` creates `/dev/voip/{dtmfdet0,dtmfdet1,ivr8k,mgr,pcmrx0,pcmrx1,pcmtx0,pcmtx1,ipc,log_ioctl}`.
  - `rc34`: `etc/scripts/rcm_voip&` runs `voip_def_init` and `/bin/voip_gwdt /etc/app.gwdt &` (monitors `/bin/mainctrl` and `/bin/voipnetlink`).
  - Configs: `etc/voip_init.xml`, `etc/voip_lan.xml`, `etc/solar.conf.in`, `bin/voipflashcmd`, `lib/libvoip_manager.so`, `lib/voip/{voice_rtk_wrapper.so,omci_voice_util.so}`.
  - MIB flag `FXSPORT_FLAG` exists in `configd`/`libmib.so`.

---

## 6. Memory, Clocks, Flash & Misc Peripherals

### 6.1 Memory & Clocks `[verified]`
- `arch/mips/bsp_rtl9607c/prom.c` (`uImage.kernel` @ `0x5d9c74..0x5d9f5c`) uses **`DEBUG_MEM_AUTO`** (`dcr`, `bankcnt`, `banksize`, `add_memory_region`) and reserves PBO DRAM regions (`LUNA_PBO_UL_DRAM_OFFSET`, `LUNA_PBO_DL_DRAM_OFFSET`). RAM size is **128 MB** per public spec / gist (must confirm via `/proc/meminfo` and `dmesg`).
- `prom.c` also has `Realtek Semiconductor RTL8198D` and chip-ID prints for `APOLLO`, `APOLLOMP`, `RTL9601B`, `RTL9602C`, `RTL9603CVD`, `RTL9607C`, and revs `0`, `A`..`G` (`0x5eea6c..0x5eec50`).
- **UART0:** `serial@18002000` (`ns16550a`, `reg-shift = 2`, `reg-io-width = 1`, GIC shared IRQ `23`), `clock-frequency = 0xbc19200` (**197,235,200 Hz** → `197235200 / (16 * 115200) = 107.0069`, 0.006% baud error). Compare with `200 MHz` in GPL U-Boot (`108.5069`).
- **Interrupts & Timers (stock DTB):** `cpuintc@0`, `ictl@1f000000` (`rtk,dw-apb-ictl`, absent in upstream `rtl960x.dtsi`), `gic@1fbc0000` (`mti,gic`, timer `mti,rtl9603cvd`), `timer@18003200` (`rtk,ext`), `soctimer` (`0x18003280/3200/3210/3220/3230`, IRQs 7, 0, 1, 2, 3).
- **Watchdog:** `arch/mips/bsp_rtl9607c/luna_watchdog.c` (`0x5da6d0`), `/proc/luna_watchdog/{watchdog_flag,wdg_timeout,kick_wdg_time,registers,wdt_lock_test}`, `BSP_WDTCNTRR`/`BSP_WDTCTRLR`/`BSP_WDTINTRR`. Enabled in `rc34` (`echo 1 > /proc/luna_watchdog/watchdog_flag`).
- **Thermal:** `rtk_switch_thermal_get` (`uImage.kernel` @ `0x669d93`).
- **Power/misc scripts:**
  - `etc/scripts/CMU_8.sh`: writes `0xb8000388`, `0xb8000380`.
  - `etc/scripts/USB_disable.sh`: writes `0xb800063C`, `0xb8000600` (disables USB PHY/clock).
  - `board_setting` / `0x801a4f68`: PCIe HW reset uses `0xb8000504` bit 24 (PCIe0) and bit 21 (PCIe1); `0x801a4ef0` reads `/board_setting/pci0_gpio_rst` (`gpio1 8`).

### 6.2 SPI NOR Flash Clues `[verified]`
- Stock kernel uses **`Luna SPI NOR FLASH G3 driver`** (`0x600d64`) + `physmap-flash` (rewriting `mtdparts=rtk_spi_nor_mtd` → `mtdparts=physmap-flash` at boot, `0x5ec460`).
- Generic Linux `spi-nor` JEDEC table compiled into `uImage.kernel` (`0x5f0690..0x5f0cb4`) includes 16 MiB (128 Mbit) parts: `w25q128`, `w25q128fw`, `gd25q128`, `en25qh128`, `mx25l12805d`, `mx25l12855e`, `n25q128a11`, `n25q128a13`, `s25fl128s`, `s25fl129p0`, `s25fl129p1`, `m25p128`. (No GR6011-specific chip override found — confirm exact IC on bootlog / PCB.)

### 6.3 GPIO Bank & Pinmux Conflicts / Overlaps

| Global GPIO | Bank/Pin | Claimed By (Source) | Conflict / Note |
|---|---|---|---|
| **5** | `gpio0` pin 5 | Kernel `aipc` SLIC reset (`0x801be940`) | Distinct from `gpio1` pin 5 (`btn,reset` = GPIO 37) |
| **10** | `gpio0` pin 10 | `pled4` (`pinctrl-rtl9607c.c`), `PON_serdes_disable.sh`, `LED_PON` (`engboard.dts`) | Confirm whether PON LED or TX/serdes control |
| **12** | `gpio0` pin 12 | `pled5` (`pinctrl-rtl9607c.c`), `hg322g_led_hw_init` (`LED_TYPE_UTP3`), `LED_EPHY3` (`engboard.dts`) | Confirm whether LAN LED |
| **21** | `gpio0` pin 21 | `pled14` (`pinctrl-rtl9607c.c`), `PON_serdes_disable.sh`, `LED_LOS` (`engboard.dts`), `uart1` RX | Confirm whether LOS LED or PON control |
| **2, 4** | `gpio0` pins 2, 4 | `insert_europa.sh` (`TXDIS_PIN=2`, `INTR_PIN=4`, `TXPWR_PIN=4`) | Only relevant if RTL8290B BOSA is fitted; note `TXPWR_PIN` == `INTR_PIN` == 4 in stock script! |
| **0, 1 / 8, 9** | `gpio0` pins 0,1 / 8,9 | `i2c0` (`i2c_mst1`) / `i2c1` (`i2c_mst2`); pins 8,9 also `pled2`, `pled3` | Confirm which I2C bus connects to BOSA (`I2C_PORT=1`) |
| **28, 38** | `gpio0` 28 / `gpio1` 6 | `disableSlic.sh` / `disableSlic_vb.sh` / `low_power.sh` | Generic SDK scripts; kernel uses GPIO 5 |
| **34** | `gpio1` pin 2 | `btn,wifi` (`dtb.dts`) | Probably unpopulated (no Wi-Fi) |
| **35** | `gpio1` pin 3 | `LED_PWR_G` (`dtb.dts`) | No conflict |
| **37** | `gpio1` pin 5 | `btn,reset` (`dtb.dts`) | No conflict |
| **39** | `gpio1` pin 7 | `LED_INTERNET_GREEN` (`dtb.dts`) vs `pci1_gpio_rst` (`dtb.dts`) | **Conflict in DTB**, harmless when PCIe is disabled (kernel does not read `pci1_gpio_rst`) |
| **40** | `gpio1` pin 8 | `pci0_gpio_rst` (`dtb.dts` + kernel `0x801a4ef0`) | Keep PCIe disabled in Phase 1 |
| **41, 42** | `gpio1` pins 9, 10 | `uart0` (`pinctrl-rtl9607c.c`) | Console — do not repurpose |

---

## 7. Upstream OpenWrt DTS Implications & Ranked Live Probe List

### 7.1 Ranked Candidates to Test First

**Switch port / internal PHY (test with Ethernet cable connected to LAN jack):**
1. **`SWITCH_PORT(3, 1, internal)` + `PHY_C22(3, 3)`** — *unexpected #1 suspect!* `board_hg322g` (`0x801a5040`) explicitly sets `pled5` to `LED_TYPE_UTP3` (10/100/500/1000M link+act).
2. **`SWITCH_PORT(0, 1, internal)` + `PHY_C22(0, 0)`** — standard first LAN port on RTL9607C boards (and matches unused DTB `ext_gphy` stub `<0 0>`).
3. **`SWITCH_PORT(1, 1, internal)` / `(2, 1, internal)`** — fallback if neither 3 nor 0 links up.
*(On stock shell, a single command settles this immediately before building OpenWrt!)*

**LEDs:**
1. **`power`**: `&gpio1 3 GPIO_ACTIVE_LOW` (`default-state = "on"`) — `[verified]` in DTB.
2. **`internet`**: `&gpio1 7 GPIO_ACTIVE_LOW` (`default-state = "off"`) — `[verified]` in DTB + `rtk_led` + `board_hg322g`. (Safe as long as `&pcie1` stays disabled.)
3. **`lan`**: HW parallel LED 5 (`pled5` = `&gpio0 12`, `LED_TYPE_UTP3`) — test whether `diag` shows it active and whether toggling/linking turns on the LAN LED.
4. **`pon`**: test `&gpio0 10` (`pled4`) and `LED_PON` behavior.
5. **`los`**: test `&gpio0 21` (`pled14`) and `LED_LOS` behavior.
6. **`fxs` / `phone`**: scan remaining GPIOs only after identifying the physical LEDs on the front panel.

**Buttons:**
1. **`reset`**: `&gpio1 5 GPIO_ACTIVE_LOW` (`KEY_RESTART`) — `[verified]` in DTB.
2. Skip `btn,wifi` (`&gpio1 2`) unless a second physical button exists on the case/PCB.

### 7.2 Quick Targeted Live Probe Commands (Stock Shell, Read-Only)

```sh
# 1. Resolve the LAN switch port (plug PC into LAN RJ45 first)
diag port get link-status port all
for p in 0 1 2 3; do echo "=== port $p ==="; diag port get phy-reg port $p page 0 reg 1; done
diag switch get port-mapping 2>/dev/null || flash get PORT_REMAPPING VS_PORT_REMAPPING WAN_PHY_PORT

# 2. Resolve LEDs (HW parallel LEDs + gpio-leds)
ls -la /sys/class/leds/
diag led get operation
diag led get parallel-state
for i in 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do diag led get config led $i; done
cat /proc/device-tree/leds/*/{label,default-state} 2>/dev/null; echo
dmesg | grep -iE "RTK LED|rtk_gpio|hg322|SLIC|GPIO 5|bosa|europa|8290|gn25|gn28|ux33"

# 3. Resolve BOSA / I2C / SLIC / RAM / Flash / Chip rev
flash get BOSA_VENDOR_NAME BOSA_PART_NUMBER BOSA_SERIAL_NUMBER PON_MODE PON_LED_SPEC FXSPORT_FLAG
ls -la /var/config/
cat /proc/mtd; cat /proc/meminfo | head -n 5; cat /proc/cmdline
dmesg | grep -iE "chip|RTL9607|RTL9603|NOR|SPI|JEDEC|MEM_AUTO|PBO|SLIC|dxs|uart|ttyS"
cat /proc/luna_watchdog/registers
```

*(Reminder: do not modify `firmware/` or flash partitions until full MTD backup and `config`/`rtkbosa_*.bin` preservation are complete.)*

---

*Deliverable: `/home/shuhaib/routerv1/docs/analysis/03-hardware-map-static.md`.*
