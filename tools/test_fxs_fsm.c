// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "../openwrt-port/target/linux/realtek/files-6.18/drivers/misc/fxs_fsm.h"

#define TEST_PI			3.14159265358979323846
#define TEST_TONE_SAMPLES	800U	/* 100 ms @ 8 kHz */
#define TEST_SOAK_SAMPLES	1000000U
#define TEST_SOAK_CHUNK		800U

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

static double dft_permille(const int16_t *buf, uint32_t count, uint32_t freq_hz)
{
	double re = 0.0;
	double im = 0.0;
	double tot = 0.0;
	double bin_e;
	uint32_t i;

	for (i = 0U; i < count; i++) {
		double s = (double)buf[i];
		double ang = (2.0 * TEST_PI * (double)freq_hz * (double)i) /
			     (double)RTKFXS_SAMPLE_RATE_HZ;

		re += s * cos(ang);
		im += s * sin(ang);
		tot += s * s;
	}
	if (tot <= 0.0)
		return 0.0;
	bin_e = (2.0 * (re * re + im * im)) / (double)count;
	return (1000.0 * bin_e) / tot;
}

static void test_presets_and_cadences(void)
{
	struct fxs_ring_cadence bad_cad = { 10U, 400U, 200U, 400U, 2000U };
	struct fxs_tone_profile bad_prof = {
		"bad", 777U, 0U, 0U, 0U, 0U, 0U, 4096U
	};

	assert(fxs_cadence_valid(&fxs_cadence_india_ring));
	assert(fxs_cadence_india_ring.freq_hz == 25U);
	assert(!fxs_cadence_valid(&bad_cad));
	assert(!fxs_cadence_valid(NULL));

	assert(fxs_tone_profile_valid(&fxs_tone_india_dial));
	assert(fxs_tone_profile_valid(&fxs_tone_india_busy));
	assert(fxs_tone_profile_valid(&fxs_tone_india_ringback));
	assert(fxs_tone_profile_valid(&fxs_tone_india_congestion));
	assert(fxs_tone_profile_valid(&fxs_tone_bench_1khz));
	assert(!fxs_tone_profile_valid(&bad_prof));

	/* Ringback 400/200/400/2000 ms */
	assert(fxs_tone_is_active_ms(&fxs_tone_india_ringback, 0U));
	assert(fxs_tone_is_active_ms(&fxs_tone_india_ringback, 399U));
	assert(!fxs_tone_is_active_ms(&fxs_tone_india_ringback, 400U));
	assert(!fxs_tone_is_active_ms(&fxs_tone_india_ringback, 599U));
	assert(fxs_tone_is_active_ms(&fxs_tone_india_ringback, 600U));
	assert(fxs_tone_is_active_ms(&fxs_tone_india_ringback, 999U));
	assert(!fxs_tone_is_active_ms(&fxs_tone_india_ringback, 1000U));
	assert(!fxs_tone_is_active_ms(&fxs_tone_india_ringback, 2999U));
	assert(fxs_tone_is_active_ms(&fxs_tone_india_ringback, 3000U));

	/* Busy 750/750 ms & Congestion 250/250 ms */
	assert(fxs_tone_is_active_ms(&fxs_tone_india_busy, 749U));
	assert(!fxs_tone_is_active_ms(&fxs_tone_india_busy, 750U));
	assert(fxs_tone_is_active_ms(&fxs_tone_india_busy, 1500U));
	assert(fxs_tone_is_active_ms(&fxs_tone_india_congestion, 249U));
	assert(!fxs_tone_is_active_ms(&fxs_tone_india_congestion, 250U));
}

static void test_tone_generator_and_soak(void)
{
	static int16_t buf[TEST_TONE_SAMPLES];
	const struct fxs_tone_profile dual = {
		"dual", 400U, 1000U, 0U, 0U, 0U, 0U, 32767U
	};
	double pm400;
	double pm1000;
	uint32_t off;
	uint32_t i;

	assert(fxs_pcm_gen_tone_s16(buf, TEST_TONE_SAMPLES, 0U,
				    &fxs_tone_india_dial, 4096U) == FXS_FSM_OK);
	pm400 = dft_permille(buf, TEST_TONE_SAMPLES, 400U);
	assert(pm400 >= 990.0);

	assert(fxs_pcm_gen_tone_s16(buf, TEST_TONE_SAMPLES, 0U,
				    &fxs_tone_bench_1khz, 8192U) == FXS_FSM_OK);
	pm1000 = dft_permille(buf, TEST_TONE_SAMPLES, 1000U);
	assert(pm1000 >= 995.0);

	/* Off-cadence silence check (ringback at 1000..1100 ms must be all 0) */
	assert(fxs_pcm_gen_tone_s16(buf, TEST_TONE_SAMPLES, 8000U,
				    &fxs_tone_india_ringback, 4096U) ==
	       FXS_FSM_OK);
	for (i = 0U; i < TEST_TONE_SAMPLES; i++)
		assert(buf[i] == 0);

	/* Invalid peak rejected */
	assert(fxs_pcm_gen_tone_s16(buf, 80U, 0U, &fxs_tone_india_dial,
				    32768U) == FXS_FSM_ERR_INVAL);

	/* Dual-tone max amplitude soak: 1,000,000 samples, zero overflow */
	for (off = 0U; off < TEST_SOAK_SAMPLES; off += TEST_SOAK_CHUNK) {
		assert(fxs_pcm_gen_tone_s16(buf, TEST_SOAK_CHUNK, off,
					    &dual, 32767U) == FXS_FSM_OK);
		for (i = 0U; i < TEST_SOAK_CHUNK; i++)
			assert(buf[i] >= -32767);
	}
	printf("test_fxs_fsm: tones OK (400Hz=%.2fpm 1kHz=%.2fpm soak=%u samples)\n",
	       pm400, pm1000, TEST_SOAK_SAMPLES);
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

	assert(fxs_fsm_step(&fsm, FXS_EVT_DISABLE, now + 1U, 0U) == FXS_FSM_OK);
	assert(fsm.state == RTKFXS_ST_DISABLED);
	printf("test_fxs_fsm: 200000 fuzz iterations (seed=0x%08x) PASSED\n",
	       seed);
}

int main(void)
{
	test_directed_safety();
	test_presets_and_cadences();
	test_tone_generator_and_soak();
	test_fuzz_200k();
	printf("test_fxs_fsm: ALL CHECKS PASSED\n");
	return 0;
}
