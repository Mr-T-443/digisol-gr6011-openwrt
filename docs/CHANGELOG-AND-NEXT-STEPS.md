# DIGISOL DG-GR6011 OpenWrt Port — Full Changelog (`v1`→`v19`), Recovery & Next Steps

> **Latest live flash build:** `v20` (`76e983f`, `OpenWrt` pinned to `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`, `Linux 6.18.68`, CI squashfs run `51019492186`, SHA-256 `c041e73b132b767b1e767f895f7b1988e2bd4d3e3d0050ad84d3a4de7edc99c4`, initramfs run `51019489108`, SHA-256 `e019f15bb331709421ba210773debea7a8ee0a041f1e0fddd10e797acbb72cad`).

---

## 1. Version-by-Version Bring-Up History

| Version | Commit / CI | Change | Live-Silicon Outcome |
|---|---|---|---|
| **v1–v3** | early | Realtek `rtl960x` port, `64 MiB` DDR2 DTS, custom `irq-rtl9603d-gisr.c` (no CM/GIC on `0x96032000`), `IRR` 1-indexed `RS=1` (`0x11111111`) | First OpenWrt Linux 6.18 boot from RAM over UART/TFTP! |
| **v4–v5** | early | Remapped 6-port `RTL9603CVD` switch core (`port 3`/PHY 3 LAN, `port 4` PON, `port 5` CPU/GMAC0), VLAN/L2 bitfields, `02_network` reading `ELAN_MAC_ADDR` from `mtd3:config_hs.xml` (XOR `tecomtec`) | First live Ethernet + DHCP/SSH + `00:17:7c:cd:56:ea` MAC |
| **v6** | baseline | Clean RAM-boot Ethernet baseline (`nosmp`, no L2 cache) | `iperf3`: `389` / `304` / `401` / `302` / `352 Mbps`, `5.84 pkts/IRQ` |
| **v7** | opt | `xmit_more` + `writel` doorbell in `rtl960x_gmac` | `391` / `317` / `401` / `318` / `350 Mbps`, `6.77 pkts/IRQ`; mapped `mst1` (`0xb4`) & `IO_MODE_EN` `BIT(12)` live |
| **v8** | `c276f98` | Native `i2c_mst1` (`reg = <0xb4 0x4>`), `IMAGE_SIZE := 14848k`, direct `readw`/`writew` GMAC ISR/IMR | Proved native `i2c-0` worked; caught `napi_alloc_skb()` non-coherent DMA collision (`66× non-realtek 0x04cc`) & RC `SLV_NACK` |
| **v9** | `9bb6703` | Reverted `napi_alloc_skb()` → `netdev_alloc_skb()`, single-read `read_poll_timeout` returning `-ENXIO` on `BIT(3)` | `0` `non-realtek`, `0` drops, `391` / `316` / `397` / `313` / `362 Mbps`, deterministic `10/10` NACK on `0x77` |
| **v10** | `99e0b19` | `sleep_before_read` (`500 us`) in `831-i2c` + `IO_CMD_RX_INT_12PKTS` | **`418` / `317` / `420` / `316` / `376 Mbps`**, `7.19 pkts/IRQ`, `0` drops |
| **v11** | `a63e9f0` | Added `gn25l95.c` + `pon_optics.c` + `bosa@50` + explicit `usleep_range(500, 600)` | Failed `syncconfig` (missing `# CONFIG_PON_GN25L95_STORE is not set`) |
| **v12** | `f482efa` | Fixed `config-6.18` | **Phase 2 Step 1 LIVE:** `hwmon0 (gn25l95)` (`30.56–30.91 °C`, `3.245 V`), `debugfs a2`, **5/5 `i2cdetect` scans `50: UU UU`, 0/560 phantoms**, `415/323 Mbps` |
| **v13** | `1ebf0d1` | `833-mips-rtl9603d-enable-l2-cache.patch` + dropped `nosmp` | Proved BOTH 128 KiB L2 cache (`Config2 80001307 -> 80000347`) and `2 CPUs` booted; stalled on SMP/GISR CPU1 `timer1` IRQ affinity |
| **v14** | `ce2af88` | Isolated L2 cache (`nosmp`) + dynamic `firmware` (`denx,uimage`, `0x100000..0xf80000`) | **First persistent cold-boot flash!** JFFS2 `/overlay` (`8.9 MiB` free) + reboot persistence verified; RAM `461/387/429 Mbps`, flash **`482/377/432 Mbps`** |
| **v15** | `0f84a00` | Dual-VPE `irq-rtl9603d-gisr.c` (`0x18003000`/`0x18003040`, `.irq_set_affinity`, `CPUHP` `STATUSF_IP2` on `CPU1`) + removed `nosmp` | **Phase 1 COMPLETE & persistent on flash!** `697.95 BogoMIPS` × 2 VPEs, symmetric timers, **`645 Mbps` RX (4s) / `613 Mbps` RX (1s) / `468 Mbps` TX (4s) / `591 Mbps` bidir** (+57–68% vs v6!), live `eth0` IRQ migration to `CPU1`, `0/0/0/0` drops, `ERR: 0` on cold boot |
| **v16** | `8f400a1` | Safe laser-OFF `rtl9603d-pon` probe + `reserved-memory` (`0x02f00000`/`0x03f00000`) | Discovered real `SDS_CFG = 0x1b000200` (default `0x1f` = OFF); live-woke GPON MAC (`rst_done=1`, `onu_ctrl=0x0000ff01` `O1_INITIAL`, `ds_los=0x00000100`) & verified both PBO US/DS `INIT_DONE = 1` |
| **v17** | `16eb9cf` | Fixed `SDS_CFG=0x000200`, baked PBO init, added full `open-dfp-34x-2c` PON class | Missing `IFLA_GEM_*` enum (`uapi/linux/if_link.h` in upstream) |
| **v18** | `f5b4b69` | Added `#ifndef IFLA_GEM_MAX` `IFLA_GEM_*` enums in `include/uapi/linux/pon.h` | **Phase 2b LIVE & persistent on flash!** `pon0`, `/dev/pon0omci0` (`253:0`), `awake=1 pbo=1 omci=1`, `0x1b0001d0` untouched, `602/388 Mbps`, laser strictly OFF |
| **v19** | `85eaceb` | Added `pon_device_register()` (`pon` genl live status) + read-only `debugfs/rtl9603d-pon/epon` | Cold-boot verified via `relay.py off 4`, `awake=1 pbo=1 omci=1 pondev=1`, live EPON dump (`67/69` exact match, ticking `EPON_LOCAL_TIME`), `604/392 Mbps`, `0` drops, `8.8 MiB` free overlay, `40.0 °C` |
| **v20** | `76e983f` | Persistent `eth0` IRQ 26 → `CPU1` (`gr6011-tune`), `GN25L95` cold-boot `rtkbosa_k.bin` loader (`gr6011-bosa`, `PERSIST_OFF` `0xc7=0x03` written first), EPON mode (`SDS_CFG=0x0c` default) + lock-free `epon_mac` cloning + `epon_status`/`epon_cdr_reset`/`epon_reg_req`/opt-in `laser` debugfs + `RTL9607C` `0x032e80..` counters, `dnsmasq`, `ppp`, `ppp-mod-pppoe`, `libmnl`, removed `CONFIG_DEVMEM=y` from `config-6.18`, added `gr6011-pon-check` | **Current flash build (`5,738,767 B`)!** Cold-boot verified via `relay.py off 4` (`ERR: 0`, auto-init in `34.5 s`): `temp1_input=32684` (`32.68 °C`), `in0_input=3245` (`3.245 V`), `T2 b1=0c b7=00 c7=03` (laser OFF), `eth0 irq=26 eff=2` (`CPU1`), `epon_mac` clone live-verified (`00:17:7c:cd:4c:5a` without `MAC_KEY`), `dnsmasq` active on `192.168.1.1/24` (`100–249`), `pppd`/`pppoe.so` ready, `devmem`/`/dev/mem` absent, `8.6 MiB` free JFFS2 `/overlay` |

---

## 2. Recovery Procedures (Never Lose Stock)

1. **Return to stock firmware from OpenWrt:**
   - Write backed-up `mtd4.bin` (`0x100000`, `2.5 MiB` kernel `k0`) + `mtd5.bin` (`0x380000`, `6 MiB` rootfs `r0`) + `mtd6.bin` (`0x980000`, `6 MiB` rootfs `r1`) back into `mtd4` (`firmware`, `0x100000..0xf80000`).
   - Verify SHA-256 readback before rebooting.
   - `boot` (`mtd0`), `env` (`mtd1`), `env2` (`mtd2`), `config` (`mtd3`), and `opt3` (`mtd8`) were **never modified**.
2. **Recover from a bad OpenWrt flash via U-Boot (`9603CVD# `):**
   - Interrupt autoboot over UART (`/dev/ttyUSB0`, 115200 8N1).
   - Serve image via TFTP at `192.168.3.2` (set `serverip`/`ipaddr` in U-Boot RAM only; do NOT `saveenv`).
   - RAM-boot first: `tftp 0x81000000 <initramfs.bin> && bootm 0x81000000`.
   - Or flash directly: `tftp 0x81000000 <squashfs.bin> && sf probe 0 && sf erase 0x100000 <size_rounded_4k> && sf write 0x81000000 0x100000 ${filesize}`.
3. **Hard-brick fallback (SPI NOR clip):**
   - `IC1` is an accessible SOIC-8 **`FM25Q128A`** right next to UART header `XS3`. Flash `gr6011-full-16m.bin` (`16 MiB`, SHA-256 `5e302662681f0dfe085df8a743baa58df98c7ba427389c8231140fcfcde5ff6f`).

---

## 3. Exact Next Steps (Bench Checklist)

### Step A — Optional Quick Wins (No Fiber Needed)
1. **Default `eth0` IRQ affinity to `CPU1`:** Add a small hotplug/init script (`echo 2 > /proc/irq/26/smp_affinity`) so `lan1`/`br-lan` consistently hits **`645 Mbps` RX / `591 Mbps` bidir** (matching stock Linux 4.4's affinity).
2. **Investigate `v19` `pon` genl from userspace:** Cross-compile `open-dfp-34x-2c/onu-utils` (`ponctl`) or a small static libnl/netlink check to read `PON_CMD_DEV_GET` (`O1_INITIAL`, `LOS`, `onu_id=-1`).
3. **Investigate `ERR: 1` occasional startup edge** in `/proc/interrupts` (was `0` on `v15` & `v19` cold boot, `1` on `v15` RAM & `v18` cold boot — likely single harmless edge during `cpuhp`/driver probe).
4. **Test `sysupgrade -n`** end-to-end (with `sha256` verification) and add a `platform_do_upgrade` check if needed.
5. **Final release hardening (after Phase 2/3):** Disable `CONFIG_KERNEL_DEVMEM` / `CONFIG_DEVMEM`, test LED triggers (`power`, `internet`, `pon`, `los`, `phone`), and test reset button (`gpio1 5`).

### Step B — Phase 2 (Connect Optical Fiber + OLT / Attenuator!)
> **Laser safety:** Never deassert `TX_DISABLE_OPTIC` (`WSDS_ANA_00` bit 13 / `WSDS_DIG_18` bit 11) without fiber or a proper optical attenuator connected.
1. **Verify `RX_POWER` & `GN25L95` cold-boot init:**
   - Implement clean `rtkbosa_k.bin` cold-boot loader in `gn25l95.c` (read-only from `mtd3:config/rtkbosa_k.bin`, following stock `Semtech_GN25L95_GN25L98_GN28L95_Initialization_From_MCU` sequence documented in [06-phase2d-epon-and-phase3-fxs.md](analysis/06-phase2d-epon-and-phase3-fxs.md)).
   - Confirm `hwmon0` reports real `temp1_input`, `in0_input`, and `power2_input` (`RX_power`) after cold power-cycle, and `Table 2[0xc7] == 0x03` (`PERSIST_OFF`).
2. **Confirm `LOS` clears (`0x1b701040` `BIT(8)` `1 -> 0`):** With fiber connected, verify `sds_ext_reg29` (`SYNC=1`, `SIGNAL=1`).
3. **Full GPON activation (`O1 → O5`):**
   - Port `open-dfp-34x-2c`'s `rtl9602c-gpon.c`, `rtl9602c-ponmac.c`, `rtl9602c-omci.c`, `rtl9602c-gem.c` onto `rtl9603d-pon-regs.h` (`SDS_CFG=0x000200`, `PBO` `+0x04/+0x08/-0x68`, `SerDes` `+0x1e000`, `PORT_PON=4`, `PORT_CPU=5`).
   - Add opt-in `TX_DISABLE_OPTIC` control via `WSDS_ANA_00`/`WSDS_DIG_18`.
   - Wire switch port `4` (`PON`) in `rtl960x_dsa.c` and test `omcid`/`pond` from `open-dfp-34x-2c`.
4. **EPON (`PON_MODE=2`):** Implement clean-room MPCP/OAM on `0x036000..0x0361b4` (`67 / 69` exact match vs `RTL9607C`).

### Step C — Phase 3 (Connect FXS RJ11 Handset)
1. Write clean-room Realtek `PCM` controller driver (`0x18008000..0x180080e0`, GISR **`17`**).
2. Load MaxLinear `DUSLIC XS` firmware (`fw_dxs-2.1.3.bin`, 20 KiB, kept out of git — extracted from stock `mtd5`/`mtd6`).
3. Verify hook detect, dial tone, ring generation, DTMF, and bidirectional audio (e.g., via Asterisk/PJSIP or `chan_alsa`/PCM loopback test).

---

## 4. Upstream Reference Repositories (Pinned Commits)
- `openwrt/openwrt` — `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`
- `saquili/open-dfp-34x-2c` — `7a12bb0c974e04ffdabb9e6015a786c7d13471f8` (`pon` class, `gn25l95`, `rtl9602c-pon`)
- `AndreZiviani/odi-oss` — `728c68d9be1c767a4d2a487f140ca56b98f3baa9`
- `jameywine/realtek-registers` — `8da7fc70581e0d0be1adb1dde863e67c0b48692d`
- `jameywine/realtek-user-sources` — `58c6daaeb296ae8d0e3e1f5531936a36247a7267`
- `jameywine/GPL-for-GP3000` — `5090fbcb6ba743dd7b1314811ef557bad0460147`
- `cssbruno/uf-wifi-openwrt` — `c618544be122ceed24fb4797572a8e9a3f48c767`
- `ricklou2/RTL8198D-Control-Guide` — `28937e6ef137210b973f5c1de9b2d125326c8a19`
