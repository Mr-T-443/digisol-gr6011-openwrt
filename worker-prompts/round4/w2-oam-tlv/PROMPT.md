# Worker 2 (Round 4): Double-Check `v26` OAM Wire Bytes, `0x0f90` + `oamd` TLV Compatibility vs `<vendor-oui>` OLT

> **Environment:** API-only LLM worker — NO build server. Do **NOT** clone or compile OpenWrt.
> **Isolation:** Work ONLY inside `~/gr6011-workers/w2-oam-tlv/`. Never touch `~/routerv1`, other worker folders, or live hardware (`upstream-router`, `192.168.3.1`, `<UPSTREAM_ROUTER_IP>`, `/dev/ttyUSB*`, relay).
> **Output:** Write full audit to `~/gr6011-workers/w2-oam-tlv/REPORT.md`. If you find a genuine `oamd` or `rtl9603d_pon` TX-frame/OAM bug (not duplicating `w1-pbo-tx`'s PBO scheduler work), push minimal fix to branch **`fix/v27-oam-tlv`** (branched from `origin/master @ 01bc65e`). Never push to `master`.
> **Chat reply:** MAX 3 lines (`STATUS`, `BRANCH`, `REPORT` path).

## Exact Live `v26` Wire Capture (BSNL Realtek `<vendor-oui>` OLT, `LLID <ASSIGNED_LLID>`)
```text
RX #15 @90408ms len=60 sid=16 rsn=229 flags=0x0008 code=0x00 sa=<OLT_MAC>
  loc(v=1 rev=0 st=0x00 cfg=0x0f pdu=1518 oui=<vendor-oui> vnd=00000000)
  00: 01 80 c2 00 00 02 <olt-mac-bytes> 88 09 03 00 08 00 01 10 01 00 00 00 0f 05 ee <vendor-oui-bytes> 00 00
  32: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00

TX #19 @92161ms len=60 sid=8 tag2=0x0f90 flags=0x0030 code=0x00 sa=<CLONED_EPON_MAC>
  loc(v=1 rev=0 st=0x00 cfg=0x14 pdu=1518 oui=<vendor-oui> vnd=<mac-tail-4b>)
  rem(v=1 rev=0 st=0x00 cfg=0x0f pdu=1518 oui=<vendor-oui> vnd=00000000)
  00: 01 80 c2 00 00 02 <cloned-epon-mac-bytes> 88 09 03 00 30 00 01 10 01 00 00 00 14 05 ee <vendor-oui-bytes> <tail-hi>
  32: <tail-lo> 02 10 01 00 00 00 0f 05 ee <vendor-oui-bytes> 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
```
- **Switch/CPU/EPON state:**
  - `oam_mib_p4=w0:20,w1:16` (switch port 4 sent 20 TX frames into PBO/EPON and received 16 RX!)
  - `ctag_ins=0x00000001 ctag_aware=0x00000001`
  - `pbo: us_ctl=0x00000007 ds_ctl=0x0000008d sidvalid0=0x000001ff sch_ctl=0x00026000 tcont_en=0x00000000`
  - `cnt_032ea8: reg_ack=1 rpt0=10637 gate0=21271 reg_req=1`
  - Note **`TX #19` `vnd=<mac-tail-4b>`**, `cfg=0x14`, `flags=0x0030`, `rev=0` — AND `RX #15` `sid=16`, `rsn=229` (`0xe5`).
  - Also notice **`TX #19` `len=60`** (padded with zeros, matching `RX #15`).

## Your Tasks (Do NOT duplicate `w1-pbo-tx`'s `PBO_US` scheduler patch!)
1. **Byte-by-byte IEEE 802.3ah / CTC OAM check of `TX #19` vs `RX #15`:**
   - Verify EVERY byte of `TX #19` (`DA`, `SA`, `0x8809`, `0x03`, `flags=0x0030` **endianness!!** — wait: `0x30 0x00` on wire = `0x3000` BE or `0x0030`?! Check IEEE 802.3 Clause 57.4.2 **bit ordering** vs `RX #15` `0x00 0x08`!).
   - Compare `TX #19` byte-for-byte against `research2/odi-epon-pr578/` (`oamd` test fixtures / logs from real BSNL/Realtek OLTs!).
   - Check `local.cfg=0x14` (`0x14` = passive? unidirectional? loopback? link events? var retrieval?) vs `RX #15` `cfg=0x0f` (`0x0f` = active, unidirectional, loopback, link events, var retrieval — **is `0x14` (`max_pdu` / `mode`) valid for `<vendor-oui>`?**).
   - Check `local.oui=<vendor-oui>`, `local.vnd=<mac-tail-4b>` (why `<mac-tail-4b>`? Last 4 bytes of MAC — fine or should it be `0` / stock DIGISOL OUI?), `rem` TLV copy (byte 34..49: exact match to `RX #15` bytes 18..33?), `flags=0x0030` (`LOCAL_STABLE` bit 4 vs bit 5? — verify `oam.h` `OAM_F_*` vs `RX #15` `0x00 0x08` = `0x0008` = bit 3!).
2. **Check `EPON_LLID_TBL` / `EPON_TX_CTL` / `PON_MODE` / `swcore` port 4 `epon` egress path:**
   - Check what `ctag_ins=0x1`, `ctag_aware=0x1`, and `rsn=229` mean on `RTL9603CVD` (from `research/realtek-registers` or stock kernel `epon_drv.ko` / `oamd`).
   - Check whether **ANY** `EPON` MAC register (`0x032xxx`, `0x036xxx`) gates software-injected OAM TX (separate from MPCP `reg_req`/`rpt0`, which ARE reaching the OLT!).
   - Check **how `w2`'s `RX #15` `sid=16` happened** (`sid=16` is `0x10` — is `RX` `sid` from `tag16[2]` shifted in `tag_rtl8_4ap.c`? **WAIT: `tag16[2]` bitfield check!** `0x0010` vs `LLID0`!).
3. **Output:** Clear verdict (`PASS` or exact bug + minimal patch on `fix/v27-oam-tlv`). Do NOT modify `PBO_US` scheduler regs (`w1-pbo-tx` owns those) and do NOT touch `master`.
