/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Explicit, deterministic safety state machine for DG-GR6011 /dev/rtkfxs0.
 * Zero scattered booleans; every safety limit enforced centrally.
 */

#ifndef _RTL9603D_FXS_FSM_H
#define _RTL9603D_FXS_FSM_H

#include <stdbool.h>
#include <stdint.h>

#include "../../include/uapi/linux/rtkfxs.h"

enum fxs_fsm_event {
	FXS_EVT_PROBE_START = 0,
	FXS_EVT_PROBE_OK = 1,
	FXS_EVT_CAL_OK = 2,
	FXS_EVT_OFF_HOOK = 3,
	FXS_EVT_ON_HOOK = 4,
	FXS_EVT_DIALTONE_ON = 5,
	FXS_EVT_CONNECT = 6,
	FXS_EVT_RING_START = 7,
	FXS_EVT_RING_STOP = 8,
	FXS_EVT_FAULT = 9,
	FXS_EVT_DISABLE = 10,
	FXS_EVT_RECOVER = 11,
	FXS_EVT_TICK = 12,
	FXS_EVT_COUNT = 13,
};

enum fxs_fsm_rc {
	FXS_FSM_OK = 0,
	FXS_FSM_ERR_INVAL = -22,
	FXS_FSM_ERR_REJECT = -1,
	FXS_FSM_ERR_TIMEOUT = -110,
};

struct fxs_fsm {
	enum rtkfxs_state state;
	enum rtkfxs_linefeed linefeed;
	enum rtkfxs_fault_code fault_code;
	uint32_t state_enter_ms;
	uint32_t ring_limit_ms;
};

void fxs_fsm_init(struct fxs_fsm *fsm, uint32_t now_ms);
enum fxs_fsm_rc fxs_fsm_step(struct fxs_fsm *fsm, enum fxs_fsm_event ev,
			     uint32_t now_ms, uint32_t arg_ms);
const char *fxs_fsm_state_name(enum rtkfxs_state st);
bool fxs_fsm_valid(const struct fxs_fsm *fsm);

#endif /* _RTL9603D_FXS_FSM_H */
