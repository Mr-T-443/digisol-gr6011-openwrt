// SPDX-License-Identifier: GPL-2.0-only
/*
 * Single-open /dev/rtkfxs0 misc char device glue for DIGISOL DG-GR6011.
 *
 * Connects:
 *   - rtl9603d_pcm (via rtl9603d_rtkfxs_register_pcm)
 *   - rtl9603d_dxs (via rtl9603d_rtkfxs_register_dxs)
 *   - fxs_fsm      (explicit table-driven safety state machine)
 *   - userspace    (uapi/linux/rtkfxs.h: 160 B PCM frames, poll, 6 ioctls)
 *
 * Strict 6-level lock order (deadlock-free):
 *   1. ioctl_mutex  -> 2. dxs->lock -> 3. pcm->lock ->
 *   4. fsm_lock     -> 5. dma_lock  -> 6. wait_queue_head_t.lock
 *
 * Zero copy_from_user()/copy_to_user(), request_firmware(), or sleeping calls
 * occur under fsm_lock or dma_lock. All structs are snapshotted on stack or
 * in device-owned staging buffers before user copies.
 */

#include <linux/atomic.h>
#include <linux/err.h>
#include <linux/firmware.h>
#include <linux/fs.h>
#include <linux/jiffies.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include <linux/workqueue.h>

#include "fxs_fsm.h"
#include "rtl9603d_rtkfxs.h"

#define RTKFXS_DEV_NAME			"rtkfxs0"
#define RTKFXS_DEV_MODE			0600U
#define RTKFXS_EV_RING_SLOTS		16U
#define RTKFXS_POLL_INTERVAL_MS		25U

#define RTKFXS_FW_PATCH_PATH		"dxs/fw_dxs-2.1.3.bin"
#define RTKFXS_FW_BBD_PATH		"dxs/IBB12_R600.BIN"
#define RTKFXS_FW_MAX_SIZE		(64U * 1024U)
#define RTKFXS_FW_HDR_MIN		0x24U
#define RTKFXS_FW_WRAP_OFF		0x08U
#define RTKFXS_FW_WRAP_END		0x2cU
#define RTKFXS_BBD_MIN_SIZE		12U
#define RTKFXS_BBD_MAX_SIZE		(4U * 1024U)
#define RTKFXS_BBD_WRAP_OFF		0x08U

struct rtkfxs_dev {
	struct miscdevice miscdev;
	bool misc_registered;
	atomic_t dev_open;
	bool removing;

	/* Level 1: serializes open/release/ioctl/bring-up/teardown. */
	struct mutex ioctl_mutex;
	/* Level 4: protects fsm, event ring, and cached status metadata. */
	spinlock_t fsm_lock;
	/* Level 6: wait queues (woken strictly outside Levels 4 and 5). */
	wait_queue_head_t rx_wq;
	wait_queue_head_t tx_wq;
	wait_queue_head_t ev_wq;
	u32 rx_seq;
	u32 tx_seq;
	struct delayed_work poll_work;

	const struct rtl9603d_pcm_ops *pcm_ops;
	void *pcm_ctx;
	const struct rtl9603d_dxs_ops *dxs_ops;
	void *dxs_ctx;

	struct fxs_fsm fsm;
	struct dxs_chip_id chip_id;
	bool pcm_started;
	u32 base_rx_ovr;
	u32 base_tx_udr;
	u32 base_dma_err;
	bool lb_active;
	bool off_hook;

	struct rtkfxs_event ev_ring[RTKFXS_EV_RING_SLOTS];
	unsigned int ev_head;
	unsigned int ev_tail;

	/* Heap-owned 160 B frame staging keeps kernel stack frames tiny. */
	s16 tx_stage[RTKFXS_FRAME_SAMPLES];
	s16 rx_stage[RTKFXS_FRAME_SAMPLES];
};

static DEFINE_MUTEX(g_reg_lock);
static struct rtkfxs_dev *g_rtkfxs;
static const struct rtl9603d_pcm_ops *g_pending_pcm_ops;
static void *g_pending_pcm_ctx;
static const struct rtl9603d_dxs_ops *g_pending_dxs_ops;
static void *g_pending_dxs_ctx;

static u32 rtkfxs_now_ms(void)
{
	return jiffies_to_msecs(jiffies);
}

static u32 rtkfxs_be32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) |
	       ((u32)p[2] << 8) | (u32)p[3];
}

static bool rtkfxs_sec_fit(size_t total, u32 s1, u32 s2, u32 s3)
{
	if (s1 > total || s2 > total - s1)
		return false;
	return s3 <= total - (s1 + s2);
}

static int rtkfxs_validate_fw(const u8 *buf, size_t len)
{
	static const u8 dxsf[4] = { 'D', 'X', 'S', 'F' };
	size_t base = 0U;

	if (!buf || len < RTKFXS_FW_HDR_MIN || len > RTKFXS_FW_MAX_SIZE)
		return -EBADMSG;
	if (memcmp(buf, dxsf, 4) == 0) {
		base = 0U;
	} else if (len >= RTKFXS_FW_WRAP_END &&
		   memcmp(buf + RTKFXS_FW_WRAP_OFF, dxsf, 4) == 0 &&
		   rtkfxs_be32(buf + 4U) == (u32)(len - RTKFXS_FW_WRAP_END)) {
		base = RTKFXS_FW_WRAP_OFF;
	} else {
		return -EBADMSG;
	}
	if (!rtkfxs_sec_fit(len, rtkfxs_be32(buf + base + 0x10U),
			    rtkfxs_be32(buf + base + 0x18U),
			    rtkfxs_be32(buf + base + 0x20U)))
		return -EBADMSG;
	return 0;
}

static int rtkfxs_validate_bbd(const u8 *buf, size_t len)
{
	static const u8 magic[8] = { '!', 'b', 'b', 'd', 'D', 'X', 'S', '!' };
	static const u8 end_mk[4] = { 0x55U, 0x55U, 0x33U, 0x33U };
	size_t base = 0U, i;

	if (!buf || len < RTKFXS_BBD_MIN_SIZE || len > RTKFXS_BBD_MAX_SIZE)
		return -EBADMSG;
	if (memcmp(buf, magic, 8) == 0)
		base = 0U;
	else if (len >= RTKFXS_BBD_WRAP_OFF + 8U &&
		 memcmp(buf + RTKFXS_BBD_WRAP_OFF, magic, 8) == 0)
		base = RTKFXS_BBD_WRAP_OFF;
	else
		return -EBADMSG;

	for (i = base + 8U; i + 4U <= len; i++) {
		if (memcmp(buf + i, end_mk, 4) == 0)
			return 0;
	}
	return -EBADMSG;
}

/* Caller holds fsm_lock. Returns true if an event was queued. */
static void rtkfxs_push_event_locked(struct rtkfxs_dev *fxs,
				     enum rtkfxs_event_type type, u8 code)
{
	unsigned int next = (fxs->ev_head + 1U) % RTKFXS_EV_RING_SLOTS;
	struct rtkfxs_event *ev;

	if (next == fxs->ev_tail)
		fxs->ev_tail = (fxs->ev_tail + 1U) % RTKFXS_EV_RING_SLOTS;
	ev = &fxs->ev_ring[fxs->ev_head];
	ev->type = (u32)type;
	ev->timestamp_ms = rtkfxs_now_ms();
	ev->code = code;
	ev->off_hook = fxs->off_hook ? 1U : 0U;
	ev->reserved = 0U;
	fxs->ev_head = next;
}

static bool rtkfxs_pop_event_locked(struct rtkfxs_dev *fxs,
				    struct rtkfxs_event *out)
{
	if (fxs->ev_head == fxs->ev_tail)
		return false;
	*out = fxs->ev_ring[fxs->ev_tail];
	fxs->ev_tail = (fxs->ev_tail + 1U) % RTKFXS_EV_RING_SLOTS;
	return true;
}

/* Caller holds ioctl_mutex (Level 1 -> Level 3 pcm->lock). */
static void rtkfxs_snapshot_counter_base(struct rtkfxs_dev *fxs)
{
	u32 rx_ovr = 0U, tx_udr = 0U, dma_err = 0U;

	if (fxs->pcm_ops && fxs->pcm_ops->get_counters)
		fxs->pcm_ops->get_counters(fxs->pcm_ctx, &rx_ovr,
					   &tx_udr, &dma_err);
	fxs->base_rx_ovr = rx_ovr;
	fxs->base_tx_udr = tx_udr;
	fxs->base_dma_err = dma_err;
}

static int rtkfxs_ensure_pcm_started(struct rtkfxs_dev *fxs)
{
	int ret;

	if (fxs->pcm_started || !fxs->pcm_ops || !fxs->pcm_ops->start)
		return 0;
	ret = fxs->pcm_ops->start(fxs->pcm_ctx, false);
	if (!ret) {
		fxs->pcm_started = true;
		rtkfxs_snapshot_counter_base(fxs);
	}
	return ret;
}

static void rtkfxs_stop_pcm_if_started(struct rtkfxs_dev *fxs)
{
	if (!fxs->pcm_started)
		return;
	if (fxs->pcm_ops && fxs->pcm_ops->stop)
		fxs->pcm_ops->stop(fxs->pcm_ctx);
	fxs->pcm_started = false;
}

static void rtkfxs_force_ring_off(struct rtkfxs_dev *fxs)
{
	struct rtkfxs_ring_req stop;

	memset(&stop, 0, sizeof(stop));
	stop.enable = 0U;
	if (fxs->dxs_ops && fxs->dxs_ops->set_ring)
		(void)fxs->dxs_ops->set_ring(fxs->dxs_ctx, &stop);
}

static void rtkfxs_enter_fault(struct rtkfxs_dev *fxs,
			       enum rtkfxs_fault_code flt, bool *wake_ev)
{
	unsigned long flags;

	rtkfxs_force_ring_off(fxs);
	rtkfxs_stop_pcm_if_started(fxs);
	if (fxs->dxs_ops && fxs->dxs_ops->set_linefeed)
		(void)fxs->dxs_ops->set_linefeed(fxs->dxs_ctx,
						 RTKFXS_LF_DISABLED);

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_FAULT, rtkfxs_now_ms(), 0U);
	fxs->fsm.fault_code = flt;
	rtkfxs_push_event_locked(fxs, RTKFXS_EV_FAULT, (u8)flt);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
	*wake_ev = true;
}

static void rtkfxs_schedule_poll(struct rtkfxs_dev *fxs)
{
	if (!READ_ONCE(fxs->removing))
		schedule_delayed_work(&fxs->poll_work,
				      msecs_to_jiffies(RTKFXS_POLL_INTERVAL_MS));
}

/* Caller holds ioctl_mutex. */
static void rtkfxs_poll_cal_step(struct rtkfxs_dev *fxs, bool *wake_ev)
{
	bool done = false, fault = false;
	enum fxs_fsm_rc frc;
	unsigned long flags;
	int ret;

	if (!fxs->dxs_ops || !fxs->dxs_ops->cal_poll) {
		rtkfxs_enter_fault(fxs, RTKFXS_FLT_SPI_IO, wake_ev);
		return;
	}
	ret = fxs->dxs_ops->cal_poll(fxs->dxs_ctx, &done, &fault);
	if (ret || fault) {
		rtkfxs_enter_fault(fxs, fault ? RTKFXS_FLT_DCDC :
						RTKFXS_FLT_SPI_IO, wake_ev);
		return;
	}
	if (done) {
		spin_lock_irqsave(&fxs->fsm_lock, flags);
		frc = fxs_fsm_step(&fxs->fsm, FXS_EVT_CAL_OK,
				   rtkfxs_now_ms(), 0U);
		if (frc == FXS_FSM_OK)
			rtkfxs_push_event_locked(fxs, RTKFXS_EV_CAL_DONE, 0U);
		spin_unlock_irqrestore(&fxs->fsm_lock, flags);
		if (fxs->dxs_ops->set_linefeed)
			(void)fxs->dxs_ops->set_linefeed(fxs->dxs_ctx,
							 RTKFXS_LF_STANDBY);
		*wake_ev = (frc == FXS_FSM_OK);
		return;
	}

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	frc = fxs_fsm_step(&fxs->fsm, FXS_EVT_TICK, rtkfxs_now_ms(), 0U);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
	if (frc == FXS_FSM_ERR_TIMEOUT)
		rtkfxs_enter_fault(fxs, RTKFXS_FLT_CAL_TIMEOUT, wake_ev);
}

/* Caller holds ioctl_mutex. */
static void rtkfxs_apply_dxs_event(struct rtkfxs_dev *fxs,
				   enum rtkfxs_event_type ev, u8 code,
				   bool *wake_ev)
{
	unsigned long flags;
	bool was_ringing = false;

	if (ev == RTKFXS_EV_FAULT) {
		rtkfxs_enter_fault(fxs, (enum rtkfxs_fault_code)code, wake_ev);
		return;
	}
	if (ev == RTKFXS_EV_NONE)
		return;

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	was_ringing = (fxs->fsm.state == RTKFXS_ST_RINGING);
	if (ev == RTKFXS_EV_OFF_HOOK) {
		fxs->off_hook = true;
		(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_OFF_HOOK,
				   rtkfxs_now_ms(), 0U);
	} else if (ev == RTKFXS_EV_ON_HOOK) {
		fxs->off_hook = false;
		(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_ON_HOOK,
				   rtkfxs_now_ms(), 0U);
	}
	rtkfxs_push_event_locked(fxs, ev, code);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);

	if (ev == RTKFXS_EV_OFF_HOOK && was_ringing) {
		rtkfxs_force_ring_off(fxs);
		if (fxs->dxs_ops && fxs->dxs_ops->set_linefeed)
			(void)fxs->dxs_ops->set_linefeed(fxs->dxs_ctx,
							 RTKFXS_LF_ACTIVE);
		(void)rtkfxs_ensure_pcm_started(fxs);
	}
	*wake_ev = true;
}

/* Caller holds ioctl_mutex. */
static void rtkfxs_poll_ring_expiry(struct rtkfxs_dev *fxs, bool *wake_ev)
{
	unsigned long flags;
	enum rtkfxs_state before, after;

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	before = fxs->fsm.state;
	(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_TICK, rtkfxs_now_ms(), 0U);
	after = fxs->fsm.state;
	if (before == RTKFXS_ST_RINGING && after == RTKFXS_ST_IDLE)
		rtkfxs_push_event_locked(fxs, RTKFXS_EV_RING_DONE, 0U);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);

	if (before == RTKFXS_ST_RINGING && after == RTKFXS_ST_IDLE) {
		rtkfxs_force_ring_off(fxs);
		if (fxs->dxs_ops && fxs->dxs_ops->set_linefeed)
			(void)fxs->dxs_ops->set_linefeed(fxs->dxs_ctx,
							 RTKFXS_LF_STANDBY);
		*wake_ev = true;
	}
}

static void rtkfxs_poll_active_step(struct rtkfxs_dev *fxs, bool *wake_ev)
{
	enum rtkfxs_event_type ev = RTKFXS_EV_NONE;
	u8 code = 0U;

	if (fxs->dxs_ops && fxs->dxs_ops->poll_event &&
	    fxs->dxs_ops->poll_event(fxs->dxs_ctx, &ev, &code) == 0)
		rtkfxs_apply_dxs_event(fxs, ev, code, wake_ev);
	rtkfxs_poll_ring_expiry(fxs, wake_ev);
}

static void rtkfxs_poll_work_fn(struct work_struct *work)
{
	struct rtkfxs_dev *fxs = container_of(to_delayed_work(work),
					      struct rtkfxs_dev, poll_work);
	enum rtkfxs_state st;
	unsigned long flags;
	bool wake_ev = false;

	if (READ_ONCE(fxs->removing))
		return;
	if (!mutex_trylock(&fxs->ioctl_mutex)) {
		rtkfxs_schedule_poll(fxs);
		return;
	}
	if (READ_ONCE(fxs->removing))
		goto out_unlock;

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	st = fxs->fsm.state;
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);

	if (st == RTKFXS_ST_CALIBRATING)
		rtkfxs_poll_cal_step(fxs, &wake_ev);
	else if (st >= RTKFXS_ST_IDLE && st <= RTKFXS_ST_RINGING)
		rtkfxs_poll_active_step(fxs, &wake_ev);

out_unlock:
	mutex_unlock(&fxs->ioctl_mutex);
	if (wake_ev)
		wake_up_interruptible(&fxs->ev_wq);
	rtkfxs_schedule_poll(fxs);
}

static bool rtkfxs_dxs_can_bringup(const struct rtkfxs_dev *fxs)
{
	return fxs->dxs_ops && fxs->dxs_ops->identify &&
	       fxs->dxs_ops->load_fw_and_bbd && fxs->dxs_ops->cal_start;
}

static void rtkfxs_reset_fsm_disabled(struct rtkfxs_dev *fxs)
{
	unsigned long flags;

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_DISABLE, rtkfxs_now_ms(), 0U);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
}

static int rtkfxs_fetch_opt_patch(struct device *dev,
				  const struct firmware **out)
{
	int ret = request_firmware(out, RTKFXS_FW_PATCH_PATH, dev);

	if (ret == -ENOENT) {
		*out = NULL;
		return 0;
	}
	if (ret)
		return ret;
	if (rtkfxs_validate_fw((*out)->data, (*out)->size)) {
		release_firmware(*out);
		*out = NULL;
		return -EBADMSG;
	}
	return 0;
}

static int rtkfxs_fetch_req_bbd(struct device *dev,
				const struct firmware **out)
{
	int ret = request_firmware(out, RTKFXS_FW_BBD_PATH, dev);

	if (ret)
		return ret;
	if (rtkfxs_validate_bbd((*out)->data, (*out)->size)) {
		release_firmware(*out);
		*out = NULL;
		return -EBADMSG;
	}
	return 0;
}

static int rtkfxs_load_fw_pair(struct rtkfxs_dev *fxs)
{
	struct device *dev = fxs->miscdev.this_device;
	const struct firmware *fw = NULL;
	const struct firmware *bbd = NULL;
	int ret;

	/* PRAM patch is optional (ROM fallback); IBB12 BBD is mandatory. */
	ret = rtkfxs_fetch_opt_patch(dev, &fw);
	if (ret)
		return ret;
	ret = rtkfxs_fetch_req_bbd(dev, &bbd);
	if (!ret)
		ret = fxs->dxs_ops->load_fw_and_bbd(fxs->dxs_ctx,
						    fw ? fw->data : NULL,
						    fw ? fw->size : 0U,
						    bbd->data, bbd->size);
	if (bbd)
		release_firmware(bbd);
	if (fw)
		release_firmware(fw);
	return ret;
}

/* Optional bring-up helper: loads user-extracted FW + BBD via request_firmware(). */
static int rtkfxs_bringup_dxs(struct rtkfxs_dev *fxs)
{
	struct dxs_chip_id id;
	unsigned long flags;
	int ret;

	if (!rtkfxs_dxs_can_bringup(fxs))
		return -ENODEV;

	memset(&id, 0, sizeof(id));
	spin_lock_irqsave(&fxs->fsm_lock, flags);
	ret = fxs_fsm_step(&fxs->fsm, FXS_EVT_PROBE_START, rtkfxs_now_ms(), 0U);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
	if (ret != FXS_FSM_OK)
		return -EBUSY;

	ret = fxs->dxs_ops->identify(fxs->dxs_ctx, &id);
	if (!ret)
		ret = rtkfxs_load_fw_pair(fxs);
	if (!ret)
		ret = fxs->dxs_ops->cal_start(fxs->dxs_ctx);
	if (ret) {
		rtkfxs_reset_fsm_disabled(fxs);
		return ret;
	}

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	fxs->chip_id = id;
	(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_PROBE_OK, rtkfxs_now_ms(), 0U);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
	return 0;
}

static void rtkfxs_sync_dxs_id(struct rtkfxs_dev *fxs)
{
	struct dxs_chip_id id;
	unsigned long flags;

	if (!fxs->dxs_ops->identify || fxs->chip_id.fw_ver != 0U)
		return;
	memset(&id, 0, sizeof(id));
	if (fxs->dxs_ops->identify(fxs->dxs_ctx, &id) != 0)
		return;
	if (id.fw_ver == 0U && id.prod_id == 0U)
		return;
	spin_lock_irqsave(&fxs->fsm_lock, flags);
	fxs->chip_id = id;
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
}

static void rtkfxs_sync_dxs_status(struct rtkfxs_dev *fxs)
{
	bool done = false, fault = false;
	unsigned long flags;

	if (!fxs->dxs_ops)
		return;
	/* Sync passive debugfs bring-up state without triggering active HW ops. */
	rtkfxs_sync_dxs_id(fxs);
	if (!fxs->dxs_ops->cal_poll)
		return;
	if (fxs->dxs_ops->cal_poll(fxs->dxs_ctx, &done, &fault) != 0 || !done || fault)
		return;
	spin_lock_irqsave(&fxs->fsm_lock, flags);
	if (fxs->fsm.state == RTKFXS_ST_DISABLED) {
		(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_PROBE_START, rtkfxs_now_ms(), 0U);
		(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_PROBE_OK, rtkfxs_now_ms(), 0U);
		(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_CAL_OK, rtkfxs_now_ms(), 0U);
	}
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
}

static u32 rtkfxs_counter_delta(u32 cur, u32 base)
{
	return (cur >= base) ? (cur - base) : cur;
}

static int rtkfxs_ioc_get_status(struct rtkfxs_dev *fxs, void __user *uarg)
{
	struct rtkfxs_status st;
	u32 rx_ovr = 0U, tx_udr = 0U, dma_err = 0U;
	unsigned long flags;

	rtkfxs_sync_dxs_status(fxs);
	memset(&st, 0, sizeof(st));
	/* Only expose overrun/underrun/dma_err deltas during active /dev/rtkfxs0 streaming. */
	if (atomic_read(&fxs->dev_open) != 0 && fxs->pcm_started &&
	    fxs->pcm_ops && fxs->pcm_ops->get_counters) {
		fxs->pcm_ops->get_counters(fxs->pcm_ctx, &rx_ovr,
					   &tx_udr, &dma_err);
		rx_ovr = rtkfxs_counter_delta(rx_ovr, fxs->base_rx_ovr);
		tx_udr = rtkfxs_counter_delta(tx_udr, fxs->base_tx_udr);
		dma_err = rtkfxs_counter_delta(dma_err, fxs->base_dma_err);
	}

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	st.state = (u32)fxs->fsm.state;
	st.linefeed = (u32)fxs->fsm.linefeed;
	st.fault_code = (u32)fxs->fsm.fault_code;
	st.prod_id = fxs->chip_id.prod_id;
	st.hw_rev = fxs->chip_id.hw_rev;
	st.fw_ver = fxs->chip_id.fw_ver;
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);

	if (fxs->pcm_ops && fxs->pcm_ops->get_hw_info)
		fxs->pcm_ops->get_hw_info(fxs->pcm_ctx, &st.io_mode_en,
					  &st.sds_cfg);
	st.rx_overruns = rx_ovr;
	st.tx_underruns = tx_udr;
	st.dma_errors = dma_err;
	return copy_to_user(uarg, &st, sizeof(st)) ? -EFAULT : 0;
}

static int rtkfxs_set_lf_standby(struct rtkfxs_dev *fxs)
{
	unsigned long flags;
	enum rtkfxs_state st;

	/* Avoid redundant BBD re-upload/re-cal if DXS is already calibrated. */
	rtkfxs_sync_dxs_status(fxs);
	spin_lock_irqsave(&fxs->fsm_lock, flags);
	st = fxs->fsm.state;
	if (st == RTKFXS_ST_FAULT)
		(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_RECOVER,
				   rtkfxs_now_ms(), 0U);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);

	if (st == RTKFXS_ST_DISABLED || st == RTKFXS_ST_FAULT)
		return rtkfxs_bringup_dxs(fxs);
	rtkfxs_force_ring_off(fxs);
	rtkfxs_stop_pcm_if_started(fxs);
	return fxs->dxs_ops->set_linefeed(fxs->dxs_ctx, RTKFXS_LF_STANDBY);
}

static int rtkfxs_ioc_set_linefeed(struct rtkfxs_dev *fxs, void __user *uarg)
{
	struct rtkfxs_linefeed_req req;
	int ret;

	if (copy_from_user(&req, uarg, sizeof(req)))
		return -EFAULT;
	if (req.mode > (u32)RTKFXS_LF_RINGING)
		return -EINVAL;
	if (!fxs->dxs_ops || !fxs->dxs_ops->set_linefeed)
		return -ENODEV;

	if (req.mode == (u32)RTKFXS_LF_DISABLED) {
		unsigned long flags;

		rtkfxs_force_ring_off(fxs);
		rtkfxs_stop_pcm_if_started(fxs);
		ret = fxs->dxs_ops->set_linefeed(fxs->dxs_ctx,
						 RTKFXS_LF_DISABLED);
		spin_lock_irqsave(&fxs->fsm_lock, flags);
		(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_DISABLE,
				   rtkfxs_now_ms(), 0U);
		spin_unlock_irqrestore(&fxs->fsm_lock, flags);
		return ret;
	}
	if (req.mode == (u32)RTKFXS_LF_RINGING)
		return -EINVAL; /* must use SET_RING with explicit burst cap */

	if (req.mode == (u32)RTKFXS_LF_STANDBY)
		return rtkfxs_set_lf_standby(fxs);

	/* RTKFXS_LF_ACTIVE: start normal (non-loopback) PCM DMA cleanly. */
	ret = rtkfxs_ensure_pcm_started(fxs);
	if (ret)
		return ret;
	ret = fxs->dxs_ops->set_linefeed(fxs->dxs_ctx, RTKFXS_LF_ACTIVE);
	if (ret)
		rtkfxs_stop_pcm_if_started(fxs);
	return ret;
}

static int rtkfxs_stop_ring_hw(struct rtkfxs_dev *fxs, bool to_standby)
{
	unsigned long flags;

	rtkfxs_force_ring_off(fxs);
	spin_lock_irqsave(&fxs->fsm_lock, flags);
	(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_RING_STOP, rtkfxs_now_ms(), 0U);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
	if (!to_standby)
		return 0;
	return fxs->dxs_ops->set_linefeed(fxs->dxs_ctx, RTKFXS_LF_STANDBY);
}

static bool rtkfxs_ring_params_valid(const struct rtkfxs_ring_req *req)
{
	if (req->duration_ms == 0U || req->duration_ms > RTKFXS_MAX_RING_BURST_MS)
		return false;
	return req->freq_hz >= RTKFXS_MIN_RING_FREQ_HZ &&
	       req->freq_hz <= RTKFXS_MAX_RING_FREQ_HZ;
}

static int rtkfxs_start_ring_hw(struct rtkfxs_dev *fxs,
				const struct rtkfxs_ring_req *req)
{
	unsigned long flags;
	enum fxs_fsm_rc frc;
	int ret;

	if (!rtkfxs_ring_params_valid(req))
		return -EINVAL;
	spin_lock_irqsave(&fxs->fsm_lock, flags);
	frc = fxs_fsm_step(&fxs->fsm, FXS_EVT_RING_START,
			   rtkfxs_now_ms(), req->duration_ms);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
	if (frc != FXS_FSM_OK)
		return (frc == FXS_FSM_ERR_INVAL) ? -EINVAL : -EBUSY;

	ret = fxs->dxs_ops->set_ring(fxs->dxs_ctx, req);
	if (!ret)
		ret = fxs->dxs_ops->set_linefeed(fxs->dxs_ctx,
						 RTKFXS_LF_RINGING);
	if (ret)
		(void)rtkfxs_stop_ring_hw(fxs, false);
	return ret;
}

static int rtkfxs_ioc_set_ring(struct rtkfxs_dev *fxs, void __user *uarg)
{
	struct rtkfxs_ring_req req;

	if (copy_from_user(&req, uarg, sizeof(req)))
		return -EFAULT;
	if (req.enable > 1U)
		return -EINVAL;
	if (!fxs->dxs_ops || !fxs->dxs_ops->set_ring ||
	    !fxs->dxs_ops->set_linefeed)
		return -ENODEV;
	if (req.enable == 0U)
		return rtkfxs_stop_ring_hw(fxs, true);
	return rtkfxs_start_ring_hw(fxs, &req);
}

static int rtkfxs_ioc_get_event(struct rtkfxs_dev *fxs, void __user *uarg)
{
	struct rtkfxs_event ev;
	unsigned long flags;
	bool got;

	memset(&ev, 0, sizeof(ev));
	spin_lock_irqsave(&fxs->fsm_lock, flags);
	got = rtkfxs_pop_event_locked(fxs, &ev);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
	if (!got)
		return -EAGAIN;
	return copy_to_user(uarg, &ev, sizeof(ev)) ? -EFAULT : 0;
}

static int rtkfxs_ioc_set_pcm_fmt(struct rtkfxs_dev *fxs, void __user *uarg)
{
	struct rtkfxs_pcm_fmt fmt;

	if (copy_from_user(&fmt, uarg, sizeof(fmt)))
		return -EFAULT;
	if (fmt.sample_rate_hz != RTKFXS_SAMPLE_RATE_HZ ||
	    fmt.coding > (u32)RTKFXS_PCM_ULAW ||
	    (fmt.dcl_khz != 2048U && fmt.dcl_khz != 4096U))
		return -EINVAL;
	if (!fxs->pcm_ops || !fxs->pcm_ops->set_fmt)
		return -ENODEV;
	return fxs->pcm_ops->set_fmt(fxs->pcm_ctx, &fmt);
}

static int rtkfxs_ioc_self_test(struct rtkfxs_dev *fxs, void __user *uarg)
{
	struct rtkfxs_selftest req;
	u32 pm = 0U;
	int ret;

	if (copy_from_user(&req, uarg, sizeof(req)))
		return -EFAULT;
	if (req.enable_loopback > 1U ||
	    (req.tone_hz != 0U && req.tone_hz != 1000U) ||
	    req.peak_amp > 16384U)
		return -EINVAL;
	if (!fxs->pcm_ops || !fxs->pcm_ops->loopback_1khz)
		return -ENODEV;

	ret = fxs->pcm_ops->loopback_1khz(fxs->pcm_ctx,
					  req.enable_loopback != 0U, &pm);
	if (ret)
		return ret;

	fxs->lb_active = (req.enable_loopback != 0U);
	req.energy_share_pm = pm;
	return copy_to_user(uarg, &req, sizeof(req)) ? -EFAULT : 0;
}

static long rtkfxs_unlocked_ioctl(struct file *file, unsigned int cmd,
				  unsigned long arg)
{
	struct rtkfxs_dev *fxs = file->private_data;
	void __user *uarg = (void __user *)arg;
	long ret;

	if (_IOC_TYPE(cmd) != RTKFXS_IOC_MAGIC)
		return -ENOTTY;

	mutex_lock(&fxs->ioctl_mutex);
	if (READ_ONCE(fxs->removing)) {
		mutex_unlock(&fxs->ioctl_mutex);
		return -ENODEV;
	}

	switch (cmd) {
	case RTKFXS_IOC_GET_STATUS:
		ret = rtkfxs_ioc_get_status(fxs, uarg);
		break;
	case RTKFXS_IOC_SET_LINEFEED:
		ret = rtkfxs_ioc_set_linefeed(fxs, uarg);
		break;
	case RTKFXS_IOC_SET_RING:
		ret = rtkfxs_ioc_set_ring(fxs, uarg);
		break;
	case RTKFXS_IOC_GET_EVENT:
		ret = rtkfxs_ioc_get_event(fxs, uarg);
		break;
	case RTKFXS_IOC_SET_PCM_FMT:
		ret = rtkfxs_ioc_set_pcm_fmt(fxs, uarg);
		break;
	case RTKFXS_IOC_SELF_TEST:
		ret = rtkfxs_ioc_self_test(fxs, uarg);
		break;
	default:
		ret = -ENOTTY;
		break;
	}
	mutex_unlock(&fxs->ioctl_mutex);
	return ret;
}

static int rtkfxs_try_rx_frame(struct rtkfxs_dev *fxs)
{
	int ret;

	mutex_lock(&fxs->ioctl_mutex);
	if (READ_ONCE(fxs->removing) || !fxs->pcm_ops ||
	    !fxs->pcm_ops->rx_dequeue)
		ret = -ENODEV;
	else if (!fxs->pcm_started && rtkfxs_ensure_pcm_started(fxs) != 0)
		ret = -EIO;
	else
		ret = fxs->pcm_ops->rx_dequeue(fxs->pcm_ctx, fxs->rx_stage);
	mutex_unlock(&fxs->ioctl_mutex);
	return ret;
}

static ssize_t rtkfxs_read(struct file *file, char __user *ubuf,
			   size_t count, loff_t *ppos)
{
	struct rtkfxs_dev *fxs = file->private_data;
	int ret;

	(void)ppos;
	if (count != RTKFXS_FRAME_BYTES)
		return -EINVAL;

	for (;;) {
		u32 seq = READ_ONCE(fxs->rx_seq);

		ret = rtkfxs_try_rx_frame(fxs);
		if (ret != -EAGAIN)
			break;
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		ret = wait_event_interruptible(fxs->rx_wq,
					       READ_ONCE(fxs->rx_seq) != seq ||
					       READ_ONCE(fxs->removing) ||
					       !READ_ONCE(fxs->pcm_ops));
		if (ret)
			return -ERESTARTSYS;
	}
	if (ret)
		return ret;
	return copy_to_user(ubuf, fxs->rx_stage, RTKFXS_FRAME_BYTES) ?
		-EFAULT : (ssize_t)RTKFXS_FRAME_BYTES;
}

static int rtkfxs_try_tx_frame(struct rtkfxs_dev *fxs)
{
	int ret;

	mutex_lock(&fxs->ioctl_mutex);
	if (READ_ONCE(fxs->removing) || !fxs->pcm_ops ||
	    !fxs->pcm_ops->tx_enqueue)
		ret = -ENODEV;
	else if (!fxs->pcm_started && rtkfxs_ensure_pcm_started(fxs) != 0)
		ret = -EIO;
	else
		ret = fxs->pcm_ops->tx_enqueue(fxs->pcm_ctx, fxs->tx_stage);
	mutex_unlock(&fxs->ioctl_mutex);
	return ret;
}

static ssize_t rtkfxs_write(struct file *file, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	struct rtkfxs_dev *fxs = file->private_data;
	int ret;

	(void)ppos;
	if (count != RTKFXS_FRAME_BYTES)
		return -EINVAL;
	if (copy_from_user(fxs->tx_stage, ubuf, RTKFXS_FRAME_BYTES))
		return -EFAULT;

	for (;;) {
		u32 seq = READ_ONCE(fxs->tx_seq);

		ret = rtkfxs_try_tx_frame(fxs);
		if (ret != -EAGAIN)
			break;
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		ret = wait_event_interruptible(fxs->tx_wq,
					       READ_ONCE(fxs->tx_seq) != seq ||
					       READ_ONCE(fxs->removing) ||
					       !READ_ONCE(fxs->pcm_ops));
		if (ret)
			return -ERESTARTSYS;
	}
	return ret ? ret : (ssize_t)RTKFXS_FRAME_BYTES;
}

static __poll_t rtkfxs_poll(struct file *file, poll_table *wait)
{
	struct rtkfxs_dev *fxs = file->private_data;
	unsigned long flags;
	__poll_t mask = 0;

	poll_wait(file, &fxs->rx_wq, wait);
	poll_wait(file, &fxs->tx_wq, wait);
	poll_wait(file, &fxs->ev_wq, wait);

	if (fxs->pcm_ops)
		mask |= EPOLLIN | EPOLLRDNORM | EPOLLOUT | EPOLLWRNORM;

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	if (fxs->ev_head != fxs->ev_tail)
		mask |= EPOLLPRI;
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);
	return mask;
}

static int rtkfxs_open(struct inode *inode, struct file *file)
{
	struct rtkfxs_dev *fxs = container_of(file->private_data,
					      struct rtkfxs_dev, miscdev);

	(void)inode;
	if (READ_ONCE(fxs->removing))
		return -ENODEV;
	if (atomic_cmpxchg(&fxs->dev_open, 0, 1) != 0)
		return -EBUSY;

	mutex_lock(&fxs->ioctl_mutex);
	if (READ_ONCE(fxs->removing)) {
		mutex_unlock(&fxs->ioctl_mutex);
		atomic_set(&fxs->dev_open, 0);
		return -ENODEV;
	}
	/* Defer PCM DMA start to LF_ACTIVE / read() / write() so --status is passive. */
	rtkfxs_snapshot_counter_base(fxs);
	mutex_unlock(&fxs->ioctl_mutex);
	file->private_data = fxs;
	return 0;
}

static int rtkfxs_release(struct inode *inode, struct file *file)
{
	struct rtkfxs_dev *fxs = file->private_data;
	unsigned long flags;
	bool was_ringing;

	(void)inode;
	mutex_lock(&fxs->ioctl_mutex);
	if (fxs->lb_active && fxs->pcm_ops && fxs->pcm_ops->loopback_1khz) {
		u32 unused_pm = 0U;

		(void)fxs->pcm_ops->loopback_1khz(fxs->pcm_ctx, false,
						  &unused_pm);
		fxs->lb_active = false;
	}

	spin_lock_irqsave(&fxs->fsm_lock, flags);
	was_ringing = (fxs->fsm.state == RTKFXS_ST_RINGING);
	if (was_ringing)
		(void)fxs_fsm_step(&fxs->fsm, FXS_EVT_RING_STOP,
				   rtkfxs_now_ms(), 0U);
	spin_unlock_irqrestore(&fxs->fsm_lock, flags);

	if (was_ringing) {
		rtkfxs_force_ring_off(fxs);
		if (fxs->dxs_ops && fxs->dxs_ops->set_linefeed)
			(void)fxs->dxs_ops->set_linefeed(fxs->dxs_ctx,
							 RTKFXS_LF_STANDBY);
	}
	rtkfxs_stop_pcm_if_started(fxs);
	atomic_set(&fxs->dev_open, 0);
	mutex_unlock(&fxs->ioctl_mutex);
	return 0;
}

static const struct file_operations rtl9603d_rtkfxs_fops = {
	.owner = THIS_MODULE,
	.open = rtkfxs_open,
	.release = rtkfxs_release,
	.read = rtkfxs_read,
	.write = rtkfxs_write,
	.poll = rtkfxs_poll,
	.unlocked_ioctl = rtkfxs_unlocked_ioctl,
	.llseek = noop_llseek,
};

int rtl9603d_rtkfxs_register_pcm(const struct rtl9603d_pcm_ops *ops, void *ctx)
{
	if (!ops)
		return -ENODEV;
	mutex_lock(&g_reg_lock);
	if (!g_rtkfxs) {
		g_pending_pcm_ops = ops;
		g_pending_pcm_ctx = ctx;
		mutex_unlock(&g_reg_lock);
		return 0;
	}
	mutex_lock(&g_rtkfxs->ioctl_mutex);
	g_rtkfxs->pcm_ops = ops;
	g_rtkfxs->pcm_ctx = ctx;
	mutex_unlock(&g_rtkfxs->ioctl_mutex);
	mutex_unlock(&g_reg_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(rtl9603d_rtkfxs_register_pcm);

void rtl9603d_rtkfxs_unregister_pcm(void *ctx)
{
	mutex_lock(&g_reg_lock);
	if (g_pending_pcm_ctx == ctx) {
		g_pending_pcm_ops = NULL;
		g_pending_pcm_ctx = NULL;
	}
	if (!g_rtkfxs) {
		mutex_unlock(&g_reg_lock);
		return;
	}
	mutex_lock(&g_rtkfxs->ioctl_mutex);
	if (g_rtkfxs->pcm_ctx == ctx) {
		g_rtkfxs->pcm_ops = NULL;
		g_rtkfxs->pcm_ctx = NULL;
		g_rtkfxs->pcm_started = false;
		g_rtkfxs->lb_active = false;
	}
	mutex_unlock(&g_rtkfxs->ioctl_mutex);
	wake_up_interruptible(&g_rtkfxs->rx_wq);
	wake_up_interruptible(&g_rtkfxs->tx_wq);
	mutex_unlock(&g_reg_lock);
}
EXPORT_SYMBOL_GPL(rtl9603d_rtkfxs_unregister_pcm);

int rtl9603d_rtkfxs_register_dxs(const struct rtl9603d_dxs_ops *ops, void *ctx)
{
	if (!ops)
		return -ENODEV;
	mutex_lock(&g_reg_lock);
	if (!g_rtkfxs) {
		g_pending_dxs_ops = ops;
		g_pending_dxs_ctx = ctx;
		mutex_unlock(&g_reg_lock);
		return 0;
	}
	mutex_lock(&g_rtkfxs->ioctl_mutex);
	g_rtkfxs->dxs_ops = ops;
	g_rtkfxs->dxs_ctx = ctx;
	mutex_unlock(&g_rtkfxs->ioctl_mutex);
	mutex_unlock(&g_reg_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(rtl9603d_rtkfxs_register_dxs);

void rtl9603d_rtkfxs_unregister_dxs(void *ctx)
{
	mutex_lock(&g_reg_lock);
	if (g_pending_dxs_ctx == ctx) {
		g_pending_dxs_ops = NULL;
		g_pending_dxs_ctx = NULL;
	}
	if (!g_rtkfxs) {
		mutex_unlock(&g_reg_lock);
		return;
	}
	mutex_lock(&g_rtkfxs->ioctl_mutex);
	if (g_rtkfxs->dxs_ctx == ctx) {
		g_rtkfxs->dxs_ops = NULL;
		g_rtkfxs->dxs_ctx = NULL;
	}
	mutex_unlock(&g_rtkfxs->ioctl_mutex);
	mutex_unlock(&g_reg_lock);
}
EXPORT_SYMBOL_GPL(rtl9603d_rtkfxs_unregister_dxs);

void rtl9603d_rtkfxs_notify_pcm_rx(void)
{
	struct rtkfxs_dev *fxs = READ_ONCE(g_rtkfxs);

	if (!fxs)
		return;
	WRITE_ONCE(fxs->rx_seq, READ_ONCE(fxs->rx_seq) + 1U);
	wake_up_interruptible(&fxs->rx_wq);
}
EXPORT_SYMBOL_GPL(rtl9603d_rtkfxs_notify_pcm_rx);

void rtl9603d_rtkfxs_notify_pcm_tx(void)
{
	struct rtkfxs_dev *fxs = READ_ONCE(g_rtkfxs);

	if (!fxs)
		return;
	WRITE_ONCE(fxs->tx_seq, READ_ONCE(fxs->tx_seq) + 1U);
	wake_up_interruptible(&fxs->tx_wq);
}
EXPORT_SYMBOL_GPL(rtl9603d_rtkfxs_notify_pcm_tx);

static int __init rtl9603d_rtkfxs_init(void)
{
	struct rtkfxs_dev *fxs;
	int ret;

	fxs = kzalloc(sizeof(*fxs), GFP_KERNEL);
	if (!fxs)
		return -ENOMEM;

	mutex_init(&fxs->ioctl_mutex);
	spin_lock_init(&fxs->fsm_lock);
	init_waitqueue_head(&fxs->rx_wq);
	init_waitqueue_head(&fxs->tx_wq);
	init_waitqueue_head(&fxs->ev_wq);
	INIT_DELAYED_WORK(&fxs->poll_work, rtkfxs_poll_work_fn);
	atomic_set(&fxs->dev_open, 0);
	fxs_fsm_init(&fxs->fsm, rtkfxs_now_ms());

	fxs->miscdev.minor = MISC_DYNAMIC_MINOR;
	fxs->miscdev.name = RTKFXS_DEV_NAME;
	fxs->miscdev.mode = RTKFXS_DEV_MODE;
	fxs->miscdev.fops = &rtl9603d_rtkfxs_fops;

	ret = misc_register(&fxs->miscdev);
	if (ret) {
		kfree(fxs);
		return ret;
	}
	fxs->misc_registered = true;
	mutex_lock(&g_reg_lock);
	fxs->pcm_ops = g_pending_pcm_ops;
	fxs->pcm_ctx = g_pending_pcm_ctx;
	fxs->dxs_ops = g_pending_dxs_ops;
	fxs->dxs_ctx = g_pending_dxs_ctx;
	g_pending_pcm_ops = NULL;
	g_pending_pcm_ctx = NULL;
	g_pending_dxs_ops = NULL;
	g_pending_dxs_ctx = NULL;
	WRITE_ONCE(g_rtkfxs, fxs);
	mutex_unlock(&g_reg_lock);
	rtkfxs_schedule_poll(fxs);
	pr_info("rtkfxs0: registered (single-open, mode 0600, pcm=%u dxs=%u)\n",
		!!fxs->pcm_ops, !!fxs->dxs_ops);
	return 0;
}

static void __exit rtl9603d_rtkfxs_exit(void)
{
	struct rtkfxs_dev *fxs = g_rtkfxs;

	if (!fxs)
		return;

	/* Exact safe teardown: removing -> cancel_delayed_work_sync OUTSIDE mutex. */
	WRITE_ONCE(fxs->removing, true);
	cancel_delayed_work_sync(&fxs->poll_work);

	mutex_lock(&g_reg_lock);
	mutex_lock(&fxs->ioctl_mutex);
	rtkfxs_force_ring_off(fxs);
	if (fxs->dxs_ops && fxs->dxs_ops->set_linefeed)
		(void)fxs->dxs_ops->set_linefeed(fxs->dxs_ctx,
						 RTKFXS_LF_DISABLED);
	rtkfxs_stop_pcm_if_started(fxs);
	WRITE_ONCE(g_rtkfxs, NULL);
	mutex_unlock(&fxs->ioctl_mutex);
	mutex_unlock(&g_reg_lock);

	wake_up_interruptible(&fxs->rx_wq);
	wake_up_interruptible(&fxs->tx_wq);
	wake_up_interruptible(&fxs->ev_wq);
	if (fxs->misc_registered)
		misc_deregister(&fxs->miscdev);
	kfree(fxs);
}

module_init(rtl9603d_rtkfxs_init);
module_exit(rtl9603d_rtkfxs_exit);

MODULE_AUTHOR("DIGISOL DG-GR6011 OpenWrt contributors");
MODULE_DESCRIPTION("Realtek RTL9603CVD /dev/rtkfxs0 single-open FXS glue driver");
MODULE_LICENSE("GPL");
