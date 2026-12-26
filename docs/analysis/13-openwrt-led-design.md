# OpenWrt LED Audit & Minimal Native Design — DIGISOL DG-GR6011

Status: **code/config audit only** (against `master@36e4643`, no live hardware, UART, or CI touched; pending W1 stock/register verification and W3 live LED pin/polarity proof).
Scope: `openwrt-port/` tree, `openwrt-port/phase1.patch`, `.github/workflows/build-openwrt.yml`, and existing analysis docs (`docs/analysis/01`–`04`, `08`). External upstream OpenWrt files referenced by `OPENWRT_COMMIT` (`b4e9ce1383970bbc50b59e082eefb453ff5f34e3`, e.g., `rtl9607c-vb.dtsi`, `target/linux/generic/config-6.18`, `target/linux/realtek/rtl960x/config-6.18` baseline) are **not** checked into this repository and are flagged explicitly wherever inferred.

---

## 1. Executive Summary

Only **`POWER` (`led_power`, `gpio1-3`)** is guaranteed to illuminate in the current OpenWrt port because it is the only LED both declared in DTS with `default-state = "on"` and wired to OpenWrt's boot/running/failsafe/upgrade aliases (`led-boot`, `led-failsafe`, `led-running`, `led-upgrade`). The other five front-panel LEDs (`WAN`, `LAN`, `PON`, `LOS`, `PHONE`) fail for distinct, concrete reasons in the repository:

| Front-Panel LED (L→R) | Current OpenWrt State | Primary Root Cause(s) |
|---|---|---|
| **`POWER`** (`LED4`, green) | Works | Declared in DTS (`gpio1-3`, active-low, `default-state = "on"`), bound to all 4 `led-*` aliases, needs no trigger or carrier. |
| **`WAN`** (`green:wan`) | Unproven / broken semantics (sysfs shows `[netdev]`, physical LED unconfirmed) | DTS `default-state = "off"`, duplicate/racing setup (`99-gr6011` UCI vs `gr6011-tune` raw sysfs with silent error suppression), `pon0` uses `fixed-link` 1000FD with no `netif_carrier` link tracking, `gpio1-7` physical wiring/polarity not visually proven on `M12.210005`, and no `board.d/01_leds`. |
| **`LAN`** | Missing (always off) | Zero DTS node, zero `01_leds` entry, zero switch HW-LED setup in `rtl960x_dsa.c` (no `pled5` / `LED_TYPE_UTP3` init). |
| **`PON`** | Missing (always off) | Zero DTS node, zero `01_leds` entry, zero LED/trigger hooks in `rtl9603d_pon.c` or `oamd`. |
| **`LOS`** | Missing (always off) | Zero DTS node, zero `01_leds` entry, zero LED/trigger hooks in `rtl9603d_pon.c` or `oamd`. |
| **`PHONE`** | Missing (always off) | Zero DTS node, zero `01_leds` entry, zero LED hooks in `rtl9603d_rtkfxs.c`, `rtl9603d_dxs.c`, or `baresip-mod-rtkfxs`. (Must stay off/unused on `hl-mc` and `*nofxs*` editions.) |

**Recommended design:** Keep `POWER` as `gpio-leds` + `aliases`, eliminate the duplicate sysfs hack in `gr6011-tune` and `99-gr6011`, add a canonical `board.d/01_leds`, add DTS nodes for all confirmed physical LEDs using OpenWrt 24.x/main `color`/`function` naming, drive `PON` and `LOS` **in-kernel** from `rtl9603d_pon.c` via lightweight `led_trigger` hooks (zero extra userspace daemon, works identically on `hl-mc`), and drive `LAN` via switch HW parallel LED (`rtl960x_dsa.c`) **or** `gpio-leds` + `netdev` (`lan1`) depending on W1/W3 silicon proof. Keep `PHONE` unmapped/off on `hl-mc` and `*nofxs*` editions.

---

## 2. File-by-File Audit Findings

### 2.1 Device Tree — `openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts`

- **External include (line 5):** `#include "rtl9607c-vb.dtsi"` (lives in upstream OpenWrt commit `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`; not present in this repo). Upstream `gpio0`/`gpio1`/`gpio2` `gpio-ranges`, `pinmux` groups, and default `LEDS_*` options inherit from there.
- **Aliases (lines 90–95):**
  ```dts
  aliases {
      led-boot = &led_power;
      led-failsafe = &led_power;
      led-running = &led_power;
      led-upgrade = &led_power;
  };
  ```
  All four lifecycle aliases collapse onto `&led_power`. No alias references `WAN`, `LAN`, `PON`, `LOS`, or `PHONE`.
- **LEDs node (lines 107–124):** Only two child nodes exist under `leds { compatible = "gpio-leds"; }`:
  - `led_power: power` (lines 110–115): `color = <LED_COLOR_ID_GREEN>`, `function = LED_FUNCTION_POWER`, `gpios = <&gpio1 3 GPIO_ACTIVE_LOW>`, `default-state = "on"`. → sysfs `green:power`.
  - `led_internet: internet` (lines 118–123): `color = <LED_COLOR_ID_GREEN>`, `function = LED_FUNCTION_WAN`, `gpios = <&gpio1 7 GPIO_ACTIVE_LOW>`, `default-state = "off"`. → sysfs `green:wan`.
  - **Missing:** Zero DTS nodes for `LAN`, `PON`, `LOS`, and `PHONE`.
- **PCIe overlap note (lines 18, 117):** `/delete-node/ &pcie1;` removes the conflicting `pcie1` `reset-gpios` reference on `gpio1-7`.
- **Pinctrl override (lines 274–276):** `&pinmux { compatible = "realtek,rtl9603d-pinctrl"; };`.
- **Switch ports & `fixed-link` on `pon0` (lines 260–262, 278–308):**
  - `&mdio_ctrl { PHY_C22(3, 3) };` — no PHY `leds` child node.
  - `port@5`: CPU port (`gmac0`), `fixed-link { speed = <1000>; full-duplex; };`.
  - `SWITCH_PORT(3, 1, internal)`: RJ45 `lan1` (switch port 3, internal PHY 3) — no switch port `leds` child node.
  - `port@4` (lines 297–306): `label = "pon0"; phy-mode = "internal"; fixed-link { speed = <1000>; full-duplex; };`.
    **Key consequence:** Because `pon0` is a DSA port with a static `fixed-link`, `phylink` reports permanent 1000FD carrier whenever `pon0` is administratively UP — completely decoupled from real optical signal lock, LLID registration, or OAM state.
- **I2C mux divergence precedent (lines 310–315):** Already proves RTL9603CVD `IO_MODE_EN` (`0x23014`) bit positions differ from RTL9607C (`i2c_mst1` is bit 12 on RTL9603CVD, not bit 13).

### 2.2 Kernel & Driver Patch — `openwrt-port/phase1.patch`

- **`board.d/02_network` (lines 1–53):** Configures `lan` interface and `ELAN_MAC_ADDR` only. `openwrt-port/target/linux/realtek/base-files/etc/board.d/01_leds` **does not exist**.
- **`rtl960x_dsa.c` / `rtl960x_dsa.h` (lines 54–493):** Adds `rtl9603d_switch_info` (6 ports, CPU port 5, PON port 4, OAM trap regs). **Zero** occurrences of `led`, `LED`, `pled`, `UTP`, or `LED_OP_PARALLEL`. No switch HW parallel-LED setup exists anywhere in the DSA driver, and no DSA/PHY LED ops are registered.
- **`target/linux/realtek/rtl960x/config-6.18` (lines 955–977):** Adds `CONFIG_MTD_SPI_NOR_USE_4K_SECTORS=y`, `CONFIG_PON*`, and `CONFIG_REALTEK_RTL9603D_{PCM,DXS,RTKFXS}=y`. **Zero** `CONFIG_LEDS_*` or `CONFIG_LEDS_TRIGGER_*` lines added.
- **`pinctrl-rtl9607c.c` (lines 978–1089):**
  - Adds `#define RTL9603D_IO_GPIO_EN 0x3c` (line 992), matching stock `REG[20]` (`0x1b00003c`, vs RTL9607C `0x1b000038`).
  - `set_gpio_pin()` (lines 1009–1019) computes `reg_offset = pin / 32 * 4` and `bit = BIT(pin % 32)`, writing `pctrl->io_gpio_en + reg_offset` (`0x3c` for `gpio0`, `0x40` for `gpio1`, `0x44` for `gpio2`).
  - `get_gpio_pin()` (lines 1022–1032), `rtl9607c_set_mux()` (lines 1035–1051), `rtl9607c_gpio_request_enable()` (lines 1052–1058), and `rtl9607c_gpio_disable_free()` (lines 1060–1067) all route through `pctrl->io_gpio_en`.
  - Match table (lines 1079–1089) binds `realtek,rtl9603d-pinctrl` to `RTL9603D_IO_GPIO_EN` (`0x3c`).
  - **Gap / risk:** `pinctrl-rtl9607c.c` ONLY moves `IO_GPIO_EN` from `0x38` to `0x3c`. It does **not** touch `0x38`, `IO_MODE_EN` (`0x23014`), or any RTL9603CVD parallel-LED enable / `LED_EN` register, nor does it clear a competing switch-LED mux when a pin is requested as GPIO. Any `gpio0` pin shared with `pled*` (e.g., `gpio0-10` / `pled4`, `gpio0-12` / `pled5`, `gpio0-21` / `pled14`) or `uart1` (`gpio0-21`) could remain overridden by switch HW-LED muxing until W1 dumps the exact RTL9603CVD LED mux registers.
  - **Direction note:** `pinctrl-rtl9607c.c` does not configure GPIO direction (that lives in the GPIO controller driver), and `rtl9603d_pon.c:178-196` only explicitly forces `IO_GPIO_EN` `BIT(2)` + `GPIO_DIR` for `gpio0-2` (`TX_DISABLE`). `gpio1-3` and `gpio1-7` rely entirely on upstream `gpio-leds` → `gpiod` → `gpio` driver → `pinctrl` `gpio_request_enable()`.

### 2.3 First-Boot UCI Defaults — `openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011`

- Lines 360–371:
  ```sh
  # Drive the verified front-panel Internet/WAN LED (gpio1-7, green:wan) from pon0 link+activity.
  if [ -d /sys/class/leds/green:wan ]; then
      uci -q batch <<-EOF_LED
          set system.led_internet=led
          set system.led_internet.name='Internet'
          set system.led_internet.sysfs='green:wan'
          set system.led_internet.trigger='netdev'
          set system.led_internet.dev='pon0'
          set system.led_internet.mode='link tx rx'
          commit system
      EOF_LED
  fi
  ```
- **Issues found:**
  1. Uses `uci-defaults` instead of OpenWrt's standard `etc/board.d/01_leds` (`ucidef_set_led_netdev`).
  2. Guarded by `[ -d /sys/class/leds/green:wan ]` on first boot only; if probe fails or defers on first boot, `system.led_internet` is permanently omitted (because `uci-defaults` removes the script after `exit 0`).
  3. Duplicates `gr6011-tune:53-59` (see below).
  4. Configures `dev='pon0'` with `mode='link tx rx'`, tying `WAN` to a `fixed-link` L2 DSA port rather than actual L3 WAN (`pppoe-wan`) or optical registration state. On `hl-mc` (pure L2 media converter, no `pppoe-wan`), `pon0` traffic blink is meaningful, whereas `link` is always 1 whenever `pon0` is UP.

### 2.4 Boot Init Script — `openwrt-port/target/linux/realtek/base-files/etc/init.d/gr6011-tune`

- Lines 52–59 (`_setup_pon0`, called from `start()`, `START=99`):
  ```sh
  ip link set dev pon0 up 2>/dev/null
  if [ -d /sys/class/leds/green:wan ]; then
      echo netdev > /sys/class/leds/green:wan/trigger 2>/dev/null || true
      echo pon0 > /sys/class/leds/green:wan/device_name 2>/dev/null || true
      for m in link tx rx; do
          [ -w "/sys/class/leds/green:wan/$m" ] && echo 1 > "/sys/class/leds/green:wan/$m" 2>/dev/null || true
      done
  fi
  ```
- **Issues found:**
  1. **Duplicate/racing writer:** Runs on every boot at `START=99`, imperatively overwriting `/sys/class/leds/green:wan/*` directly — racing with OpenWrt's `system` init script / UCI config and silently clobbering any user customization in `/etc/config/system`.
  2. **Silent failures:** Redirects all stderr to `/dev/null` with `|| true`. If `netdev` trigger is missing or `device_name`/`link`/`tx`/`rx` attributes are absent or read-only, nothing is logged.
  3. **Coupled to `pon0` bring-up:** Only runs inside `_setup_pon0()`, which returns early on line 23 (`[ -d /sys/class/net/pon0 ] || return 0`) if `pon0` is absent.

### 2.5 `board.d/01_leds` & `board.d/02_network`

- `openwrt-port/target/linux/realtek/base-files/etc/board.d/01_leds`: **ABSENT**. No `ucidef_set_led_*` calls exist anywhere in `openwrt-port/`.
- `board.d/02_network` (patched via `openwrt-port/phase1.patch:1-53`): Only configures `lan` and `ELAN_MAC_ADDR`. Does not configure `wan` or any LED.

### 2.6 EPON OAM Daemon — `openwrt-port/package/oamd/`

Audited all files under `openwrt-port/package/oamd/src/` (`main.c`, `drv.c`, `cfg.c`, `link.c`, `disc.c`, `pdu.c`, `status.c`, `rtl9603d_epon.h`, `oui/*.c`) and `openwrt-port/package/oamd/files/oamd.init`.

- **Zero LED hooks anywhere in `oamd`.** No sysfs writes to `/sys/class/leds/`, no LED ioctls, no LED config keys in `cfg.c`.
- `oamd` already tracks the exact states in `main.c`:
  - `state_name()` (lines 306–319): `"inactive"`, `"no-signal"`, `"up"`, `"refused"`, `"registering"`, `"discovery"`.
  - `line_poll()` (lines 382–398) and `line_event()` (lines 400–433) consume `RTL9603D_EPON_EV_{LOS,SIGNAL,REGISTERED,DEREGISTERED,REFUSED}` from `/dev/pon0epon`.
  - `hw_oam_up()` (lines 138–143) sends `RTL9603D_EPON_OAM_UP` / `RTL9603D_EPON_OAM_DOWN` down to the kernel driver.
- Note: `oamd` is retained in `hl-mc` (`openwrt-port/config/gr6011-media-converter.config:20`, `CONFIG_PACKAGE_oamd=y`).

### 2.7 Kernel PON & BOSA Drivers — `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/`

Audited `rtl9603d_pon.c`, `rtl9603d-pon-regs.h`, `gn25l95.c`, `pon_core.c`, `pon_optics.c`, `Kconfig`, and `Makefile`.

- **Zero LED hooks anywhere in `drivers/net/pon/`.** Zero references to `led_classdev`, `led_trigger`, `netif_carrier_on`, or `netif_carrier_off`.
- `rtl9603d_pon.c` already holds the authoritative state transitions needed for `PON` and `LOS`:
  - `rtl9603d_epon_oam_hw_up()` (lines 925–930): sets `p->oam_up = true`.
  - `rtl9603d_epon_work_fn()` (lines 997–1075):
    - Line 1032: `los = ((rx >> 4) & 0xfU) != 1U;`
    - Lines 1033–1044: edge-triggered `RTL9603D_EPON_EV_LOS` / `RTL9603D_EPON_EV_SIGNAL` transitions; clears `p->oam_up` on LOS.
    - Lines 1048–1067: edge-triggered LLID0 registration (`valid` true → `RTL9603D_EPON_EV_REGISTERED`; cleared → `RTL9603D_EPON_EV_DEREGISTERED`, clears `p->oam_up`).
  - `rtl9603d_dev_status()` (lines 1760–1797): computes `PON_ALARM_LOS` (lines 1774–1775 EPON, line 1794 GPON) and `PON_ONU_STATE_O5` vs `O1` (line 1771).
  - `rtl9603d_epon_dev_ioctl()` `RTL9603D_EPON_IOC_STATUS` (lines 1474–1496): exposes `s.active`, `s.los`, `s.laser`, `s.uni_link`.
- `rtl9603d_pon.c:178-196` only touches `gpio0-2` (`TX_DISABLE`) and `RTL9603D_IO_GPIO_EN` (`0x3c`) `BIT(2)`.
- `gn25l95.c` handles BOSA SFF-8472 hwmon DDM and optional `tx-disable` GPIO only; zero LED hooks.
- **Note on `rtl9603d_rtkfxs.c` / `rtl9603d_dxs.c`:** Zero LED hooks; both explicitly forbid claiming `gpio0-2`, `gpio1-3`, and `gpio1-5` (`rtl9603d_pcm.c:86-90`, `rtl9603d_dxs.c:84-90`).

### 2.8 Kernel & Edition Configs — `openwrt-port/config/` & `phase1.patch`

- `openwrt-port/config/gr6011-*.config` (all 7 configs, including `gr6011-media-converter.config`): Only `CONFIG_PACKAGE_kmod-gpio-button-hotplug=y` is set. **Zero** `CONFIG_PACKAGE_kmod-ledtrig-*` or `CONFIG_LEDS_*` symbols appear in any edition config.
- `openwrt-port/config/gr6011-kernel-slim.frag`: Sets `CONFIG_NR_CPUS=2`, `CONFIG_SLUB_TINY=y`, prunes PCI/NAND/UBI/fan/ZSTD/LZO. **Zero** `CONFIG_LEDS_*` lines.
- `openwrt-port/phase1.patch:955-977` (`target/linux/realtek/rtl960x/config-6.18`): **Zero** `CONFIG_LEDS_*` lines.
- **Cross-check with live release notes (`docs/RELEASES.md:30,31,77,103`, `docs/OPTIMIZATION-BACKLOG.md:193,206`):** Live `gui-rb-voip-nofxs` and `aio-gui-nofxs` builds did expose `/sys/class/leds/green:wan` accepting `[netdev]`, proving upstream OpenWrt `b4e9ce1383970bbc50b59e082eefb453ff5f34e3` provides `CONFIG_LEDS_CLASS`, `CONFIG_LEDS_GPIO`, and `CONFIG_LEDS_TRIGGER_NETDEV` by default for `realtek/rtl960x`. **Unverified in-repo** (must be confirmed in the built `.config` / upstream commit): whether `CONFIG_LEDS_TRIGGER_HEARTBEAT`, `CONFIG_LEDS_TRIGGER_TIMER`, `CONFIG_LEDS_TRIGGER_DEFAULT_ON`, and `CONFIG_LEDS_TRIGGER_ONESHOT` are `=y`, `=m`, or unset.

---

## 3. Definitive Root-Cause Summary: Why Only `POWER` Worked

1. **Missing DTS nodes and aliases (`rtl9607_digisol_dg-gr6011.dts:90-124`):** Only `led_power` (`gpio1-3`) and `led_internet` (`gpio1-7`) exist in `/leds`; all 4 `led-*` aliases point to `&led_power`. `LAN`, `PON`, `LOS`, and `PHONE` do not exist in DT at all, so `gpio-leds` never creates sysfs entries for them.
2. **`POWER` needs no trigger or carrier:** `led_power` has `default-state = "on"` (line 114), so it lights immediately when `gpio-leds` probes.
3. **`WAN` (`green:wan`, `gpio1-7`) has three compounding defects (and unconfirmed physical proof):**
   - `default-state = "off"` (line 122), so it stays dark unless a trigger explicitly drives it.
   - Configured in two conflicting places — `99-gr6011:361-371` (UCI, first-boot-only, guarded by sysfs existence) and `gr6011-tune:53-59` (raw sysfs on every boot, errors swallowed by `2>/dev/null || true`) — with no `board.d/01_leds`.
   - Bound to `pon0`, which is a `fixed-link` 1000FD DSA port (`rtl9607_digisol_dg-gr6011.dts:297-306`). Neither `rtl9603d_pon.c` nor `oamd` updates carrier on `pon0`, so `netdev` `link` on `pon0` stays permanently high once `pon0` is UP regardless of fiber/LOS/OAM/PPPoE state (and dark if `pon0` never comes up).
   - *Hardware caveat:* `docs/analysis/04-live-silicon-facts.md:67` carried `gpio1-7` from static stock DTB analysis (`docs/analysis/03-hardware-map-static.md:19,148`); `docs/OPTIMIZATION-BACKLOG.md:193` only verified that sysfs accepted the `netdev` trigger, not visual LED illumination on the `M12.210005` PCB.
4. **No explicit `CONFIG_LEDS_*` / `CONFIG_LEDS_TRIGGER_*` in repo configs:** Repo configs rely implicitly on upstream OpenWrt defaults (`b4e9ce1383970bbc50b59e082eefb453ff5f34e3`). `netdev` worked in sysfs on live builds per `docs/RELEASES.md`, but `heartbeat`/`timer`/`default-on` status is unverified in-repo.
5. **Incomplete `pinctrl` coverage (`phase1.patch:978-1089`):** `realtek,rtl9603d-pinctrl` fixes `IO_GPIO_EN` (`0x3c` vs `0x38`) for `gpio0..2`, which fixed `gpio0-2` (`TX_DISABLE`). However, it does **not** manage RTL9603CVD parallel-LED enable / mux registers (`IO_LED_EN`, `0x38`, or `IO_MODE_EN` `0x23014`). Any `gpio0` pin sharing a `pled*` pad (`gpio0-10`/`pled4`, `gpio0-12`/`pled5`, `gpio0-21`/`pled14`) can be masked or driven by the switch core instead of `gpio-leds`.
6. **Zero switch HW-LED support (`phase1.patch:54-493`):** `rtl960x_dsa.c` never initializes `LED_OP_PARALLEL`, `pled5`, or `LED_TYPE_UTP3` (unlike stock `hg322g_led_hw_init` documented in `docs/analysis/03-hardware-map-static.md:112-130`).
7. **Zero `PON`/`LOS` hooks (`rtl9603d_pon.c`, `oamd`):** Both track LOS, LLID0 registration, and `oam_up`, but neither emits LED events or writes any LED classdev/trigger.
8. **Zero `PHONE` hooks (`rtl9603d_rtkfxs.c`, `rtl9603d_dxs.c`, `baresip-mod-rtkfxs`):** No FXS/SIP LED integration exists.
9. **Other concrete repo omissions:** `board.d/01_leds` is completely absent; `gr6011-setup` has no LED handling; `02_network` only configures `lan` + MAC; stock `led-id`/`label` naming (`LED_PWR_G`, `LED_INTERNET_GREEN`) is rightly not reused (OpenWrt uses `color`/`function`), so any script assuming stock labels fails.

---

## 4. Minimal Native OpenWrt Design (All 6 LEDs, Zero Extra Daemon)

Design goals:
- Works identically on router editions, bridge editions, and ultra-lean `hl-mc` (`gr6011-media-converter.config`) with **zero extra userspace daemon** and zero OpenSSL/rpcd/LuCI dependency.
- Pure declarative DTS + `board.d/01_leds` + minimal kernel `led_trigger` hooks (no hardcoded GPIO numbers inside `rtl9603d_pon.c` or `oamd`).
- `PHONE` remains **off and unused** on `hl-mc` and all `*nofxs*` editions.
- **Do NOT edit any code/DTS/patch files until W1 + W3 confirm physical pin/polarity/HW-LED mappings.**

### 4.1 Target LED Behavior Matrix

| LED | OpenWrt DTS Node & `color`/`function` | Expected sysfs Name | Normal Runtime Behavior | `hl-mc` Behavior | Driver / Trigger Owner |
|---|---|---|---|---|---|
| `POWER` | `led_power: power` (`GREEN`, `LED_FUNCTION_POWER`) | `green:power` | Solid ON (`default-on`); heartbeat/blink on `led-failsafe` / `led-upgrade` / `led-boot` via OpenWrt `diag.sh` | Same | `gpio-leds` + `aliases` |
| `WAN` | `led_wan: wan` (`GREEN`, `LED_FUNCTION_WAN`) | `green:wan` | Router editions: `netdev` on `pppoe-wan` (`link tx rx`) if PPPoE/WAN exists, else `pon0` (`tx rx` only — avoids false solid-on from `fixed-link`). | `netdev` on `pon0` (`tx rx`) or off when LOS (see §4.4) | `gpio-leds` + `board.d/01_leds` (`netdev`) |
| `LAN` | **Option A (preferred if HW-LED):** switch `pled5` (`LED_TYPE_UTP3`)<br>**Option B (if SoC GPIO):** `led_lan: lan` (`GREEN`, `LED_FUNCTION_LAN`) | HW: none (or PHY LED)<br>GPIO: `green:lan` | 10/100/1000 link + TX/RX activity on `lan1` (switch port 3) | Same | Option A: `rtl960x_dsa.c`<br>Option B: `gpio-leds` + `01_leds` (`netdev` `lan1` `link tx rx`) |
| `PON` | `led_pon: pon` (`GREEN`, `LED_FUNCTION_STATUS` or `LED_FUNCTION_WAN_ONLINE` — check `<dt-bindings/leds/common.h>` in 6.18; see note below) | `green:pon` (or `green:status` — recommend explicit `label` or `function-enumerator` if needed) | OFF: LOS / inactive · Blink: optical signal lock / registering / waiting for OAM · Solid ON: LLID0 registered & `oam_up` (or O5 in GPON) | Same (driven in-kernel, no daemon needed) | `gpio-leds` + tiny `pon-link` trigger in `rtl9603d_pon.c` |
| `LOS` | `led_los: los` (`RED` or `AMBER` per PCB LED die color, `LED_FUNCTION_FAULT` or `LED_FUNCTION_INDICATOR` — confirm die color in W3) | `red:los` (or `red:fault`) | Blink or Solid ON: LOS asserted (`los == 1` in EPON or `PON_ALARM_LOS` in GPON) · OFF: optical signal present (`los == 0`) | Same (driven in-kernel, no daemon needed) | `gpio-leds` + tiny `pon-los` trigger in `rtl9603d_pon.c` |
| `PHONE` | `led_phone: phone` (`GREEN`, `LED_FUNCTION_INDICATOR` / `LED_FUNCTION_TELEPHONY`) | `green:phone` (or `green:voice` — match 6.18 `common.h`) | `default-state = "off"`; optional future hook from `baresip-mod-rtkfxs` / `rtl9603d_rtkfxs.c` (FXS registered / off-hook) | **Strictly OFF / unused** (`default-state = "off"`, `linux,default-trigger = "none"`) | `gpio-leds` (idle on `hl-mc` & `*nofxs*`) |

> **OpenWrt 24.x/main naming note:** Use `color` + `function` from `<dt-bindings/leds/common.h>` (do **not** use deprecated `label` unless disambiguating two LEDs with the same `color`+`function`, in which case use `function-enumerator`). Verify exact `LED_FUNCTION_*` macros available in Linux 6.18 headers during integration (`LED_FUNCTION_POWER`, `LED_FUNCTION_WAN`, `LED_FUNCTION_LAN`, `LED_FUNCTION_FAULT`, `LED_FUNCTION_STATUS`, `LED_FUNCTION_INDICATOR` are standard; avoid assuming vendor-specific `LED_FUNCTION_PON` / `LED_FUNCTION_LOS` exist without checking `common.h` in `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`!). Note: `linux,default-trigger = "pon-link"` / `"pon-los"` works cleanly on `gpio-leds` nodes even when `function` uses standard upstream names (e.g., `green:status` / `red:fault`, or `label = "green:pon"` / `"red:los"` only if LuCI/userspace needs exact strings).

### 4.2 Proposed DTS Skeleton (`rtl9607_digisol_dg-gr6011.dts`)

Placeholders `<W1_W3_*>` MUST be filled only after W1/W3 silicon proof:

```dts
	aliases {
		led-boot = &led_power;
		led-failsafe = &led_power;
		led-running = &led_power;
		led-upgrade = &led_power;
	};

	leds {
		compatible = "gpio-leds";

		led_power: power {
			color = <LED_COLOR_ID_GREEN>;
			function = LED_FUNCTION_POWER;
			gpios = <&gpio1 3 GPIO_ACTIVE_LOW>;
			default-state = "on";
		};

		/* Confirm bank/pin + polarity on M12.210005 in W1/W3 */
		led_wan: wan {
			color = <LED_COLOR_ID_GREEN>;
			function = LED_FUNCTION_WAN;
			gpios = <&gpio1 7 GPIO_ACTIVE_LOW>; /* <W1_W3_VERIFY> */
			default-state = "off";
		};

		/* Omit this node if LAN uses switch HW parallel LED (pled5) */
		led_lan: lan {
			color = <LED_COLOR_ID_GREEN>;
			function = LED_FUNCTION_LAN;
			gpios = <&gpio0 12 GPIO_ACTIVE_LOW>; /* <W1_W3_TBD> */
			default-state = "off";
		};

		led_pon: pon {
			color = <LED_COLOR_ID_GREEN>;
			function = LED_FUNCTION_STATUS; /* verify vs common.h */
			function-enumerator = <0>;
			gpios = <&gpio0 10 GPIO_ACTIVE_LOW>; /* <W1_W3_TBD> */
			linux,default-trigger = "pon-link";
			default-state = "off";
		};

		led_los: los {
			color = <LED_COLOR_ID_RED>; /* <W3_VERIFY_DIE_COLOR> */
			function = LED_FUNCTION_FAULT;
			gpios = <&gpio0 21 GPIO_ACTIVE_LOW>; /* <W1_W3_TBD> */
			linux,default-trigger = "pon-los";
			default-state = "off";
		};

		/* Stays strictly off on hl-mc and *nofxs* editions */
		led_phone: phone {
			color = <LED_COLOR_ID_GREEN>;
			function = LED_FUNCTION_INDICATOR; /* verify vs common.h */
			gpios = <&gpio0 0 GPIO_ACTIVE_LOW>; /* <W1_W3_TBD: DO NOT USE gpio0-0 (i2c0)!> */
			default-state = "off";
		};
	};
```

> **Safety reminder:** Never assign `gpio0-0`/`gpio0-1` (`i2c_mst1`), `gpio0-2` (`tx-disable-gpios`), `gpio0-5` (SLIC reset candidate), `gpio1-3` (`green:power`), `gpio1-5` (`btn,reset`), or `gpio1-9`/`gpio1-10` (`uart0`). The `led_phone` line above is a placeholder **only** — leave `led_phone` omitted/disabled until W1/W3 prove the exact pin.

### 4.3 Required Kernel Trigger Configs

Because `openwrt-port/config/*.config` and `phase1.patch` currently rely on implicit upstream OpenWrt defaults, explicitly pin only the minimal built-in configs needed (tiny footprint, zero extra `.ko` or RAM overhead vs modules):

| Symbol | Status in Repo | Required? | Purpose |
|---|---|---|---|
| `CONFIG_LEDS_CLASS` | Implicit (upstream; confirmed live via `/sys/class/leds/green:wan`) | **Yes (`=y`)** | Core LED sysfs class |
| `CONFIG_LEDS_GPIO` | Implicit (upstream; confirmed live) | **Yes (`=y`)** | `gpio-leds` driver |
| `CONFIG_LEDS_TRIGGERS` | Implicit (upstream; confirmed live) | **Yes (`=y`)** | Trigger framework |
| `CONFIG_LEDS_TRIGGER_DEFAULT_ON` | Unverified in-repo | **Yes (`=y`)** | `POWER` steady on (safe fallback) |
| `CONFIG_LEDS_TRIGGER_TIMER` | Unverified in-repo | **Yes (`=y`)** | OpenWrt `diag.sh` failsafe/upgrade blink & `pon-link` registering blink |
| `CONFIG_LEDS_TRIGGER_NETDEV` | Implicit (upstream; confirmed live via `[netdev]`) | **Yes (`=y`)** | `WAN` (`pppoe-wan` / `pon0`) and `LAN` (Option B `lan1`) |
| `CONFIG_LEDS_TRIGGER_HEARTBEAT` | Unverified in-repo | Optional (`=y` or unset) | Only if desired for `POWER` load indication; omit if saving bytes on `hl-mc` |

Note: If `CONFIG_LEDS_TRIGGER_NETDEV` is `=m` upstream, `kmod-ledtrig-netdev` must be present in `gr6011-*.config`; pinning `=y` in `config-6.18` (or `gr6011-kernel-slim.frag`) avoids module overhead and works before `kmodloader` runs. Check `openwrt/.config` during the next CI build to confirm each symbol's current upstream value (`=y` / `=m` / unset).

### 4.4 Minimal Patch Plan (Do NOT Apply Until W1 + W3 Silicon Proof)

1. **`openwrt-port/target/linux/realtek/dts/rtl9607_digisol_dg-gr6011.dts`**
   - Fill verified bank/pin/polarity/color for `led_wan`, `led_pon`, `led_los`, and (if GPIO) `led_lan`, and (if known) `led_phone` with `default-state = "off"`.
   - Keep all 4 `aliases` (`led-boot`, `led-failsafe`, `led-running`, `led-upgrade`) pointed at `&led_power`.
   - Keep `port@4` (`pon0`) `fixed-link` intact (do **not** fight DSA `phylink` with manual `netif_carrier` calls on `pon0`).

2. **`openwrt-port/target/linux/realtek/base-files/etc/board.d/01_leds`** (new file)
   - Use standard OpenWrt `ucidef_set_led_netdev` for `digisol,dg-gr6011`:
     - On router editions (where `pppoe-wan` or `wan` exists): `WAN` = `netdev` on `pppoe-wan`, mode `link tx rx` (or `pon0` `tx rx` if bridged).
     - On `media-converter` (`hl-mc`) and bridge editions: `WAN` = `netdev` on `pon0`, mode `tx rx` (omit `link` because `pon0` is a permanent `fixed-link`).
     - If `LAN` is Option B (SoC GPIO): `LAN` = `netdev` on `lan1`, mode `link tx rx`.
   - Do **not** override `PON` or `LOS` here when driven by kernel `linux,default-trigger = "pon-link"` / `"pon-los"` — that guarantees instant boot-to-runtime behavior on `hl-mc` with zero UCI/daemon dependency.

3. **`openwrt-port/target/linux/realtek/base-files/etc/uci-defaults/99-gr6011`**
   - Delete lines 360–371 (`system.led_internet` block), now owned by `board.d/01_leds`.

4. **`openwrt-port/target/linux/realtek/base-files/etc/init.d/gr6011-tune`**
   - Delete lines 53–59 (imperative raw sysfs writes to `/sys/class/leds/green:wan/*`). Keep `ip link set dev pon0 up`.

5. **`openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c`** (~40–60 LOC, zero GPIO hardcoding)
   - Register two lightweight `DEFINE_LED_TRIGGER` triggers (`pon-link`, `pon-los`) or `led_trigger_register_simple()` in `rtl9603d_pon_probe()` and unregister in `.remove()` (guarded by `CONFIG_LEDS_TRIGGERS`).
   - Update them in one tiny helper `rtl9603d_pon_led_update(p)` called at probe, on every `los` edge (line 1033), on every LLID0 `valid` edge (lines 1059/1065), on `rtl9603d_epon_oam_hw_up()` (line 925), and in `rtl9603d_epon_los_drop_all()` (line 942):
     - **`pon-los`:** `LED_FULL` (or slow blink via `led_trigger_blink`) when `los == 1` (or GPON `PON_ALARM_LOS`); `LED_OFF` when `los == 0`.
     - **`pon-link`:** `LED_OFF` when `los == 1` or inactive; slow blink (`250 ms` on / `250 ms` off) when `!los && !registered` (or registered waiting for `oam_up`); `LED_FULL` when `registered && oam_up` (note: **verify** whether `hl-mc` always runs `oamd` so `oam_up` becomes true — yes, `CONFIG_PACKAGE_oamd=y` is enabled in `gr6011-media-converter.config:20`; optionally fall back to solid ON on LLID0 `valid` if desired).
   - **Why in-kernel triggers beat `oamd` sysfs writes:**
     - Zero extra daemon, zero `popen`/file-I/O overhead, instant LOS reaction (<100 ms in `epon_work_fn`, even if `oamd` is stopped or restarting).
     - Hardware-agnostic: pin number, bank, and active-low/high polarity stay 100% in DTS.
     - Works identically in GPON (future Phase 2) and EPON, and on `hl-mc`.

6. **`openwrt-port/package/oamd/`**
   - **No change required.** `oamd` already informs the kernel of `OAM_UP`/`OAM_DOWN` via `RTL9603D_EPON_IOC_OAM_CTRL` (`main.c:138-143`), so `rtl9603d_pon.c` already sees the complete optical + LLID + OAM state machine.

7. **`openwrt-port/phase1.patch` — `pinctrl-rtl9607c.c`** (conditional on W1)
   - If W1 shows RTL9603CVD has a separate parallel-LED enable register (e.g., `IO_LED_EN` or `0x38` bits) that overrides `IO_GPIO_EN` (`0x3c`), add clear/guard logic in `rtl9607c_gpio_request_enable()` for `realtek,rtl9603d-pinctrl` only (keep `realtek,rtl9607c-pinctrl` untouched).

8. **`openwrt-port/phase1.patch` — `rtl960x_dsa.c`** (conditional on W1/W3 Option A)
   - Only if W1/W3 confirm `LAN` is a switch HW parallel LED (`pled5` = `LED_TYPE_UTP3`): program RTL9603CVD's parallel LED mode + `pled5` enable + `LED_TYPE_UTP3` config (10/100/1000 link+act) inside `rtl960x_dsa_setup()` when `priv->info->has_pon_oam` (i.e., `rtl9603d_switch_info`). Zero runtime CPU cost, zero netdev trigger needed, works before userspace boots.
   - If W1/W3 show `LAN` is a plain SoC GPIO, skip `rtl960x_dsa.c` entirely and use DTS `led_lan` + `board.d/01_leds`.

9. **`rtl9603d_rtkfxs.c` / `baresip-mod-rtkfxs`** (deferred, optional Phase 3 follow-up)
   - Keep `PHONE` strictly `default-state = "off"` on `hl-mc` and `*nofxs*` builds. Only add a `phone-reg` / `offhook` LED trigger on AIO/FXS builds after W3 confirms the `PHONE` GPIO pin and polarity.

10. **Kernel config check (`openwrt-port/config/gr6011-kernel-slim.frag` or `phase1.patch`)**
    - After inspecting upstream OpenWrt `.config`, pin `CONFIG_LEDS_CLASS=y`, `CONFIG_LEDS_GPIO=y`, `CONFIG_LEDS_TRIGGERS=y`, `CONFIG_LEDS_TRIGGER_DEFAULT_ON=y`, `CONFIG_LEDS_TRIGGER_TIMER=y`, `CONFIG_LEDS_TRIGGER_NETDEV=y` explicitly only where not already `=y`.

---

## 5. Hardware Mapping Dependencies (Must Be Confirmed by W1 / W3)

Before any code/DTS edit is integrated, W1 (stock RE) and W3 (live probe) must confirm:

1. **`WAN` (`led_internet`):** Visual confirmation that `gpio1-7` (global 39) drives the front-panel `WAN` LED, and confirm active-low vs active-high polarity on `M12.210005`.
2. **`LAN`:** Switch HW parallel LED `pled5` (`LED_TYPE_UTP3`, register base & enable bits on RTL9603CVD `0x96032000`) **vs** SoC GPIO (`gpio0-12` or other) + polarity.
3. **`PON`:** Exact bank+pin (candidate `gpio0-10` / `pled4`), polarity, and whether switch HW `PON` mode or SoC GPIO controls it.
4. **`LOS`:** Exact bank+pin (candidate `gpio0-21` / `pled14`, check conflict with `uart1` RX), polarity, and physical LED die color (red vs amber vs green).
5. **`PHONE`:** Exact bank+pin and polarity (currently completely unknown from static firmware).
6. **RTL9603CVD register precedence:** Exact addresses and precedence between `IO_GPIO_EN` (`0x1b00003c`), `0x1b000038`, `IO_MODE_EN` (`0x1b023014`), and any `LED_PAR_EN` / `LED_OP_MODE` / `LED_CFG` registers on `0x96032000` (do NOT assume RTL9607C offsets).
7. **GPIO controller bank-1/bank-2 direction & pull:** Confirm `gpio1-3` and `gpio1-7` `IO_GPIO_EN` (`0x1b000040`) and `GPIO_CNR`/`GPIO_DIR`/`GPIO_DAT` live values on OpenWrt.
8. **`oamd` + `hl-mc` interaction:** Confirm whether `PON` LED should go solid ON on LLID0 `valid` or only after `oam_up` (`oamd` is enabled in `hl-mc`, so `oam_up` is preferred as long as `oamd` completes discovery on the target OLT).
9. **Upstream Linux 6.18 header & config check:** Confirm exact `LED_FUNCTION_*` names in `common.h` and `CONFIG_LEDS_TRIGGER_*` values in pinned OpenWrt commit `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`.
