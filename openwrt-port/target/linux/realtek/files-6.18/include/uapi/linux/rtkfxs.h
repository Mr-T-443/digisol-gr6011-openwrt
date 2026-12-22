/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * Shared UAPI contract for /dev/rtkfxs0 on DIGISOL DG-GR6011 (RTL9603CVD).
 *
 * Data path (read/write):
 *   - 160-byte frames (80 signed 16-bit linear samples, 10 ms @ 8 kHz, mono).
 *   - poll(): POLLIN (RX frame ready), POLLOUT (TX space), POLLPRI (event).
 *
 * Safety invariants enforced by kernel:
 *   - Calibration timeout: 5000 ms -> RTKFXS_ST_FAULT (LINEFEED_DISABLED).
 *   - Ring burst hard cap: <= 10000 ms -> auto-return to RTKFXS_ST_IDLE.
 *   - Ring rejected when off-hook; mid-ring off-hook triggers instant ring-trip.
 */

#ifndef _UAPI_LINUX_RTKFXS_H
#define _UAPI_LINUX_RTKFXS_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#elif defined(__linux__) && !defined(RTKFXS_FREESTANDING)
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <stdint.h>
typedef uint8_t  __u8;
typedef uint16_t __u16;
typedef uint32_t __u32;
typedef int32_t  __s32;
#ifndef _IOC
#define _IOC(dir, type, nr, size) \
	(((unsigned int)(dir) << 30) | ((unsigned int)(type) << 8) | \
	 ((unsigned int)(nr) << 0) | ((unsigned int)(size) << 16))
#define _IOR(type, nr, sz)  _IOC(2U, (type), (nr), sizeof(sz))
#define _IOW(type, nr, sz)  _IOC(1U, (type), (nr), sizeof(sz))
#define _IOWR(type, nr, sz) _IOC(3U, (type), (nr), sizeof(sz))
#endif
#endif

#define RTKFXS_IOC_MAGIC		'F'

#define RTKFXS_SAMPLE_RATE_HZ		8000U
#define RTKFXS_FRAME_MS			10U
#define RTKFXS_FRAME_SAMPLES		80U
#define RTKFXS_FRAME_BYTES		160U

#define RTKFXS_CAL_TIMEOUT_MS		5000U
#define RTKFXS_MAX_RING_BURST_MS	10000U
#define RTKFXS_MIN_RING_FREQ_HZ		16U
#define RTKFXS_MAX_RING_FREQ_HZ		50U

/* India / BSNL PSTN & FTTH FXS defaults (VOIP_TBL.TONE_OF_COUNTRY=13). */
#define RTKFXS_IN_DIAL_TONE_HZ		400U
#define RTKFXS_IN_RINGBACK_HZ		400U
#define RTKFXS_IN_RINGBACK_ON1_MS	400U
#define RTKFXS_IN_RINGBACK_OFF1_MS	200U
#define RTKFXS_IN_RINGBACK_ON2_MS	400U
#define RTKFXS_IN_RINGBACK_OFF2_MS	2000U
#define RTKFXS_IN_BUSY_HZ		400U
#define RTKFXS_IN_BUSY_ON_MS		750U
#define RTKFXS_IN_BUSY_OFF_MS		750U
#define RTKFXS_IN_RING_FREQ_HZ		25U
#define RTKFXS_IN_RING_ON_MS		1000U
#define RTKFXS_IN_RING_OFF_MS		2000U

enum rtkfxs_state {
	RTKFXS_ST_DISABLED = 0,
	RTKFXS_ST_PROBING = 1,
	RTKFXS_ST_CALIBRATING = 2,
	RTKFXS_ST_IDLE = 3,
	RTKFXS_ST_OFFHOOK = 4,
	RTKFXS_ST_DIALTONE = 5,
	RTKFXS_ST_CONNECTED = 6,
	RTKFXS_ST_RINGING = 7,
	RTKFXS_ST_FAULT = 8,
	RTKFXS_ST_COUNT = 9,
};

enum rtkfxs_linefeed {
	RTKFXS_LF_DISABLED = 0,
	RTKFXS_LF_STANDBY = 1,
	RTKFXS_LF_ACTIVE = 2,
	RTKFXS_LF_RINGING = 3,
};

enum rtkfxs_event_type {
	RTKFXS_EV_NONE = 0,
	RTKFXS_EV_ON_HOOK = 1,
	RTKFXS_EV_OFF_HOOK = 2,
	RTKFXS_EV_HOOK_FLASH = 3,
	RTKFXS_EV_DTMF = 4,
	RTKFXS_EV_FAULT = 5,
	RTKFXS_EV_RING_DONE = 6,
	RTKFXS_EV_CAL_DONE = 7,
};

enum rtkfxs_pcm_coding {
	RTKFXS_PCM_S16_LINEAR = 0,
	RTKFXS_PCM_ALAW = 1,
	RTKFXS_PCM_ULAW = 2,
};

enum rtkfxs_fault_code {
	RTKFXS_FLT_NONE = 0,
	RTKFXS_FLT_CAL_TIMEOUT = 1,
	RTKFXS_FLT_DCDC = 2,
	RTKFXS_FLT_THERMAL = 3,
	RTKFXS_FLT_SPI_IO = 4,
	RTKFXS_FLT_DMA = 5,
};

struct rtkfxs_status {
	__u32 state;		/* enum rtkfxs_state */
	__u32 linefeed;		/* enum rtkfxs_linefeed */
	__u32 fault_code;	/* enum rtkfxs_fault_code */
	__u32 io_mode_en;	/* read-only 0x1b023014 snapshot */
	__u32 sds_cfg;		/* read-only 0x1b000200 snapshot */
	__u32 rx_overruns;
	__u32 tx_underruns;
	__u32 dma_errors;
	__u16 prod_id;
	__u16 hw_rev;
	__u32 fw_ver;
};

struct rtkfxs_linefeed_req {
	__u32 mode;		/* enum rtkfxs_linefeed */
	__u32 reserved;
};

struct rtkfxs_ring_req {
	__u32 enable;		/* 0 = stop, 1 = start */
	__u32 duration_ms;	/* hard cap: 1..RTKFXS_MAX_RING_BURST_MS */
	__u32 freq_hz;		/* 16..50 Hz (25 Hz for India/BSNL) */
	__u32 cadence_on_ms;
	__u32 cadence_off_ms;
	__u32 reserved;
};

struct rtkfxs_event {
	__u32 type;		/* enum rtkfxs_event_type */
	__u32 timestamp_ms;	/* monotonic ms */
	__u8  code;		/* ASCII DTMF ('0'-'9','*','#','A'-'D') or fault */
	__u8  off_hook;		/* 0 = on-hook, 1 = off-hook */
	__u16 reserved;
};

struct rtkfxs_pcm_fmt {
	__u32 sample_rate_hz;	/* 8000 */
	__u32 coding;		/* enum rtkfxs_pcm_coding */
	__u32 dcl_khz;		/* 2048 or 4096 */
	__u8  rx_slot;
	__u8  tx_slot;
	__u8  rx_byteswap;
	__u8  reserved;
};

struct rtkfxs_selftest {
	__u32 enable_loopback;	/* 0 = off, 1 = 1 kHz digital loopback */
	__u32 tone_hz;		/* 0 or 1000 */
	__u32 peak_amp;		/* 0..16384 (default bench: 8192) */
	__u32 energy_share_pm;	/* output: per-mille energy at tone_hz */
};

/* Fixed-size ABI verification across MIPS32r2 BE and x86_64 LP64. */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(struct rtkfxs_status) == 40U,
	       "rtkfxs_status ABI size mismatch");
_Static_assert(sizeof(struct rtkfxs_linefeed_req) == 8U,
	       "rtkfxs_linefeed_req ABI size mismatch");
_Static_assert(sizeof(struct rtkfxs_ring_req) == 24U,
	       "rtkfxs_ring_req ABI size mismatch");
_Static_assert(sizeof(struct rtkfxs_event) == 12U,
	       "rtkfxs_event ABI size mismatch");
_Static_assert(sizeof(struct rtkfxs_pcm_fmt) == 16U,
	       "rtkfxs_pcm_fmt ABI size mismatch");
_Static_assert(sizeof(struct rtkfxs_selftest) == 16U,
	       "rtkfxs_selftest ABI size mismatch");
_Static_assert(__builtin_offsetof(struct rtkfxs_status, fw_ver) == 36U,
	       "rtkfxs_status.fw_ver offset mismatch");
_Static_assert(__builtin_offsetof(struct rtkfxs_ring_req, reserved) == 20U,
	       "rtkfxs_ring_req.reserved offset mismatch");
_Static_assert(__builtin_offsetof(struct rtkfxs_event, off_hook) == 9U,
	       "rtkfxs_event.off_hook offset mismatch");
_Static_assert(__builtin_offsetof(struct rtkfxs_pcm_fmt, rx_byteswap) == 14U,
	       "rtkfxs_pcm_fmt.rx_byteswap offset mismatch");
_Static_assert(__builtin_offsetof(struct rtkfxs_selftest, energy_share_pm) == 12U,
	       "rtkfxs_selftest.energy_share_pm offset mismatch");
#endif

#define RTKFXS_IOC_GET_STATUS	_IOR(RTKFXS_IOC_MAGIC, 0x01, struct rtkfxs_status)
#define RTKFXS_IOC_SET_LINEFEED	_IOW(RTKFXS_IOC_MAGIC, 0x02, struct rtkfxs_linefeed_req)
#define RTKFXS_IOC_SET_RING	_IOW(RTKFXS_IOC_MAGIC, 0x03, struct rtkfxs_ring_req)
#define RTKFXS_IOC_GET_EVENT	_IOR(RTKFXS_IOC_MAGIC, 0x04, struct rtkfxs_event)
#define RTKFXS_IOC_SET_PCM_FMT	_IOW(RTKFXS_IOC_MAGIC, 0x05, struct rtkfxs_pcm_fmt)
#define RTKFXS_IOC_SELF_TEST	_IOWR(RTKFXS_IOC_MAGIC, 0x06, struct rtkfxs_selftest)

#endif /* _UAPI_LINUX_RTKFXS_H */
