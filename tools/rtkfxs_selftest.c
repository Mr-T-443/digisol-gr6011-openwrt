// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal dependency-free C11 userspace selftest CLI for /dev/rtkfxs0.
 *
 * Usage:
 *   rtkfxs_selftest [-d /dev/rtkfxs0] --status
 *   rtkfxs_selftest [-d /dev/rtkfxs0] --loopback
 *   rtkfxs_selftest [-d /dev/rtkfxs0] --watch
 *   rtkfxs_selftest [-d /dev/rtkfxs0] --ring-test
 *
 * Safety:
 *   - --ring-test refuses to start unless state == RTKFXS_ST_IDLE, runs at most
 *     one 1 s ON / 2 s OFF cycle (hard-capped <= 3000 ms), stops immediately on
 *     OFF_HOOK, FAULT, RING_DONE, or SIGINT/SIGTERM, and always sends enable=0.
 *   - Zero SIP credentials, zero firmware blobs, zero device-specific IDs.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "../openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux/rtkfxs.h"

#define RTKFXS_DEFAULT_DEV		"/dev/rtkfxs0"
#define RTKFXS_LOOPBACK_TONE_HZ		1000U
#define RTKFXS_LOOPBACK_PEAK_AMP	8192U
#define RTKFXS_LOOPBACK_PASS_PM		995U
#define RTKFXS_RING_TEST_MAX_MS		3000U
#define RTKFXS_WATCH_POLL_MS		250
#define RTKFXS_RING_POLL_SLICE_MS	100

enum rtkfxs_cli_mode {
	CLI_MODE_NONE = 0,
	CLI_MODE_STATUS,
	CLI_MODE_LOOPBACK,
	CLI_MODE_WATCH,
	CLI_MODE_RING_TEST,
};

struct rtkfxs_io_ops {
	void *ctx;
	int (*open_dev)(void *ctx, const char *path, int flags);
	int (*close_dev)(void *ctx, int fd);
	int (*ioctl_dev)(void *ctx, int fd, unsigned long req, void *arg);
	int (*poll_dev)(void *ctx, struct pollfd *pfd, int timeout_ms);
	uint32_t (*now_ms)(void *ctx);
	int (*should_stop)(void *ctx);
};

struct rtkfxs_ctx {
	const struct rtkfxs_io_ops *ops;
	const char *dev_path;
	int fd;
	FILE *out;
	FILE *err;
};

#ifndef RTKFXS_SELFTEST_UNIT
static volatile sig_atomic_t g_fxs_stop;

static void fxs_on_signal(int sig)
{
	(void)sig;
	g_fxs_stop = 1;
}

static int fxs_install_signals(void)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = fxs_on_signal;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0; /* interrupt poll() cleanly on SIGINT/SIGTERM */
	if (sigaction(SIGINT, &sa, NULL) != 0)
		return -1;
	if (sigaction(SIGTERM, &sa, NULL) != 0)
		return -1;
	return 0;
}

static int posix_open_dev(void *ctx, const char *path, int flags)
{
	(void)ctx;
	return open(path, flags);
}

static int posix_close_dev(void *ctx, int fd)
{
	(void)ctx;
	return close(fd);
}

static int posix_ioctl_dev(void *ctx, int fd, unsigned long req, void *arg)
{
	(void)ctx;
	return ioctl(fd, req, arg);
}

static int posix_poll_dev(void *ctx, struct pollfd *pfd, int timeout_ms)
{
	(void)ctx;
	return poll(pfd, 1U, timeout_ms);
}

static uint32_t posix_now_ms(void *ctx)
{
	struct timespec ts;

	(void)ctx;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
		return 0U;
	return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL +
			  (uint64_t)ts.tv_nsec / 1000000ULL);
}

static int posix_should_stop(void *ctx)
{
	(void)ctx;
	return (int)g_fxs_stop;
}

static const struct rtkfxs_io_ops g_posix_ops = {
	.ctx = NULL,
	.open_dev = posix_open_dev,
	.close_dev = posix_close_dev,
	.ioctl_dev = posix_ioctl_dev,
	.poll_dev = posix_poll_dev,
	.now_ms = posix_now_ms,
	.should_stop = posix_should_stop,
};
#endif

static const char *fxs_state_name(uint32_t st)
{
	static const char *const names[] = {
		"DISABLED", "PROBING", "CALIBRATING", "IDLE",
		"OFFHOOK", "DIALTONE", "CONNECTED", "RINGING", "FAULT",
	};

	if (st < (uint32_t)(sizeof(names) / sizeof(names[0])))
		return names[st];
	return "UNKNOWN";
}

static const char *fxs_linefeed_name(uint32_t lf)
{
	static const char *const names[] = {
		"DISABLED", "STANDBY", "ACTIVE", "RINGING",
	};

	if (lf < (uint32_t)(sizeof(names) / sizeof(names[0])))
		return names[lf];
	return "UNKNOWN";
}

static const char *fxs_fault_name(uint32_t flt)
{
	static const char *const names[] = {
		"NONE", "CAL_TIMEOUT", "DCDC", "THERMAL", "SPI_IO", "DMA",
	};

	if (flt < (uint32_t)(sizeof(names) / sizeof(names[0])))
		return names[flt];
	return "UNKNOWN";
}

static const char *fxs_event_name(uint32_t ev)
{
	static const char *const names[] = {
		"NONE", "ON_HOOK", "OFF_HOOK", "HOOK_FLASH",
		"DTMF", "FAULT", "RING_DONE", "CAL_DONE",
	};

	if (ev < (uint32_t)(sizeof(names) / sizeof(names[0])))
		return names[ev];
	return "UNKNOWN";
}

static const char *fxs_hook_hint(uint32_t st)
{
	if (st == (uint32_t)RTKFXS_ST_OFFHOOK ||
	    st == (uint32_t)RTKFXS_ST_DIALTONE ||
	    st == (uint32_t)RTKFXS_ST_CONNECTED)
		return "off-hook";
	if (st == (uint32_t)RTKFXS_ST_IDLE ||
	    st == (uint32_t)RTKFXS_ST_RINGING)
		return "on-hook";
	return "unknown";
}

static void fxs_report_errno(FILE *errf, const char *op,
			     const char *path, int err)
{
	const char *hint = strerror(err);

	switch (err) {
	case ENOENT:
		hint = "device node missing (driver not loaded or bound)";
		break;
	case ENODEV:
		hint = "FXS hardware unavailable or not initialized";
		break;
	case EBUSY:
		hint = "device busy (already opened by another process)";
		break;
	case EPERM:
	case EACCES:
		hint = "permission denied or safety interlock refused";
		break;
	case ENOTTY:
		hint = "unsupported ioctl (UAPI/kernel mismatch)";
		break;
	default:
		break;
	}
	(void)fprintf(errf, "rtkfxs_selftest: %s %s failed (%d): %s\n",
		      op, path, err, hint);
}

static int fxs_open(struct rtkfxs_ctx *c)
{
	int fd = c->ops->open_dev(c->ops->ctx, c->dev_path, O_RDWR | O_CLOEXEC);

	if (fd < 0) {
		fxs_report_errno(c->err, "open", c->dev_path, errno);
		return 1;
	}
	c->fd = fd;
	return 0;
}

static void fxs_close(struct rtkfxs_ctx *c)
{
	if (c->fd >= 0) {
		(void)c->ops->close_dev(c->ops->ctx, c->fd);
		c->fd = -1;
	}
}

static int fxs_ioctl(struct rtkfxs_ctx *c, const char *name,
		     unsigned long req, void *arg)
{
	if (c->ops->ioctl_dev(c->ops->ctx, c->fd, req, arg) < 0) {
		fxs_report_errno(c->err, name, c->dev_path, errno);
		return -1;
	}
	return 0;
}

static int fxs_cmd_status(struct rtkfxs_ctx *c)
{
	struct rtkfxs_status st;
	int fw_loaded;

	memset(&st, 0, sizeof(st));
	if (fxs_ioctl(c, "RTKFXS_IOC_GET_STATUS",
		      (unsigned long)RTKFXS_IOC_GET_STATUS, &st) != 0)
		return 1;

	fw_loaded = (st.fw_ver != 0U) ? 1 : 0;
	(void)fprintf(c->out,
		      "state=%s (%u) fw_loaded=%d linefeed=%s (%u) hook=%s fault=%s (%u)\n",
		      fxs_state_name(st.state), (unsigned int)st.state,
		      fw_loaded,
		      fxs_linefeed_name(st.linefeed),
		      (unsigned int)st.linefeed,
		      fxs_hook_hint(st.state),
		      fxs_fault_name(st.fault_code),
		      (unsigned int)st.fault_code);
	(void)fprintf(c->out,
		      "prod_id=0x%04x hw_rev=0x%04x fw_ver=0x%08x\n",
		      (unsigned int)st.prod_id, (unsigned int)st.hw_rev,
		      (unsigned int)st.fw_ver);
	(void)fprintf(c->out,
		      "io_mode_en=0x%08x sds_cfg=0x%08x\n",
		      (unsigned int)st.io_mode_en, (unsigned int)st.sds_cfg);
	(void)fprintf(c->out,
		      "rx_overruns=%u tx_underruns=%u dma_errors=%u\n",
		      (unsigned int)st.rx_overruns,
		      (unsigned int)st.tx_underruns,
		      (unsigned int)st.dma_errors);
	return 0;
}

static int fxs_cmd_loopback(struct rtkfxs_ctx *c)
{
	struct rtkfxs_selftest req;
	struct rtkfxs_selftest off;
	int pass;

	memset(&req, 0, sizeof(req));
	req.enable_loopback = 1U;
	req.tone_hz = RTKFXS_LOOPBACK_TONE_HZ;
	req.peak_amp = RTKFXS_LOOPBACK_PEAK_AMP;
	if (fxs_ioctl(c, "RTKFXS_IOC_SELF_TEST",
		      (unsigned long)RTKFXS_IOC_SELF_TEST, &req) != 0)
		return 1;

	memset(&off, 0, sizeof(off));
	(void)c->ops->ioctl_dev(c->ops->ctx, c->fd,
				(unsigned long)RTKFXS_IOC_SELF_TEST, &off);

	pass = (req.energy_share_pm >= RTKFXS_LOOPBACK_PASS_PM) ? 1 : 0;
	(void)fprintf(c->out,
		      "loopback=%s tone_hz=%u peak_amp=%u energy_share_pm=%u threshold_pm=%u\n",
		      pass ? "PASS" : "FAIL",
		      (unsigned int)req.tone_hz,
		      (unsigned int)req.peak_amp,
		      (unsigned int)req.energy_share_pm,
		      RTKFXS_LOOPBACK_PASS_PM);
	return pass ? 0 : 1;
}

static void fxs_print_event(FILE *outf, const struct rtkfxs_event *ev)
{
	char dtmf_ch = (ev->code >= 0x20U && ev->code <= 0x7eU) ?
		       (char)ev->code : '.';

	(void)fprintf(outf,
		      "event=%s (%u) ts_ms=%u off_hook=%u code=0x%02x ('%c')\n",
		      fxs_event_name(ev->type), (unsigned int)ev->type,
		      (unsigned int)ev->timestamp_ms,
		      (unsigned int)ev->off_hook,
		      (unsigned int)ev->code, dtmf_ch);
	(void)fflush(outf);
}

static int fxs_cmd_watch(struct rtkfxs_ctx *c)
{
	struct pollfd pfd;

	(void)fprintf(c->out, "watching %s for POLLPRI events (Ctrl-C to stop)\n",
		      c->dev_path);
	(void)fflush(c->out);

	while (!c->ops->should_stop(c->ops->ctx)) {
		int pr;

		pfd.fd = c->fd;
		pfd.events = POLLPRI;
		pfd.revents = 0;
		pr = c->ops->poll_dev(c->ops->ctx, &pfd, RTKFXS_WATCH_POLL_MS);
		if (pr < 0) {
			if (errno == EINTR)
				continue;
			fxs_report_errno(c->err, "poll", c->dev_path, errno);
			return 1;
		}
		if (pr == 0 || (pfd.revents & POLLPRI) == 0)
			continue;

		{
			struct rtkfxs_event ev;

			memset(&ev, 0, sizeof(ev));
			if (fxs_ioctl(c, "RTKFXS_IOC_GET_EVENT",
				      (unsigned long)RTKFXS_IOC_GET_EVENT,
				      &ev) != 0)
				return 1;
			fxs_print_event(c->out, &ev);
		}
	}
	return 0;
}

static void fxs_ring_stop(struct rtkfxs_ctx *c)
{
	struct rtkfxs_ring_req stop;

	memset(&stop, 0, sizeof(stop));
	stop.enable = 0U;
	(void)c->ops->ioctl_dev(c->ops->ctx, c->fd,
				(unsigned long)RTKFXS_IOC_SET_RING, &stop);
}

static int fxs_ring_check_event(struct rtkfxs_ctx *c, bool *stop_now,
				bool *faulted)
{
	struct rtkfxs_event ev;

	memset(&ev, 0, sizeof(ev));
	if (fxs_ioctl(c, "RTKFXS_IOC_GET_EVENT",
		      (unsigned long)RTKFXS_IOC_GET_EVENT, &ev) != 0) {
		*faulted = true;
		*stop_now = true;
		return 1;
	}
	fxs_print_event(c->out, &ev);
	if (ev.type == (uint32_t)RTKFXS_EV_OFF_HOOK ||
	    ev.type == (uint32_t)RTKFXS_EV_RING_DONE) {
		*stop_now = true;
	} else if (ev.type == (uint32_t)RTKFXS_EV_FAULT) {
		*faulted = true;
		*stop_now = true;
	}
	return 0;
}

static int fxs_ring_wait_loop(struct rtkfxs_ctx *c, uint32_t start_ms,
			      bool *faulted)
{
	bool stop_now = false;

	while (!stop_now && !c->ops->should_stop(c->ops->ctx)) {
		uint32_t elapsed = (uint32_t)(c->ops->now_ms(c->ops->ctx) -
					      start_ms);
		uint32_t rem;
		int slice;
		struct pollfd pfd;
		int pr;

		if (elapsed >= RTKFXS_RING_TEST_MAX_MS)
			break;
		rem = RTKFXS_RING_TEST_MAX_MS - elapsed;
		slice = (rem < (uint32_t)RTKFXS_RING_POLL_SLICE_MS) ?
			(int)rem : RTKFXS_RING_POLL_SLICE_MS;

		pfd.fd = c->fd;
		pfd.events = POLLPRI;
		pfd.revents = 0;
		pr = c->ops->poll_dev(c->ops->ctx, &pfd, slice);
		if (pr < 0) {
			if (errno == EINTR)
				continue;
			fxs_report_errno(c->err, "poll", c->dev_path, errno);
			*faulted = true;
			return 1;
		}
		if (pr > 0 && (pfd.revents & POLLPRI) != 0)
			(void)fxs_ring_check_event(c, &stop_now, faulted);
	}
	return *faulted ? 1 : 0;
}

static int fxs_cmd_ring_test(struct rtkfxs_ctx *c)
{
	struct rtkfxs_status st;
	struct rtkfxs_ring_req req;
	uint32_t start_ms;
	bool faulted = false;
	int rc;

	memset(&st, 0, sizeof(st));
	if (fxs_ioctl(c, "RTKFXS_IOC_GET_STATUS",
		      (unsigned long)RTKFXS_IOC_GET_STATUS, &st) != 0)
		return 1;
	if (st.state != (uint32_t)RTKFXS_ST_IDLE) {
		(void)fprintf(c->err,
			      "rtkfxs_selftest: refusing --ring-test in state %s (need IDLE)\n",
			      fxs_state_name(st.state));
		return 1;
	}

	memset(&req, 0, sizeof(req));
	req.enable = 1U;
	req.duration_ms = RTKFXS_RING_TEST_MAX_MS;
	req.freq_hz = RTKFXS_IN_RING_FREQ_HZ;
	req.cadence_on_ms = RTKFXS_IN_RING_ON_MS;
	req.cadence_off_ms = RTKFXS_IN_RING_OFF_MS;
	if (fxs_ioctl(c, "RTKFXS_IOC_SET_RING",
		      (unsigned long)RTKFXS_IOC_SET_RING, &req) != 0)
		return 1;

	start_ms = c->ops->now_ms(c->ops->ctx);
	rc = fxs_ring_wait_loop(c, start_ms, &faulted);
	fxs_ring_stop(c);
	(void)fprintf(c->out, "ring_test=%s max_ms=%u\n",
		      (rc == 0 && !faulted) ? "DONE" : "ABORTED",
		      RTKFXS_RING_TEST_MAX_MS);
	return rc;
}

#ifndef RTKFXS_SELFTEST_UNIT
static void fxs_usage(FILE *fp)
{
	(void)fprintf(fp,
		      "usage: rtkfxs_selftest [-d /dev/rtkfxs0] "
		      "<--status|--loopback|--watch|--ring-test>\n");
}
#endif

static int fxs_parse_mode_flag(const char *arg, enum rtkfxs_cli_mode *mode)
{
	enum rtkfxs_cli_mode next = CLI_MODE_NONE;

	if (strcmp(arg, "--status") == 0)
		next = CLI_MODE_STATUS;
	else if (strcmp(arg, "--loopback") == 0)
		next = CLI_MODE_LOOPBACK;
	else if (strcmp(arg, "--watch") == 0)
		next = CLI_MODE_WATCH;
	else if (strcmp(arg, "--ring-test") == 0)
		next = CLI_MODE_RING_TEST;
	else
		return -1;

	if (*mode != CLI_MODE_NONE)
		return -1;
	*mode = next;
	return 0;
}

static int fxs_parse_args(int argc, char **argv, const char **dev_path,
			  enum rtkfxs_cli_mode *mode)
{
	int i;

	*dev_path = RTKFXS_DEFAULT_DEV;
	*mode = CLI_MODE_NONE;
	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-h") == 0 ||
		    strcmp(argv[i], "--help") == 0)
			return 1;
		if ((strcmp(argv[i], "-d") == 0 ||
		     strcmp(argv[i], "--device") == 0) &&
		    i + 1 < argc) {
			*dev_path = argv[++i];
			continue;
		}
		if (fxs_parse_mode_flag(argv[i], mode) != 0)
			return -1;
	}
	return (*mode == CLI_MODE_NONE) ? -1 : 0;
}

static int fxs_dispatch(struct rtkfxs_ctx *c, enum rtkfxs_cli_mode mode)
{
	switch (mode) {
	case CLI_MODE_STATUS:
		return fxs_cmd_status(c);
	case CLI_MODE_LOOPBACK:
		return fxs_cmd_loopback(c);
	case CLI_MODE_WATCH:
		return fxs_cmd_watch(c);
	case CLI_MODE_RING_TEST:
		return fxs_cmd_ring_test(c);
	default:
		return 2;
	}
}

#ifndef RTKFXS_SELFTEST_UNIT
int main(int argc, char **argv)
{
	const char *dev_path = RTKFXS_DEFAULT_DEV;
	enum rtkfxs_cli_mode mode = CLI_MODE_NONE;
	struct rtkfxs_ctx ctx;
	int prc;
	int rc;

	prc = fxs_parse_args(argc, argv, &dev_path, &mode);
	if (prc > 0) {
		fxs_usage(stdout);
		return 0;
	}
	if (prc < 0) {
		fxs_usage(stderr);
		return 2;
	}

	g_fxs_stop = 0;
	if ((mode == CLI_MODE_WATCH || mode == CLI_MODE_RING_TEST) &&
	    fxs_install_signals() != 0) {
		(void)fprintf(stderr, "rtkfxs_selftest: sigaction failed: %s\n",
			      strerror(errno));
		return 1;
	}

	memset(&ctx, 0, sizeof(ctx));
	ctx.ops = &g_posix_ops;
	ctx.dev_path = dev_path;
	ctx.fd = -1;
	ctx.out = stdout;
	ctx.err = stderr;

	if (fxs_open(&ctx) != 0)
		return 1;
	rc = fxs_dispatch(&ctx, mode);
	fxs_close(&ctx);
	return rc;
}
#endif
