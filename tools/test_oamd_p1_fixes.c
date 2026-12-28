// SPDX-License-Identifier: GPL-2.0-or-later
/* Characterize the audit baseline. A fix should change the affected assertion.
 * Build as documented in docs/GR6011-VS-ODIOSS-DEEP-DIFF.md.
 * Include the two adapters to exercise static helpers with synthetic I/O.
 * The daemon entry point is never called.
 */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int reads, writes, controls, discarded, published;
static int short_write, fail_close;

static int hangup(struct pollfd *p, nfds_t count, int timeout)
{
	assert(count == 1 && timeout == 50);
	p->revents = POLLHUP;
	return 1;
}

static ssize_t inject_write(size_t len)
{
	writes++;
	if (fail_close)
		return (ssize_t)len;
	if (short_write)
		return (ssize_t)len - 1;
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
#define read(fd, buf, len) ((void)(fd), (void)(buf), ++reads, 0)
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
	/* P1-1. HUP still reaches read and EOF becomes a hard error. */
	assert(drv_recv(&idx, &event, g_rx_buf, sizeof g_rx_buf, &len) == -EIO);
	assert(reads == 1);

	/* P1-5. Never send the tail of a short message as another frame. */
	assert(drv_send_oam(0, g_rx_buf, 60) == -EINTR);
	assert(writes == 1);
	short_write = 1;
	assert(drv_send_oam(0, g_rx_buf, 60) == -EIO);
	assert(writes == 2);
}

static void publication(void)
{
	/* P1-4. Short file write and interruption discard the snapshot.
	 * Even a failed close permits publication after a full write. */
	g_active = 0;
	status_write();
	assert(discarded == 1 && published == 0);
	short_write = 0;
	status_write();
	assert(discarded == 2 && published == 0);
	fail_close = 1;
	status_write();
	assert(published == 1);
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
	assert(ctc_pdu(&g_link, &g_ctc, get, sizeof get, out, sizeof out, 0) == 0);
	assert(g_ctc.cnt.get_unknown == 1 && g_ctc.auth == CTC_AUTH_OK);
}

static void resets(void)
{
	session();
	/* P1-2 and P1-5. One interrupted status call synthesizes LOS. */
	controls = 0;
	line_poll();
	assert(controls == 1 && g_active == 0 && g_link.los);
	assert(g_ctc.auth == CTC_AUTH_WAITING && drops == 0);

	session();
	line_event(0, RTL9603D_EPON_EV_DEREGISTERED);
	assert(g_ctc.auth == CTC_AUTH_WAITING && drops == 0);

	session();
	/* P1-3. Failure leaves Information due on each timer tick. */
	attempts = 0;
	for (unsigned t = 50; t <= 1000; t += 50)
		oam_link_tick(&g_link, t);
	assert(attempts == 20 && !g_link.disc.sent_in_period);
	oam_link_tick(&g_link, 4999);
	assert(!drops && g_ctc.auth == CTC_AUTH_OK);
	oam_link_tick(&g_link, 5000);
	assert(drops == 1 && g_ctc.auth == CTC_AUTH_WAITING);
}

int main(void)
{
	transport();
	discovery();
	resets();
	publication();
	/* P1-6. Probe the size calculation only. */
	g_link.disc.local.pdu_size = OAM_HDR_LEN + 3;
	assert(oam_link_max_data(&g_link) == UINT32_MAX);
	puts("P1-1 through P1-6 and CTC baseline reproduced");
	return 0;
}
