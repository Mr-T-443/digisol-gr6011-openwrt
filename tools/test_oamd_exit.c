// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host unit tests for oamd clean exit (OAM_DOWN before LLID drop) and the
 * bounded post-EV_REGISTERED grace window for delayed first OLT Info PDUs.
 *
 * Build & run with gcc and clang using -std=c11 -O2 -Wall -Wextra -Werror
 * and -fsanitize=address,undefined, linking disc, pdu, link, status, cfg,
 * and oui sources from openwrt-port/package/oamd/src.
 */
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include "rtl9603d_epon.h"

enum {
	EV_OAM_DOWN = 1,
	EV_OAM_UP,
	EV_REG_DROP,
	EV_REG_START,
};

static int g_ioctl_log[8];
static int g_ioctl_n;

static void record_ioctl(int ev)
{
	if (g_ioctl_n < 8)
		g_ioctl_log[g_ioctl_n++] = ev;
}

static int fake_ioctl(int fd, unsigned long req, void *arg)
{
	(void)fd;
	if (req == RTL9603D_EPON_IOC_OAM_CTRL) {
		const struct rtl9603d_epon_oam_arg *a = arg;

		record_ioctl((a->what == RTL9603D_EPON_OAM_DOWN) ? EV_OAM_DOWN : -1);
		return 0;
	}
	if (req == RTL9603D_EPON_IOC_LLID_SET) {
		const struct rtl9603d_epon_llid_arg *a = arg;

		record_ioctl(a->valid ? -2 : EV_REG_DROP);
		return 0;
	}
	if (req == RTL9603D_EPON_IOC_LLID_GET) {
		((struct rtl9603d_epon_llid_arg *)arg)->valid = 1;
		return 0;
	}
	if (req == RTL9603D_EPON_IOC_STATUS) {
		memset(arg, 0, sizeof(struct rtl9603d_epon_status));
		return 0;
	}
	return -1;
}

#define ioctl fake_ioctl
#define main unused_daemon_main
#include "drv.c"
#include "main.c"
#undef main
#undef ioctl

static int g_hw_log[16];
static int g_hw_n;
static int g_tx_n;
static int g_reg_n;

static void reset_logs(void)
{
	memset(g_hw_log, 0, sizeof(g_hw_log));
	memset(g_ioctl_log, 0, sizeof(g_ioctl_log));
	g_hw_n = 0;
	g_ioctl_n = 0;
	g_tx_n = 0;
	g_reg_n = 0;
}

static void record_hw(int ev)
{
	if (g_hw_n < 16)
		g_hw_log[g_hw_n++] = ev;
}

static int mock_send(void *ctx, unsigned idx, const uint8_t *frame, uint32_t len)
{
	(void)ctx;
	assert(idx == 0U && frame && len >= OAM_HDR_LEN);
	g_tx_n++;
	return 0;
}

static int mock_reg_start(void *ctx, unsigned idx, const uint8_t mac[6])
{
	(void)ctx;
	assert(idx == 0U && mac);
	g_reg_n++;
	record_hw(EV_REG_START);
	return 0;
}

static int mock_reg_drop(void *ctx, unsigned idx)
{
	(void)ctx;
	assert(idx == 0U);
	record_hw(EV_REG_DROP);
	return 0;
}

static int mock_loopback(void *ctx, unsigned idx, int on)
{
	(void)ctx;
	(void)on;
	assert(idx == 0U);
	return 0;
}

static int mock_oam_up(void *ctx, unsigned idx, int up)
{
	(void)ctx;
	assert(idx == 0U);
	record_hw(up ? EV_OAM_UP : EV_OAM_DOWN);
	return 0;
}

static const struct oam_hw k_mock_hw = {
	.send = mock_send,
	.reg_start = mock_reg_start,
	.reg_drop = mock_reg_drop,
	.loopback = mock_loopback,
	.oam_up = mock_oam_up,
};

static void setup_session(uint32_t now, const struct oam_hw *hw)
{
	static const uint8_t mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };
	struct oam_info local = {
		.version = 0x01,
		.revision = 1,
		.pdu_size = OAM_MAX_PDU_SIZE,
		.config = OAM_CFG_LOOPBACK | OAM_CFG_VARS,
	};

	reset_logs();
	g_active = 1;
	g_now = now;
	memcpy(g_cfg.mac, mac, sizeof(mac));
	oam_link_init(&g_link, 0U, mac, &local, hw);
	oam_link_los(&g_link, 0, now);
}

static uint32_t build_olt_info(uint8_t *buf, uint16_t flags)
{
	static const uint8_t olt_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 };
	struct oam_info peer = {
		.version = 0x01,
		.revision = 1,
		.pdu_size = OAM_MAX_PDU_SIZE,
		.config = OAM_CFG_ACTIVE | OAM_CFG_LOOPBACK,
	};
	uint32_t len;

	len = oam_put_hdr(buf, olt_mac, flags, OAM_CODE_INFO);
	oam_put_info(buf + len, OAM_TLV_LOCAL, &peer);
	len += OAM_INFO_TLV_LEN;
	buf[len++] = OAM_TLV_END;
	return oam_pad(buf, len, OAM_MIN_FRAME);
}

static void tick_range(uint32_t start, uint32_t end_excl, uint32_t step)
{
	uint32_t elapsed = 0;
	uint32_t span = end_excl - start;

	while (elapsed < span) {
		g_now = start + elapsed;
		oam_link_tick(&g_link, g_now);
		elapsed += step;
	}
}

static void test_shutdown_emits_oam_down_before_reg_drop(void)
{
	setup_session(0U, &k_mock_hw);
	g_link.up = 1;
	shutdown_link();
	assert(g_link.up == 0);
	assert(g_hw_n == 2);
	assert(g_hw_log[0] == EV_OAM_DOWN);
	assert(g_hw_log[1] == EV_REG_DROP);

	/* Even when g_link.up is 0, active shutdown still clears kernel oam_up. */
	setup_session(0U, &k_mock_hw);
	g_link.up = 0;
	shutdown_link();
	assert(g_hw_n == 2);
	assert(g_hw_log[0] == EV_OAM_DOWN);
	assert(g_hw_log[1] == EV_REG_DROP);

	/* Inactive or unknown state must not touch kernel oam_up or LLID. */
	reset_logs();
	g_active = 0;
	shutdown_link();
	g_active = -1;
	shutdown_link();
	assert(g_hw_n == 0);

	/* Production g_hw_ops emits OAM_DOWN ioctl before LLID clear ioctl. */
	drv_fd = 42;
	setup_session(0U, &g_hw_ops);
	g_link.up = 1;
	shutdown_link();
	assert(g_ioctl_n == 2);
	assert(g_ioctl_log[0] == EV_OAM_DOWN);
	assert(g_ioctl_log[1] == EV_REG_DROP);
}

static void test_ev_registered_grace_delays_retry(void)
{
	uint8_t frame[OAM_MIN_FRAME];
	uint32_t flen;

	setup_session(0U, &k_mock_hw);
	tick_range(0U, 1050U, 50U);
	assert(g_reg_n == 1);

	/* EV_REGISTERED arrives after first try; normal 3 s retries at 4 s, 7 s,
	 * and 10 s must all be suppressed while waiting for first OLT Info. */
	g_now = 1500U;
	line_event(0U, RTL9603D_EPON_EV_REGISTERED);
	tick_range(1500U, 6000U, 50U);
	assert(g_reg_n == 1);

	/* Delayed first Info PDU arrives 4.5 s after EV_REGISTERED. */
	g_now = 6000U;
	flen = build_olt_info(frame, OAM_F_LOCAL_STABLE);
	oam_link_rx(&g_link, frame, flen, g_now);
	assert(oam_disc_done(&g_link.disc));
	assert(g_hw_log[0] == EV_REG_START);
	assert(g_hw_log[1] == EV_OAM_UP);
	assert(g_reg_n == 1);
	assert(g_tx_n == 1);
}

static void test_ev_registered_grace_wraparound_and_expiry(void)
{
	uint32_t base = UINT32_MAX - 500U;

	/* Grace before first register try across uint32_t wraparound. */
	setup_session(base, &k_mock_hw);
	g_now = base;
	line_event(0U, RTL9603D_EPON_EV_REGISTERED);
	tick_range(base, base + 10000U, 50U);
	assert(g_reg_n == 0);
	g_now = base + 10000U;
	oam_link_tick(&g_link, g_now);
	assert(g_reg_n == 1);

	/* Grace after first try across wrap; duplicate EV_REGISTERED must not
	 * extend the deadline, and stale registration recovers at expiry. */
	base = UINT32_MAX - 1500U;
	setup_session(base, &k_mock_hw);
	tick_range(base, base + 1050U, 50U);
	assert(g_reg_n == 1);
	g_now = base + 1300U;
	line_event(0U, RTL9603D_EPON_EV_REGISTERED);
	tick_range(base + 1300U, base + 6300U, 50U);
	assert(g_reg_n == 1);
	g_now = base + 6300U;
	line_event(0U, RTL9603D_EPON_EV_REGISTERED);
	tick_range(base + 6300U, base + 11300U, 50U);
	assert(g_reg_n == 1);
	g_now = base + 11300U;
	oam_link_tick(&g_link, g_now);
	assert(g_reg_n == 2);

	/* Normal 3 s retry cadence resumes after grace expiry. */
	tick_range(base + 11300U, base + 14300U, 50U);
	assert(g_reg_n == 2);
	g_now = base + 14300U;
	oam_link_tick(&g_link, g_now);
	assert(g_reg_n == 3);
}

static void test_dereg_and_los_clear_grace(void)
{
	setup_session(0U, &k_mock_hw);
	g_now = 100U;
	line_event(0U, RTL9603D_EPON_EV_REGISTERED);
	tick_range(100U, 2000U, 50U);
	assert(g_reg_n == 0);

	/* Deregistration clears grace so normal 1 s retry fires promptly. */
	g_now = 2000U;
	line_event(0U, RTL9603D_EPON_EV_DEREGISTERED);
	tick_range(2000U, 3000U, 50U);
	assert(g_reg_n == 0);
	g_now = 3000U;
	oam_link_tick(&g_link, g_now);
	assert(g_reg_n == 1);

	/* LOS followed by signal also clears any active grace window. */
	g_now = 3500U;
	line_event(0U, RTL9603D_EPON_EV_REGISTERED);
	g_now = 4000U;
	line_event(0U, RTL9603D_EPON_EV_LOS);
	g_now = 4100U;
	line_event(0U, RTL9603D_EPON_EV_SIGNAL);
	tick_range(4100U, 5100U, 50U);
	assert(g_reg_n == 1);
	g_now = 5100U;
	oam_link_tick(&g_link, g_now);
	assert(g_reg_n == 2);
}

int main(void)
{
	test_shutdown_emits_oam_down_before_reg_drop();
	test_ev_registered_grace_delays_retry();
	test_ev_registered_grace_wraparound_and_expiry();
	test_dereg_and_los_clear_grace();
	puts("PASS: test_oamd_exit");
	return 0;
}
