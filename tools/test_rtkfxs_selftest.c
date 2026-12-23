// SPDX-License-Identifier: GPL-2.0-only
/*
 * Host mock-ioctl/write unit test for tools/rtkfxs_selftest.c.
 * Covers --status, --loopback, --watch, --ring-test (India 400/200 cadence,
 * warning banner, <= 3000 ms cap, OFF_HOOK/FAULT abort), --tone (duration cap,
 * bit-exact parity with fxs_fsm.c Q14 generator, signal stop + trailing zero
 * frame), and ENOENT/ENODEV/EBUSY/EPERM errors.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../openwrt-port/target/linux/realtek/files-6.18/drivers/misc/fxs_fsm.h"

#define RTKFXS_SELFTEST_UNIT 1
#include "rtkfxs_selftest.c"

struct mock_fxs {
	int open_err;
	int ioctl_err;
	uint32_t now;
	int stop_after_polls;
	int stop_after_writes;
	int polls;
	int writes;
	int16_t first_frame[RTKFXS_FRAME_SAMPLES];
	int16_t last_frame[RTKFXS_FRAME_SAMPLES];
	struct rtkfxs_status st;
	struct rtkfxs_event ev_queue[4];
	unsigned int ev_head;
	unsigned int ev_tail;
	uint32_t loopback_pm;
	int loopback_off_calls;
	int ring_start_calls;
	int ring_stop_calls;
	struct rtkfxs_ring_req last_ring_start;
	uint32_t ring_stop_time;
};

static int m_open(void *ctx, const char *path, int flags)
{
	const struct mock_fxs *m = ctx;

	(void)path;
	(void)flags;
	if (m->open_err != 0) {
		errno = m->open_err;
		return -1;
	}
	return 7;
}

static int m_close(void *ctx, int fd)
{
	(void)ctx;
	assert(fd == 7);
	return 0;
}

static ssize_t m_read(void *ctx, int fd, void *buf, size_t len)
{
	int16_t *s = buf;
	size_t i;

	(void)ctx;
	assert(fd == 7 && len == RTKFXS_FRAME_BYTES);
	for (i = 0U; i < RTKFXS_FRAME_SAMPLES; i++)
		s[i] = (i == 0U) ? 255 : 0;
	return (ssize_t)len;
}

static ssize_t m_write(void *ctx, int fd, const void *buf, size_t len)
{
	struct mock_fxs *m = ctx;

	assert(fd == 7 && len == RTKFXS_FRAME_BYTES);
	if (m->writes == 0)
		memcpy(m->first_frame, buf, len);
	memcpy(m->last_frame, buf, len);
	m->writes++;
	return (ssize_t)len;
}

static int m_handle_ring(struct mock_fxs *m, const struct rtkfxs_ring_req *r)
{
	if (r->enable != 0U) {
		assert(r->duration_ms <= 3000U);
		assert(r->freq_hz == RTKFXS_IN_RING_FREQ_HZ);
		assert(r->cadence_on_ms == RTKFXS_RING_IN_ON1_MS);
		assert(r->cadence_off_ms == RTKFXS_RING_IN_OFF1_MS);
		m->ring_start_calls++;
		m->last_ring_start = *r;
		m->st.state = (uint32_t)RTKFXS_ST_RINGING;
	} else {
		m->ring_stop_calls++;
		m->ring_stop_time = m->now;
		m->st.state = (uint32_t)RTKFXS_ST_IDLE;
	}
	return 0;
}

static int m_ioctl(void *ctx, int fd, unsigned long req, void *arg)
{
	struct mock_fxs *m = ctx;

	assert(fd == 7);
	if (m->ioctl_err != 0) {
		errno = m->ioctl_err;
		return -1;
	}
	if (req == (unsigned long)RTKFXS_IOC_GET_STATUS) {
		*(struct rtkfxs_status *)arg = m->st;
		return 0;
	}
	if (req == (unsigned long)RTKFXS_IOC_SELF_TEST) {
		struct rtkfxs_selftest *s = arg;

		if (s->enable_loopback != 0U)
			s->energy_share_pm = m->loopback_pm;
		else
			m->loopback_off_calls++;
		return 0;
	}
	if (req == (unsigned long)RTKFXS_IOC_GET_EVENT) {
		assert(m->ev_head != m->ev_tail);
		*(struct rtkfxs_event *)arg = m->ev_queue[m->ev_tail++];
		return 0;
	}
	if (req == (unsigned long)RTKFXS_IOC_SET_RING)
		return m_handle_ring(m, arg);

	errno = ENOTTY;
	return -1;
}

static int m_poll(void *ctx, struct pollfd *pfd, int timeout_ms)
{
	struct mock_fxs *m = ctx;

	m->polls++;
	if (m->ev_head != m->ev_tail) {
		pfd->revents = POLLPRI;
		return 1;
	}
	m->now += (uint32_t)((timeout_ms > 0) ? timeout_ms : 100);
	pfd->revents = 0;
	return 0;
}

static uint32_t m_now_ms(void *ctx)
{
	const struct mock_fxs *m = ctx;

	return m->now;
}

static int m_should_stop(void *ctx)
{
	const struct mock_fxs *m = ctx;

	if (m->stop_after_polls > 0 && m->polls >= m->stop_after_polls)
		return 1;
	if (m->stop_after_writes > 0 && m->writes >= m->stop_after_writes)
		return 1;
	return 0;
}

static void init_ctx(struct rtkfxs_ctx *c, struct rtkfxs_io_ops *ops,
		     struct mock_fxs *m, FILE *outf, FILE *errf)
{
	memset(m, 0, sizeof(*m));
	memset(ops, 0, sizeof(*ops));
	ops->ctx = m;
	ops->open_dev = m_open;
	ops->close_dev = m_close;
	ops->ioctl_dev = m_ioctl;
	ops->read_dev = m_read;
	ops->write_dev = m_write;
	ops->poll_dev = m_poll;
	ops->now_ms = m_now_ms;
	ops->should_stop = m_should_stop;

	memset(c, 0, sizeof(*c));
	c->ops = ops;
	c->dev_path = "/dev/rtkfxs0";
	c->fd = -1;
	c->out = outf;
	c->err = errf;
}

static void test_open_errors(FILE *sink)
{
	static const int errs[4] = { ENOENT, ENODEV, EBUSY, EPERM };
	static struct mock_fxs m;
	static struct rtkfxs_io_ops ops;
	static struct rtkfxs_ctx c;
	size_t i;

	for (i = 0; i < 4U; i++) {
		int rc;

		init_ctx(&c, &ops, &m, sink, sink);
		m.open_err = errs[i];
		rc = fxs_open(&c);
		assert(rc == 1 && c.fd == -1);
	}
}

static void test_status_and_loopback(FILE *sink)
{
	static struct mock_fxs m;
	static struct rtkfxs_io_ops ops;
	static struct rtkfxs_ctx c;
	int rc;

	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_IDLE;
	m.st.linefeed = (uint32_t)RTKFXS_LF_STANDBY;
	m.st.prod_id = 0x020cU;
	m.st.fw_ver = 0x02010300U;
	rc = fxs_open(&c);
	assert(rc == 0);
	rc = fxs_dispatch(&c, CLI_MODE_STATUS);
	assert(rc == 0);

	m.loopback_pm = 999U;
	rc = fxs_dispatch(&c, CLI_MODE_LOOPBACK);
	assert(rc == 0 && m.loopback_off_calls == 1);

	/* cppcheck-suppress redundantAssignment */
	m.loopback_pm = 500U;
	rc = fxs_dispatch(&c, CLI_MODE_LOOPBACK);
	assert(rc == 1 && m.loopback_off_calls == 2);
	fxs_close(&c);
}

static void test_watch(FILE *sink)
{
	static struct mock_fxs m;
	static struct rtkfxs_io_ops ops;
	static struct rtkfxs_ctx c;
	int rc;

	init_ctx(&c, &ops, &m, sink, sink);
	m.ev_queue[0].type = (uint32_t)RTKFXS_EV_DTMF;
	m.ev_queue[0].code = (uint8_t)'5';
	m.ev_queue[0].timestamp_ms = 1234U;
	m.ev_queue[0].off_hook = 1U;
	m.ev_head = 1U;
	m.stop_after_polls = 2;

	rc = fxs_open(&c);
	assert(rc == 0);
	rc = fxs_dispatch(&c, CLI_MODE_WATCH);
	assert(rc == 0 && m.ev_tail == 1U);
	fxs_close(&c);
}

static void test_ring_safety(FILE *sink)
{
	static struct mock_fxs m;
	static struct rtkfxs_io_ops ops;
	static struct rtkfxs_ctx c;
	int rc;

	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_OFFHOOK;
	rc = fxs_open(&c);
	assert(rc == 0);
	rc = fxs_dispatch(&c, CLI_MODE_RING_TEST);
	assert(rc == 1 && m.ring_start_calls == 0);
	fxs_close(&c);

	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_IDLE;
	m.now = 0xfffffe00U;
	rc = fxs_open(&c);
	assert(rc == 0);
	rc = fxs_dispatch(&c, CLI_MODE_RING_TEST);
	assert(rc == 0 && m.ring_start_calls == 1 && m.ring_stop_calls == 1);
	assert((uint32_t)(m.ring_stop_time - 0xfffffe00U) == 3000U);
	fxs_close(&c);

	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_IDLE;
	m.ev_queue[0].type = (uint32_t)RTKFXS_EV_OFF_HOOK;
	m.ev_queue[0].off_hook = 1U;
	m.ev_head = 1U;
	rc = fxs_open(&c);
	assert(rc == 0);
	rc = fxs_dispatch(&c, CLI_MODE_RING_TEST);
	assert(rc == 0 && m.ring_start_calls == 1 && m.ring_stop_calls == 1);
	fxs_close(&c);

	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_IDLE;
	m.ev_queue[0].type = (uint32_t)RTKFXS_EV_FAULT;
	m.ev_queue[0].code = (uint8_t)RTKFXS_FLT_DCDC;
	m.ev_head = 1U;
	rc = fxs_open(&c);
	assert(rc == 0);
	rc = fxs_dispatch(&c, CLI_MODE_RING_TEST);
	assert(rc == 1 && m.ring_start_calls == 1 && m.ring_stop_calls == 1);
	fxs_close(&c);
}

static void test_tone_parity_and_limits(FILE *sink)
{
	static struct mock_fxs m;
	static const int16_t zeros[RTKFXS_FRAME_SAMPLES] = { 0 };
	static int16_t fsm_buf[RTKFXS_FRAME_SAMPLES];
	static int16_t cli_buf[RTKFXS_FRAME_SAMPLES];
	static struct rtkfxs_io_ops ops;
	static struct rtkfxs_ctx c;
	const struct fxs_tone_profile *const fsm_profs[5] = {
		&fxs_tone_india_dial, &fxs_tone_india_busy,
		&fxs_tone_india_ringback, &fxs_tone_india_congestion,
		&fxs_tone_bench_1khz,
	};
	size_t i;
	int rc;

	/* Bit-exact parity between standalone CLI LUT and kernel fxs_fsm.c */
	for (i = 0U; i < 5U; i++) {
		uint32_t pos = 0U;

		for (pos = 0U; pos < 24000U; pos += RTKFXS_FRAME_SAMPLES) {
			fxs_selftest_gen_tone(cli_buf, pos, &g_tone_specs[i]);
			rc = fxs_pcm_gen_tone_s16(fsm_buf, RTKFXS_FRAME_SAMPLES,
						  pos, fsm_profs[i],
						  fsm_profs[i]->default_peak_amp);
			assert(rc == FXS_FSM_OK);
			assert(memcmp(cli_buf, fsm_buf, sizeof(cli_buf)) == 0);
		}
	}

	/* Play 200 ms dial tone -> 20 frames + 1 trailing silence frame */
	init_ctx(&c, &ops, &m, sink, sink);
	c.tone = fxs_find_tone("dial");
	c.tone_ms = 200U;
	rc = fxs_open(&c);
	assert(rc == 0);
	rc = fxs_dispatch(&c, CLI_MODE_TONE);
	assert(rc == 0 && m.writes == 21);
	assert(memcmp(m.last_frame, zeros, sizeof(zeros)) == 0);
	fxs_close(&c);

	/* Signal stop after 3 writes -> stops early + sends silence */
	init_ctx(&c, &ops, &m, sink, sink);
	c.tone = fxs_find_tone("1khz");
	c.tone_ms = 5000U;
	m.stop_after_writes = 3;
	rc = fxs_open(&c);
	assert(rc == 0);
	rc = fxs_dispatch(&c, CLI_MODE_TONE);
	assert(rc == 0 && m.writes == 4);
	assert(memcmp(m.last_frame, zeros, sizeof(zeros)) == 0);
	fxs_close(&c);
}

static void test_cli_parse(void)
{
	static char a0[] = "rtkfxs_selftest";
	static char a1[] = "-d";
	static char a2[] = "/dev/testfxs";
	static char a3[] = "--ring-test";
	static char a4[] = "--tone";
	static char a5[] = "ringback";
	static char a6[] = "--ms";
	static char a7[] = "1500";
	static char a8[] = "99";
	static char a9[] = "5001";
	static char *ok_ring[] = { a0, a1, a2, a3 };
	static char *ok_tone[] = { a0, a4, a5, a6, a7 };
	static char *bad_lo[] = { a0, a4, a5, a6, a8 };
	static char *bad_hi[] = { a0, a4, a5, a6, a9 };
	static char *bad_ms_mode[] = { a0, a3, a6, a7 };
	static struct rtkfxs_cli_opts opts;
	int rc;

	rc = fxs_parse_args(4, ok_ring, &opts);
	assert(rc == 0 && strcmp(opts.dev_path, "/dev/testfxs") == 0);
	assert(opts.mode == CLI_MODE_RING_TEST);
	rc = fxs_parse_args(5, ok_tone, &opts);
	assert(rc == 0 && opts.mode == CLI_MODE_TONE && opts.tone_ms == 1500U);
	assert(strcmp(opts.tone->name, "ringback") == 0);
	rc = fxs_parse_args(5, bad_lo, &opts);
	assert(rc == -1);
	rc = fxs_parse_args(5, bad_hi, &opts);
	assert(rc == -1);
	rc = fxs_parse_args(4, bad_ms_mode, &opts);
	assert(rc == -1);
}

static void test_rx_probe(void)
{
	static struct rtkfxs_io_ops ops;
	static struct mock_fxs m;
	static struct rtkfxs_ctx c;
	static struct rtkfxs_cli_opts opts;
	static char outb[128];
	FILE *outf;

	{
		static char a0[] = "rtkfxs_selftest";
		static char a_rx[] = "--rx-probe";
		static char *argv[] = { a0, a_rx };
		int prc = fxs_parse_args(2, argv, &opts);

		assert(prc == 0);
		assert(opts.mode == CLI_MODE_RX_PROBE);
	}

	memset(&m, 0, sizeof(m));
	memset(outb, 0, sizeof(outb));
	outf = fmemopen(outb, sizeof(outb), "w");
	assert(outf != NULL);
	init_ctx(&c, &ops, &m, outf, stderr);
	c.fd = 7;
	{
		int drc = fxs_dispatch(&c, CLI_MODE_RX_PROBE);

		assert(drc == 0);
	}
	(void)fclose(outf);
	assert(strstr(outb, "rx_frames=8 raw_peak=255 head=00ff,0000") != NULL);
}

int main(void)
{
	FILE *sink = fopen("/dev/null", "w");

	assert(sink != NULL);
	test_cli_parse();
	test_open_errors(sink);
	test_status_and_loopback(sink);
	test_watch(sink);
	test_ring_safety(sink);
	test_tone_parity_and_limits(sink);
	(void)fclose(sink);
	test_rx_probe();
	printf("PASS: test_rtkfxs_selftest (parse, errors, status, loopback, watch, ring, tone parity)\n");
	return 0;
}
