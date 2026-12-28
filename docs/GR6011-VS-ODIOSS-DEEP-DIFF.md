# GR6011 and odi-oss on the same BSNL EPON drop

## Finding

The first missing fact is **which event happened first on each failing registration**. The GR6011 can explicitly invalidate a working LLID after five seconds of OAM silence. It can also invalidate one on receipt of a REGISTER message without checking its assigned LLID. The two paths produce different evidence. Neither the aggregate counts nor the matched MAC registers establish why the OLT stopped exchanging OAM.

Treat unit 1's service failure separately. The driver can keep the OAM stream open while all eight data streams are closed. Successful authentication alone cannot establish delivery of a single tagged service frame.

This is a source audit at `56d105f` and an analysis of supplied observations from 2026-12-28. The OpenWrt tree differs from `7809812` only by the two anti-flap scripts. Verify the deployed guard revision separately. The older image is unidentified. The stick comparison uses reported measurements, with GR register definitions as a working interpretation across chips. No stick source parity or hardware experiment is assumed.

| Same drop, peer OUI 00:13:25, CTC 0x30 | Control plane | Service and optics |
|---|---|---|
| Unit 2, hl-mc, 7 h 45 min | 115 explicit OLT deregistration logs, 88 OAM losses, 69 repeated agreements. Trips at 14:39, 15:00 and hard latch at 15:19 | Failures even with WAN disabled or 27–85 KB per five minutes. RX −22.2 dBm, TX +2.3 dBm, 10–11 mA, 3.27 V, 38–39.8 °C falling to 31.6 °C parked |
| Unit 1, gui-rb-voip-nofxs, 7 min | 395 RX / 395 TX, auth OK, zero deregistrations or losses | VLAN 202 TX/RX 49/0, no PADO. VLAN 1831 144/1, no lease. RX −23 dBm, TX +2.1 dBm, 12 mA, 30–31.6 °C |
| HSGQ stick, RTL9602C, over 8 min | 491 RX / 492 TX, one completion, auth OK, zero repeats, losses or deregistrations | Voice lease in 0.5 s. IPv4 14.5–16.1 ms and IPv6 36.8–38.5 ms, both under 2 ms jitter |

Zero downstream FEC, CRC8 and LOS counts weaken a sustained downstream impairment explanation. They say little about burst reception at the OLT. Low load weakens a saturation explanation, though ASIC forwarding can bypass CPU accounting. Cooling after park is consistent with a change in power dissipation. The short controls cannot isolate board, temperature, image, forwarding mode or OLT scheduling. Device MAC collision is excluded by the supplied multi-ONU tests.

## Reconstruct the first failure

Source anchors below refer to `drivers/net/pon/rtl9603d_pon.c` under the Realtek 6.18 overlay and `package/oamd/src` under `openwrt-port`.

1. **REGISTER first.** In `epon_rx_cb` (672–734), PON ingress with EtherType 0x8808, opcode 5 and at least nine payload bytes is checked for local or MAC-control group destination. Byte 8 equal to 2 sets pending deregistration, 4 sets refusal. There is no comparison of assigned LLID against current LLID or stream. The worker (1115–1194) consumes coalesced bits, invalidates LLID0, closes data flows and logs the explicit OLT message. A group message needs target validation before attributing intent. Preserve the destination class, flag, stream and LLID match result at receipt, before invalidation. Validate legitimate group semantics before changing acceptance.
2. **MAC clears first.** With lock, a cleared VALID bit and a set flow bitmap bit produce the distinct MAC-clear log. Both paths increment the same driver deregistration counter and deliver the same daemon event. A software drop through `llid_set` clears the bitmap itself. Do not add the three reported totals as independent outages.
3. **OAM silence first.** The trap maps streams outside the LLID range to index zero. RX accounting can advance even if ring insertion fails (580–704). Compare trap, ring drops, daemon reads and accepted PDUs. In `disc.c:114–160`, calls to `oam_disc_rx` refresh the deadline, including non-Info traffic. Outside FAULT and PASSIVE_WAIT, 5000 ms of silence forgets the peer. `link.c:409–440` drops the LLID and resets extensions. This alone cannot synthesize an incoming REGISTER flag.
4. **Retry amplifies disruption.** In passive wait with signal and no silent interval, the daemon tries after 1 s and every 3 s thereafter. REGISTERED only logs in `main.c:400–430`. Even if MPCP succeeded, a late first Info can leave retries armed. The REGISTER ioctl (1653–1685) checks mode and laser, invalidates the target **before** checking for any valid LLID, then drains if none remain. `epon_hw_register` (833–875) selects the index, arms the interrupt and, with no valid entry, clears request, jitters, pulses RX reset, reseeds and toggles debug/backup bits before requesting again. Test delayed first Info with a valid LLID and bound any grace period so a stale entry can recover.

### Driver timing and upstream delivery

- `epon_hw_init` (1306–1360) sequences SerDes init, mode off, common settings, EPON mode and post settings, holds RX across MAC setup, enables priority-7 OAM trapping, parks TX and applies PBO mode. Matching steady registers cannot compare that sequence.
- `epon_poll_intr` (1069–1087) assumes active-low pending status, acknowledges registration, LOS, drift and MPCP timeout, and clears the registration mask on that event. A failed read can leave zero looking like all pending. Check errors before acknowledgement and count raw events before clearing. A timeout interrupt by itself does not generate the explicit deregistration log.
- The worker samples at nominal 1 s with a valid link or 200 ms on LOS/invalid. LOS tests the whole RX nibble against 1. `epon_cdr_tick` uses signal bit 8 and sync bit 4, resetting after at least 2 s of sampled light without sync. Thus nibble 3 reports LOS while bit 4 suppresses CDR recovery. Correlate raw state, reset reason and elapsed time. Manual resets share the counter.
- `epon_tx_oam` (737–810) checks size, protocol, mode and running conduit, pads to 60 bytes, inserts an eight-byte protocol-4 tag for port 4 and defaults to SID 8 for LLID0. It has no laser or VALID gate. Successful queue submission proves local acceptance only. Early validation, allocation and conduit failures bypass the final TX-drop counter. Compare daemon errors, queue occupancy, transmitted frames and OLT reception.
- `pon_led_apply` (948–1040) synchronously cancels blink work on a state change while callers can hold the PON mutex shared with writes. The blink worker uses atomics and trigger events without acquiring that mutex. No direct lock cycle is evident. Measure hold time and tick delays before blaming the LED change. If material, publish desired state to independent LED work and drain safely during teardown.

## What the registers distinguish

All 13 supplied matching EPON words are listed in hex. The two columns are independent address/value pairs.

| Offset | Both | Offset | Both |
|---|---|---|---|
| 036000 | 000c8000 | 036004 | 00040000 |
| 036008 | 00e50004 | 036014 | 0001a000 |
| 036024 | 00200020 | 036028 | 000008a0 |
| 036034 | 00030000 | 036038 | 00000024 |
| 03609c | 00000000 | 0360a4 | 00000001 |
| 036138 | 00000e00 | 036144 | 00000045 |
| 03614c | 00000000 | | |

Using `rtl9603d-pon-regs.h` masks, the other stick readings imply the following. Only DIG_18 has a supplied GR counterpart here.

| Address | Stick | Interpretation and limit |
|---|---|---|
| 036044 | 00058033 | W2 VALID set, LLID 0x33, report timer 5, timeout bit clear. The GR read-modify-write at 541–556 preserves timer bits. Compare timer and timeout history, never transplant the assigned ID. |
| 1b022090 | 00009000 | GR 00009880 differs by 0880. Both set burst OE bit 12 and bit 15. GR also sets TX disable OE bit 11 and force bit 7 with bit 6 clear, exactly as the enable helper specifies. This is a board control difference. Copying the stick word could change pin ownership. |
| 1b0220a4 | 0001c000 | DIG_1D bit 15 set. Init pulses the RX reset field and CDR recovery clears then sets it. A snapshot misses pulses. |
| 1b022800 | 00001403 | REG0 RX reset hold bit 4 clear at sampling. |
| 1b022808 | 000051e0 | REG2 bits 13–12 equal 01, matching GR post-init IPG programming. US FEC transitions write 11 on enable and 00 on disable (886–912). A no-op leaves the field alone. Replay off → on → off and compare against cold off before proposing a mask change. DS FEC transitions also reset RX. |

The hardware REPORT and GATE counters at 032eac and 032ecc are read sequentially (2058–2075), separate from trapped GATEs. Unit 2's quoted ratio is about 0.992, while 1094/1096 gives 0.998. Unit 1 gives 527/1055 or 0.500. Recompute unsigned deltas across identical uninterrupted registration windows, excluding resets, failed reads and partial windows. Compare grant types, report requests, W2 and queue demand. Neither rate establishes required REPORT frequency or successful reception. There is no supplied stick ratio to use as a target.

## CTC and authentication

`cfg.c` defaults to laser off and CTC OUI 11:11:11. `main.c:514–546` copies the selected CTC OUI separately from the Local Info identity. The supported version table in `oui/ctc.c` has fixed OUI/version pairs. Check both extension selection and version support when overriding configuration. The observed peer OUI describes a separate field.

- **Repeated agreements** can occur inside one completed IEEE discovery. In `ctc_info` (275–320), state 1 offers a 27-byte TLV. State 2 accepts a supported extended version, logs agreement and returns seven bytes. In agreed state, ext=1 with at least one complete four-byte list entry clears just version and CTC discovery state, returning no extension. Subsequent offers can repeat the log. Correlate list length, extension flag, version, IEEE completions and reset reason. Deduplicating messages would hide this distinction.
- **Get 0xc7/0x0061** lacks a getter. `get_walk` (1585–1600) increments the aggregate `ctc_get_unknown` and skips the descriptor. Other supported values can still be returned. A lone unknown leaves a four-byte header and the dispatcher suppresses that empty reply (2136). The aggregate cannot identify the leaf. Compare sanitized request batches, response lengths and OLT retry order against the stick before assigning semantics or inventing a value. There is no direct reset here.
- **Waiting** can follow a fresh authentication request or a reset. LOS, deregistration, restart and timeout reach `l_start_over` (link.c:154–216,416–421). The reset hook requests FEC off, restarts CTC discovery and moves every non-NONE auth state to WAITING (ctc.c:187–198,234–241). Only restart and timeout explicitly drop registration here. An explicit result can restore OK or set FAILED. The third qualifying Set infers acceptance only from NONE (1628–1636). A previously inferred OK can therefore remain WAITING after reset on a provisioning-only OLT. Track inferred and explicit acceptance separately and preserve fresh authentication requirements.
- Keep **period_ms + sent_in_period**. Immediate Info replies count toward the fixed one-second window, as do successful sends of other codes. An empty window owes a keepalive. Preserve the existing 1:1 and wraparound regressions in `tools/test_oamd_keepalive.c`. Never pace from the time of the last Info transmission.

### Recheck of the six [stability findings](OAMD-STABILITY-AUDIT.md)

| ID and source | Baseline reproduction | Recommended change |
|---|---|---|
| P1-1 drv.c:56–62, main.c:598–615 | HUP proceeds to read, EOF yields EIO. The loop ignores negative results. Persistent immediate errors can spin. | Inspect error, hangup and invalid descriptor flags, handle readable data and bound retries with backoff. |
| P1-2 main.c:382–392 | Interrupted status ioctl fabricates inactivity and LOS, resetting auth without a hardware drop. The first good poll can then restart the registration timer. | Preserve state on transient errors, expose stale status and handle persistent unavailability separately. |
| P1-3 link.c:89–98,414–415 | A pending Info with failed sends produces 20 attempts in 20 ticks. Successful-send count stays zero. | Bound failed retry frequency separately from normal pacing. |
| P1-4 main.c:350–360 | Short or interrupted status writes discard the update. Failed close after full write still permits rename. | Complete regular file writes with progress checks, handle interruption and require successful close before rename. |
| P1-5 drv.c:89–102 | Interrupted frame and ioctl each get one attempt. A short frame write returns EIO. | Retry safe interrupted operations with a bound. Preserve message boundaries. The driver write at 1518–1545 returns full count or error. Never write a suffix as a new frame. |
| P1-6 link.c:66–79 | Local size 21 wraps the payload budget to UINT32_MAX. Production initializes 1518. | Reject undersized local PDUs before subtracting header and FCS, and cap buffers independently. |

## Why service can fail with OAM up

`pbo_mode_apply` and scheduler setup (462–536,1281–1304) require PBO readiness. They keep SID 8 open, mapping OAM and MPCP SIDs 8/9 to strict queue 7 shared with data SID 7. Data SIDs 0–7 map to queues 0–7. The registration path drains those queues and also passes OAM **flow** 8 to a **queue** drain helper. Verify the queue namespace before changing it. Queue 7 is already in the data drain.

Check effective `data_hold` first. It defaults off. When configured, startup requests HOLD and wires the traffic callback to TK (main.c:514,550). CTC auth OK alone does not issue OPEN. HOLD can clear the driver's flow bitmap while VALID remains set (1765–1770). The worker can then record another registration and set that bit while leaving data disabled. OPEN before polling can also mask a registration edge. Separate observed VALID from flow enablement and verify actual SID validity, queue map and T-CONT enablement.

For unit 1, follow each PADI and DHCP Discover from VLAN child through CPU tag, port 4 and upstream queue. If the OLT saw the request, locate the first missing return between OLT service mapping, PON ingress, VLAN membership, CPU port 5 and child demultiplexing. Verify VID, tagging, isolation and response type. One RX packet need not be an Offer. The [earlier hl-mc audit](MEDIA-CONVERTER-L2-BYPASS.md) documents port 3 ↔ 4 offload using SID 0 with the CPU excluded from service VLANs. That topology explains why CPU counters alone are insufficient and would be inappropriate for locally terminated services. Unit 2's 78 length errors account for all 78 RX errors. Its 7856–8725 drops need interval deltas and attribution to the originating netdev counters before linking them to OAM ring loss.

## Parking defects confirmed in source

1. `gr6011-antiflap:253–274` judges parking by the laser write, also writes numeric 1 to `tx_dis`, then stops the daemon. `rtl9603d_txdis_write` (2438–2472) accepts only `force0`, `force0_inv`, `force1` and `auto`. Numeric input yields EINVAL in either order. Remove the redundant write. Substituting force1 would re-enable the output driver that park deliberately clears.
2. Debugfs and ioctl administrative off (2359–2370,1810–1816) cancel delayed re-enable, clear authorization and held state, assert hard disable, clear both output enables, force disable and park burst enable (192–249). Neither clears `oam_up`. Daemon exit drops the LLID without issuing OAM_DOWN (main.c:632–638), bypassing the worker's bitmap-based clear. A late OAM_UP checks mode only. Clear the latch and update LEDs on administrative park, reject stale UP and distinguish temporary OLT power holds. Report authorization, emission command, LLID validity and session freshness separately.
3. `gn25l95.c:278–351,918–946` exposes optical diagnostics and a separate optional hard-disable GPIO. It avoids EEPROM-backed software disable. A2h byte 0x6e reading 0x02 has bit 6 clear and does not establish actual burst emission. Keep the hard latch intact. Require independent TX power and bias evidence for optical shutdown.

## Verification and priorities

First correct the parking contract and stale status. Then instrument one monotonic timeline per registration with pre-clear interrupt status, REGISTER classification, VALID edges, retry and drop reasons, last accepted RX age, queue errors, CTC transitions and auth provenance. Keep payloads and identifiers out of traces. If matched deregistration leads, seek OLT reason and upstream reception evidence. If trap delivery continues through daemon silence, prioritize ring and process errors. If delayed discovery precedes local re-registration, test retry gating first. Compare equal-duration, same-profile board observations before attributing a temperature or build effect.

The host test below characterizes current behavior. A pass reproduces defects. Change the affected assertions when fixes land. It includes the real driver adapter and main-loop helpers with synthetic system calls, bypasses daemon startup and calls CTC handlers directly. It checks one HUP iteration and size arithmetic without inducing a spin or an oversized copy. It cannot validate kernel scheduling, optical behavior or the initiating field event.

```bash
set -eu
src=openwrt-port/package/oamd/src
bin=$(mktemp)
trap 'unlink "$bin"' EXIT
for cc in gcc clang; do
  "$cc" -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -D_POSIX_C_SOURCE=200809L -I"$src" tools/test_oamd_p1_fixes.c \
    "$src"/{disc,pdu,link,status,cfg}.c "$src"/oui/*.c -o "$bin"
  UBSAN_OPTIONS=halt_on_error=1 "$bin"
done
lizard -C 10 -w tools/test_oamd_p1_fixes.c
```
