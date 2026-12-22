# Worker 1 (Round 4): Fix `RTL9603CVD` `PBO_US` Scheduler (`tcont_en=0`, `qmap=0`, `sid2qid=0`) so OAM + Data TX Hit Fiber

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-pbo-tx/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Write full analysis + patch summary to `~/gr6011-workers/w1-pbo-tx/REPORT.md`. Push fix to branch **`fix/v27-pbo-us-sched`** (branched from `origin/master @ 01bc65e`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Live `v26` (`01bc65e`) Evidence — 100% Smoking Gun!
- `v26` flashed & booted cleanly (zero crashes), **`pon0` UP isolated from `br-lan`**, **`LLID <ASSIGNED_LLID>`** registered in 1.2s, optical TX **`+2.11 dBm` (`11.3 mA`)**, `rx power = 4.9 uW`, `fec_corr=0`, `crc8=0`, `reg_ack=1`, `rpt0=10637`, `gate0=21271`.
- **Exact `oam_dump` capture (`tag2=0x0f90`, `sid=8`):**
```text
cfg: mode=epon epon_mac=<CLONED_EPON_MAC> oam_up=0 tx_tag2=0x0f90 tx_sid=-1
sw:  rma01=0x00000020 rma02=0x0000001f parser=0x00000000 mux=0x00000000 en=0x00000010 prio=0x00000007
cpu: ctag_ins=0x00000001 ctag_aware=0x00000001 oam_mib_p4=w0:20,w1:16 tx_ctl=0x00000000 mpcp_ctr=0x00000000
cnt: oam_rx=16 rx_drop=0 oam_tx=20 tx_drop=0 gate_rx=0 reg=1 dereg=0 ref=0
pbo: us_ctl=0x00000007 ds_ctl=0x0000008d sidvalid0=0x000001ff sch_ctl=0x00026000 tcont_en=0x00000000
pbo: sid2qid[0..15]=0x00000000 0x00000000 0x00000000 0x00000000
pbo: qmap[0..7]=0x00000000 0x00000000 cir0/8=0x0/0x0 pir0/8=0x3ffff/0x3ffff glb_th=0x1fb81fa4 rpv0=0x00fa00c8
```
- **Live `oam_tx_cfg` sweep proved `tag2`/`sid` alone is NOT the blocker:**
  - `0x0f90 0`, `0x0f90 7`, `0x0f90 16`, `0x0fb2 8`, `0x0f90 8` ALL left BSNL OLT `RX #n` at `flags=0x0008` (`LOCAL_EVAL`, no `rem` TLV echoed — OLT never received a single TX OAM frame!).
- **All 20 TX OAM frames EXITED switch port 4 (`oam_mib_p4=w0:20,w1:16`)**, right into the **`PBO_US` block**, where:
  - **`tcont_en = 0x00000000`** (ZERO T-CONTs/LLIDs enabled in PBO scheduler!)
  - **`qmap[0..7] = 0x00000000`** (ZERO queues mapped!)
  - **`sid2qid[0..15] = 0x00000000`** (all flows 0..15 mapped to queue 0, and queue 0 isn't even mapped to a T-CONT!)
  - **`cir0/8 = 0x0/0x0`**!

## Your Tasks
1. **Disassemble stock `RTL9603CVD` `ponmac` + `epon_drv.ko` PBO US init & queue/flow setup** (`/tmp/gr6011_stock_kernel.bin` base `0x80010000` + `firmware/240813/rootfs_tree/lib/modules/epon_drv.ko` if accessible; else `research/realtek-registers` + `research2/odi-epon-pr578`!):
   - Disassemble `dal_rtl9603cvd_ponmac_init`, `dal_rtl9603cvd_ponmac_queue_add`, `dal_rtl9603cvd_ponmac_flow2Queue_set`, `dal_rtl9603cvd_ponmac_mode_set(EPON)`, AND `epon_drv.ko`'s `rtk_ponmac_queue_add` / `flow2Queue_set` calls for **LLID 0 OAM flow (`8`)** and **LLID 0 data flows (`0..7`)**!
   - Also check `PON_SCH_CTRL` (`0x1bf021e4` = `0x00026000`), **`PON_TCONT_EN` (`0x1bf025fc`)**, **`PON_SCH_QMAP` (`0x1bf025e8`)**, **`PON_SID2QID` (`0x1bf0210c`)**, **`PON_QID_CIR_RATE` / `PIR_RATE`**, **`PON_WFQ_TYPE` / `WEIGHT`**, **`PON_QUEUE_EN`** (if any!), **`PONIP_CTL_US` (`0x1bf020ec`)**, AND `tx_ctl` (`0x032...` / EPON TX enable)!
   - **Check `odi-epon-pr578` (`RTL9602C`)** too for comparison — verify EVERY single bit difference between `RTL9602C` and `RTL9603CVD` (especially `PON_SCH_QMAP` 8-bit/T-CONT packing and `T-CONT`/`LLID` index!).
   - **ALSO verify `PON_US_POOL_USED` (`0x1bf02100`) / `PBO_US` packet counters / drop counters** — if frames were stuck in PBO queue 0, `pool_used` will literally be non-zero on live `v26`!
2. **Patch `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/rtl9603d_pon.c` (+ `-regs.h`) on `fix/v27-pbo-us-sched`:**
   - Program the **exact stock-verified** `PBO_US` scheduler setup for `EPON` LLID 0 (`OAM` flow `8` → high-priority queue + `T-CONT 0` / LLID 0 scheduler, data flows `0..7` → data queue(s) + `T-CONT 0`, `tcont_en`, `qmap`, `sid2qid`, `cir`/`pir`, `wfq`).
   - Also double-check `rtl9603d_epon_llid_drain_data` & `oam_flow` drain order!
   - Add `us_pool_used`, `ds_pool_used`, `pbo_us_stat`, and `tx_ctl`/queue occupancy to `oam_dump` + `epon_status` so one live `v27` run proves **frames actually leave PBO onto the fiber**!
   - Preserve **laser OFF by default** (`tx-disable-gpios` HIGH at boot), zero `CONFIG_DEVMEM` changes, and keep stack frames small (`kmalloc` if >256 B; `-Werror=frame-larger-than=1024`).
3. **Verify** with host `gcc`/`clang -Werror` unit test (checking exact register address/value sequence vs stock disassembly!) and `sh -n` if any script is touched.
4. **Do NOT** commit dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`.
