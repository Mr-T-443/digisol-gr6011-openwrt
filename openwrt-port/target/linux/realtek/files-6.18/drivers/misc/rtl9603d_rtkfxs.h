/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Registration contract between rtl9603d_pcm (w1), rtl9603d_dxs (w2),
 * and the /dev/rtkfxs0 misc char device glue (rtl9603d_rtkfxs.c).
 *
 * Zero cross-driver symbol cycles: pcm and dxs remain independent and may
 * register/unregister in any order. Unbound backends return -ENODEV.
 *
 * Lock hierarchy (strict outer-to-inner total order):
 *   1. fxs_dev.ioctl_mutex  (sleeping mutex)
 *   2. dxs->lock            (sleeping mutex, inside dxs_ops callbacks)
 *   3. pcm->lock            (sleeping mutex, inside pcm_ops callbacks)
 *   4. fxs_dev.fsm_lock     (spin_lock_irqsave)
 *   5. pcm->dma_lock        (spin_lock_irqsave, inside pcm_ops ring/cnt)
 *   6. wait_queue_head_t.lock (wake_up_interruptible, outside Levels 4-5)
 */

#ifndef _RTL9603D_RTKFXS_H
#define _RTL9603D_RTKFXS_H

#ifdef __KERNEL__
#include <linux/types.h>
#include <uapi/linux/rtkfxs.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../../include/uapi/linux/rtkfxs.h"
#ifndef _RTL9603D_RTKFXS_HOST_TYPES
#define _RTL9603D_RTKFXS_HOST_TYPES
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int16_t  s16;
#endif
#endif

#include "dxs_proto.h"

/* Provided by rtl9603d_pcm (rx/tx enqueue/dequeue & counters are non-blocking). */
struct rtl9603d_pcm_ops {
	int  (*start)(void *ctx, bool int_loopback);
	void (*stop)(void *ctx);
	int  (*tx_enqueue)(void *ctx, const s16 *samples_80);
	int  (*rx_dequeue)(void *ctx, s16 *samples_80);
	int  (*set_fmt)(void *ctx, const struct rtkfxs_pcm_fmt *fmt);
	int  (*loopback_1khz)(void *ctx, bool enable, u32 *energy_share_pm);
	void (*get_counters)(void *ctx, u32 *rx_ovr, u32 *tx_udr, u32 *dma_err);
	void (*get_hw_info)(void *ctx, u32 *io_mode_en, u32 *sds_cfg);
};

/* Provided by rtl9603d_dxs (ALL callbacks may sleep; process/wq context ONLY). */
struct rtl9603d_dxs_ops {
	int  (*identify)(void *ctx, struct dxs_chip_id *out);
	int  (*load_fw_and_bbd)(void *ctx, const u8 *fw, size_t fw_len,
				const u8 *bbd, size_t bbd_len);
	int  (*cal_start)(void *ctx);
	int  (*cal_poll)(void *ctx, bool *done, bool *fault);
	int  (*set_linefeed)(void *ctx, enum rtkfxs_linefeed lf);
	int  (*set_ring)(void *ctx, const struct rtkfxs_ring_req *req);
	int  (*poll_event)(void *ctx, enum rtkfxs_event_type *ev, u8 *code);
};

int  rtl9603d_rtkfxs_register_pcm(const struct rtl9603d_pcm_ops *ops,
				  void *ctx);
void rtl9603d_rtkfxs_unregister_pcm(void *ctx);

int  rtl9603d_rtkfxs_register_dxs(const struct rtl9603d_dxs_ops *ops,
				  void *ctx);
void rtl9603d_rtkfxs_unregister_dxs(void *ctx);

/* Safe from PCM hard-IRQ context (acquires waitqueue lock only, Level 6). */
void rtl9603d_rtkfxs_notify_pcm_rx(void);
void rtl9603d_rtkfxs_notify_pcm_tx(void);

#endif /* _RTL9603D_RTKFXS_H */
