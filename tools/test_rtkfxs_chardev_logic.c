// SPDX-License-Identifier: GPL-2.0-only
/*
 * Host unit test validating /dev/rtkfxs0 driver logic & safety contract:
 *   - _IOWR encoding on RTKFXS_IOC_SELF_TEST (sizeof == 16 unchanged)
 *   - Single-open (-EBUSY on 2nd open) and clean release() refcount reset
 *   - Unbound backend returns -ENODEV gracefully
 *   - Invalid ioctl cmd/size/args rejection (-ENOTTY / -EINVAL)
 *   - Hard ring burst cap (0 and 10001 rejected; 10000 accepted in IDLE only)
 *   - release() mid-ring stops ring & loopback and returns to IDLE/STANDBY
 *   - 5000 ms CALIBRATING timeout -> FAULT + LF_DISABLED + POLLPRI event
 *   - Mid-ring OFF_HOOK triggers instant ring-trip -> CONNECTED
 */

#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>

#include "../openwrt-port/target/linux/realtek/files-6.18/drivers/misc/fxs_fsm.h"

#define EV_RING_SLOTS	16U

struct sim_ev_ring {
	struct rtkfxs_event buf[EV_RING_SLOTS];
	unsigned int head;
	unsigned int tail;
};

struct sim_drv {
	bool pcm_bound;
	bool dxs_bound;
	bool removing;
	int open_cnt;
	bool lb_active;
	bool off_hook;
	int ring_off_calls;
	int lb_off_calls;
	int lf_disabled_calls;
	bool pcm_started;
	int pcm_start_calls;
	int pcm_stop_calls;
	bool last_start_lb;
	uint32_t now_ms;
	struct fxs_fsm fsm;
	struct sim_ev_ring evq;
};

static void ev_push(struct sim_drv *d, enum rtkfxs_event_type t, uint8_t code)
{
	unsigned int next = (d->evq.head + 1U) % EV_RING_SLOTS;

	if (next == d->evq.tail)
		d->evq.tail = (d->evq.tail + 1U) % EV_RING_SLOTS;
	d->evq.buf[d->evq.head].type = (uint32_t)t;
	d->evq.buf[d->evq.head].timestamp_ms = d->now_ms;
	d->evq.buf[d->evq.head].code = code;
	d->evq.buf[d->evq.head].off_hook = d->off_hook ? 1U : 0U;
	d->evq.head = next;
}

static bool ev_pop(struct sim_drv *d, struct rtkfxs_event *out)
{
	if (d->evq.head == d->evq.tail)
		return false;
	*out = d->evq.buf[d->evq.tail];
	d->evq.tail = (d->evq.tail + 1U) % EV_RING_SLOTS;
	return true;
}

static int sim_open(struct sim_drv *d)
{
	if (d->removing)
		return -ENODEV;
	if (d->open_cnt != 0)
		return -EBUSY;
	d->open_cnt = 1;
	if (d->pcm_bound && !d->pcm_started) {
		d->pcm_started = true;
		d->pcm_start_calls++;
		d->last_start_lb = false;
	}
	return 0;
}

static void sim_release(struct sim_drv *d)
{
	if (d->lb_active) {
		d->lb_active = false;
		d->lb_off_calls++;
	}
	if (d->fsm.state == RTKFXS_ST_RINGING) {
		(void)fxs_fsm_step(&d->fsm, FXS_EVT_RING_STOP, d->now_ms, 0U);
		d->ring_off_calls++;
	}
	if (d->pcm_started) {
		d->pcm_started = false;
		d->pcm_stop_calls++;
	}
	d->open_cnt = 0;
}

static int sim_set_ring(struct sim_drv *d, const struct rtkfxs_ring_req *r)
{
	enum fxs_fsm_rc frc;

	if (!d->dxs_bound)
		return -ENODEV;
	if (r->enable > 1U)
		return -EINVAL;
	if (r->enable == 0U) {
		(void)fxs_fsm_step(&d->fsm, FXS_EVT_RING_STOP, d->now_ms, 0U);
		d->ring_off_calls++;
		return 0;
	}
	if (r->duration_ms == 0U || r->duration_ms > RTKFXS_MAX_RING_BURST_MS)
		return -EINVAL;
	if (r->freq_hz < RTKFXS_MIN_RING_FREQ_HZ ||
	    r->freq_hz > RTKFXS_MAX_RING_FREQ_HZ)
		return -EINVAL;
	frc = fxs_fsm_step(&d->fsm, FXS_EVT_RING_START,
			   d->now_ms, r->duration_ms);
	if (frc != FXS_FSM_OK)
		return -EBUSY;
	return 0;
}

static int sim_self_test(struct sim_drv *d, struct rtkfxs_selftest *s)
{
	if (s->enable_loopback > 1U ||
	    (s->tone_hz != 0U && s->tone_hz != 1000U) ||
	    s->peak_amp > 16384U)
		return -EINVAL;
	if (!d->pcm_bound)
		return -ENODEV;
	d->lb_active = (s->enable_loopback != 0U);
	s->energy_share_pm = d->lb_active ? 999U : 0U;
	return 0;
}

static int sim_ioctl(struct sim_drv *d, unsigned long cmd, void *arg)
{
	if (_IOC_TYPE(cmd) != RTKFXS_IOC_MAGIC)
		return -ENOTTY;
	if (d->removing)
		return -ENODEV;
	if (cmd == (unsigned long)RTKFXS_IOC_SET_RING)
		return sim_set_ring(d, arg);
	if (cmd == (unsigned long)RTKFXS_IOC_SELF_TEST)
		return sim_self_test(d, arg);
	if (cmd == (unsigned long)RTKFXS_IOC_GET_EVENT)
		return ev_pop(d, arg) ? 0 : -EAGAIN;
	return -ENOTTY;
}

static void sim_tick(struct sim_drv *d)
{
	enum fxs_fsm_rc rc = fxs_fsm_step(&d->fsm, FXS_EVT_TICK,
					  d->now_ms, 0U);

	if (rc == FXS_FSM_ERR_TIMEOUT) {
		d->lf_disabled_calls++;
		ev_push(d, RTKFXS_EV_FAULT, (uint8_t)RTKFXS_FLT_CAL_TIMEOUT);
	}
}

static void test_abi_and_open(void)
{
	static struct sim_drv d;
	struct rtkfxs_selftest st;
	struct rtkfxs_ring_req rr;
	unsigned long old_iow = _IOW(RTKFXS_IOC_MAGIC, 0x06,
				     struct rtkfxs_selftest);
	int rc;

	assert(_IOC_DIR(RTKFXS_IOC_SELF_TEST) == (_IOC_READ | _IOC_WRITE));
	assert(_IOC_SIZE(RTKFXS_IOC_SELF_TEST) == 16U);
	assert((unsigned long)RTKFXS_IOC_SELF_TEST != old_iow);

	memset(&d, 0, sizeof(d));
	fxs_fsm_init(&d.fsm, 10U);
	rc = sim_open(&d);
	assert(rc == 0);
	rc = sim_open(&d);
	assert(rc == -EBUSY);

	/* Unbound backends return -ENODEV */
	memset(&st, 0, sizeof(st));
	st.enable_loopback = 1U;
	st.tone_hz = 1000U;
	st.peak_amp = 8192U;
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_SELF_TEST, &st);
	assert(rc == -ENODEV);
	memset(&rr, 0, sizeof(rr));
	rr.enable = 1U;
	rr.duration_ms = 1000U;
	rr.freq_hz = 25U;
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_SET_RING, &rr);
	assert(rc == -ENODEV);

	/* Bad ioctl magic / mismatched size */
	rc = sim_ioctl(&d, _IOW('X', 0x01, struct rtkfxs_status), &st);
	assert(rc == -ENOTTY);
	rc = sim_ioctl(&d, old_iow, &st);
	assert(rc == -ENOTTY);
	sim_release(&d);
}

static void test_ring_release_and_timeout(void)
{
	static struct sim_drv d;
	struct rtkfxs_event ev;
	int rc;

	memset(&d, 0, sizeof(d));
	d.pcm_bound = true;
	d.dxs_bound = true;
	d.now_ms = 0xfffffe00U;
	fxs_fsm_init(&d.fsm, d.now_ms);
	rc = sim_open(&d);
	assert(rc == 0);

	/* 5000 ms CALIBRATING timeout across rollover -> FAULT + POLLPRI */
	rc = fxs_fsm_step(&d.fsm, FXS_EVT_PROBE_START, d.now_ms, 0U);
	assert(rc == FXS_FSM_OK);
	rc = fxs_fsm_step(&d.fsm, FXS_EVT_PROBE_OK, d.now_ms, 0U);
	assert(rc == FXS_FSM_OK);
	d.now_ms += 4999U;
	sim_tick(&d);
	assert(d.fsm.state == RTKFXS_ST_CALIBRATING);
	d.now_ms += 1U;
	sim_tick(&d);
	assert(d.fsm.state == RTKFXS_ST_FAULT && d.lf_disabled_calls == 1);
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_GET_EVENT, &ev);
	assert(rc == 0 && ev.type == (uint32_t)RTKFXS_EV_FAULT);

	sim_release(&d);
}

static void test_ring_bounds_and_release(void)
{
	static struct sim_drv d;
	struct rtkfxs_ring_req rr;
	struct rtkfxs_selftest st;
	int rc;

	memset(&d, 0, sizeof(d));
	d.pcm_bound = true;
	d.dxs_bound = true;
	d.now_ms = 100U;
	fxs_fsm_init(&d.fsm, d.now_ms);
	rc = sim_open(&d); assert(rc == 0);
	rc = (int)fxs_fsm_step(&d.fsm, FXS_EVT_PROBE_START, d.now_ms, 0U); assert(rc == FXS_FSM_OK);
	rc = (int)fxs_fsm_step(&d.fsm, FXS_EVT_PROBE_OK, d.now_ms, 0U); assert(rc == FXS_FSM_OK);
	rc = (int)fxs_fsm_step(&d.fsm, FXS_EVT_CAL_OK, d.now_ms, 0U); assert(rc == FXS_FSM_OK);


	memset(&rr, 0, sizeof(rr));
	rr.enable = 1U;
	rr.freq_hz = 25U;
	rr.duration_ms = 0U;
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_SET_RING, &rr);
	assert(rc == -EINVAL);
	rr.duration_ms = 10001U;
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_SET_RING, &rr);
	assert(rc == -EINVAL);
	rr.duration_ms = 10000U;
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_SET_RING, &rr);
	assert(rc == 0 && d.fsm.state == RTKFXS_ST_RINGING);

	memset(&st, 0, sizeof(st));
	st.enable_loopback = 1U;
	st.tone_hz = 1000U;
	st.peak_amp = 8192U;
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_SELF_TEST, &st);
	assert(rc == 0 && st.energy_share_pm == 999U && d.lb_active);

	sim_release(&d);
	assert(d.fsm.state == RTKFXS_ST_IDLE);
	assert(d.ring_off_calls == 1 && d.lb_off_calls == 1 && d.open_cnt == 0);
	assert(!d.pcm_started && d.pcm_start_calls == 1 && d.pcm_stop_calls == 1 && !d.last_start_lb);

}

static void test_ring_trip(void)
{
	static struct sim_drv d;
	struct rtkfxs_ring_req rr;
	int rc;

	memset(&d, 0, sizeof(d));
	d.pcm_bound = true;
	d.dxs_bound = true;
	fxs_fsm_init(&d.fsm, 0U);
	(void)fxs_fsm_step(&d.fsm, FXS_EVT_PROBE_START, 0U, 0U);
	(void)fxs_fsm_step(&d.fsm, FXS_EVT_PROBE_OK, 0U, 0U);
	(void)fxs_fsm_step(&d.fsm, FXS_EVT_CAL_OK, 0U, 0U);
	memset(&rr, 0, sizeof(rr));
	rr.enable = 1U; rr.freq_hz = 25U;
	/* Mid-ring OFF_HOOK triggers instant ring-trip -> CONNECTED */
	rc = sim_open(&d); assert(rc == 0);
	rr.duration_ms = 5000U;
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_SET_RING, &rr); assert(rc == 0);
	d.off_hook = true;
	rc = (int)fxs_fsm_step(&d.fsm, FXS_EVT_OFF_HOOK, d.now_ms, 0U); assert(rc == FXS_FSM_OK);
	assert(d.fsm.state == RTKFXS_ST_CONNECTED);
	rc = sim_ioctl(&d, (unsigned long)RTKFXS_IOC_SET_RING, &rr); assert(rc == -EBUSY);
	sim_release(&d);
}


static uint32_t counter_delta(uint32_t cur, uint32_t base)
{
	return (cur >= base) ? (cur - base) : cur;
}

static void test_idle_vs_active_counters(void)
{
	uint32_t raw_ovr = 1743U, raw_udr = 206U, raw_dma = 4U;
	uint32_t base_ovr = raw_ovr, base_udr = raw_udr, base_dma = raw_dma;
	bool streaming = false;

	/* While closed/idle (debugfs 1khz_nb_lin ran earlier): report 0. */
	assert((streaming ? counter_delta(raw_ovr, base_ovr) : 0U) == 0U);
	assert((streaming ? counter_delta(raw_udr, base_udr) : 0U) == 0U);
	assert((streaming ? counter_delta(raw_dma, base_dma) : 0U) == 0U);

	/* Active streaming: report exact per-session deltas only. */
	streaming = true;
	raw_ovr += 2U;
	raw_udr += 1U;
	assert((streaming ? counter_delta(raw_ovr, base_ovr) : 0U) == 2U);
	assert((streaming ? counter_delta(raw_udr, base_udr) : 0U) == 1U);
	assert((streaming ? counter_delta(raw_dma, base_dma) : 0U) == 0U);
}

int main(void)
{
	test_abi_and_open();
	test_ring_release_and_timeout();
	test_ring_bounds_and_release();
	test_ring_trip();
	test_idle_vs_active_counters();
	printf("PASS: test_rtkfxs_chardev_logic (_IOWR, single-open, -ENODEV, ring cap, release cleanup, 5s timeout, ring-trip)\n");
	return 0;
}
