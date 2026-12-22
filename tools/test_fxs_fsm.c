// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <stdint.h>

#include "../openwrt-port/target/linux/realtek/files-6.18/drivers/misc/fxs_fsm.h"

static uint32_t xorshift32(uint32_t *state)
{
	uint32_t x = *state;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return x;
}

static void test_directed_safety(void)
{
	struct fxs_fsm fsm;

	/* Cal timeout across uint32_t rollover */
	fxs_fsm_init(&fsm, 0xfffffffbU);
	assert(fxs_fsm_step(&fsm, FXS_EVT_PROBE_START, 0xfffffffcU, 0U) ==
	       FXS_FSM_OK);
	assert(fxs_fsm_step(&fsm, FXS_EVT_PROBE_OK, 0xfffffffdU, 0U) ==
	       FXS_FSM_OK);
	assert(fxs_fsm_step(&fsm, FXS_EVT_TICK,
			    0xfffffffdU + 4999U, 0U) == FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_CALIBRATING);
	assert(fxs_fsm_step(&fsm, FXS_EVT_TICK,
			    0xfffffffdU + 5000U, 0U) == FXS_FSM_ERR_TIMEOUT);
	assert(fsm.state == RTKFXS_ST_FAULT);
	assert(fsm.linefeed == RTKFXS_LF_DISABLED);
	assert(fsm.fault_code == RTKFXS_FLT_CAL_TIMEOUT);

	/* Recover from FAULT -> DISABLED -> IDLE */
	assert(fxs_fsm_step(&fsm, FXS_EVT_RING_START, 6000U, 1000U) ==
	       FXS_FSM_ERR_REJECT);
	assert(fxs_fsm_step(&fsm, FXS_EVT_RECOVER, 6001U, 0U) == FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_DISABLED);
	assert(fxs_fsm_step(&fsm, FXS_EVT_PROBE_START, 6002U, 0U) == FXS_FSM_OK);
	assert(fxs_fsm_step(&fsm, FXS_EVT_PROBE_OK, 6003U, 0U) == FXS_FSM_OK);
	assert(fxs_fsm_step(&fsm, FXS_EVT_CAL_OK, 6100U, 0U) == FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_IDLE && fsm.linefeed == RTKFXS_LF_STANDBY);

	/* Hard ring burst cap (>10000 ms rejected; 10000 ms auto-stops across wrap) */
	assert(fxs_fsm_step(&fsm, FXS_EVT_RING_START, 0xfffffff0U, 10001U) ==
	       FXS_FSM_ERR_INVAL);
	assert(fxs_fsm_step(&fsm, FXS_EVT_RING_START, 0xfffffff0U, 0U) ==
	       FXS_FSM_ERR_INVAL);
	assert(fxs_fsm_step(&fsm, FXS_EVT_RING_START, 0xfffffff0U, 10000U) ==
	       FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_RINGING);
	assert(fxs_fsm_step(&fsm, FXS_EVT_TICK, 0xfffffff0U + 9999U, 0U) ==
	       FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_RINGING);
	assert(fxs_fsm_step(&fsm, FXS_EVT_TICK, 0xfffffff0U + 10000U, 0U) ==
	       FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_IDLE && fsm.linefeed == RTKFXS_LF_STANDBY);

	/* Instant ring-trip + forbid RINGING when OFFHOOK/DIALTONE/CONNECTED */
	assert(fxs_fsm_step(&fsm, FXS_EVT_RING_START, 100U, 5000U) == FXS_FSM_OK);
	assert(fxs_fsm_step(&fsm, FXS_EVT_OFF_HOOK, 250U, 0U) == FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_CONNECTED);
	assert(fsm.linefeed == RTKFXS_LF_ACTIVE);
	assert(fxs_fsm_step(&fsm, FXS_EVT_RING_START, 300U, 2000U) ==
	       FXS_FSM_ERR_REJECT);
	assert(fxs_fsm_step(&fsm, FXS_EVT_ON_HOOK, 400U, 0U) == FXS_FSM_OK);
	assert(fxs_fsm_step(&fsm, FXS_EVT_OFF_HOOK, 500U, 0U) == FXS_FSM_OK);
	assert(fxs_fsm_step(&fsm, FXS_EVT_RING_START, 510U, 2000U) ==
	       FXS_FSM_ERR_REJECT);
	assert(fxs_fsm_step(&fsm, FXS_EVT_DIALTONE_ON, 520U, 0U) == FXS_FSM_OK);
	assert(fxs_fsm_step(&fsm, FXS_EVT_RING_START, 530U, 2000U) ==
	       FXS_FSM_ERR_REJECT);

	/* Invalid inputs do not mutate state */
	assert(fxs_fsm_step(&fsm, (enum fxs_fsm_event)99, 600U, 0U) ==
	       FXS_FSM_ERR_INVAL);
	assert(fsm.state == RTKFXS_ST_DIALTONE);
	assert(fxs_fsm_step(NULL, FXS_EVT_TICK, 600U, 0U) == FXS_FSM_ERR_INVAL);
}

static void test_fuzz_200k(void)
{
	const uint32_t seed = 0x96032000U;
	uint32_t rng = seed;
	uint32_t now = 0xffffff00U;
	struct fxs_fsm fsm;
	unsigned int i;
	unsigned int visited[RTKFXS_ST_COUNT] = { 0 };

	fxs_fsm_init(&fsm, now);
	for (i = 0U; i < 200000U; i++) {
		enum fxs_fsm_event ev =
			(enum fxs_fsm_event)(xorshift32(&rng) % (FXS_EVT_COUNT + 2U));
		uint32_t dt = xorshift32(&rng) % 6000U;
		uint32_t arg = xorshift32(&rng) % 15000U;
		enum rtkfxs_state prev = fsm.state;
		enum fxs_fsm_rc rc;

		now += dt;
		rc = fxs_fsm_step(&fsm, ev, now, arg);
		assert(fxs_fsm_valid(&fsm));
		if (rc == FXS_FSM_ERR_INVAL || rc == FXS_FSM_ERR_REJECT)
			assert(fsm.state == prev);
		if (ev == FXS_EVT_RING_START &&
		    (prev == RTKFXS_ST_OFFHOOK || prev == RTKFXS_ST_DIALTONE ||
		     prev == RTKFXS_ST_CONNECTED))
			assert(fsm.state != RTKFXS_ST_RINGING);
		visited[fsm.state]++;
	}

	for (i = 0U; i < RTKFXS_ST_COUNT; i++)
		assert(visited[i] > 0U);

	/* Ensure recovery from any fuzzed state reaches DISABLED cleanly */
	assert(fxs_fsm_step(&fsm, FXS_EVT_DISABLE, now + 1U, 0U) == FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_DISABLED);
	printf("test_fxs_fsm: 200000 fuzz iterations (seed=0x%08x) PASSED\n",
	       seed);
}

int main(void)
{
	test_directed_safety();
	test_fuzz_200k();
	printf("test_fxs_fsm: ALL CHECKS PASSED\n");
	return 0;
}
