# DIGISOL DG-GR6011 OpenWrt Port — Full Changelog (`v1`→`v40`), Recovery & Next Steps

> **Latest live builds:** `v27` (`0132281`, Phase 2 production EPON + PPPoE, `5,775,631 B`, `OpenWrt` `b4e9ce1383970bbc50b59e082eefb453ff5f34e3`, `Linux 6.18.68`) · `v40` (`5ef60c6`, GH Actions `51297292119`, `12m56s`, latest live-tested Phase 3 bench build on `feat/phase3-fxs-pcm`).
> **Status:** **Phase 1: DONE** · **Phase 2 (Native EPON + CTC `0x30` + VLAN PPPoE + `2.5 h` soak): DONE** · **Phase 3 (FXS / `DUSLIC XS`): PCM 100% silicon-proven & DXS SPI bidirectional verified (`v30`/`v31`); `fw_dl=OK` in `57 ms` & `w20`/`w06` recovery verified (`v34`); 6-TLV `IBB12` `safe` upload & async `CAP0` verified (`v36`–`v37`); LIVE `1 kHz` AUDIO `pass=1` (`998/1000` purity!) & `bbd_cal standby` in `190 ms` (`v40`); `v41` fixes `byteswap_rec=1`, `cb=80` default & CI bloat.**

---

## 1. Version-by-Version Bring-Up History

| Version | Commit / CI | Change | Live-Silicon Outcome |
|---|---|---|---|
| **v1–v3** | early | Realtek `rtl960x` port, `64 MiB` DDR2 DTS, custom `irq-rtl9603d-gisr.c` (no CM/GIC on `0x96032000`), `IRR` 1-indexed `RS=1` (`0x11111111`) | First OpenWrt Linux 6.18 boot from RAM over UART/TFTP! |
| **v4–v5** | early | Remapped 6-port `RTL9603CVD` switch core (`port 3`/PHY 3 LAN, `port 4` PON, `port 5` CPU/GMAC0), VLAN/L2 bitfields, `02_network` reading `ELAN_MAC_ADDR` from `mtd3:config_hs.xml` (XOR `tecomtec`) | First live Ethernet + DHCP/SSH + `<FACTORY_LAN_MAC>` MAC |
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
| **v19** | `85eaceb` | Added `pon_device_register()` (`pon` genl live status) + read-only `debugfs/rtl9603d-pon/epon` | Cold-boot verified via cold power-cycle, `awake=1 pbo=1 omci=1 pondev=1`, live EPON dump (`67/69` exact match, ticking `EPON_LOCAL_TIME`), `604/392 Mbps`, `0` drops, `8.8 MiB` free overlay, `40.0 °C` |
| **v20** | `76e983f` | Persistent `eth0` IRQ 26 → `CPU1` (`gr6011-tune`), `GN25L95` cold-boot `rtkbosa_k.bin` loader (`gr6011-bosa`, `PERSIST_OFF` `0xc7=0x03` written first), EPON mode (`SDS_CFG=0x0c` default) + lock-free `epon_mac` cloning + `epon_status`/`epon_cdr_reset`/`epon_reg_req`/opt-in `laser` debugfs + `RTL9607C` `0x032e80..` counters, `dnsmasq`, `ppp`, `ppp-mod-pppoe`, `libmnl`, removed `CONFIG_DEVMEM=y` from `config-6.18`, added `gr6011-pon-check` | Cold-boot verified via cold power-cycle (`ERR: 0`, `34.5 s`), live BSNL fiber DDM **`5.3 uW` (`-22.76 dBm`, `RX_LOS=0`)**, `signal_detect=1` |
| **v21** | `52f916e` | Initial `RTL9602C`-adapted EPON SerDes+MAC init, `serdes` debugfs dump, `192.168.3.1/24` default in `99-gr6011` | Flashed over LAN; confirmed `gpon_ds_los=0`, `EPON_INTR` `0x0142000f->0x01420007`, `rx_sync=0` led to disassembling stock `dal_rtl9603cvd_ponmac_mode_set(EPON)` |
| **v22** | `bc7ee16` | Exact stock `RTL9603CVD` EPON SerDes init (`0x04058c..5ec`, `0x0000e0` `BIT(10)`, `0x040a3c=0x1562`, `0x04081c=0x4059`, removed `0x040508=0x3000`) | **BSNL OLT RX LOCK & MPCP TX!** `rx_state=0x00000111` (`signal_detect=1`, `rx_sync=1`), `disc=137->146->186`, `fec_corr=0`, `crc8=0`, `reg_req=6` (`<CLONED_EPON_MAC>`), `tx_bias=0 uA` |
| **v23** | `347aecf` | Added `WSDS_DIG_18` `CFG_FRC_TX_DISABLE_OPTIC` control + `tx_dis` debugfs + `scripts/build-local.sh` | Built on warm friend server (`20e9b100...`); `force0`/`force0_inv`/`auto` left `A2h[0x6e]=0x82` → led to disassembling `dal_rtl9603cvd_ponmac_txDisableGpio_set` (`gpio0-2`) |
| **v24** | `5965c50` | Merged `oamd` + `/dev/pon0epon` + `PORT_PON=4` + `P0/P1` audit fixes + **exact `RTL9603CVD` `IO_GPIO_EN=0x3c` (`pinctrl-rtl9607c.c`)** + `gpio0-2` `tx-disable-gpios` + heap-allocated `dev_read` slot | **FIRST LIVE `LLID <ASSIGNED_LLID>` (1.47 s)!** Caught 1-line `consume_skb()` double-free in `tag_rtl8_4ap.c` via `115200` baud UART capture |
| **v25** | `7eb33e2` | Removed `consume_skb(skb)` before `return NULL` in `tag_rtl8_4ap.c` | **Stable live TX/RX!** Zero crashes, **`tx bias=11.8 mA`**, **`tx power=+2.11 dBm (1624.7 uW)`**, `A2h[0x6e]=0x02`, `LLID <ASSIGNED_LLID>`, `olt_oui 00:13:25`, `oam_rx=80`, `oam_tx=98`; stayed `discovery` (`dereg` ~24s) |
| **v26** | `01bc65e` | Stock `RTL9603CVD` OAM TX tag (`0x0f90`, `16*idx+8`), `oam_dump`/`oam_tx_cfg` debugfs, `PSEL=1` on `PORT_PON=4` data TX, standalone `pon0` UP isolated from `br-lan`, `BSNL-EPON-PPPOE.md` | Live `oam_dump` + `oam_tx_cfg` sweep proved `oam_mib_p4=w0:20,w1:16` (all frames exited port 4) & 60/60 OAM wire bytes exact; exposed `PBO_US` `tcont_en=0x0`, `qmap=0x0`, `sid2qid=0x0` |
| **v27** | `0132281` | Exact stock `RTL9603CVD` `PBO_US` scheduler (`T-CONT 0`, `QMAP[0]=0xff`, `SID2QID` `0..7->0..7` & `OAM(8)/MPCP(9)->7`, `CIR=0`, `PIR=0x3ffff`, strict priority, `BW_THRES=0x00050005`, `SCH_CTRL|=BIT(18)|BIT(16)`, `DBA_IFG|=BIT(0)`, `DBG_CTRL_US` IPG=`0x0d`, `PON_TRAP_CFG=7`) | **PHASE 2 100% COMPLETE (production build)!** `LLID <ASSIGNED_LLID>` in 1.14s, **`oamd`: `state up`, `oam_complete=1`, `ctc_version 0x30`, `auth ok`, `deregistered=0`**, zero-touch cold-boot recovery verified (`ERR: 0`, `8.5 MiB` free `/overlay`, `22.9 MiB` free RAM, `irq=26 eff=2`), **live FTTH internet (IPv4 + IPv6)**: `ping 1.1.1.1` **`7.19 ms` (0% loss)**, `cloudflare.com` **`5.69 ms`**, **4-stream HTTP `101 Mbps`** (`101.5 MB / 8 s`, `pppoe drop=0`, `fec_corr=0`, `crc8=0`, `dereg=0`), **`2.5 h` soak with `0` deregs / `0` FEC errors / `ERR: 0`**! *(Note: BSNL binds PPPoE port-binding to cloned `pon0.202` MAC, keeping `EPON LLID0 MAC` distinct.)* |
| **v28** | `a83a81c` | Wired `834-misc-add-rtl9603d-pcm.patch`, `pcm0` DTS (`status = "okay"`, `reset-gpios` commented out), `CONFIG_REALTEK_RTL9603D_PCM=y` (zero active writes at probe), `-Werror=format=` cast | **Phase 3 Stage 0 & 2 passed live** alongside live EPON (`state up`, `dereg=0`, `i2c_mst1` `BIT(12)` preserved). Prepares `v29` active PCM DMA IRQ + `0x18009000` DXS SPI probe. |
| **v29** | `adb770f` | `CH0TXBSA`/`CH0RXBSA` `OWN` bits `[1:0]`, `835-misc-add-rtl9603d-dxs.patch`, `dxs0` DTS (`0x18009000`), read-only VoIP HW SPI probe | Unlocked `100 Hz` PCM TX + clean `isr_after_stop=0x00000000`; first non-blank `DUSLIC XS` reads over dedicated `0x18009000..0x1800901c` SPI. |
| **v30** | `9801c8c` | Fixed `PCMISR03` layout, `10 B` skip-`rx[0]` + per-byte CS0 DXS probe, `echo_test`, `fw_load` validator, `rtkfxs_selftest`, duplicate `*_open` fix | **Bidirectional `DUSLIC XS` SPI verified** (`0x06=0x0004`, `0x18=0x0610`, `0x24=0x0012`, `0x48=0x0202`, `echo_test pass=1`); `fw_load validated-staged` (`20168 B` + `514 B`); Phase 2 `state up`, `5.43 ms` ping, `0` deregs/errors. |
| **v31** | `694fb7a` | PCM NB linear/A-law/μ-law/WB presets + `imr_stock` (`0x3f000000`), DXS mailbox `fw_dl`/`bbd_cal` (`5 s` timeout)/`pcm_cfg`/`lf_state`, `/dev/rtkfxs0` glue (`836` patch, `CONFIG_REALTEK_RTL9603D_RTKFXS=n`), `SELF_TEST` `_IOWR` | **PCM silicon-proven offline (laser OFF):** NB/A-law (`0xea80`)/μ-law (`0x8284`) at `100 Hz` (`0` UA), WB `BIT(27)=1` at `~200 Hz` TX, `isr_after_stop=0x00000000`. DXS `fw_dl` timed out at `5.021 s` -> `POWER_DOWN` + `fault_latched=1` (`-EPERM` interlocks; `0xf1f1` wedge cleared by soft reboot). See [PHASE3-LIVE-BENCH.md](PHASE3-LIVE-BENCH.md). |
| **v32** | `83f57d4` | Per-window PCM `tx_hz`/`rx_hz`, `4 B` DXS `0x14` write cap, `mbx_probe`, `dxs_loop`, `rtkfxs-selftest` pkg staging | Offline (`laser=0`): PCM exact (`NB 100/100 Hz`, `WB 200/100 Hz`, `0` UA, `isr_after_stop=0`); `mbx_probe drain` read live `12 B` boot events (`09 00 e0 00`, `09 00 24 04 00 00 00 05`). |
| **v33** | `4178f9b` | `reg 0x20` polarity fix, `mbx_step`, India/BSNL `400 Hz` tones + `25 Hz` cadence + `--tone`, `baresip-mod-rtkfxs` | Offline (`laser=0`): bidirectional mailbox replies confirmed (`ch0`/`ch1` -> `r18: 0010->0610`, `cap0` -> `r18: 060c->0c10`, hdr `09 00 e2 08`); `fw_reg06_84` dropped `r24: 0012->0001`. |
| **v34** | `add0b3c` | Fixed `fw_prep` `0x20`/`0x06` order, dynamic `CAP0`/`CAP1`, `w06`/`w20` `mbx_step`, `baresip-mod-rtkfxs` staging, normal PCM DMA in `rtl9603d_rtkfxs`, `drain_events` fwd decl | **Software recovery (`w20 0000`+`w06 0084` -> `r24=0012`) & `fw_dl=OK` in `57 ms`!** (`fw_mode=2`, `3768 B`, `942` chunks, `boot_ready=1`, `sdd=0x05`, `reg10=0x0001 reg12=0x0100 reg24=0x0012`). `bbd_cal safe` (18 chunks, `514 B`) returned `r18=0x0000` -> `5 s` `POWER_DOWN` latch (`code=6`). |
| **v35** | `2058719` | BBD TLV walker (`POWER_DOWN` dry-validate), `cap_resp` ev_name, stray fault filter, stock `06000104`+`dxs_loop`, guarded `dxs_ops`, `__KERNEL__` guard, `baresip` init/templates | Offline (`laser=0`): `echo_test=OK`, `fw_dl=OK` (`fw_mode=2`, `boot_ready=1`, `sdd=0x05`, `09 00 e2 08 00 00 00 01 80 81 00 00`), `bbd_cal_safe=OK` (stopped at `off=16` before `0x14` TLV), `pcm_cfg=OK`, `dxs_loop=OK` (no wedge); `1khz_nb_lin` `100/100 Hz` `raw_peak=0`. |
| **v36** | `624d4e4` | Real 6-TLV `IBB12` `0x14` upload (`21` frames), `bbd_cal safe`/`standby`, `pcm_cfg`/`dxs_loop` sweeps, `PCMTSR03` `ts` override, `telemetry` `bus_wedged` guard | Offline (`laser=0`, empty RJ11): `echo_test=OK`, `fw_dl=OK` (`fw_ver=0x02010300`, `fw_mode=2`, `fw_sec=3768`, `fw_chunks=942`), **`bbd_cal safe=OK` (`6` TLVs, `21` frames, `bus_wedged=0`)**; `bbd_cal standby` uploaded all 6 TLVs without wedging then hit `wait_outbox_timeout` (`r18=0x0010`, latched `POWER_DOWN`). Async `CAP0` printed `09 00 e2 08 00 00 00 01 80 81 00 00`, but `read_caps()` wrongly polled `0x86000304`. |
| **v37** | `1b87183` | Exact stock `drv_dxs-1.3.0.11` wire opcodes: `SYS_CFG` (`06 00 e8 04 00 00 00 4c`), `PCM_IF` (`06 00 00 04 c7 01 00 00`), `PCM_CH` (`06 00 01 04 80 00 <rx> <tx>`), `PCM_LOOP` (`06 00 04 04 00 00 00 01`), linefeed (`01 00 07 04 00 <opmode> 00 00`), SDD cal poll (`09 00 24 04 ... 05`), async `CAP0` fix | Offline (`laser=0`, empty RJ11): **`cap0=0x00000001 cap1=0x80810000`, `hw_rev=0x0001`** (fixed!), `bbd_cal safe=OK`, `dxs_loop` in `POWER_DOWN` stayed `raw_peak=0`; `bbd_cal standby` timed out (`cal_sdd_timeout`, `sdd_opmode=0x00`, `reg18=0x0010`). Confirmed **`pcm_off` triggers `0xf1f1` wedge** (`bus_wedged=0` while `pcm_on` active; re-enabling `pcm_on` shifted to `0x0000`). |
| **v38** | `c49e9ef` / GH `51281208195` | Exact stock BBD RMW (`1005`/`1008`/`1009`), `1003` skip, stock tag order, `mbx_raw` (`0600`, ring `0x01` blocked). GH Actions build (`93.11%` ccache hit, `3.73 GB` cache, `tools`/`toolchain` skipped). | Offline (`laser=0`, `pcm_on` active): `mbx_raw` passed pre-BBD (`8600e60c`, `8600e704=0x7b`, `81000414`, `81000c08`, `81000608`, `81000514`); `0600e804`/`0004`/`0104`/`0404` read back identically (`raw_peak=0` in `POWER_DOWN`). `bbd_cal standby` hung mailbox in `TLV[0..2]` before `0x1005` RMW (`-145`); `r 8600e60c` also timed out afterward. `IBB12` `0x1008` at `0x1f2` overlaps `0x55553333`. |
| **v39** | `9ca320c` / GH `51290930746` | Enabled `RTKFXS=y` + `rtkfxs-selftest`, fixed `=y` init-order & `read()`/`write()` waits, guarded `PCMCR` on close, deferred DMA from `open()`, fixed `dxs_glue_*` + enum map, `mbx_raw` 32 B, BBD bisect filters, `__KERNEL__` guard in `fxs_fsm.{h,c}`. Built in **`15m23s`** (vs `26m58s`). | **`bbd_cal standby` PASSED in `198 ms`!** `/dev/rtkfxs0` (`0600`, `pcm=1 dxs=1`) & passive `--status` OK. Isolated `fw_dl` as `0x8600e60c` hang (`POST_FW_ALIVE=FAIL`); skipping `fw_dl` (`w20 0000`+`w06 0084`) passed all 6 TLVs + RMW (`ALIVE_AFTER_*=OK`), SDD `0x06->0x00->0x02` (`cal_done=1`, `dcdc_ok=1`, `bus_wedged=0`). `ACTIVE` (`0x03`) RX `raw_peak=255` (`0x00ff/0x0000` idle floor). |
| **v40** | `5ef60c6` / GH `51297292119` | `fw_commit` `reg24`-before-`reg20`, skip PRAM on ROM `mode=2`, `glue_fw_step` `v39` path, `PCM_LOOP`-before-`CH` + `<cb>` arg, `rtkfxs_selftest --rx-probe`. Built in **`12m56s`** (vs `26m58s`). | **LIVE `1 kHz` AUDIO `pass=1` (`998/1000` purity)!** `fw_dl` skipped cleanly (`POST_FW_ALIVE=OK`), `bbd_cal standby` `190 ms` (`cal_done=1`, `dcdc_ok=1`). `ACTIVE`, `PCM_IF=c701`, `PCM_CH=80` (`tx=0, rx=0`), `LOOP=0`: `swap_1khz_pm=998/1000`, `swap_peak=5120`, `raw_peak=250`, `byteswap_rec=1` (`0012 0011 0006 00f6 00ec 00ee 00f9 0009`); `s=0001` `swap_peak=17664`, `rx=01` `0x0000`. Cosmetic `mbx_cap0=0x7b` regression noted. |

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
   - `IC1` is an accessible SOIC-8 **`FM25Q128A`** right next to UART header `XS3`. Flash `gr6011-full-16m.bin` (`16 MiB`, SHA-256 `<YOUR_FULL_BACKUP_SHA256>`).

---

## 3. Exact Next Steps

### Completed (Phases 1 & 2)
- Persistent cold-boot flash, 128 KiB L2 cache, dual-VPE SMP (`645/468/591 Mbps` LAN `lan1`), `eth0` IRQ 26 pinned to `CPU1` (`gr6011-tune`), `CONFIG_DEVMEM` omitted on squashfs.
- Native `i2c-0` (`mst1`, `IO_MODE_EN` `BIT(12)`), `GN25L95` cold-boot loader (`gr6011-bosa`), `IO_GPIO_EN=0x3c` + `gpio0-2` `TX_DISABLE` (`laser='0'` default).
- Native EPON + `oamd` CTC `0x30` + `PBO_US` scheduler + isolated `pon0` + VLAN PPPoE (`101 Mbps`, `2.5 h` soak `0` deregs / `0` FEC / `ERR: 0`, `22.9 MiB` free RAM).

### Active / Remaining
1. **Phase 3 (`v28`–`v40`, FXS / `DUSLIC XS`):**
   - See [`PHASE3-LIVE-BENCH.md`](PHASE3-LIVE-BENCH.md) for verified `v28`–`v40` silicon results (**`bbd_cal standby` `190 ms`**, **LIVE `1 kHz` `pass=1` `998/1000`**).
   - Next (`v41`): fix `byteswap_rec=1` lane shift, default `cb=80` voice path, preserve `CAP0`, drop `i2c-tools` Python/BlueZ bloat in CI -> run 1-minute handset test in [`BSNL-FXS-BARESIP.md`](BSNL-FXS-BARESIP.md).
2. **Release hardening & UX:**
   - Test `sysupgrade -n` end-to-end with SHA-256 readback.
   - Map remaining front-panel LEDs (`pon`, `los`, `phone`) and verify `btn,reset` (`gpio1-5`).
   - Optional: investigate occasional `ERR: 1` startup edge (observed `0` on `v27` cold boot), `ponctl` genl utility, and full GPON `O1 -> O5` OMCI activation.
3. **Profiling & Optimization:** See [`OPTIMIZATION-BACKLOG.md`](OPTIMIZATION-BACKLOG.md).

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
