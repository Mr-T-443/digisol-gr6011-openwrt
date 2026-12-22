// SPDX-License-Identifier: GPL-2.0-only
/*
 * Compile & run (from repo root; links real rtkfxs_core.c + rtl9603d_rtkfxs.c + fxs_fsm.c):
 *   See ~/gr6011-workers/w3-rtkfxs-check/REPORT.md for the exact kshim TU recipe,
 *   because rtl9603d_rtkfxs.c #includes Linux kernel headers (<linux/mutex.h>,
 *   <linux/miscdevice.h>, etc.). Passing -I.../drivers/misc alone now resolves
 *   rtl9603d_rtkfxs.h cleanly on host thanks to its #ifdef __KERNEL__ guard.
 *
 * End-to-end host test linking:
 *   1. Real openwrt-port/package/baresip-mod-rtkfxs/src/rtkfxs_core.c
 *   2. Real openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_rtkfxs.c
 *      (compiled via minimal kshim headers in build invocation)
 *   3. Real openwrt-port/target/linux/realtek/files-6.18/drivers/misc/fxs_fsm.c
 *
 * Verifies:
 *   open() -> get_status() -> set_linefeed(ACTIVE) starts normal DMA
 *   (int_loopback=false) -> 20 ms (160 sample) RX/TX roundtrip bit-exact ->
 *   set_ring(400/200, 3000 ms) -> mid-ring OFF_HOOK trips immediately to
 *   CONNECTED -> DTMF event decoded -> close() stops ring + DMA + LF_DISABLED.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "../openwrt-port/target/linux/realtek/files-6.18/drivers/misc/rtl9603d_rtkfxs.h"

/* Host shim prototypes implemented by kshim build of rtl9603d_rtkfxs.c. */
int kshim_rtkfxs_init(void);
void kshim_rtkfxs_exit(void);
int kshim_rtkfxs_open(unsigned int f_flags);
int kshim_rtkfxs_release(void);
long kshim_rtkfxs_ioctl(unsigned int cmd, unsigned long arg);
ssize_t kshim_rtkfxs_read(char *buf, size_t count, unsigned int f_flags);
ssize_t kshim_rtkfxs_write(const char *buf, size_t count, unsigned int f_flags);
unsigned int kshim_rtkfxs_poll(void);
void kshim_rtkfxs_advance_ms(unsigned int delta_ms);
void kshim_rtkfxs_run_poll_work(void);

/* Redirect rtkfxs_core.c POSIX syscalls directly into the real driver entry points. */
static int e2e_open(const char *path, int flags, ...)
{
	int rc;

	assert(strcmp(path, "/dev/rtkfxs0") == 0);
	rc = kshim_rtkfxs_open((unsigned int)flags);
	if (rc < 0) {
		errno = -rc;
		return -1;
	}
	return 42;
}

static int e2e_close(int fd)
{
	int rc;

	assert(fd == 42);
	rc = kshim_rtkfxs_release();
	if (rc < 0) {
		errno = -rc;
		return -1;
	}
	return 0;
}

static int e2e_ioctl(int fd, unsigned long req, ...)
{
	void *arg;
	long rc;
	__builtin_va_list ap;

	assert(fd == 42);
	__builtin_va_start(ap, req);
	arg = __builtin_va_arg(ap, void *);
	__builtin_va_end(ap);
	rc = kshim_rtkfxs_ioctl((unsigned int)req, (unsigned long)arg);
	if (rc < 0) {
		errno = (int)(-rc);
		return -1;
	}
	return 0;
}

static int e2e_poll(struct pollfd *fds, nfds_t nfds, int timeout)
{
	unsigned int mask;

	(void)timeout;
	assert(nfds == 1U && fds[0].fd == 42);
	mask = kshim_rtkfxs_poll();
	fds[0].revents = (short)(mask & (unsigned int)fds[0].events);
	return (fds[0].revents != 0) ? 1 : 0;
}

static ssize_t e2e_read(int fd, void *buf, size_t len)
{
	ssize_t n;

	assert(fd == 42);
	n = kshim_rtkfxs_read((char *)buf, len, O_NONBLOCK);
	if (n < 0) {
		errno = (int)(-n);
		return -1;
	}
	return n;
}

static ssize_t e2e_write(int fd, const void *buf, size_t len)
{
	ssize_t n;

	assert(fd == 42);
	n = kshim_rtkfxs_write((const char *)buf, len, O_NONBLOCK);
	if (n < 0) {
		errno = (int)(-n);
		return -1;
	}
	return n;
}

#define open  e2e_open
#define close e2e_close
#define ioctl e2e_ioctl
#define poll  e2e_poll
#define read  e2e_read
#define write e2e_write
#include "../openwrt-port/package/baresip-mod-rtkfxs/src/rtkfxs_core.c"
#undef open
#undef close
#undef ioctl
#undef poll
#undef read
#undef write

struct mock_pcm_be {
	bool running;
	bool last_int_lb;
	int start_calls;
	int stop_calls;
	int16_t ring[4][RTKFXS_FRAME_SAMPLES];
	unsigned int head;
	unsigned int tail;
};

struct mock_dxs_be {
	bool cal_done;
	enum rtkfxs_linefeed last_lf;
	bool ring_on;
	struct rtkfxs_ring_req last_ring;
	enum rtkfxs_event_type next_ev;
	uint8_t next_code;
	int lf_disabled_calls;
};

static int mp_start(void *ctx, bool int_loopback)
{
	struct mock_pcm_be *m = ctx;

	m->running = true;
	m->last_int_lb = int_loopback;
	m->start_calls++;
	return 0;
}

static void mp_stop(void *ctx)
{
	struct mock_pcm_be *m = ctx;

	m->running = false;
	m->stop_calls++;
}

static int mp_tx_enq(void *ctx, const int16_t *samples_80)
{
	struct mock_pcm_be *m = ctx;
	unsigned int next = (m->head + 1U) % 4U;

	if (!m->running)
		return -EAGAIN;
	if (next == m->tail)
		return -EAGAIN;
	memcpy(m->ring[m->head], samples_80, RTKFXS_FRAME_BYTES);
	m->head = next;
	return 0;
}

static int mp_rx_deq(void *ctx, int16_t *samples_80)
{
	struct mock_pcm_be *m = ctx;

	if (!m->running || m->head == m->tail)
		return -EAGAIN;
	memcpy(samples_80, m->ring[m->tail], RTKFXS_FRAME_BYTES);
	m->tail = (m->tail + 1U) % 4U;
	return 0;
}

static void mp_cnt(void *ctx, u32 *rx_ovr, u32 *tx_udr, u32 *dma_err)
{
	(void)ctx;
	*rx_ovr = 0U;
	*tx_udr = 0U;
	*dma_err = 0U;
}

static int md_ident(void *ctx, struct dxs_chip_id *out)
{
	(void)ctx;
	out->prod_id = 0x3201U;
	out->hw_rev = 0x000cU;
	out->fw_ver = 0x02010300U;
	return 0;
}

static int md_load(void *ctx, const u8 *fw, size_t fw_len,
		   const u8 *bbd, size_t bbd_len)
{
	(void)ctx;
	(void)fw;
	(void)fw_len;
	(void)bbd;
	(void)bbd_len;
	return 0;
}

static int md_cal_start(void *ctx)
{
	struct mock_dxs_be *d = ctx;

	d->cal_done = true;
	return 0;
}

static int md_cal_poll(void *ctx, bool *done, bool *fault)
{
	const struct mock_dxs_be *d = ctx;

	*done = d->cal_done;
	*fault = false;
	return 0;
}

static int md_set_lf(void *ctx, enum rtkfxs_linefeed lf)
{
	struct mock_dxs_be *d = ctx;

	d->last_lf = lf;
	if (lf == RTKFXS_LF_DISABLED)
		d->lf_disabled_calls++;
	return 0;
}

static int md_set_ring(void *ctx, const struct rtkfxs_ring_req *req)
{
	struct mock_dxs_be *d = ctx;

	d->ring_on = (req->enable != 0U);
	d->last_ring = *req;
	return 0;
}

static int md_poll_ev(void *ctx, enum rtkfxs_event_type *ev, u8 *code)
{
	struct mock_dxs_be *d = ctx;

	*ev = d->next_ev;
	*code = d->next_code;
	d->next_ev = RTKFXS_EV_NONE;
	d->next_code = 0U;
	return 0;
}

static const struct rtl9603d_pcm_ops g_pcm_ops = {
	.start = mp_start,
	.stop = mp_stop,
	.tx_enqueue = mp_tx_enq,
	.rx_dequeue = mp_rx_deq,
	.get_counters = mp_cnt,
};

static const struct rtl9603d_dxs_ops g_dxs_ops = {
	.identify = md_ident,
	.load_fw_and_bbd = md_load,
	.cal_start = md_cal_start,
	.cal_poll = md_cal_poll,
	.set_linefeed = md_set_lf,
	.set_ring = md_set_ring,
	.poll_event = md_poll_ev,
};

static void e2e_audio_roundtrip(int fd)
{
	static struct rtkfxs_packet tx;
	static struct rtkfxs_packet rx;
	unsigned int i;
	int rc;

	memset(&tx, 0, sizeof(tx));
	memset(&rx, 0, sizeof(rx));
	for (i = 0U; i < RTKFXS_PACKET_SAMPLES; i++)
		tx.samples[i] = (int16_t)(1000 + (int)i * 17);
	rc = rtkfxs_tx_step(fd, &tx);
	assert(rc == 0 && tx.offset == RTKFXS_FRAME_SAMPLES);
	rc = rtkfxs_tx_step(fd, &tx);
	assert(rc == 0 && tx.offset == RTKFXS_PACKET_SAMPLES);
	rc = rtkfxs_rx_step(fd, &rx);
	assert(rc == 0 && rx.offset == RTKFXS_FRAME_SAMPLES);
	rc = rtkfxs_rx_step(fd, &rx);
	assert(rc == 0 && rx.offset == RTKFXS_PACKET_SAMPLES);
	assert(memcmp(tx.samples, rx.samples, sizeof(tx.samples)) == 0);
}

static void e2e_verify_ring_and_dtmf(int fd, struct mock_pcm_be *pcm,
				     struct mock_dxs_be *dxs)
{
	struct rtkfxs_event ev;
	int rc;

	rc = rtkfxs_cli_set_ring(fd, true, 3000U);
	assert(rc == 0 && dxs->ring_on);
	dxs->next_ev = RTKFXS_EV_OFF_HOOK;
	kshim_rtkfxs_run_poll_work();
	assert(!dxs->ring_on && dxs->last_lf == RTKFXS_LF_ACTIVE);
	assert(pcm->running && !pcm->last_int_lb);
	rc = rtkfxs_cli_poll_event(fd, &ev);
	assert(rc == 0 && ev.type == (uint32_t)RTKFXS_EV_OFF_HOOK);

	rc = rtkfxs_cli_set_linefeed(fd, RTKFXS_LF_ACTIVE);
	assert(rc == 0 && pcm->running && !pcm->last_int_lb);
	e2e_audio_roundtrip(fd);

	dxs->next_ev = RTKFXS_EV_DTMF;
	dxs->next_code = (uint8_t)'#';
	kshim_rtkfxs_run_poll_work();
	rc = rtkfxs_cli_poll_event(fd, &ev);
	assert(rc == 0 && ev.type == (uint32_t)RTKFXS_EV_DTMF);
	assert(ev.code == (uint8_t)'#');
}

static void test_full_e2e(void)
{
	static struct mock_pcm_be pcm;
	static struct mock_dxs_be dxs;
	static struct rtkfxs_status st;
	int fd;
	int rc;

	memset(&pcm, 0, sizeof(pcm));
	memset(&dxs, 0, sizeof(dxs));
	rc = kshim_rtkfxs_init();
	assert(rc == 0);
	rc = rtl9603d_rtkfxs_register_pcm(&g_pcm_ops, &pcm);
	assert(rc == 0);
	rc = rtl9603d_rtkfxs_register_dxs(&g_dxs_ops, &dxs);
	assert(rc == 0);

	fd = rtkfxs_cli_open();
	assert(fd == 42 && pcm.running && !pcm.last_int_lb);
	rc = rtkfxs_cli_get_status(fd, &st);
	assert(rc == 0 && st.state == (uint32_t)RTKFXS_ST_DISABLED);

	rc = rtkfxs_cli_set_linefeed(fd, RTKFXS_LF_STANDBY);
	assert(rc == 0);
	kshim_rtkfxs_run_poll_work();
	rc = rtkfxs_cli_get_status(fd, &st);
	assert(rc == 0 && st.state == (uint32_t)RTKFXS_ST_IDLE);
	{
		struct rtkfxs_event cal_ev;

		rc = rtkfxs_cli_poll_event(fd, &cal_ev);
		assert(rc == 0 && cal_ev.type == (uint32_t)RTKFXS_EV_CAL_DONE);
	}

	e2e_verify_ring_and_dtmf(fd, &pcm, &dxs);

	rc = rtkfxs_cli_close(fd);
	assert(rc == 0 && !pcm.running && !dxs.ring_on);
	assert(dxs.last_lf == RTKFXS_LF_DISABLED && dxs.lf_disabled_calls >= 1);
	kshim_rtkfxs_exit();
}

int main(void)
{
	test_full_e2e();
	printf("PASS: test_rtkfxs_baresip_e2e (open->ACTIVE DMA->20ms RT->ring-trip->DTMF->close)\n");
	return 0;
}
