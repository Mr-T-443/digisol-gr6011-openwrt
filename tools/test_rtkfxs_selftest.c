// SPDX-License-Identifier: GPL-2.0-only
/*
 * Host mock-ioctl unit test for tools/rtkfxs_selftest.c.
 * Tests --status, --loopback (PASS/FAIL + cleanup off), --watch (POLLPRI +
 * signal stop), --ring-test (non-IDLE refusal, normal <=3000 ms cap, mid-ring
 * OFF_HOOK stop, mid-ring FAULT stop), and ENOENT/ENODEV/EBUSY/EPERM errors.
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

#define RTKFXS_SELFTEST_UNIT 1
#include "rtkfxs_selftest.c"

struct mock_fxs {
	int open_err;
	int ioctl_err;
	uint32_t now;
	int stop_after_polls;
	int polls;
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

static int m_handle_ring(struct mock_fxs *m, const struct rtkfxs_ring_req *r)
{
	if (r->enable != 0U) {
		assert(r->duration_ms <= 3000U);
		assert(r->freq_hz == RTKFXS_IN_RING_FREQ_HZ);
		assert(r->cadence_on_ms == RTKFXS_IN_RING_ON_MS);
		assert(r->cadence_off_ms == RTKFXS_IN_RING_OFF_MS);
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

	return (m->stop_after_polls > 0 && m->polls >= m->stop_after_polls) ?
	       1 : 0;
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
	struct rtkfxs_io_ops ops;
	struct rtkfxs_ctx c;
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
	struct rtkfxs_io_ops ops;
	struct rtkfxs_ctx c;

	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_IDLE;
	m.st.linefeed = (uint32_t)RTKFXS_LF_STANDBY;
	m.st.prod_id = 0x020cU;
	m.st.fw_ver = 0x02010300U;
	{
		int rc = fxs_open(&c);

		assert(rc == 0);
		rc = fxs_dispatch(&c, CLI_MODE_STATUS);
		assert(rc == 0);

		m.loopback_pm = 999U;
		rc = fxs_dispatch(&c, CLI_MODE_LOOPBACK);
		assert(rc == 0 && m.loopback_off_calls == 1);

		/* cppcheck-suppress redundantAssignment */
		m.loopback_pm = 500U;
		rc = fxs_dispatch(&c, CLI_MODE_LOOPBACK);
		assert(rc == 1);
	}
	assert(m.loopback_off_calls == 2);
	fxs_close(&c);
}

static void test_watch(FILE *sink)
{
	static struct mock_fxs m;
	struct rtkfxs_io_ops ops;
	struct rtkfxs_ctx c;

	init_ctx(&c, &ops, &m, sink, sink);
	m.ev_queue[0].type = (uint32_t)RTKFXS_EV_DTMF;
	m.ev_queue[0].code = (uint8_t)'5';
	m.ev_queue[0].timestamp_ms = 1234U;
	m.ev_queue[0].off_hook = 1U;
	m.ev_head = 1U;
	m.stop_after_polls = 2;

	{
		int rc = fxs_open(&c);

		assert(rc == 0);
		rc = fxs_dispatch(&c, CLI_MODE_WATCH);
		assert(rc == 0);
	}
	assert(m.ev_tail == 1U);
	fxs_close(&c);
}

static void test_ring_safety(FILE *sink)
{
	static struct mock_fxs m;
	struct rtkfxs_io_ops ops;
	struct rtkfxs_ctx c;

	/* Refuse when not IDLE */
	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_OFFHOOK;
	{
		int rc = fxs_open(&c);

		assert(rc == 0);
		rc = fxs_dispatch(&c, CLI_MODE_RING_TEST);
		assert(rc == 1 && m.ring_start_calls == 0);
	}
	fxs_close(&c);

	/* Normal cap at 3000 ms (across uint32_t wraparound) */
	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_IDLE;
	m.now = 0xfffffe00U;
	{
		int rc = fxs_open(&c);

		assert(rc == 0);
		rc = fxs_dispatch(&c, CLI_MODE_RING_TEST);
		assert(rc == 0);
	}
	assert(m.ring_start_calls == 1 && m.ring_stop_calls == 1);
	assert((uint32_t)(m.ring_stop_time - 0xfffffe00U) == 3000U);
	fxs_close(&c);

	/* Instant stop on mid-ring OFF_HOOK */
	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_IDLE;
	m.ev_queue[0].type = (uint32_t)RTKFXS_EV_OFF_HOOK;
	m.ev_queue[0].off_hook = 1U;
	m.ev_head = 1U;
	{
		int rc = fxs_open(&c);

		assert(rc == 0);
		rc = fxs_dispatch(&c, CLI_MODE_RING_TEST);
		assert(rc == 0 && m.ring_start_calls == 1 && m.ring_stop_calls == 1);
	}
	fxs_close(&c);

	/* Immediate abort (rc=1) on mid-ring FAULT */
	init_ctx(&c, &ops, &m, sink, sink);
	m.st.state = (uint32_t)RTKFXS_ST_IDLE;
	m.ev_queue[0].type = (uint32_t)RTKFXS_EV_FAULT;
	m.ev_queue[0].code = (uint8_t)RTKFXS_FLT_DCDC;
	m.ev_head = 1U;
	{
		int rc = fxs_open(&c);

		assert(rc == 0);
		rc = fxs_dispatch(&c, CLI_MODE_RING_TEST);
		assert(rc == 1);
	}
	assert(m.ring_start_calls == 1 && m.ring_stop_calls == 1);
	fxs_close(&c);
}

static void test_cli_parse(void)
{
	char a0[] = "rtkfxs_selftest";
	char a1[] = "-d";
	char a2[] = "/dev/testfxs";
	char a3[] = "--ring-test";
	char a4[] = "--status";
	char a5[] = "--bogus";
	char *ok_argv[] = { a0, a1, a2, a3 };
	char *dup_argv[] = { a0, a3, a4 };
	char *bad_argv[] = { a0, a5 };
	const char *dev = NULL;
	enum rtkfxs_cli_mode mode = CLI_MODE_NONE;
	int rc = fxs_parse_args(4, ok_argv, &dev, &mode);

	assert(rc == 0 && strcmp(dev, "/dev/testfxs") == 0);
	assert(mode == CLI_MODE_RING_TEST);
	rc = fxs_parse_args(3, dup_argv, &dev, &mode);
	assert(rc == -1);
	rc = fxs_parse_args(2, bad_argv, &dev, &mode);
	assert(rc == -1);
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
	(void)fclose(sink);
	printf("PASS: test_rtkfxs_selftest (parse, errors, status, loopback, watch, ring safety)\n");
	return 0;
}
