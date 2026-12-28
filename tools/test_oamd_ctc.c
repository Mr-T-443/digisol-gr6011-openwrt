// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host regression & fuzz test for CTC extended OAM (openwrt-port/package/oamd/src/oui/ctc.c):
 *   - version negotiation & re-negotiation
 *   - explicit authentication flow (LOID/passwd, OK, FAILED)
 *   - provisioning-only auth inference & post-ctc_reset() recovery
 *   - strict CTC_AUTH_FAILED and explicit-auth rejection across SETs/resets
 *   - 0xc7/0x0061 (IADInfo) explicit no-resource GET response
 *   - 0xc7/0x0081 (alarm admin) GET/SET regression
 *   - malformed/truncated CTC TLV & PDU fuzzing (65536 iterations)
 */
#include "oui/ctc.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FUZZ_ITERS 65536u

static const uint8_t k_oui[3] = { 0x11, 0x11, 0x11 };
static const uint8_t k_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };

static void fail_at(const char *expr, int line)
{
	fprintf(stderr, "FAIL line %d: %s\n", line, expr);
	exit(1);
}

#define CHECK(cond) do { if (!(cond)) fail_at(#cond, __LINE__); } while (0)

struct test_ctx {
	struct ctc c;
	struct oam_link link;
	struct oam_org org;
	struct ctc_cfg cfg;
	struct ctc_env env;
	unsigned notes;
	unsigned fec_sets;
};

static int stub_fec_set(void *ctx, unsigned idx, int on)
{
	struct test_ctx *t = ctx;

	(void)idx;
	(void)on;
	t->fec_sets++;
	return 0;
}

static void stub_note(void *ctx, const char *what)
{
	struct test_ctx *t = ctx;

	(void)what;
	t->notes++;
}

static void ctx_init(struct test_ctx *t)
{
	memset(t, 0, sizeof(*t));
	memcpy(t->cfg.oui, k_oui, 3);
	memcpy(t->cfg.vendor_id, "TEST", 4);
	memcpy(t->cfg.model, "ONU1", 4);
	memcpy(t->cfg.hw_ver, "HW1.0", 5);
	memcpy(t->cfg.sw_ver, "SW1.0", 5);
	memcpy(t->cfg.ext_model, "EXTONU1", 7);
	memcpy(t->cfg.fw_ver, "FW1.0", 5);
	memcpy(t->cfg.loid, "test-loid", 9);
	memcpy(t->cfg.passwd, "test-pass", 9);
	t->env.ctx = t;
	t->env.fec_set = stub_fec_set;
	t->env.note = stub_note;
	ctc_init(&t->c, 0, k_mac, &t->cfg, &t->env);
	ctc_org(&t->org, &t->c);
}

static uint32_t send_pdu(struct test_ctx *t, const uint8_t *pdu, uint32_t len,
			 uint8_t *out, uint32_t room, uint32_t now_ms)
{
	uint32_t n = ctc_pdu(&t->link, &t->c, pdu, len, out, room, now_ms);

	CHECK(n <= room);
	return n;
}

static uint32_t send_set_pause(struct test_ctx *t, uint8_t val)
{
	uint8_t req[] = {
		0x11, 0x11, 0x11, CTC_OP_SET_REQ,
		CTC_BR_INST_OLD, 0x00, 0x01, 0x01, 0x01,
		0xc7, 0x00, 0x12, 0x01, val
	};
	uint8_t out[64];

	return send_pdu(t, req, (uint32_t)sizeof(req), out, (uint32_t)sizeof(out), 100);
}

static uint32_t send_set_aging(struct test_ctx *t, uint32_t secs)
{
	uint8_t req[12] = { 0x11, 0x11, 0x11, CTC_OP_SET_REQ, 0xc7, 0x00, 0xa4, 0x04 };
	uint8_t out[64];

	oam_put32(req + 8, secs);
	return send_pdu(t, req, (uint32_t)sizeof(req), out, (uint32_t)sizeof(out), 200);
}

static uint32_t send_set_loop(struct test_ctx *t, uint32_t mode)
{
	uint8_t req[12] = { 0x11, 0x11, 0x11, CTC_OP_SET_REQ, 0xc7, 0x00, 0x17, 0x04 };
	uint8_t out[64];

	oam_put32(req + 8, mode);
	return send_pdu(t, req, (uint32_t)sizeof(req), out, (uint32_t)sizeof(out), 300);
}

static void send_n_valid_sets(struct test_ctx *t, unsigned count)
{
	unsigned i;

	for (i = 0; i < count; i++) {
		uint32_t n = (i % 3u == 0u) ? send_set_pause(t, 1) :
			     (i % 3u == 1u) ? send_set_aging(t, 300) :
					      send_set_loop(t, 1);
		CHECK(n == ((i % 3u == 0u) ? 14u : 9u));
	}
}

static uint32_t send_auth(struct test_ctx *t, uint8_t code, const uint8_t *payload,
			  uint32_t plen, uint8_t *out, uint32_t room)
{
	uint8_t req[64];

	CHECK(7u + plen <= sizeof(req));
	memcpy(req, k_oui, 3);
	req[3] = CTC_OP_AUTH;
	req[4] = code;
	oam_put16(req + 5, (uint16_t)plen);
	if (plen)
		memcpy(req + 7, payload, plen);
	return send_pdu(t, req, 7u + plen, out, room, 400);
}

static void check_info_reply(struct test_ctx *t, const uint8_t *in, uint32_t ilen,
			     uint32_t exp_len, uint8_t exp_state, uint8_t exp_ok)
{
	uint8_t out[64];

	CHECK(ctc_info(&t->link, &t->c, in, ilen, out, sizeof(out)) == exp_len);
	CHECK(t->c.disc_state == exp_state);
	if (exp_len >= 6u)
		CHECK(out[5] == exp_ok);
}

static void test_version_negotiation(void)
{
	static const uint8_t list[] = { 0x11, 0x11, 0x11, 1, 0x30, 0x11, 0x11, 0x11, 0x30 };
	static const uint8_t bad_ver[] = { 0x11, 0x11, 0x11, 1, 0x99 };
	struct test_ctx t;

	ctx_init(&t);
	CHECK(t.c.disc_state == 1 && t.c.version == 0);
	check_info_reply(&t, list, sizeof(list), 27u, 2, 1);

	/* Unsupported offer drops back to state 1. */
	check_info_reply(&t, bad_ver, sizeof(bad_ver), 7u, 1, 0);
	CHECK(t.c.version == 0);

	/* Agree on 0x30, then re-offer list resets CTC discovery state only. */
	check_info_reply(&t, list, sizeof(list), 27u, 2, 1);
	check_info_reply(&t, list, 5u, 7u, 3, 1);
	CHECK(t.c.version == 0x30);
	check_info_reply(&t, list, sizeof(list), 0u, 1, 0);
	CHECK(t.c.version == 0);
}

static void test_initial_auth_flow(void)
{
	const uint8_t type_loid = 0x01;
	const uint8_t type_other = 0x02;
	const uint8_t fail_type = 0x02;
	struct test_ctx t;
	uint8_t out[64];
	uint32_t n;

	ctx_init(&t);
	CHECK(t.c.auth == CTC_AUTH_NONE);

	n = send_auth(&t, 0x01, &type_other, 1, out, sizeof(out));
	CHECK(n == 9u && out[4] == 0x02 && out[7] == 0x02 && out[8] == 0x01);
	CHECK(t.c.auth == CTC_AUTH_WAITING);

	n = send_auth(&t, 0x01, &type_loid, 1, out, sizeof(out));
	CHECK(n == 44u && out[4] == 0x02 && out[7] == 0x01);
	CHECK(memcmp(out + 8 + (CTC_LOID_MAX - 9), "test-loid", 9) == 0);
	CHECK(memcmp(out + 8 + CTC_LOID_MAX + (CTC_PASSWD_MAX - 9), "test-pass", 9) == 0);
	CHECK(t.c.auth == CTC_AUTH_WAITING);

	/* Explicit OK. */
	CHECK(send_auth(&t, 0x03, NULL, 0, out, sizeof(out)) == 0u);
	CHECK(t.c.auth == CTC_AUTH_OK);

	/* Explicit FAILED records reason. */
	CHECK(send_auth(&t, 0x04, &fail_type, 1, out, sizeof(out)) == 0u);
	CHECK(t.c.auth == CTC_AUTH_FAILED && t.c.auth_fail_type == fail_type);
}

static void test_invalid_sets_do_not_imply_auth(void)
{
	/* Wrong-length aging (R_NONE), no-resource 0xc7/0x0009, and aborted tx_power. */
	static const uint8_t set_bad_len[] = { 0x11, 0x11, 0x11, CTC_OP_SET_REQ, 0xc7, 0x00, 0xa4, 0x01, 0x01 };
	static const uint8_t set_no_res[] = { 0x11, 0x11, 0x11, CTC_OP_SET_REQ, 0xc7, 0x00, 0x09, 0x01, 0x00 };
	static const uint8_t set_abort[] = {
		0x11, 0x11, 0x11, CTC_OP_SET_REQ, 0xc7, 0x00, 0xa1, 0x0c,
		0x00, 0x00, 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x00, 0x00, 0x00, 0x00
	};
	struct test_ctx t;
	uint8_t out[64];

	ctx_init(&t);
	CHECK(send_pdu(&t, set_bad_len, sizeof(set_bad_len), out, sizeof(out), 10) == 0u);
	CHECK(send_pdu(&t, set_no_res, sizeof(set_no_res), out, sizeof(out), 20) == 9u);
	CHECK(out[7] == CTC_SET_NO_RESOURCE);
	CHECK(send_pdu(&t, set_abort, sizeof(set_abort), out, sizeof(out), 30) == 0u);
	CHECK(t.c.auth == CTC_AUTH_NONE);

	/* Partial count before reset must not leak across ctc_reset(). */
	send_n_valid_sets(&t, 2);
	CHECK(t.c.auth == CTC_AUTH_NONE);
	ctc_reset(&t.link, &t.c);
	send_n_valid_sets(&t, 2);
	CHECK(t.c.auth == CTC_AUTH_NONE);
	send_n_valid_sets(&t, 1);
	CHECK(t.c.auth == CTC_AUTH_OK);
}

static void test_reset_provisioning_only_recovery(void)
{
	struct test_ctx t;
	unsigned cycle;

	ctx_init(&t);
	send_n_valid_sets(&t, 2);
	CHECK(t.c.auth == CTC_AUTH_NONE);
	send_n_valid_sets(&t, 1);
	CHECK(t.c.auth == CTC_AUTH_OK);

	for (cycle = 0; cycle < 2; cycle++) {
		ctc_reset(&t.link, &t.c);
		CHECK(t.c.auth == CTC_AUTH_WAITING);
		CHECK(t.fec_sets == cycle + 1u);
		send_n_valid_sets(&t, 2);
		CHECK(t.c.auth == CTC_AUTH_WAITING);
		send_n_valid_sets(&t, 1);
		CHECK(t.c.auth == CTC_AUTH_OK);
	}
}

static void test_auth_fail_and_explicit_stay_strict(void)
{
	const uint8_t type_loid = 0x01;
	const uint8_t fail_type = 0x01;
	struct test_ctx t;
	uint8_t out[64];

	/* 1. Explicit AUTH_FAILED rejects SETs both before and after ctc_reset(). */
	ctx_init(&t);
	CHECK(send_auth(&t, 0x04, &fail_type, 1, out, sizeof(out)) == 0u);
	CHECK(t.c.auth == CTC_AUTH_FAILED);
	send_n_valid_sets(&t, 5);
	CHECK(t.c.auth == CTC_AUTH_FAILED);
	ctc_reset(&t.link, &t.c);
	CHECK(t.c.auth == CTC_AUTH_WAITING);
	send_n_valid_sets(&t, 5);
	CHECK(t.c.auth == CTC_AUTH_WAITING);

	/* 2. Manual CTC_AUTH_FAILED state also rejects SETs. */
	ctx_init(&t);
	t.c.auth = CTC_AUTH_FAILED;
	send_n_valid_sets(&t, 5);
	CHECK(t.c.auth == CTC_AUTH_FAILED);
	ctc_reset(&t.link, &t.c);
	CHECK(t.c.auth == CTC_AUTH_WAITING);
	send_n_valid_sets(&t, 5);
	CHECK(t.c.auth == CTC_AUTH_WAITING);

	/* 3. Explicit AUTH_OK followed by ctc_reset() requires fresh explicit auth. */
	ctx_init(&t);
	CHECK(send_auth(&t, 0x01, &type_loid, 1, out, sizeof(out)) == 44u);
	send_n_valid_sets(&t, 5);
	CHECK(t.c.auth == CTC_AUTH_WAITING);
	CHECK(send_auth(&t, 0x03, NULL, 0, out, sizeof(out)) == 0u);
	CHECK(t.c.auth == CTC_AUTH_OK);
	ctc_reset(&t.link, &t.c);
	CHECK(t.c.auth == CTC_AUTH_WAITING);
	send_n_valid_sets(&t, 5);
	CHECK(t.c.auth == CTC_AUTH_WAITING);
	CHECK(send_auth(&t, 0x03, NULL, 0, out, sizeof(out)) == 0u);
	CHECK(t.c.auth == CTC_AUTH_OK);

	/* 4. Provisioning-only OLT that switches to explicit AUTH_0x01 cannot be bypassed. */
	ctx_init(&t);
	send_n_valid_sets(&t, 3);
	CHECK(t.c.auth == CTC_AUTH_OK);
	ctc_reset(&t.link, &t.c);
	CHECK(send_auth(&t, 0x01, &type_loid, 1, out, sizeof(out)) == 44u);
	send_n_valid_sets(&t, 5);
	CHECK(t.c.auth == CTC_AUTH_WAITING);
}

static void check_0061_rooms(struct test_ctx *t, const uint8_t *req, uint32_t rlen)
{
	uint8_t out[32];
	uint32_t room;

	for (room = 0; room < 12; room++) {
		uint32_t exp = room < 8u ? 0u : (room == 8u ? 8u : 9u);

		CHECK(send_pdu(t, req, rlen, out, room, 11) == exp);
	}
}

static void test_get_0061(void)
{
	static const uint8_t get_0061[] = { 0x11, 0x11, 0x11, CTC_OP_GET_REQ, 0xc7, 0x00, 0x61 };
	static const uint8_t get_all_0061[] = {
		0x11, 0x11, 0x11, CTC_OP_GET_REQ,
		CTC_BR_INST_NEW, 0x00, 0x01, 0x04, 0x01, 0x00, 0xff, 0xff,
		0xc7, 0x00, 0x61
	};
	static const uint8_t expect_0061[] = {
		0x11, 0x11, 0x11, CTC_OP_GET_RESP, 0xc7, 0x00, 0x61, CTC_SET_NO_RESOURCE,
		OAM_BRANCH_END
	};
	struct test_ctx t;
	uint8_t out[128];
	uint32_t n;

	ctx_init(&t);
	n = send_pdu(&t, get_0061, sizeof(get_0061), out, sizeof(out), 10);
	CHECK(n == sizeof(expect_0061) && memcmp(out, expect_0061, sizeof(expect_0061)) == 0);
	CHECK(t.c.cnt.get_unknown == 0 && t.c.cnt.get_vars == 1);
	check_0061_rooms(&t, get_0061, sizeof(get_0061));
	n = send_pdu(&t, get_all_0061, sizeof(get_all_0061), out, sizeof(out), 12);
	CHECK(n > 9u && out[n - 1] == OAM_BRANCH_END && t.c.cnt.get_unknown == 0);
}

static void test_get_0081_regression(void)
{
	static const uint8_t get_combo[] = {
		0x11, 0x11, 0x11, CTC_OP_GET_REQ,
		0xc7, 0x00, 0x61,
		0xc7, 0x00, 0x81, 0x02, 0x01, 0x01
	};
	static const uint8_t exp_combo[] = {
		0x11, 0x11, 0x11, CTC_OP_GET_RESP,
		0xc7, 0x00, 0x61, CTC_SET_NO_RESOURCE,
		0xc7, 0x00, 0x81, 0x06, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01,
		OAM_BRANCH_END
	};
	static const uint8_t set_on[] = {
		0x11, 0x11, 0x11, CTC_OP_SET_REQ,
		0xc7, 0x00, 0x81, 0x06, 0x01, 0x01, 0x00, 0x00, 0x00, 0x02
	};
	static const uint8_t set_off[] = {
		0x11, 0x11, 0x11, CTC_OP_SET_REQ,
		0xc7, 0x00, 0x81, 0x06, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01
	};
	static const uint8_t get_0081[] = {
		0x11, 0x11, 0x11, CTC_OP_GET_REQ,
		0xc7, 0x00, 0x81, 0x02, 0x01, 0x01
	};
	static const uint8_t get_noparam[] = {
		0x11, 0x11, 0x11, CTC_OP_GET_REQ, 0xc7, 0x00, 0x81
	};
	struct test_ctx t;
	uint8_t out[128];

	ctx_init(&t);
	CHECK(send_pdu(&t, get_combo, sizeof(get_combo), out, sizeof(out), 20) == sizeof(exp_combo));
	CHECK(memcmp(out, exp_combo, sizeof(exp_combo)) == 0 && t.c.cnt.get_unknown == 0);
	CHECK(send_pdu(&t, set_on, sizeof(set_on), out, sizeof(out), 30) == 9u && out[7] == CTC_SET_OK);
	CHECK(send_pdu(&t, get_0081, sizeof(get_0081), out, sizeof(out), 31) == 15u);
	CHECK(oam_get32(out + 10) == 2u);
	CHECK(send_pdu(&t, set_off, sizeof(set_off), out, sizeof(out), 32) == 9u);
	CHECK(send_pdu(&t, get_0081, sizeof(get_0081), out, sizeof(out), 33) == 15u);
	CHECK(oam_get32(out + 10) == 1u);
	CHECK(send_pdu(&t, get_noparam, sizeof(get_noparam), out, sizeof(out), 34) == 0u);
}

static uint64_t xorshift64star(uint64_t *state)
{
	uint64_t x = *state;

	x ^= x >> 12;
	x ^= x << 25;
	x ^= x >> 27;
	*state = x;
	return x * 2685821657736338717ULL;
}

static void shape_fuzz_tlv(uint8_t *buf, uint32_t n, uint64_t s)
{
	static const uint8_t branches[] = {
		CTC_BR_STD_ATTR, CTC_BR_STD_ACT, CTC_BR_EXT_ATTR, CTC_BR_EXT_ACT,
		CTC_BR_INST_OLD, CTC_BR_INST_NEW, OAM_BRANCH_END, 0x42
	};

	if (n < 7 || (s & 7u) != 1u)
		return;
	buf[4] = branches[(s >> 16) % (sizeof(branches) / sizeof(branches[0]))];
	if ((s & 16u) != 0u) {
		buf[4] = CTC_BR_EXT_ATTR;
		buf[5] = 0x00;
		buf[6] = (s & 32u) ? 0x61 : 0x81;
	}
}

static void fill_fuzz_buf(uint8_t *buf, uint32_t *len, uint64_t *rng)
{
	static const uint8_t ops[] = {
		CTC_OP_GET_REQ, CTC_OP_SET_REQ, CTC_OP_AUTH, CTC_OP_SWDL,
		CTC_OP_CHURNING, CTC_OP_DBA, CTC_OP_EVENT, CTC_OP_GET_RESP, 0x7f
	};
	uint64_t s = xorshift64star(rng);
	uint32_t i, n = (uint32_t)(s % 160u);

	for (i = 0; i < n; i++)
		buf[i] = (uint8_t)(xorshift64star(rng) >> 56);
	if (n >= 4 && (s & 3u) != 0u) {
		memcpy(buf, k_oui, 3);
		buf[3] = ops[(s >> 8) % (sizeof(ops) / sizeof(ops[0]))];
	}
	shape_fuzz_tlv(buf, n, s);
	/* Ensure AUTH_0x03 never accidentally flips a locked CTC_AUTH_FAILED test. */
	if (n >= 5 && buf[3] == CTC_OP_AUTH && buf[4] == 0x03)
		buf[4] = 0x04;
	*len = n;
}

static void test_fuzz_ctc_tlvs(void)
{
	uint64_t rng = 0xc0ffee55aa112233ULL;
	struct test_ctx t;
	uint8_t in[160], out[256];
	uint32_t i, now = 0;

	ctx_init(&t);
	/* First validate malformed/truncated fuzzing under strict CTC_AUTH_FAILED. */
	t.c.auth = CTC_AUTH_FAILED;
	for (i = 0; i < FUZZ_ITERS; i++) {
		uint64_t s = xorshift64star(&rng);
		uint32_t len = 0, room = (uint32_t)(s % (sizeof(out) + 1u));

		fill_fuzz_buf(in, &len, &rng);
		if ((s & 0xffu) == 0u)
			(void)ctc_info(&t.link, &t.c, in, len, out, room);
		else
			(void)send_pdu(&t, in, len, out, room, now);
		CHECK(t.c.auth == CTC_AUTH_FAILED);
		CHECK(t.c.disc_state >= 1u && t.c.disc_state <= 3u);
		now += (uint32_t)(s % 500u);
		ctc_tick(&t.link, &t.c, now);
		if ((s & 0xfffu) == 0x555u) {
			ctc_reset(&t.link, &t.c);
			CHECK(t.c.auth == CTC_AUTH_WAITING);
			t.c.auth = CTC_AUTH_FAILED;
		}
	}
	printf("fuzz: %u iters ok\n", FUZZ_ITERS);
}

int main(void)
{
	test_version_negotiation();
	test_initial_auth_flow();
	test_invalid_sets_do_not_imply_auth();
	test_reset_provisioning_only_recovery();
	test_auth_fail_and_explicit_stay_strict();
	test_get_0061();
	test_get_0081_regression();
	test_fuzz_ctc_tlvs();
	puts("PASS: test_oamd_ctc");
	return 0;
}
