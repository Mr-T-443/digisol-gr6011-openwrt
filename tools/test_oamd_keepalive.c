// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host regression & fuzz harness for oamd discovery keepalive pacing (disc.c)
 * and wire-format PDU/TLV parsing (pdu.c).
 *
 * Hard invariant (6a08e5a): disc.c MUST retain fixed-period period_ms +
 * sent_in_period pacing so 1000 ms OLT polling produces exact 1:1 Information
 * replies with zero unsolicited extra Info TX. Do NOT reintroduce
 * last_info_tx_ms (caused 2.13x OAM TX and 7-9 s BSNL OLT OAM link down loops).
 */
#include "disc.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FUZZ_ITERS 100000u

static const uint8_t k_oam_da[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x02 };
static const uint8_t k_test_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };

static void fail_at(const char *expr, int line)
{
	fprintf(stderr, "FAIL line %d: %s\n", line, expr);
	exit(1);
}

#define CHECK(cond) do { if (!(cond)) fail_at(#cond, __LINE__); } while (0)

static struct oam_info make_local_info(void)
{
	struct oam_info info;

	memset(&info, 0, sizeof(info));
	info.version = 0x01;
	info.pdu_size = OAM_MAX_PDU_SIZE;
	info.config = OAM_CFG_LOOPBACK | OAM_CFG_VARS;
	info.oui[0] = 0x02;
	info.vendor[3] = 0x01;
	return info;
}

static struct oam_info make_peer_info(void)
{
	struct oam_info info;

	memset(&info, 0, sizeof(info));
	info.version = 0x01;
	info.revision = 1;
	info.pdu_size = OAM_MAX_PDU_SIZE;
	info.config = OAM_CFG_ACTIVE | OAM_CFG_LOOPBACK;
	info.oui[0] = 0x02;
	info.vendor[3] = 0x02;
	return info;
}

/* Simulate link.c immediate reply path for an arriving OLT Info OAMPDU. */
static int sim_rx_info(struct oam_disc *d, uint16_t flags,
		       const struct oam_info *peer, uint32_t now_ms)
{
	(void)oam_disc_rx(d, flags, peer, 1, now_ms);
	if (oam_disc_may_send(d, OAM_CODE_INFO)) {
		oam_disc_sent(d, OAM_CODE_INFO, now_ms);
		return 1;
	}
	return 0;
}

static void reach_send_any(struct oam_disc *d, const struct oam_info *peer,
			   uint32_t t)
{
	int sent = sim_rx_info(d, OAM_F_LOCAL_STABLE, peer, t);

	CHECK(sent == 1);
	CHECK(oam_disc_done(d) == 1);
	CHECK(d->state == OAM_DISC_SEND_ANY);
	CHECK(d->local_pdu == OAM_PDU_ANY);
}

/* Verify exact 1:1 reply pacing when OLT polls every 1000 ms for 30 s. */
static void test_reply_pacing_1to1(uint32_t base)
{
	struct oam_info local = make_local_info();
	struct oam_info peer = make_peer_info();
	struct oam_disc d;
	uint32_t rx_cnt = 0, tx_cnt = 0, unsolicited = 0;
	uint32_t elapsed, next_poll = 10u;

	oam_disc_init(&d, &local);
	CHECK(d.state == OAM_DISC_FAULT);
	oam_disc_link(&d, 1, base);
	CHECK(d.state == OAM_DISC_PASSIVE_WAIT);
	CHECK(oam_disc_tick(&d, base) == 0);

	for (elapsed = 0; elapsed <= 30000u; elapsed++) {
		uint32_t now = base + elapsed;

		if (elapsed == next_poll) {
			rx_cnt++;
			tx_cnt += (uint32_t)sim_rx_info(&d, OAM_F_LOCAL_STABLE,
							&peer, now);
			next_poll += OAM_PDU_PERIOD_MS;
		}
		if (elapsed % 50u == 0u && oam_disc_tick(&d, now)) {
			unsolicited++;
			oam_disc_sent(&d, OAM_CODE_INFO, now);
		}
	}

	CHECK(oam_disc_done(&d) == 1);
	CHECK(d.completions == 1u);
	CHECK(rx_cnt == 30u);
	CHECK(tx_cnt == 30u);
	CHECK(unsolicited == 0u);
}

/* Verify non-INFO TX suppresses unsolicited keepalive in same 1000 ms period. */
static void test_org_tx_suppresses_period_keepalive(uint32_t base)
{
	struct oam_info local = make_local_info();
	struct oam_info peer = make_peer_info();
	struct oam_disc d;

	oam_disc_init(&d, &local);
	oam_disc_link(&d, 1, base);
	reach_send_any(&d, &peer, base + 10u);

	/* Period [0, 1000) already sent Info at +10; rollover at +1000 is silent. */
	CHECK(oam_disc_tick(&d, base + 1000u) == 0);
	/* Non-INFO TX at +1500 marks sent_in_period for [1000, 2000). */
	oam_disc_sent(&d, OAM_CODE_ORG, base + 1500u);
	CHECK(oam_disc_tick(&d, base + 2000u) == 0);
	/* Period [2000, 3000) has zero TX; rollover at +3000 owes one Info. */
	CHECK(oam_disc_tick(&d, base + 3000u) == 1);
	/* Withhold oam_disc_sent (simulates TX error): next tick retries. */
	CHECK(oam_disc_tick(&d, base + 3050u) == 1);
	oam_disc_sent(&d, OAM_CODE_INFO, base + 3050u);
	CHECK(oam_disc_tick(&d, base + 3100u) == 0);
}

/* Verify 5 s RX lost-link timeout resets discovery to PASSIVE_WAIT. */
static void test_lost_link_timeout(uint32_t base)
{
	struct oam_info local = make_local_info();
	struct oam_info peer = make_peer_info();
	struct oam_disc d;
	uint32_t t;

	oam_disc_init(&d, &local);
	oam_disc_link(&d, 1, base);
	reach_send_any(&d, &peer, base + 10u);

	for (t = 50u; t < 5000u; t += 50u)
		(void)oam_disc_tick(&d, base + t);
	(void)oam_disc_tick(&d, base + 5009u);
	CHECK(d.state == OAM_DISC_SEND_ANY);
	CHECK(d.lost_links == 0u);

	CHECK(oam_disc_tick(&d, base + 5010u) == 0);
	CHECK(d.state == OAM_DISC_PASSIVE_WAIT);
	CHECK(d.local_pdu == OAM_PDU_RX_INFO);
	CHECK(d.remote_valid == 0u);
	CHECK(d.lost_links == 1u);
}

/* Verify 5 s timeout also fires from SEND_LOCAL_REMOTE before SEND_ANY. */
static void test_lost_link_mid_discovery(uint32_t base)
{
	struct oam_info local = make_local_info();
	struct oam_info peer = make_peer_info();
	struct oam_disc d;

	oam_disc_init(&d, &local);
	oam_disc_link(&d, 1, base);
	(void)oam_disc_rx(&d, OAM_F_LOCAL_EVAL, &peer, 0, base + 20u);
	CHECK(d.state == OAM_DISC_SEND_LOCAL_REMOTE);
	oam_disc_sent(&d, OAM_CODE_INFO, base + 20u);

	CHECK(oam_disc_tick(&d, base + 5019u) == 0);
	CHECK(d.lost_links == 0u);
	CHECK(oam_disc_tick(&d, base + 5020u) == 0);
	CHECK(d.state == OAM_DISC_PASSIVE_WAIT);
	CHECK(d.lost_links == 1u);
}

/* Verify link down/up flap clears peer state and restarts passive discovery. */
static void test_link_flap_reset(uint32_t base)
{
	struct oam_info local = make_local_info();
	struct oam_info peer = make_peer_info();
	struct oam_disc d;

	oam_disc_init(&d, &local);
	oam_disc_link(&d, 1, base);
	reach_send_any(&d, &peer, base + 10u);
	CHECK(d.completions == 1u);

	oam_disc_link(&d, 0, base + 500u);
	CHECK(d.state == OAM_DISC_FAULT);
	CHECK(d.local_pdu == OAM_PDU_LF_INFO);
	CHECK(d.remote_valid == 0u);
	CHECK((oam_disc_flags(&d) & OAM_F_LINK_FAULT) != 0u);
	/* RX while link_ok == 0 is ignored. */
	CHECK(oam_disc_rx(&d, OAM_F_LOCAL_STABLE, &peer, 1, base + 550u) == 0);
	CHECK(d.state == OAM_DISC_FAULT);
	/* Duplicate link-down is a no-op. */
	oam_disc_link(&d, 0, base + 600u);
	CHECK(d.rx_ms == base + 500u);

	oam_disc_link(&d, 1, base + 1000u);
	CHECK(d.state == OAM_DISC_PASSIVE_WAIT);
	CHECK(d.local_pdu == OAM_PDU_RX_INFO);
	CHECK(oam_disc_tick(&d, base + 1000u) == 0);
	reach_send_any(&d, &peer, base + 1050u);
	CHECK(d.completions == 2u);
}

static void test_local_changed_revision(uint32_t base)
{
	struct oam_info local = make_local_info();
	struct oam_info peer = make_peer_info();
	struct oam_disc d;

	oam_disc_init(&d, &local);
	oam_disc_link(&d, 1, base);
	reach_send_any(&d, &peer, base + 10u);
	CHECK(d.local.revision == 0u);
	oam_disc_local_changed(&d);
	CHECK(d.local.revision == 1u);
	CHECK(oam_disc_tick(&d, base + 20u) == 1);
	oam_disc_sent(&d, OAM_CODE_INFO, base + 20u);
	CHECK(oam_disc_tick(&d, base + 30u) == 0);
}

static void test_pdu_parse_and_roundtrip(void)
{
	uint8_t frame[OAM_MAX_FRAME];
	struct oam_info in = make_local_info(), out;
	struct oam_pdu p;
	uint32_t n;

	CHECK(oam_parse(NULL, 0u, &p) == -1);
	CHECK(oam_parse(frame, OAM_HDR_LEN - 1u, &p) == -1);

	n = oam_put_hdr(frame, k_test_mac, OAM_F_LOCAL_STABLE, OAM_CODE_INFO);
	CHECK(n == OAM_HDR_LEN);
	oam_put_info(frame + n, OAM_TLV_LOCAL, &in);
	n += OAM_INFO_TLV_LEN;
	frame[n++] = OAM_TLV_END;
	n = oam_pad(frame, n, sizeof(frame));
	CHECK(n == OAM_MIN_FRAME);

	CHECK(oam_parse(frame, n, &p) == 0);
	CHECK(p.code == OAM_CODE_INFO);
	CHECK(p.flags == OAM_F_LOCAL_STABLE);
	CHECK(p.len == OAM_MIN_FRAME - OAM_HDR_LEN);
	oam_get_info(p.data, &out);
	CHECK(memcmp(&in, &out, sizeof(in)) == 0);

	/* Corrupt DA, EtherType, and subtype. */
	frame[0] ^= 0x01u;
	CHECK(oam_parse(frame, n, &p) == -1);
	frame[0] ^= 0x01u;
	frame[OAM_OFF_TYPE] = 0x08u;
	CHECK(oam_parse(frame, n, &p) == -1);
	frame[OAM_OFF_TYPE] = 0x88u;
	frame[OAM_OFF_SUBTYPE] = 0x02u;
	CHECK(oam_parse(frame, n, &p) == -1);
}

static void test_tlv_edge_cases_and_ctc_payloads(void)
{
	const uint8_t bad_len0[] = { OAM_TLV_ORG, 0x00u, 0x11u };
	const uint8_t bad_len1[] = { OAM_TLV_ORG, 0x01u, 0x11u };
	const uint8_t bad_over[] = { OAM_TLV_ORG, 0xffu, 0x11u };
	const uint8_t trunc_hdr[] = { OAM_TLV_LOCAL };
	/* Org TLV carrying synthetic CTC 0xc7/0x0021 and 0xc7/0x0081 descriptors. */
	const uint8_t valid_ctc[] = {
		OAM_TLV_ORG, 13u, 0x11u, 0x11u, 0x11u,
		0xc7u, 0x00u, 0x21u, 0x00u,
		0xc7u, 0x00u, 0x81u, 0x02u,
		OAM_TLV_END
	};
	uint32_t off = 0, blen = 0;
	const uint8_t *body = NULL;
	uint8_t type = 0;

	CHECK(oam_tlv_next(valid_ctc, 0u, &off, &type, &body, &blen) == 0);
	CHECK(oam_tlv_next(trunc_hdr, 1u, &off, &type, &body, &blen) == -1);
	off = 0;
	CHECK(oam_tlv_next(bad_len0, sizeof(bad_len0), &off, &type, &body, &blen) == -1);
	off = 0;
	CHECK(oam_tlv_next(bad_len1, sizeof(bad_len1), &off, &type, &body, &blen) == -1);
	off = 0;
	CHECK(oam_tlv_next(bad_over, sizeof(bad_over), &off, &type, &body, &blen) == -1);

	off = 0;
	CHECK(oam_tlv_next(valid_ctc, sizeof(valid_ctc), &off, &type, &body, &blen) == 1);
	CHECK(type == OAM_TLV_ORG && blen == 11u && off == 13u);
	CHECK(oam_tlv_next(valid_ctc, sizeof(valid_ctc), &off, &type, &body, &blen) == 0);
}

static uint64_t xorshift64star(uint64_t *state)
{
	uint64_t x = *state;

	x ^= x >> 12;
	x ^= x << 25;
	x ^= x >> 27;
	*state = x;
	return x * 0x2545f4914f6cdd1dULL;
}

static void fill_fuzz_frame(uint8_t *buf, uint32_t *len, uint64_t *rng)
{
	uint64_t r = xorshift64star(rng);
	uint32_t n = (uint32_t)(r % (OAM_MAX_FRAME + 17u));
	uint32_t i;

	for (i = 0; i < n; i++)
		buf[i] = (uint8_t)(xorshift64star(rng) >> 56);
	/* Half of iterations receive a valid OAMPDU header to reach TLV/FSM code. */
	if ((r & 1u) && n >= OAM_HDR_LEN) {
		memcpy(buf, k_oam_da, 6);
		oam_put16(buf + OAM_OFF_TYPE, OAM_ETHERTYPE);
		buf[OAM_OFF_SUBTYPE] = OAM_SUBTYPE;
	}
	*len = n;
}

static void check_disc_invariants(const struct oam_disc *d)
{
	CHECK(d->state <= OAM_DISC_SEND_ANY);
	CHECK(d->local_pdu <= OAM_PDU_ANY);
	CHECK(d->sent_in_period <= 0xffu);
	CHECK(oam_disc_state_name(d->state)[0] != '?');
}

static void fuzz_step_tlvs(struct oam_disc *d, const struct oam_pdu *p,
			   uint32_t now_ms)
{
	struct oam_info peer;
	uint32_t off = 0, blen = 0;
	const uint8_t *body = NULL;
	uint8_t type = 0;
	int have_info = 0, rc;

	while ((rc = oam_tlv_next(p->data, p->len, &off, &type, &body, &blen)) == 1) {
		CHECK(off <= p->len);
		if (type == OAM_TLV_LOCAL && blen == OAM_INFO_TLV_LEN - 2u) {
			oam_get_info(body - 2, &peer);
			have_info = 1;
		}
	}
	CHECK(rc == 0 || rc == -1);
	(void)oam_disc_rx(d, p->flags, have_info ? &peer : NULL,
			  (p->flags & 1u) == 0u, now_ms);
	if (oam_disc_may_send(d, p->code))
		oam_disc_sent(d, p->code, now_ms);
}

static void test_xorshift64_fuzz(void)
{
	uint64_t rng = 0x9e3779b97f4a7c15ULL;
	uint8_t buf[OAM_MAX_FRAME + 32u];
	struct oam_info local = make_local_info();
	struct oam_disc d;
	uint32_t now = UINT32_MAX - 500u;
	uint32_t i, parsed = 0;

	oam_disc_init(&d, &local);
	oam_disc_link(&d, 1, now);
	for (i = 0; i < FUZZ_ITERS; i++) {
		struct oam_pdu p;
		uint32_t len = 0;
		uint64_t step = xorshift64star(&rng);

		now += (uint32_t)(step % 2500u);
		fill_fuzz_frame(buf, &len, &rng);
		if (oam_parse(buf, len, &p) == 0) {
			parsed++;
			fuzz_step_tlvs(&d, &p, now);
		}
		if ((step & 0xffu) == 0u)
			oam_disc_link(&d, (int)((step >> 8) & 1u), now);
		if ((step & 0x3fu) == 0u)
			oam_disc_local_changed(&d);
		if (oam_disc_tick(&d, now))
			oam_disc_sent(&d, OAM_CODE_INFO, now);
		(void)oam_disc_flags(&d);
		check_disc_invariants(&d);
	}
	CHECK(parsed > 0u);
	printf("fuzz: %u iters (%u parsed OAMPDUs) ok\n", FUZZ_ITERS, parsed);
}

static void run_timer_suite(const char *label, uint32_t base)
{
	test_reply_pacing_1to1(base);
	test_org_tx_suppresses_period_keepalive(base);
	test_lost_link_timeout(base);
	test_lost_link_mid_discovery(base);
	test_link_flap_reset(base);
	test_local_changed_revision(base);
	printf("timer suite (%s, base=0x%08x): ok\n", label, base);
}

int main(void)
{
	run_timer_suite("zero", 0u);
	run_timer_suite("wrap", UINT32_MAX - 500u);
	test_pdu_parse_and_roundtrip();
	test_tlv_edge_cases_and_ctc_payloads();
	printf("pdu/tlv edge cases: ok\n");
	test_xorshift64_fuzz();
	printf("PASS: test_oamd_keepalive\n");
	return 0;
}
