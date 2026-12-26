# GR6011 phase 1 datapath audit

Static review of all 68 hunks at `6a08e5a`. P numbers in line references below denote physical lines in [openwrt-port/phase1.patch](../openwrt-port/phase1.patch), including context. Companion driver references are source lines under `openwrt-port/target/linux/realtek/files-6.18/drivers/net/pon/`. The complete upstream GMAC, DSA and tagger sources are absent. No hardware or kernel execution was performed.

## Decisions in priority order

| Priority | Evidence | Impact and smallest corrective action |
|---|---|---|
| P0 conditional release gate | tag_rtl8_4ap.c P905–923, rtl9603d_pon.c 679–687,701–702 | A fragmented skb can have four total bytes but fewer than two linear payload bytes. Pulling the tag guarantees only the tag. Direct subtype/opcode reads can access bytes outside linear data. Use skb_copy_bits for the first two bytes before classification and count failures. Verify whether the conduit can deliver this layout. |
| P1 | rtl960x_gmac.c P755–760,799–810 | A deferred kick can strand accepted descriptors if the final skb fails before the kick. Force a kick on every successful enqueue until error and stop exits flush pending work. |
| P1 | rtl960x_l2.c P551–556, rtl960x_dsa.c P117 | Flush returns success without invalidating learned destinations. Walk and delete dynamic entries by port under table serialization, preserving static entries. Report incomplete flushes. |
| P1 | rtl960x_dsa.c P253–280, rtl960x_vlan.c P684–707 | Global Slow Protocols trap crosses isolation domains. Restrict ingress to PON where supported, police CPU traps and propagate setup errors. Verify service VLAN membership separately. |
| P1 | tag_rtl8_4ap.c P853–867,894–899,920–923, config-6.18 P966–974 | A target-wide build flag applies port 4 behavior to other switches too. Gate PSEL and dispatch on the actual switch and conduit. |
| P1 conditional | rtl960x_gmac.c P755–775,788–796,808–817 | Direct MMIO could swap IRQ or enable bits if regmap uses different byte order. Confirm map formats and use matching accessors throughout, including init and teardown. |
| P2 | 02_network P21–45,47–57 | Predictable mount fallback and loose identity parsing can misconfigure several interfaces. Require a private temporary directory and validated unicast address. |
| P2 | rtl960x_dsa.c P230–245, rtl960x_dsa.h P363–364 | STP writes ignore failures and bridge capacity now follows port count independently of reserved VIDs. Log failed writes and cap bridge count at the reserved pool. |

## GMAC ownership, ordering and frame budget

**P733–750,751–778,779–797,798–820.** RX trigger rises from 4 to 12 packets with the 4 TU timer retained. Measure isolated control-frame latency and sustained burst overruns separately. The private base saved at probe drives 16-bit IMR/ISR and 32-bit IO_CMD. Initialization still clears ISR via regmap. Check native versus little-endian mappings on big-endian MIPS and posted mask write visibility. Cached IO_CMD repeats RX/TX enables with every TX_POLL. Serialize stop/reset against transmit and preserve any configuration changed since initialization.

The ISR filters INTR_NAPI, returns IRQ_NONE on zero, acknowledges only observed bits, masks and schedules NAPI. This relies on write-one-to-clear status and latched events during masking. Check completion only below budget after draining work, no RX or completion on zero budget, unmask only after successful napi_complete_done and recheck pending work if hardware loses edges. Synchronize IRQ and disable NAPI before ring teardown. P779 names poll in the hunk header but shows only the ISR.

The stop and kick predicates both look one slot beyond next modulo TX_RING_SIZE. This preserves a sentinel if next is the producer after enqueue and tail is stable. A concurrent reclaim could change the second test. Capture the stop decision once under the ring lock, pair stop with a space recheck and wake after reclaim. Test wrap at the last descriptor, a final mapping failure after xmit_more and a burst below the completion threshold followed by idle.

No descriptor allocation, DMA mapping, poll body or reclaim loop appears here. The following are acceptance checks for the full driver. The diff alone establishes neither a double free nor safe lifetime.

* RX requires coherent descriptors or explicit descriptor maintenance. After OWN clears, order status reads with dma_rmb, sync streaming mappings for CPU before payload access, check first/last, error flags and reported length against mapped capacity before FCS subtraction or skb_put. On refill failure retain and resync the old buffer or leave the slot CPU-owned. Never rearm a buffer delivered to the stack.
* TX must map the actual linear and fragment lengths or linearize first. Check mapping errors, unwind partial mappings once and return BUSY only with the original skb untouched. Store mapping metadata and skb before dma_wmb and OWN publication. Order the doorbell after publication. On completion unmap each mapping once and free the skb once, including shutdown after DMA quiesces.
* On non-coherent systems isolate cache lines shared with CPU metadata, sync recycled buffers for device before reuse and match direction and length at unmap. MMIO ordering alone cannot clean a dirty data cache. Exercise allocation failures, nonlinear skbs, repeated down/up and DMA API debugging.

**P319–328 and docs/BSNL-EPON-PPPOE.md lines 49–53.** The change selects ACCEPT_MAX_LEN at 0x1100c + 4 × port (LAN 0x11018, PON 0x1101c, CPU 0x11020). Only the field write is visible. For 1500 IP bytes plus 8 PPPoE/PPP bytes the user MTU is 1508. Adding the 8-byte CPU tag gives 1516 conduit MTU. Adding 14 Ethernet and 4 FCS bytes gives 1534. The documented 1580 conduit ceiling yields 1572 user MTU and 1598 frame bytes. Each in-band VLAN adds another 4 if counted, so 1538 and 1602 require explicit allowance or reduced MTU. Check whether VLAN and FCS are stripped before each comparator. Neither rwt nor jumbo programming is shown. Verify watchdog limits, field width, descriptor capacity and headroom at limit ±1 for untagged, VLAN and stacked VLAN in both directions.

## Switch topology and isolation

**rtl960x_dsa.c P66–163,164–229,230–249,281–318,329–357 and rtl960x_dsa.h P362–405.** Match data is mandatory. The old 11-port profile retains CPU 9 and alternative GMACs 10 and 7. The six-port profile selects CPU 5 as GMAC 0, PON 4, force registers 0x1ac and 0x1f0 for CPU, and bit 0 in both tag controls. The internal 1000/full capability override also affects legacy CPU and port 10. Check alternate CPU topologies because MTU lookup uses the default CPU. Confirm PHY wrapper 0xec and MSTI base 0x1713c against the selected compatible.

Packed isolation uses 0x27000, 0x27004 and 0x27008. Even ports occupy bits 0–11 and odd ports 12–23. Replace, add and delete mask before shifting, preserving siblings and the top byte. Check extended destinations in bits 6–11 separately. Test clearing port 4 while port 5 remains enabled. STP still iterates the common MSTI count.

**rtl960x_vlan.c P583–638,639–665,666–701,702–728.** Dynamic field_get/field_prep use the same layout for reads and writes. Member bits 5–0 and untag bits 11–6 are disjoint, followed by FID 13–12, SVLAN check 14, IVL 15 and extension index 20–16. Check reserved upper bits before rebuilding the entire word. Transparent mode and rollback iterate six ports. Sync, standalone, initialization, bridge writes, join snapshots and restoration all pass priv. Restore failure warns and can leave divergent hardware state.

With vlan_filtering=1 and local=0 a tagged service spanning ports 3 and 4 should read member 0x18, untag 0, CPU bit 0x20 clear. A LAN plus CPU management VID should read member 0x28 with PON excluded. Masks encode policy but do not enforce it. Standalone initialization explicitly uses all ports. Verify bridge self membership, PVID, ingress filtering, unknown unicast and flood handling after join, leave and failed rollback. A small eth0 byte ratio alone cannot prove exclusion.

**rtl960x_l2.c P410–435,436–505,506–550,551–578.** Compact SPA occupies 4–2, age 7–5, SA/DA block 8/9, ARP 10, extended SPA 13–11 and valid 14. Encode and decode agree through get-next, add, delete and dump. Reject physical SPA 6/7 unless documented special values. Test moving a learned address between ports, STP fast ageing and VID reuse. With has_l2_flush=false stale delivery or blackholing can persist until relearn or ageing even if software reports an empty FDB.

**rtl960x_dsa.c P125–131,249–280.** RMA_CTRL02 at 0x1c068 receives 0x1f globally. Bits 0–3 permit isolation and VLAN bypass, preserve format and bypass storm discard, with trap action 1 in bits 5–4 (docs/MEDIA-CONVERTER-L2-BYPASS.md lines 132–137). Only enable bit 4, parser bits 9–8 and mux bit 4 are port-specific here. Priority is 7. PAUSE control is untouched. Verify LAN-originated Slow Protocols separately from PON OAM and test partial setup failure since each warning allows later writes.

## CPU tag and receive ownership

**tag_rtl8_4ap.c P825–847,848–869,870–888,889–900,901–928.** The low mask remains separate from the high mask extracted from bits 10–8. Network-order word 2 combines high destination, KEEP, LEARN_DIS and DIRTX with RTL8_4AP_PSEL bit 4 only for exactly BIT(4) in a PON build. Word 3 zeros stream and PPPoE actions. Check multi-destination traffic and nonzero LLIDs before assuming flow 0 works universally.

RX converts word 2 before extracting source bits 3–0 and stream 12–6. Short tags and parse errors return NULL. Verify absent user-port lookup returns an error in omitted context. Flood and LUT with CPU destination invoke dsa_default_offload_fwd_mark. LUT without that bit and unknown traps skip the helper. Check duplicate forwarding on mixed software/hardware bridges. All unknown port 4 warnings are suppressed, so count unexpected reasons separately.

After stripping, rtl960x_pon_rx_dispatch (pon_core.c 90–102) invokes the hook under RCU. No hook or false returns the skb to DSA. True returns NULL to DSA for disposal. The hook must never free or retain the original. rtl9603d_pon.c 573–613,665–715 copies OAM into a bounded queue, drops oversize frames, counts full/copy failures and consumes GATE. REGISTER copy or destination failures also consume. The OAM receive counter increments even if enqueue failed. Track drops separately, validate stream before fallback to index zero and test split payload headers. Registration failure at 2734–2736 only warns.

## Board, image and pin control

**02_network P5–12,13–61.** The board inherits LAN list setup. The config partition mounts JFFS2 read-only. A marker anywhere selects plaintext, otherwise bytewise XOR repeats tecomtec from offset zero. A missing marker, prefixed ciphertext, split attributes, changed whitespace/order, duplicate entries or empty value can defeat selection. The greedy pattern and head select one match without checking uniqueness. Bound file size, reject symlinks, validate the decoded marker and require one exact 12-hex-digit unicast nonzero value before canonicalization. Reject broadcast and multicast. Keep defaults on failure, check mount directory creation, trap cleanup and report failed unmount. Avoid propagating an invalid identity to eth0, label and all LAN ports.

**rtl960x.mk P933–949 and config-6.18 P954–961,962–977.** The 14848 KiB LZMA profile with 4 KiB blocks needs a matching partition boundary and NOR erase capability. Check image growth and preservation of adjacent config data. Sector selection, PON, optics and voice options apply target-wide. Verify dependencies and legacy builds with store, injection and simulation disabled.

**pinctrl-rtl9607c.c P982–1003,1004–1034,1035–1069,1070–1089.** Match data selects GPIO enable base 0x3c with legacy fallback. Getter, setter, mux, request and free consistently use the private base plus four bytes per 32 pins. Dummy pins remain no-ops. Test pins 31/32 and both compatibles. Mux errors can leave earlier pins changed and free ignores write errors. Warn on failed release and restore earlier pins on partial mux failure.
