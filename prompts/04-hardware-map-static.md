# Task: Static extraction of the complete hardware map for DIGISOL DG-GR6011 / VSOL HG322G (RTL9607C) from the stock firmware

Working directory: `/home/shuhaib/routerv1`.

## Context
- Stock firmware unpacked read-only at `/home/shuhaib/routerv1/firmware/240813/`: `rootfs_tree/` (full SquashFS root), `custconf_tree/` (custconf SquashFS), `uImage`, `uImage.kernel` (raw Linux 4.4.140 kernel with built-in drivers + appended DTB), `dtb.dts`.
- Existing analysis docs you should read first: `docs/analysis/01-stock-firmware-240813.md` and `docs/research/02-boot-bringup.md` (they cover identity, boot, flash layout, DTB basics). Build on them; don't repeat at length.
- We have a live unit on UART; the main agent will verify on hardware. Your job is to squeeze every hardware detail possible out of the stock firmware statically, so the live probe can be targeted and quick.

## Questions to answer (with exact evidence: file path + command/strings/disasm, and mark verified/inferred)
1. **LEDs**: list every LED referenced in stock rootfs scripts/binaries/config: `rc35`, `mpctl_led_label_trigger.sh`, `board_init.sh`, `wlan_led_set.sh`, `lan_recovery.sh`, `etc/scripts/*`, `/sys/class/leds` names, LED trigger names, GPIO numbers/polarity if discoverable. Check kernel `uImage.kernel` strings for LED names (`LED_POWER_GREEN`, `LED_WPS_GREEN`, `LED_INTERNET_GREEN`, `LED_PON`, `LED_LOS`, `LED_LAN`, `LED_EPHY`, `pled`, `rtk_gpio_led`, `leds_gpio_number`, etc.). Check what `/proc/device-tree/rtk_gpio_led` and `led` nodes exist in `dtb.dts` (dump full `dtb.dts` LED/GPIO/board_setting nodes if not already in docs). Note the `mpctl_led_label_trigger.sh LED_PPP_G` call vs the DTB label `LED_INTERNET_GREEN`.
2. **Buttons/keys**: reset/wifi GPIOs and codes in DTB, any button scripts (`rtk_sys_pushbtn_wifi_action`, reset button handling in `bin/systemd` strings), debounce/behavior.
3. **Ethernet/switch**: RTL9607C has an 11-port switch and internal GPHYs. Stock DTB has `ext_gphy { port_mapping_phyAddr = <0 0>; }`. Determine how many LAN ports the board has (1 RJ45 per gist/UI), which switch port/PHY it maps to, whether it's internal PHY or external GPHY, and what GMAC (gmac0/1/2) is used. Clues: `rootfs_tree/etc/scripts/set_lan_ge_to_fe.sh`, `lan_recovery.sh`, `etc/init.d/*`, `etc/scripts/board_init.sh`, `bin/diag` / `bin/ethctl` / `bin/flash` / `bin/mib` strings, `custconf_tree/config_default.xml`/`config_default_hs.xml` (`WAN_PHY_PORT=5`), `dtb.dts` full content (ext_gphy, switch ports, gmac nodes if any), `uImage.kernel` strings for `ext_gphy`, `port_mapping_phyAddr`, `PON_MODE`, `WAN_PHY_PORT`, LAN/WAN port counts, `eth0.2`, `eth0.1`, `br0` config. Also inspect `rtkbosa.sh`, `modutils.sh`, `insdrv.sh`, `runsdk.sh` for networking/interface setup.
4. **PON / optical / BOSA**: Which BOSA/laser driver is used on GR6011 (rtkbosa only? Europa 8290B vs 8290C? GN25L95?), which I2C bus/pins, TXDIS/TXPWR/INTR GPIO numbers, lane selector, `PON_serdes_disable.sh`, `insert_europa.sh`, `insert_europa_8290c.sh`, `/var/config/rtkbosa_*.bin` names, `pondetect` logic, `modutils.sh` `modSpd`, `/proc/ca_rtk/ponmisc`. Check `rootfs_tree/lib/modules/` modules list + `europa` `.ko` strings for `I2C_PORT`, GPIO numbers, device names, compatible strings, and calibration file names. Check `uImage.kernel` strings for `rtl8290`, `gn25l`, `europa`, `i2c` init and GPIO mapping.
5. **FXS / SLIC / VoIP**: which SLIC (DUSLIC XS? Si3217x/ZL888? etc.), control pins (PCM, reset, interrupt), firmware files (`fw_dxs-2.1.3.bin`, `IBB12_R600.BIN`?), kernel driver names, how stock drives it. Only map what's useful for Phase 3.
6. **Memory / clocks / misc peripherals**: RAM size, SPI NOR chip clues (JEDEC IDs in `uImage.kernel`, chip tables), UART pinmux, GPIO banks usage conflicts (`gpio1 7` is both LED_INTERNET_GREEN and pci1_gpio_rst), watchdog, thermal, I2C buses.
7. **Upstream DTS implications**: list exact GPIO numbers to try for each LED/key and switch port/PHY combinations to test first on the live unit (ranked). Call out conflicts/unknowns.

## Constraints
- Write ONLY to `/home/shuhaib/routerv1/docs/analysis/03-hardware-map-static.md` (create it). Temp files in `/tmp` only.
- Do NOT modify anything in `firmware/`, do NOT touch `/dev/ttyUSB0`, do NOT run network scans or connect to the device, do NOT spawn tmux sessions.
- You may copy firmware files to `/tmp` and use `strings`, `llvm-objdump`, `readelf`, `python3`, `mksquashfs/unsquashfs` etc. `firmware/240813/rootfs_tree` is already extracted; `custconf_tree` too.
- Be empirical: cite exact strings/file paths; don't guess silently — mark guesses as `[inferred]`.

## Deliverable
`/home/shuhaib/routerv1/docs/analysis/03-hardware-map-static.md` with a summary table at top (subsystem → finding → evidence → confidence → live test to confirm), followed by detailed sections. Print a short summary when done.

