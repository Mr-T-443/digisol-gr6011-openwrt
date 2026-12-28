// SPDX-License-Identifier: GPL-2.0-or-later
/* Regression tests for oamd P1-1..P1-6 fixes (after fix/oamd-p1-hardening)
 * plus baseline verification of unchanged CTC discovery and 0xc7/0x0061 behavior.
 * Build command documented in docs/GR6011-VS-ODIOSS-DEEP-DIFF.md.
 */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int reads, writes, controls, discarded, published;
static int write_mode, fail_close;

static int hangup(struct pollfd *p, nfds_t count, int timeout)
{
	assert(count == 1 && timeout == 50);
	p->revents = POLLHUP;
	return 1;
}

static ssize_t inject_write(size_t len)
{
	writes++;
	if (write_mode == 1) {
		write_mode = 2;
		return len > 1 ? (ssize_t)(len - 1) : (ssize_t)len;
	}
	if (write_mode == 2)
		return (ssize_t)len;
	errno = EINTR;
	return -1;
}

static int interrupt_ioctl(void)
{
	controls++;
	errno = EINTR;
	return -1;
}

#define poll hangup
#define read(fd, buf, len) ((void)(fd), (void)(buf), (void)(len), ++reads, 0)
#define write(fd, buf, len) ((void)(fd), (void)(buf), inject_write(len))
#define ioctl(fd, req, arg) ((void)(req), (void)(arg), interrupt_ioctl())
#define open(path, ...) ((void)(path), 42)
static int inject_close(int fd)
{
	(void)fd;
	return fail_close ? -1 : 0;
}
#define close inject_close
#define unlink(path) ((void)++discarded)
#define rename(from, to) (++published, 0)
#define main unused_daemon_main
#include "drv.c"
#include "main.c"
#undef main
#undef rename
#undef unlink
#undef close
#undef open
#undef ioctl
#undef write
#undef read
#undef poll

static void transport(void)
{
	unsigned idx, event;
	uint32_t len;

	drv_fd = 42;
	/* P1-1 fixed: POLLHUP without POLLIN returns -EIO without calling read(). */
	reads = 0;
	assert(drv_recv(&idx, &event, g_rx_buf, sizeof g_rx_buf, &len) == -EIO);
	assert(reads == 0);

	/* P1-5 fixed: drv_send_oam retries bounded EINTR (8 tries) and rejects short
	 * writes with -EIO instead of resending a truncated tail as a new frame. */
	writes = 0;
	write_mode = 0;
	assert(drv_send_oam(0, g_rx_buf, 60) == -EINTR);
	assert(writes == DRV_IO_MAX_RETRIES);
	writes = 0;
	write_mode = 1;
	assert(drv_send_oam(0, g_rx_buf, 60) == -EIO);
	assert(writes == 1);
}

static void publication(void)
{
	/* P1-4 fixed: partial write completes across loop; bounded EINTR discards;
	 * failed close() discards instead of publishing. */
	g_active = 0;
	discarded = 0;
	published = 0;
	fail_close = 0;
	write_mode = 1;
	status_write();
	assert(published == 1 && discarded == 0);

	write_mode = 0;
	status_write();
	assert(published == 1 && discarded == 1);

	fail_close = 1;
	write_mode = 2;
	status_write();
	assert(published == 1 && discarded == 2);
	fail_close = 0;
}

static unsigned attempts, drops;
static int fail_tx(void *ctx, unsigned idx, const uint8_t *frame, uint32_t len)
{
	(void)ctx;
	assert(!idx && frame && len >= OAM_HDR_LEN);
	attempts++;
	return -EIO;
}

static int drop(void *ctx, unsigned idx)
{
	(void)ctx;
	assert(!idx);
	drops++;
	return 0;
}

static void session(void)
{
	static const struct oam_hw hw = { .send = fail_tx, .reg_drop = drop };
	const struct oam_info info = { .pdu_size = OAM_MAX_PDU_SIZE };

	g_active = 1;
	g_status_fail = 0;
	oam_link_init(&g_link, 0, g_cfg.mac, &info, &hw);
	oam_link_los(&g_link, 0, 0);
	oam_disc_rx(&g_link.disc, OAM_F_LOCAL_STABLE, &info, 1, 0);
	assert(oam_disc_done(&g_link.disc));
	ctc_init(&g_ctc, 0, g_cfg.mac, &g_ctc_cfg, NULL);
	ctc_org(&g_org_ctc, &g_ctc);
	assert(oam_link_org_add(&g_link, &g_org_ctc) == 0);
	g_ctc.auth = CTC_AUTH_OK;
}

static void discovery(void)
{
	const uint8_t list[] = { 17, 17, 17, 1, 0x30, 17, 17, 17, 0x30 };
	const uint8_t get[] = { 17, 17, 17, CTC_OP_GET_REQ, 0xc7, 0, 0x61 };
	uint8_t out[128];

	session();
	for (int i = 0; i < 2; i++) {
		assert(ctc_info(&g_link, &g_ctc, list, sizeof list, out, sizeof out) == 27);
		assert(ctc_info(&g_link, &g_ctc, list, 5, out, sizeof out) == 7);
		assert(g_ctc.version == 0x30);
		assert(ctc_info(&g_link, &g_ctc, list, sizeof list, out, sizeof out) == 0);
		assert(!g_ctc.version && g_ctc.auth == CTC_AUTH_OK);
	}
	assert(g_link.disc.completions == 1);
	assert(ctc_pdu(&g_link, &g_ctc, get, sizeof get, out, sizeof out, 0) == 9);
	assert(g_ctc.cnt.get_unknown == 0 && g_ctc.auth == CTC_AUTH_OK);
}

static void poll_and_dereg(void)
{
	session();
	/* P1-2 and P1-5 fixed: EINTR retries DRV_IO_MAX_RETRIES times, and
	 * 1-2 failed status polls do NOT synthesize LOS while active. */
	controls = 0;
	line_poll();
	assert(controls == DRV_IO_MAX_RETRIES && g_active == 1 && !g_link.los);
	line_poll();
	assert(g_active == 1 && !g_link.los);
	line_poll();
	assert(g_active == 0 && g_link.los);
	assert(g_ctc.auth == CTC_AUTH_WAITING && drops == 0);

	session();
	line_event(0, RTL9603D_EPON_EV_DEREGISTERED);
	assert(g_ctc.auth == CTC_AUTH_WAITING && drops == 0);
}

static void tx_backoff_and_timeout(void)
{
	session();
	/* P1-3 fixed: TX failure engages exponential backoff (200/400/800/1600 ms). */
	attempts = 0;
	for (unsigned t = 50; t <= 1000; t += 50)
		oam_link_tick(&g_link, t);
	assert(attempts == 3 && !g_link.disc.sent_in_period);
	oam_link_tick(&g_link, 4999);
	assert(!drops && g_ctc.auth == CTC_AUTH_OK);
	oam_link_tick(&g_link, 5000);
	assert(drops == 1 && g_ctc.auth == CTC_AUTH_WAITING);
}

int main(void)
{
	transport();
	discovery();
	poll_and_dereg();
	tx_backoff_and_timeout();
	publication();
	/* P1-6 fixed: undersized local pdu_size returns 0 instead of UINT32_MAX. */
	g_link.disc.local.pdu_size = OAM_HDR_LEN + 3;
	assert(oam_link_max_data(&g_link) == 0);
	puts("PASS: test_oamd_p1_fixes (P1-1..P1-6 fixes & CTC baseline verified)");
	return 0;
}
