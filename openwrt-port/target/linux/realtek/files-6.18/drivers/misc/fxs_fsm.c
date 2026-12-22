// SPDX-License-Identifier: GPL-2.0-only
/*
 * Explicit table-driven FXS safety FSM for DG-GR6011 /dev/rtkfxs0.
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

#define FXS_T(st)	((uint8_t)((st) + 1U))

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
