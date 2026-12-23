// SPDX-License-Identifier: GPL-2.0-only
/*
 * Explicit table-driven FXS safety FSM for DG-GR6011 /dev/rtkfxs0, plus pure
 * integer Q14 India/BSNL tone & ring cadence presets (zero libm/float deps).
 *
 * Enforced limits:
 *   - Never enters RINGING while OFFHOOK, DIALTONE, or CONNECTED.
 *   - Mid-ring OFFHOOK performs instant ring-trip -> CONNECTED (LF_ACTIVE).
 *   - Hard 5000 ms CALIBRATING timeout -> FAULT (LF_DISABLED).
 *   - Hard 10000 ms RINGING total burst cap -> IDLE (LF_STANDBY).
 *   - Unsigned subtraction handles uint32_t ms wraparound cleanly.
 *
 * Table encoding: 0 = invalid/rejected, (target_state + 1) = allowed.
 */

#include "fxs_fsm.h"

#ifdef __KERNEL__
#include <linux/stddef.h>
#else
#include <stddef.h>
#endif

#define FXS_T(st)		((uint8_t)((st) + 1U))
#define FXS_Q14_SCALE		16384
#define FXS_SAMPLES_PER_MS	(RTKFXS_SAMPLE_RATE_HZ / 1000U)
#define FXS_MAX_CADENCE_MS	60000U
#define FXS_MAX_PEAK_AMP	32767U

static const uint8_t fxs_table[RTKFXS_ST_COUNT][FXS_EVT_COUNT] = {
	[RTKFXS_ST_DISABLED] = {
		[FXS_EVT_PROBE_START] = FXS_T(RTKFXS_ST_PROBING),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
	[RTKFXS_ST_PROBING] = {
		[FXS_EVT_PROBE_OK]    = FXS_T(RTKFXS_ST_CALIBRATING),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
	[RTKFXS_ST_CALIBRATING] = {
		[FXS_EVT_CAL_OK]      = FXS_T(RTKFXS_ST_IDLE),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
	[RTKFXS_ST_IDLE] = {
		[FXS_EVT_OFF_HOOK]    = FXS_T(RTKFXS_ST_OFFHOOK),
		[FXS_EVT_RING_START]  = FXS_T(RTKFXS_ST_RINGING),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
	[RTKFXS_ST_OFFHOOK] = {
		[FXS_EVT_ON_HOOK]     = FXS_T(RTKFXS_ST_IDLE),
		[FXS_EVT_DIALTONE_ON] = FXS_T(RTKFXS_ST_DIALTONE),
		[FXS_EVT_CONNECT]     = FXS_T(RTKFXS_ST_CONNECTED),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
	[RTKFXS_ST_DIALTONE] = {
		[FXS_EVT_ON_HOOK]     = FXS_T(RTKFXS_ST_IDLE),
		[FXS_EVT_CONNECT]     = FXS_T(RTKFXS_ST_CONNECTED),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
	[RTKFXS_ST_CONNECTED] = {
		[FXS_EVT_ON_HOOK]     = FXS_T(RTKFXS_ST_IDLE),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
	[RTKFXS_ST_RINGING] = {
		/* Instant ring-trip on handset lift */
		[FXS_EVT_OFF_HOOK]    = FXS_T(RTKFXS_ST_CONNECTED),
		[FXS_EVT_RING_STOP]   = FXS_T(RTKFXS_ST_IDLE),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
	[RTKFXS_ST_FAULT] = {
		[FXS_EVT_RECOVER]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_DISABLE]     = FXS_T(RTKFXS_ST_DISABLED),
		[FXS_EVT_FAULT]       = FXS_T(RTKFXS_ST_FAULT),
	},
};

static const enum rtkfxs_linefeed fxs_lf_map[RTKFXS_ST_COUNT] = {
	[RTKFXS_ST_DISABLED]    = RTKFXS_LF_DISABLED,
	[RTKFXS_ST_PROBING]     = RTKFXS_LF_DISABLED,
	[RTKFXS_ST_CALIBRATING] = RTKFXS_LF_DISABLED,
	[RTKFXS_ST_IDLE]        = RTKFXS_LF_STANDBY,
	[RTKFXS_ST_OFFHOOK]     = RTKFXS_LF_ACTIVE,
	[RTKFXS_ST_DIALTONE]    = RTKFXS_LF_ACTIVE,
	[RTKFXS_ST_CONNECTED]   = RTKFXS_LF_ACTIVE,
	[RTKFXS_ST_RINGING]     = RTKFXS_LF_RINGING,
	[RTKFXS_ST_FAULT]       = RTKFXS_LF_DISABLED,
};

/* India / BSNL ITU-T E.180 / TEC presets. */
const struct fxs_ring_cadence fxs_cadence_india_ring = {
	.freq_hz = RTKFXS_IN_RING_FREQ_HZ,
	.on1_ms = 400U,
	.off1_ms = 200U,
	.on2_ms = 400U,
	.off2_ms = 2000U,
};

const struct fxs_tone_profile fxs_tone_india_dial = {
	.name = "dial",
	.freq1_hz = RTKFXS_IN_DIAL_TONE_HZ,
	.freq2_hz = 0U,
	.on1_ms = 0U,
	.off1_ms = 0U,
	.on2_ms = 0U,
	.off2_ms = 0U,
	.default_peak_amp = 4096U,
};

const struct fxs_tone_profile fxs_tone_india_busy = {
	.name = "busy",
	.freq1_hz = RTKFXS_IN_BUSY_HZ,
	.freq2_hz = 0U,
	.on1_ms = RTKFXS_IN_BUSY_ON_MS,
	.off1_ms = RTKFXS_IN_BUSY_OFF_MS,
	.on2_ms = 0U,
	.off2_ms = 0U,
	.default_peak_amp = 4096U,
};

const struct fxs_tone_profile fxs_tone_india_ringback = {
	.name = "ringback",
	.freq1_hz = RTKFXS_IN_RINGBACK_HZ,
	.freq2_hz = 0U,
	.on1_ms = RTKFXS_IN_RINGBACK_ON1_MS,
	.off1_ms = RTKFXS_IN_RINGBACK_OFF1_MS,
	.on2_ms = RTKFXS_IN_RINGBACK_ON2_MS,
	.off2_ms = RTKFXS_IN_RINGBACK_OFF2_MS,
	.default_peak_amp = 4096U,
};

const struct fxs_tone_profile fxs_tone_india_congestion = {
	.name = "congestion",
	.freq1_hz = 400U,
	.freq2_hz = 0U,
	.on1_ms = 250U,
	.off1_ms = 250U,
	.on2_ms = 0U,
	.off2_ms = 0U,
	.default_peak_amp = 4096U,
};

const struct fxs_tone_profile fxs_tone_bench_1khz = {
	.name = "1khz",
	.freq1_hz = 1000U,
	.freq2_hz = 0U,
	.on1_ms = 0U,
	.off1_ms = 0U,
	.on2_ms = 0U,
	.off2_ms = 0U,
	.default_peak_amp = 8192U,
};

/* Exact Q14 sine lookup tables at 8 kHz (zero phase drift, zero libm). */
static const int16_t fxs_q14_sin_400hz[20] = {
	0, 5063, 9630, 13255, 15582, 16384, 15582, 13255, 9630, 5063,
	0, -5063, -9630, -13255, -15582, -16384, -15582, -13255, -9630, -5063,
};

static const int16_t fxs_q14_sin_1000hz[8] = {
	0, 11585, 16384, 11585, 0, -11585, -16384, -11585,
};

static bool fxs_elapsed_ge(uint32_t now_ms, uint32_t start_ms, uint32_t limit)
{
	return (uint32_t)(now_ms - start_ms) >= limit;
}

static void fxs_apply_state(struct fxs_fsm *fsm, enum rtkfxs_state next,
			    uint32_t now_ms, enum rtkfxs_fault_code flt)
{
	fsm->state = next;
	fsm->linefeed = fxs_lf_map[next];
	fsm->state_enter_ms = now_ms;
	fsm->ring_limit_ms = 0U;
	fsm->fault_code = (next == RTKFXS_ST_FAULT) ? flt : RTKFXS_FLT_NONE;
}

static enum fxs_fsm_rc fxs_handle_tick(struct fxs_fsm *fsm, uint32_t now_ms)
{
	if (fsm->state == RTKFXS_ST_CALIBRATING &&
	    fxs_elapsed_ge(now_ms, fsm->state_enter_ms,
			   RTKFXS_CAL_TIMEOUT_MS)) {
		fxs_apply_state(fsm, RTKFXS_ST_FAULT, now_ms,
				RTKFXS_FLT_CAL_TIMEOUT);
		return FXS_FSM_ERR_TIMEOUT;
	}

	if (fsm->state == RTKFXS_ST_RINGING &&
	    fxs_elapsed_ge(now_ms, fsm->state_enter_ms, fsm->ring_limit_ms)) {
		fxs_apply_state(fsm, RTKFXS_ST_IDLE, now_ms, RTKFXS_FLT_NONE);
		return FXS_FSM_OK;
	}

	return FXS_FSM_OK;
}

static bool fxs_ring_arg_valid(uint32_t arg_ms)
{
	return arg_ms > 0U && arg_ms <= RTKFXS_MAX_RING_BURST_MS;
}

void fxs_fsm_init(struct fxs_fsm *fsm, uint32_t now_ms)
{
	if (!fsm)
		return;
	fxs_apply_state(fsm, RTKFXS_ST_DISABLED, now_ms, RTKFXS_FLT_NONE);
}

enum fxs_fsm_rc fxs_fsm_step(struct fxs_fsm *fsm, enum fxs_fsm_event ev,
			     uint32_t now_ms, uint32_t arg_ms)
{
	uint8_t encoded;
	enum rtkfxs_fault_code flt;

	if (!fsm || !fxs_fsm_valid(fsm) ||
	    (unsigned int)ev >= (unsigned int)FXS_EVT_COUNT)
		return FXS_FSM_ERR_INVAL;

	if (ev == FXS_EVT_TICK)
		return fxs_handle_tick(fsm, now_ms);

	encoded = fxs_table[fsm->state][ev];
	if (encoded == 0U)
		return FXS_FSM_ERR_REJECT;

	if (ev == FXS_EVT_RING_START && !fxs_ring_arg_valid(arg_ms))
		return FXS_FSM_ERR_INVAL;

	flt = (ev == FXS_EVT_FAULT) ? RTKFXS_FLT_DCDC : RTKFXS_FLT_NONE;
	fxs_apply_state(fsm, (enum rtkfxs_state)(encoded - 1U), now_ms, flt);
	if (ev == FXS_EVT_RING_START)
		fsm->ring_limit_ms = arg_ms;

	return FXS_FSM_OK;
}

const char *fxs_fsm_state_name(enum rtkfxs_state st)
{
	static const char *const names[RTKFXS_ST_COUNT] = {
		"DISABLED", "PROBING", "CALIBRATING", "IDLE",
		"OFFHOOK", "DIALTONE", "CONNECTED", "RINGING", "FAULT",
	};

	if ((unsigned int)st >= (unsigned int)RTKFXS_ST_COUNT)
		return "INVALID";
	return names[st];
}

bool fxs_fsm_valid(const struct fxs_fsm *fsm)
{
	if (!fsm)
		return false;
	if ((unsigned int)fsm->state >= (unsigned int)RTKFXS_ST_COUNT)
		return false;
	if (fsm->linefeed != fxs_lf_map[fsm->state])
		return false;
	if (fsm->state == RTKFXS_ST_RINGING &&
	    !fxs_ring_arg_valid(fsm->ring_limit_ms))
		return false;
	return true;
}

static bool fxs_cadence_sum_ok(uint32_t on1, uint32_t off1,
			       uint32_t on2, uint32_t off2, uint32_t *sum_out)
{
	uint64_t total = (uint64_t)on1 + (uint64_t)off1 +
			 (uint64_t)on2 + (uint64_t)off2;

	if (total == 0ULL || total > FXS_MAX_CADENCE_MS)
		return false;
	if (sum_out)
		*sum_out = (uint32_t)total;
	return true;
}

bool fxs_cadence_valid(const struct fxs_ring_cadence *cad)
{
	if (!cad)
		return false;
	if (cad->freq_hz < RTKFXS_MIN_RING_FREQ_HZ ||
	    cad->freq_hz > RTKFXS_MAX_RING_FREQ_HZ)
		return false;
	if (cad->on1_ms == 0U)
		return false;
	return fxs_cadence_sum_ok(cad->on1_ms, cad->off1_ms,
				  cad->on2_ms, cad->off2_ms, NULL);
}

static bool fxs_freq_supported(uint32_t freq_hz)
{
	return freq_hz == 400U || freq_hz == 1000U;
}

bool fxs_tone_profile_valid(const struct fxs_tone_profile *prof)
{
	if (!prof || !fxs_freq_supported(prof->freq1_hz))
		return false;
	if (prof->freq2_hz != 0U && !fxs_freq_supported(prof->freq2_hz))
		return false;
	if (prof->default_peak_amp > FXS_MAX_PEAK_AMP)
		return false;
	if (prof->on1_ms == 0U)
		return prof->off1_ms == 0U && prof->on2_ms == 0U &&
		       prof->off2_ms == 0U;
	return fxs_cadence_sum_ok(prof->on1_ms, prof->off1_ms,
				  prof->on2_ms, prof->off2_ms, NULL);
}

bool fxs_tone_is_active_ms(const struct fxs_tone_profile *prof,
			   uint32_t elapsed_ms)
{
	uint32_t cycle = 0U;
	uint32_t pos;

	if (!fxs_tone_profile_valid(prof))
		return false;
	if (prof->on1_ms == 0U)
		return true;
	(void)fxs_cadence_sum_ok(prof->on1_ms, prof->off1_ms,
				 prof->on2_ms, prof->off2_ms, &cycle);
	pos = elapsed_ms % cycle;
	if (pos < prof->on1_ms)
		return true;
	if (pos < prof->on1_ms + prof->off1_ms)
		return false;
	return prof->on2_ms > 0U &&
	       pos < prof->on1_ms + prof->off1_ms + prof->on2_ms;
}

static int16_t fxs_lut_q14(uint32_t freq_hz, uint32_t sample_idx)
{
	if (freq_hz == 400U)
		return fxs_q14_sin_400hz[sample_idx % 20U];
	return fxs_q14_sin_1000hz[sample_idx % 8U];
}

static int16_t fxs_sample_q14(const struct fxs_tone_profile *prof,
			      uint32_t sample_idx, uint16_t peak_amp)
{
	int32_t q14 = fxs_lut_q14(prof->freq1_hz, sample_idx);

	if (prof->freq2_hz != 0U)
		q14 = (q14 + (int32_t)fxs_lut_q14(prof->freq2_hz,
						  sample_idx)) / 2;
	return (int16_t)((q14 * (int32_t)peak_amp) / FXS_Q14_SCALE);
}

int fxs_pcm_gen_tone_s16(int16_t *out, uint32_t sample_count,
			 uint32_t start_sample,
			 const struct fxs_tone_profile *prof,
			 uint16_t peak_amp)
{
	uint32_t i;
	uint32_t cycle_ms = 0U;
	uint32_t cycle_samples = 0U;

	if (!out || !fxs_tone_profile_valid(prof) ||
	    peak_amp > FXS_MAX_PEAK_AMP)
		return FXS_FSM_ERR_INVAL;

	if (prof->on1_ms > 0U) {
		(void)fxs_cadence_sum_ok(prof->on1_ms, prof->off1_ms,
					 prof->on2_ms, prof->off2_ms,
					 &cycle_ms);
		cycle_samples = cycle_ms * FXS_SAMPLES_PER_MS;
	}

	for (i = 0U; i < sample_count; i++) {
		uint32_t idx = start_sample + i;
		bool on = true;

		if (cycle_samples > 0U)
			on = fxs_tone_is_active_ms(
				prof, (idx % cycle_samples) / FXS_SAMPLES_PER_MS);
		out[i] = on ? fxs_sample_q14(prof, idx, peak_amp) : 0;
	}
	return FXS_FSM_OK;
}
