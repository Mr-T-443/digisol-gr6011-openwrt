# Stock firmware analysis — `HG322G_all_V1.0.00-240813_Digisolver.tar`

Status: **extracted & analysed statically** (no hardware verification yet).
Source archive: `C:\Users\shuhaib\routerv1\HG322G_all_V1.0.00-240813_Digisolver.tar`
(8,601,632 bytes, SHA-256 `76d35d91a5f49d992075ec31c527d667db737afd6972aab2a7109ee1a6032e42`).
Working copy on `archplab`: `~/routerv1/firmware/240813/`.

## 1. Identity / version

| Item | Value | Evidence |
|---|---|---|
| Marketing name | DIGISOL DG-GR6011 (ODM: VSOL HG322G) | `fwu.sh` writes `HW_CWMP_PRODUCTCLASS "DG-GR6011"`; `custconf/custname` = `Digisolver` |
| Firmware version | `V1.0.00-240813 -- 2024-08-13 09:28:03 CST` | `fwu_ver`, `rootfs/etc/version` |
| HW tag in fwu_ver | `HW_PRIVATE_HWVER=HG-R14010G` | `fwu_ver` |
| Kernel | Linux **4.4.140** SMP `#8` MIPS32r2 big-endian, LZMA legacy uImage, load `0x80010000`, entry `0x8055fcc0` | uImage header; strings |
| Toolchain | gcc 4.8.5 `Realtek MSDK-4.8.5p1 Build 3244` | kernel version string |
| SoC (DTB) | `compatible = "rtk,9607c"` (single `cpu@0` = `mti,interaptiv`, GIC@`0x1fbc0000`) | `dtb.dts` |
| Userspace | uClibc 1.0.41, BusyBox, BOA, Realtek Luna SDK apps | `rootfs_tree` |

Kernel image details (extracted from `uImage`): lzma payload 2,268,651 B → raw kernel 9,393,280 B with DTB at offset 9,232,736. The ELF objects previously spotted inside the kernel are just the built-in `linux-vdso.so.1` and a string-table coincidence — not embedded firmware.

## 2. Flash layout (inferred — MUST be confirmed on the unit)

The tar only contains `uImage`, `rootfs`, `custconf`. Layout inferred from `fwu.sh`, `fwu_starter.sh`, `etc/init.d/rc2` and the public GR6011 gist (`docs/references/gist-ankurpandeyvns-gr6011.md`):

| MTD | Label (stock) | Offset | Size | Used as |
|---|---|---|---|---|
| mtd0 | `boot` | 0x000000 | 160 KiB (`0x28000`) | bootloader (U-Boot) |
| mtd1 | `env` | 0x028000 | 8 KiB | bootloader env #1 |
| mtd2 | `env2` | 0x02A000 | 8 KiB | bootloader env #2 |
| mtd3 | `config` | 0x02C000 | 848 KiB (`0xD4000`) | **JFFS2** mounted at `/var/config` (rc2: `mnt_cfgfs.sh "-t jffs2" config /var/config`) — user config, certs, calibration (`rtkbosa_k.bin`, etc.) |
| mtd4 | `k0` | 0x100000 | 2560 KiB (`0x280000`) | kernel slot 0 (single kernel partition; `fwu.sh` falls back to k0 if k1 absent) |
| mtd5 | `r0` | 0x380000 | 6 MiB | rootfs slot 0 (SquashFS 4.0 xz, LE) |
| mtd6 | `r1` | 0x980000 | 6 MiB | rootfs slot 1 |
| mtd7 | `framework` (called `opt3` on HG322G per `fwu.sh` fallback) | 0xF80000 | 512 KiB | `custconf` SquashFS, mounted read-only at `/custconf` (rc2 mounts `/dev/mtdblock7`) |

Total = 0x1000000 = 16 MiB exactly. Matches gist table (which names mtd4-7 `kernel`, `rootfs`, `rootfs2`, `custconf`).

- Boot slot selection: `nv getenv sw_active` / `sw_commit` / `sw_tryactive`; `fwu.sh` writes `nv setenv sw_versionN "<fwu_ver>"`. The `nv` tool (`/bin/nv`) provides `getenv`/`setenv`.
- `fwu_starter.sh` checks `fwu_ver`, `hw_ver`, optional PON lock / web-logo lock, then runs `fwu.sh <slot> <tar>`.
- Stock upgrade writes kernel/rootfs/custconf with `flash_erase` + `cp ... /dev/mtdN`.
- A/B slots: `r0`/`r1` (6 MiB each), single kernel `k0`.

## 3. Boot chain (userspace)

`/etc/inittab`: `::sysinit:/etc/init.d/rcS` → runs `/etc/init.d/rc0`…`rc63` sequentially; `ttyS0::respawn:` console.

| rc | What it does |
|---|---|
| `rc2` | `insmod smuxdev.ko`; `sysfs.sh`, `devpts.sh`, `checkroot.sh`; mounts ramfs `/var`; `mdev -s`; `mnt_cfgfs.sh "-t jffs2" config /var/config`; `mount -r /dev/mtdblock7 /custconf`; creates `/var/{tmp,log,run,lock,ppp,config,udhcpd,udhcpc,mnt,ct}`; `ifconfig lo up`. |
| `rc3` | `rc_dev_voip` (mknod `/dev/voip/*`), `check_province.sh`, `configd -D` (config daemon: loads `/custconf/config_default.xml` etc. into MIB), `rtkbosa.sh` (BOSA/optical calibration via `rtkbosa -c /var/config/rtkbosa_k.bin`), `disable_printk.sh 1`, `update_ver.sh` (province sw version from encrypted XML via `.get_new_sw_ver`), `checkomci`, `config_ubifs_recovery.sh`, `modutils.sh` (loads modules from `/etc/modules-load.d/*.conf`: `ca-ne`, `ca-plat-kernel`, `ca-sdk-cb`, `libscfg`), `checkpon`, **`/etc/insdrv.sh`**, **`/etc/runsdk.sh`**, `ins_rtk_snooping_mod.sh`, `lan_recovery.sh`. |
| `rc10` | sysctl tweaks (sendmail backlog, conntrack timeouts, panic_print). |
| `rc14` | IPv6 sysctls (IPv6 disabled on default/all, enabled on lo). |
| `rc18` | `/bin/systemd&` — NOT systemd; vendor daemon (process manager for user-space apps, also reads `scfg`). |
| `rc31` | cgroup setup. |
| `rc32` | `startup -d&` (vendor init/app launcher). |
| `rc34` | `rcm_voip&`, `echo 1 > /proc/luna_watchdog/watchdog_flag`. |
| `rc35` | `mpctl_led_label_trigger.sh LED_PPP_G`, `fw_loaded.sh`, LED/PHY power, `board_init.sh`, `rps.sh on`, `/var/config/run_test.sh`, min_free_kbytes. |
| `K10` (shutdown) | `sysconf reboot 0`. |

## 4. PON stack in stock firmware (verified strings/modules)

### Mode selection (`insdrv.sh`, `runsdk.sh`, `modutils.sh`)
- `mib get PON_MODE`: `1` = GPON, `2` = EPON, `3` = auto/AE (fiber mode), `0` = Ethernet/AE.
- `libscfg` / `/config/scfg.txt` sets `CFG_ID_PON_MAC_MODE`: GPON `0x03`, XGPON1 `0x04`, XGSPON `0x05`, EPON-1G `0x00`, EPON-D10G `0x01`, EPON-BI10G `0x02`, AE `0x07`. Also `CFG_ID_PON_LASER_BURST_POLARITY`, `CFG_ID_EPON_ENCRYPTION_MODE=0x04`, `CFG_ID_PON_VOQ_MODE=0x0`, registration ID etc.
- `modutils.sh` writes those into `/config/scfg.txt` from `/config/default_scfg.txt`, then does `echo "modSpd <mode> <speed>" > /proc/ca_rtk/ponmisc` (mode: 0=GPON, 1=EPON, 2=NGPON?, 3..6=AE variants), plus `rxLosRvsPol`/`bstPolRvs`.
- **GPON mode**: `insmod omcidrv.ko`; `insmod pf_rt_fc.ko pon_speed=$pon_speed` (platform/FleetConntrack mapper for Realtek RT: `omci_pf_rt_fc.c`); `/etc/runomci.sh` → `omci_app -ps gpon -s <GPON_SN> -f <log> -m <dualMgmt> -d <dbg> -t <bridge|router|hybrid> [-p ploam_pwd] [-l loid -w loidpwd] [-psk ...] ... &`; `/bin/pondetect 1&`.
- **EPON mode**: `modprobe epon_drv.ko`; `/etc/runoam.sh` → `eponoamd -mac <idx> <mac> ... &`; `modprobe epon_polling.ko`, `epon_mpcp.ko`; `/bin/pondetect 2&`.
- `runsdk.sh` ends with `insmod /lib/modules/rldp_drv.ko` (note: file not present in rootfs).

### Kernel built-in driver (the actual PON MAC)
The **PON MAC driver is built into the vendor kernel image** (`uImage.kernel`) and exports a large, named API (no separate `ca-rtk.ko`; `modutils.sh` looks for it but it is built-in via `ca-ne`/`ca-plat-kernel`/`ca-sdk-cb`).
Evidence strings from `uImage.kernel`:
- `/proc/ca_rtk/ponmisc` control (`rt_ponmisc_init`, `rt_ponmisc_modeSpeed_get/set`, `rxlosPolarityReverse`, `burstPolarityReverse`, `forceLaserState`, `forcePRBS`, `sid`, `transceiver`).
- PON MAC misc: `rtk_ponmac_mode_get/set`, `rtk_ponmac_init`, `rtk_ponmac_linkState_get`, `rtk_ponmac_losState_get`, `rtk_ponmac_queue_add/del`, `rtk_ponmac_flow2Queue_set`, `rtk_ponmac_schedulingType_*`, `rtk_ponmac_serdesCdr_reset`, `rtk_ponmac_txDisableGpio_*`, `rtk_ponmac_egrBandwidthCtrlRate_*`.
- Full **GPON MAC** register-level API: `rtk_gpon_*` (~150 functions, e.g. `rtk_gpon_onuState_get/set`, `rtk_gpon_usPloam_set`, `rtk_gpon_dsPloam_get`, `rtk_gpon_tcont_*`, `rtk_gpon_usFlow_*`, `rtk_gpon_dsFlow_*`, `rtk_gpon_dsGemPort_*`, `rtk_gpon_usScrambleState_*`, `rtk_gpon_aesKeyWord_set`, `rtk_gpon_gtcDsIntr*`, `rtk_gpon_forcePRBS_*`, `rtk_gpon_ploamState_*`).
- Full **EPON MAC** API: `rtk_epon_*` and `rt_epon_*` (`rtk_epon_llid_entry_get/set`, `rt_epon_llid_entry_set`, `rt_epon_mpcp_*`, `rt_epon_oam_tx`, `rt_epon_oam_rx_callback_register`, `rt_epon_churningKey_*`, `rt_epon_dsFecState_*`, `rt_epon_mibCounter_get`, `rtk_epon_forceLaserState_*`, …).
- RT wrapper layer used by modules: `rt_gpon_activate/deactivate`, `rt_gpon_omci_tx`, `rt_gpon_omci_rx_callback_register`, `rt_gpon_tcont_*`, `rt_gpon_usFlow_*`, `rt_gpon_dsFlow_*`, `rt_gpon_ponQueue_*`, `rt_gpon_registrationId_set`, `rt_gpon_serialNumber_set`, `rt_gpon_onuState_get`, `rt_gpon_pmCounter_get`, `rt_epon_*`.
- Also the whole `rtk_switch_*` switch SDK API, plus built-in `rtk_voip` DSP/TAPI.

`modules` dir (stock):
- `omcidrv.ko` (GPL, Realtek OMCI kernel module; creates `/proc` hooks so userspace `omci_app` drives MIB; symbols include `omcidrv_wrapper_*` for T-CONT/GEM/flow/VLAN/mcast/veip).
- `pf_rt_fc.ko` (GPL, "RealTek OMCI kernel module", actually platform glue between omcidrv and RT GPON MAC: `pf_rt_ActivateGpon`, `pf_rt_SetGponPasswd`, `pf_rt_SetPonBwThreshold`, `pf_rt_getPonTag`, `gpon_state_change` notifier, flow2queue mapping; depends on `omcidrv`).
- `epon_drv.ko`, `epon_polling.ko`, `epon_mpcp.ko` (GPL) — EPON discovery/MPCP/polling support around built-in EPON MAC.
- `europa_8290b_drv.ko` / `europa_8290c_drv.ko` (**Proprietary**) — Realtek RTL8290B/C "Europa" BOSA/optical driver (`I2C_PORT=1`, `INTR_PIN=4`, `TXDIS_PIN=2`, `TXPWR_PIN=4`; uses `/var/config/europa.data`, `/var/config/rtl8290b.data`). Loaded from `insert_europa.sh`? (stock GR6011 has `rtkbosa` + `europa_8290b_drv.ko` available).
- `rtk_tr142.ko` (GPL, TR-142), `smuxdev.ko` (GPL, sd5@realtk.com), `feat` `bdp_00000002.ko` (depends omcidrv), `dpbcaster.ko`, `rtk_igmp_hook.ko`, netfilter helper modules, `xt_DSCPEXT.ko`.
- `checkpon` calls `checkOMCI_startup` + `rtk_pon_sync_epon_llid_entry`; `pondetect` does PON-mode auto-detection using `rtk_ponmac_serdesCdr_reset`, `rtk_ponmac_linkState_get`, `rt_ponmisc_forcePRBS_rx_get`, I2C reads, and writes `flash set PON_MODE %d` + reboot; monitors long-laser (`opticalPowerRange`) and disables TX via GPIO.

### Optical / BOSA calibration
- `rtkbosa -c <file>` (userspace, static-ish? dynamic uClibc) reads `/var/config/rtkbosa_k.bin`, `rtkbosa_gpon_k.bin`, `rtkbosa_epon_k.bin`, or fallback `/var/config_static/rtkbosa_k.bin`, verifies md5 against `rtkbosa_k_checksum`. Supports BOSA chips RTL8290B, GN28L95/96/97, GN25L95/98, UX3320/3320S/3360/3361 etc. and writes BOSA vendor/PN/SN to MIB.
- `custconf` has no calibration data; calibration lives in the `config` JFFS2 partition (`/var/config`) or `/var/config_static` (inside rootfs). **Preserve the whole `config` and `custconf` MTD partitions before flashing anything.**

## 5. VoIP / FXS in stock firmware (for Phase 3 awareness)

- Kernel has built-in Realtek `rtk_voip` DSP/TAPI (old rtl865x lineage strings) and a **DUSLIC XS** SLIC driver (`drv_dxs`, proc `/proc/dxsfirmware`, `/proc/slicdumpreg2`, firmware `/image/fw_dxs-2.1.3.bin`, `/image/IBB12_R600.BIN`).
- `rc_dev_voip` creates `/dev/voip/{dtmfdet0,dtmfdet1,ivr8k,mgr,pcmrx0,pcmrx1,pcmtx0,pcmtx1,ipc,log_ioctl}` from `/proc/devices` major `voip`.
- `rc34` runs `/etc/scripts/rcm_voip` → `/bin/voip_gwdt /etc/app.gwdt &`.
- `libvoip_manager.so`, `lib/voip/{voice_rtk_wrapper.so,omci_voice_util.so}`, `voip_init.xml`, `voip_lan.xml`, `solar.conf.in` (SIP app config: user agent `sip phone`), `europacli` (RTL8290 config CLI), `voipflashcmd`, `voipnetlink`, `voip_def_init`.
- `insert_europa.sh` defaults `I2C_PORT=1 INTR_PIN=4 TXDIS_PIN=2 TXPWR_PIN=4`.

## 6. Stock DTB (`dtb.dts`) vs upstream OpenWrt `rtl960x.dtsi`

Stock DTB (single CPU node, vendor-style):
- `/serial@18002000` ns16550a, reg-shift 2, reg-io-width 1, clock-frequency `0xbc19200` (197,000,000? = 25 MHz × ?), IRQ GIC shared 23; `chosen stdout-path` there, bootargs `console=ttyS0,115200 init=/init rd_start=0x83000000 rd_size=0x01000000`.
- `switch@0` compatible `rtk,switch`, GIC IRQ 15.
- `ethernet@0` with `gmac0@0x18012000` (IRQ 36), `gmac1@0x18014000` (IRQ 38), `gmac2@0x18016000` (IRQ 40); rx-ring-size `0x200 0x40 0x40 0x40 0x40 0x40`, rx-buff-size `0x640`.
- `ext_gphy { num-cells=2; port_mapping_phyAddr = <0 0>; }` → external GPHY at PHY addr 0, mapped from port 0.
- `gpio-controller@1b000038` (`rtk,gpio`, reg `0x1b000038 0x0c`, `0x18003308 0x54`), 3 banks × 32: bank0 IRQ 21, bank1 IRQ 22, bank2 IRQ 18. Matches upstream `gpio0@0x3300`(reg 0x3300 + 0x3338), `gpio1@0x331c`, `gpio2@0x3340`.
- `leds`: `LED_INTERNET_GREEN` = bank1 pin7 active-low; `LED_PWR_G` = bank1 pin3 active-low (default on).
- `gpio-keys`: `btn,reset` = bank1 pin5 active-low (KEY_RESTART 0x198); `btn,wifi` = bank1 pin2 active-low (KEY_WIFI 0xee) — probably unused on GR6011 (no WiFi), left from template.
- `board_setting { pci0_gpio_rst = <&bank1 8 0>; pci1_gpio_rst = <&bank1 7 0>; }` — note upstream dtsi uses gpio1 8/7 for PCIe resets. LED_INTERNET_GREEN (gpio1 7) overlaps `pci1_gpio_rst` in the stock DTB; confirm on hardware.
- Missing from stock DTB (vendor platform code handles it): SPI NOR, UART pinmux, switch ports, I2C.
- Stock DTB has no `ictl`? It does: `ictl@1f000000` (`rtk,dw-apb-ictl`) — upstream Linux `rtl960x.dtsi` does not define it (uses GIC + CPU intc directly); check whether it is needed for the 9607C interrupt scheme or just legacy vendor wiring.

Upstream OpenWrt (`~/rtl9602c-openwrt/build/openwrt/target/linux/realtek/dts/rtl960x.dtsi`):
- 2 CPUs (`cpu@0`, `cpu@1` interAptiv), GIC @ `0x1fbc0000`, `cpc@0x1bde0000`, `soc` simple-bus `0x18000000` size `0x20000`.
- `spi0: spi@1200` (`realtek,rtl8380-spi`, pinctrl `pinmux_spi & pinmux_spi_qio`, status disabled), `snand: spi@1a400`.
- `watchdog0@3260`, `timer0@3200`, `gpio0@3300`, `gpio1@331c`, `gpio2@3340`, `uart0@2000`, `uart1@2100` (disabled), `gmac0/1/2@12000/14000/16000`, `switch0@1b000000` (DSA `realtek,rtl9607c-switch`, ports, `mdio_ctrl`, `i2c_mst1@0xb4`, `i2c_mst2@0xb8`, `thermal`, `mdio_serdes`, `pinmux`), `pcie0/1` phys & controllers, thermal zones.
- Existing boards: `bt-pon,bt-g711ax` (NAND, VB), `alphion,asee-1447` (NAND, VA), `buffalo,wsr-1500ax2s` (8198d), `eltex,rg-5520` (8198d). None use SPI NOR yet → GR6011 will likely be the first `rtl9607c` SPI-NOR board upstream (Cudy GP3000 GPL source has SPI NOR configs to reference).
- DTSI detail to verify: upstream has no `ictl@1f000000`; stock has it. Also upstream `spi0` uses `rtl8380-spi`, need to confirm RTL9607C SPI NOR works with 4-byte addressing / QIO for 16 MiB.

## 7. Open questions to resolve from the physical unit
1. `cat /proc/cpuinfo`, `cat /proc/mtd`, `cat /proc/cmdline`, `dmesg` (full boot log) from stock shell/telnet or UART.
2. U-Boot version + `printenv`/`bdinfo`/`mtdparts` via serial console; is console on the same pins as UART0 (0x18002000)?
3. Actual flash chip (`cat /proc/mtd` + dmesg SPI NOR probe message) and whether `rootfs` is at mtd5 (r0) or mtd6 (r1) when booted.
4. Which RTL9607C revision (rev A / rev B) — from stock `dmesg`/chip id or PCB.
5. LAN switch port number & internal/external PHY topology; LED GPIOs for PON/LOS/LAN/FXS (stock DTB only declares 2 LEDs).
6. Does the unit have a populated FXS port and DUSLIC XS (always?) and BOSA/Europa variant (RTL8290B vs C vs other).
7. Confirm the 240813 firmware is actually what's running (web UI version / `cat /etc/version`).

## 8. Where things are
- `~/routerv1/firmware/240813/`: `uImage`, `uImage.kernel`, `dtb.bin`, `dtb.dts`, `rootfs_tree/` (extracted rootfs, 31 MB), `custconf_tree/`, `fwu.sh`, `fwu_ver`, `hw_ver`, `md5.txt`.
- `docs/references/gist-ankurpandeyvns-gr6011.md`: public GR6011 guide (MTD table, `enterlinuxshell`, flash commands).
- `~/routerv1/docs/forum-240741.txt`: OpenWrt forum thread dump (140 posts) `Support for RTL9607C / RTL8198D`.

