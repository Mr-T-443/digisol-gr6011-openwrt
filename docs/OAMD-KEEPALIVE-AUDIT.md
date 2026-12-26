# GR6011 OAM keepalive timing audit

**GR6011 shares the bug.** At GR6011 revision `36e4643`, the Git blobs for
`disc.c` (`0873705`) and `disc.h` (`d1f17f4`) match the parent versions
in the hg323dac-openwrt fix `109d883`. This is a source review only.
All line numbers below refer to GR6011 under `openwrt-port/package/oamd/src/`.

Suppose the link comes up at 0 ms and an Information reply succeeds at
10 ms. Without another request, the tick at 1000 ms sees a nonzero send
count and resets it. At 1010 ms the reply is a second old, but the timer
waits until 2000 ms. That leaves a 1990 ms gap even with punctual ticks.
Other PDU types also increment the count and can keep deferring Information
indefinitely while the peer continues to supply traffic.

## Proposed port

| Location | Change |
| --- | --- |
| `disc.h:54–55` | Replace both period fields with `uint32_t last_info_tx_ms;`. |
| `disc.c:106–107` | Initialize `d->last_info_tx_ms = now_ms;` on link change. |
| `disc.c:152–159` | Replace the period rollover and final condition with `if (!d->info_due && now_ms - d->last_info_tx_ms < OAM_PDU_PERIOD_MS)`. Keep the following return and send permission check. |
| `disc.c:175–179` | Remove the unused-time cast and counter increment. Inside `if (code == OAM_CODE_INFO)`, set `d->last_info_tx_ms = now_ms;` and clear `d->info_due`. |
| `main.c:5` | Remove “untouched” from the provenance comment. This is the only main.c change in the reference commit. |

Keep the GR6011 event loop and board-specific driver handling. The reference
tree also contains unrelated logging and BOSA checks. GR6011 already calls
`oam_link_tick` at a nominal 50 ms cadence (`main.c:616–620`).
`link.c:409–415` checks discovery and loss of signal, and `link.c:92–98`
calls `oam_disc_sent` only after a successful driver send.

The change limits silence to one period plus scheduling and transmission
delay when sending is permitted and succeeds. This reduces exposure to peer
timeouts. Expect extra Information traffic on links carrying other PDUs and
retries on each eligible tick during sustained TX failures. Keep unsigned
elapsed-time arithmetic for wraparound, preserve immediate replies and
leave the independent five-second RX timeout intact. Rebuild all users of
the changed structure together.

## Host regression plan

GR6011 lacks `tools/test_oamd_fuzz.c`. In a follow-up, port the reference
`run_keepalive_check` into a small C assertion harness linked with `disc.c`
and `pdu.c`. Build with warnings, ASan and UBSan. Run the same cases before
and after the port with bases 0 and `UINT32_MAX - 500u`, using unsigned offsets.

1. Initialize passive discovery with version 1, raise link at base and check
   silence. Receive stable Local Information at base + 10 ms (time T).
   Require an immediate reply and record successful Information TX.
2. Check silence at base + 1000 and require TX at T + 1000. The original
   code should fail the second assertion. Simulate failure by withholding
   the sent callback. Require another attempt at T + 1050 and record success.
3. Record an organization-specific send at T + 1900. Check silence at
   T + 2049 and Information due at T + 2050. Record success.
4. At T + 5000 require passive wait, no TX and one lost link. Repeat with
   a link flap and check that the next session waits for peer Information.
