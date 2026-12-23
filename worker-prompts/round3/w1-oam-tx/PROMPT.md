# Worker 1 (Round 3): Fix `v25` `oam_tx` / `state discovery` / 24s OLT `dereg` Loop

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w1-oam-tx/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Full root cause + patch summary in `~/gr6011-workers/w1-oam-tx/REPORT.md`. Push fix to branch **`fix/v26-epon-oam-tx`** (branched from `origin/master @ 7eb33e2`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Huge Live Win Already Proven on `v25` (`7eb33e2`)
- **Zero crashes!** `v25` registered on live BSNL FTTH EPON in **1.2 seconds**, assigned **`LLID <ASSIGNED_LLID>`**, optical TX LIVE:
  - `laser 1 (auth=1 tx_dis_optic=0 burst_oe=1 dig18=0x00009880 force_ben=0x00000000)`
  - `tx_dis_gpio=0`, `io_gpio_en0=0x00000004`, `dir=0x00000004`, `dat=0xfff19733`
  - `A2h[0x6e] = 0x02` (`TX_DISABLE=0`, `RX_LOS=0`)
  - **`tx bias = 11800 uA`, `tx power = 1624.7 uW (+2.11 dBm)`, `rx power = 4.9 uW (-23.10 dBm)`**
  - `cnt_032e80 disc=358 fec_corr=0 fec_uncorr=0 crc8=0`
  - `cnt_032ea8 reg_ack=3 rpt0=49998 gate0=99988 reg_req=3`
  - `pbo_sidvalid0 = 0x000001ff ponip_us = 0x00000007 ponip_ds = 0x0000008d`
- **RX & TX counters both tick (~1/s):**
  - `oam_rx = 80, oam_rx_drop = 0`
  - `oam_tx = 98, oam_tx_drop = 0`
  - `pon0 rx_packets=219 tx_packets=122 rx_dropped=133 multicast=67`
  - `oamd -s`: `state discovery`, `registered 1`, `llid <ASSIGNED_LLID>`, **`oam_complete 0`**, **`olt_oui <vendor-oui>`**, `ctc_version none`, `auth none`, `oam_lost 0`, `oam_unanswered 0`, `unknown_organisation 0`
- **Problem:** `oamd` stays in **`state discovery`** (never hits `operational`), and the BSNL OLT sends **`dereg` every ~24 seconds** (then GR6011 immediately re-registers to `<ASSIGNED_LLID>` in ~1.2s!). Bringing `pon0` UP (`ip link set pon0 up`) did not change it.
- Note: `dmesg` also printed `[131.324] rtl9603d-pon: EPON LLID0 MAC set to <CLONED_EPON_MAC>` — check why MAC was set a second time!

## Your Tasks
1. **Audit `rtl9603d_epon_tx_oam()` CPU tag & PBO/EPON TX path vs `tag_rtl8_4ap.c` and `odi-epon-pr578` / stock `RTL9603CVD`:**
   - Check EVERY bit of `tag16[0..3]` (`0x8899`, proto `0x04`, `BIT(4)`, `PRI_EN`, `PRI=7`, `KEEP`, `LEARN_DIS`, `PSEL`, `DIRTX`, `PON_STREAM_ID = rtl9603d_epon_oam_flow(0) = 8`)!
   - Check `RTL9603D_EPON_TX_OAM` / `OAM_FLOW` (`8` vs `0` vs `7` vs `8+idx`), `PBO_US_SID2QID` (`0x010c`), `PBO_US_SIDVALID` (`0x018c`), `PONIP_CTL_US` (`0x00ec`), `OAM_MUX` (`0x0171b0`), `OAM_PARSER` (`0x0171ac`), `OAM_EN` (`0x0171b4`), AND **`skb->protocol` / `conduit` TX path** (does `rtl960x_gmac` expect `tag` byte order or `cputag` enabled, or `TX_CMD`/word 2/3 layout shifted on `RTL9603CVD` vs `RTL9607C`?!).
   - Compare against **stock kernel** (`/tmp/gr6011_stock_kernel.bin` if accessible, else `research/realtek-registers`, `research/odi-oss`, `research2/odi-epon-pr578`).
2. **Audit `oamd` discovery (`disc.c`, `main.c`, `link.c`, `drv.c`):**
   - Remember BSNL OLT returned **`olt_oui <vendor-oui>`** (Realtek!). Check how `oamd` parses incoming IEEE 802.3ah Information OAMPDUs (`local_info`, `remote_info`, `OAM_F_LOCAL_STABLE`, `OAM_F_LOCAL_EVAL`, `revision`, `oam_config`, `max_pdu_size`, `link_ok`, `registered`, `local_satisfied`), and check whether `oamd`'s own outgoing Info OAMPDUs set the right `flags`, `SA` (`<CLONED_EPON_MAC>`!), `DA` (`01:80:c2:00:00:02`), `EtherType` (`0x8809`), `subtype` (`0x03`).
   - Check why `EPON LLID0 MAC set` printed again at `t=131s`!
   - Also check `oam_up 0` in `epon_status` (is `oam_up` supposed to stay `0` until `oam_complete == 1`?).
3. **Add a tiny read-only `oam_dump` debugfs file** (ring buffer of last 8 RX + 8 TX OAM frames, first 64 bytes each in hex, plus `len`/`sid`/`flags`/`oui`/`revision` decoded) so ONE live `v26` test gives 100% ground-truth bytes both ways!
4. **Fix any confirmed CPU-tag / PBO / `oamd` bug** on `fix/v26-epon-oam-tx` with minimal clean diffs. Compile-check edited `.c` files with host `gcc`/`clang -Werror` if available (do NOT clone/compile OpenWrt).
5. **Do NOT** commit dumps, blobs, secrets, `releases/`, `photos/`, or `research*/`.
