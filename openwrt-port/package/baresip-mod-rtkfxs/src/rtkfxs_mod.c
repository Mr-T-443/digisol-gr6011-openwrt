// SPDX-License-Identifier: GPL-2.0-only
/*
 * One FXS line, one account, one call. Dial digits then #.
 * Host check with installed baresip/libre headers (4.9):
 * cc -std=c11 -pthread -fsyntax-only $(pkg-config --cflags libbaresip libre) \
 *    -I<directory-containing-rtkfxs.h> rtkfxs_mod.c
 * Without these headers, build just the core and tools/test_baresip_rtkfxs.c.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
#include <re.h>
#include <rem.h>
#include <baresip.h>

#include "rtkfxs_core.h"

struct ausrc_st {
	struct auframe af;
	ausrc_read_h *read;
	void *arg;
	struct rtkfxs_packet rx;
};

struct auplay_st {
	struct auframe af;
	auplay_write_h *write;
	void *arg;
	struct rtkfxs_packet tx;
};

static struct ausrc *source;
static struct auplay *player;
static struct mqueue *events;
static pthread_t worker;
static bool started;
static atomic_bool run;
static int fd;

/* Only the worker touches the device after open. The lock keeps callback
 * arguments alive until the last audio callback has returned.
 */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct ausrc_st *capture;
static struct auplay_st *playback;

enum ring_command { NO_CHANGE, START_RING, STOP_RING };
static atomic_int ring_command;

static bool supported(const char *device, int fmt, uint32_t rate, uint8_t ch)
{
	return (!str_isset(device) || !strcmp(device, RTKFXS_DEVICE)) &&
		fmt == AUFMT_S16LE && rate == RTKFXS_SAMPLE_RATE_HZ && ch == 1;
}

static void detach(void *arg)
{
	pthread_mutex_lock(&lock);
	if (arg == capture)
		capture = NULL;
	if (arg == playback)
		playback = NULL;
	pthread_mutex_unlock(&lock);
}

static int alloc_source(struct ausrc_st **stp, const struct ausrc *as,
			struct ausrc_prm *prm, const char *device,
			ausrc_read_h *read, ausrc_error_h *error, void *arg)
{
	struct ausrc_st *st;

	(void)as;
	(void)error;
	if (!atomic_load(&run))
		return ENODEV;
	if (!supported(device, prm->fmt, prm->srate, prm->ch))
		return ENOTSUP;
	st = mem_zalloc(sizeof(*st), detach);
	if (!st)
		return ENOMEM;
	st->read = read;
	st->arg = arg;
	prm->ptime = 2 * RTKFXS_FRAME_MS;
	pthread_mutex_lock(&lock);
	if (capture) {
		pthread_mutex_unlock(&lock);
		mem_deref(st);
		return EBUSY;
	}
	capture = st;
	pthread_mutex_unlock(&lock);
	*stp = st;
	return 0;
}

static int alloc_player(struct auplay_st **stp, const struct auplay *ap,
			struct auplay_prm *prm, const char *device,
			auplay_write_h *write, void *arg)
{
	struct auplay_st *st;

	(void)ap;
	if (!atomic_load(&run))
		return ENODEV;
	if (!supported(device, prm->fmt, prm->srate, prm->ch))
		return ENOTSUP;
	st = mem_zalloc(sizeof(*st), detach);
	if (!st)
		return ENOMEM;
	st->write = write;
	st->arg = arg;
	st->tx.offset = RTKFXS_PACKET_SAMPLES;
	prm->ptime = 2 * RTKFXS_FRAME_MS;
	pthread_mutex_lock(&lock);
	if (playback) {
		pthread_mutex_unlock(&lock);
		mem_deref(st);
		return EBUSY;
	}
	playback = st;
	pthread_mutex_unlock(&lock);
	*stp = st;
	return 0;
}

static void init_frame(struct auframe *af, struct rtkfxs_packet *packet)
{
	auframe_init(af, AUFMT_S16LE, packet->samples, RTKFXS_PACKET_SAMPLES,
		     RTKFXS_SAMPLE_RATE_HZ, 1);
	af->timestamp = tmr_jiffies() * 1000;
	packet->offset = 0;
}

static int record_step(struct ausrc_st *st)
{
	int rc = rtkfxs_rx_step(fd, &st->rx);

	if (!rc && st->rx.offset == RTKFXS_PACKET_SAMPLES) {
		init_frame(&st->af, &st->rx);
		st->read(&st->af, st->arg);
	}
	return rc;
}

static int play_step(struct auplay_st *st)
{
	if (st->tx.offset == RTKFXS_PACKET_SAMPLES) {
		init_frame(&st->af, &st->tx);
		memset(st->tx.samples, 0, sizeof(st->tx.samples));
		st->write(&st->af, st->arg);
	}
	return rtkfxs_tx_step(fd, &st->tx);
}

static int audio_step(void)
{
	int rx, tx;

	pthread_mutex_lock(&lock);
	rx = capture ? record_step(capture) : 0;
	tx = playback ? play_step(playback) : 0;
	pthread_mutex_unlock(&lock);
	if (rx && rx != -EAGAIN && rx != -EINTR)
		return rx;
	return tx == -EAGAIN || tx == -EINTR ? 0 : tx;
}

/* SIP operations run only on the libre loop. Never log the digits. */
static char digits[32];
static size_t digit_count;

static int dial_digit(struct ua *ua, struct call *call, char key)
{
	struct pl number;
	char *uri = NULL;
	int err;

	if (call) {
		err = call_send_digit(call, key);
		return err ? err : call_send_digit(call, KEYCODE_REL);
	}
	if (key != '#') {
		if (digit_count >= sizeof(digits)) {
			/* Discard the entire overlong number until # or hangup. */
			digit_count = sizeof(digits) + 1;
			return EOVERFLOW;
		}
		digits[digit_count++] = key;
		return 0;
	}
	number.p = digits;
	number.l = digit_count;
	digit_count = 0;
	if (!number.l || number.l > sizeof(digits))
		return 0;
	err = account_uri_complete_strdup(ua_account(ua), &uri, &number);
	if (!err)
		err = ua_connect(ua, NULL, NULL, uri, VIDMODE_OFF);
	mem_deref(uri);
	return err;
}

static void handset_event(int type, void *data, void *arg)
{
	struct ua *ua = list_ledata(list_head(uag_list()));
	struct call *call = ua_call(ua);
	int err = 0;

	(void)arg;
	switch (type) {
	case RTKFXS_EV_OFF_HOOK:
		digit_count = 0;
		if (call && call_state(call) == CALL_STATE_INCOMING)
			err = ua_answer(ua, call, VIDMODE_OFF);
		break;
	case RTKFXS_EV_FAULT:
	case RTKFXS_EV_ON_HOOK:
		digit_count = 0;
		if (call)
			ua_hangup(ua, call, 0, NULL);
		break;
	case RTKFXS_EV_DTMF:
		if (ua)
			err = dial_digit(ua, call, (char)(uintptr_t)data);
		break;
	}
	if (err)
		warning("rtkfxs: call control failed (%m)\n", err);
}

static void call_event(enum bevent_ev ev, struct bevent *event, void *arg)
{
	(void)event;
	(void)arg;
	if (ev == BEVENT_CALL_INCOMING)
		atomic_store(&ring_command, START_RING);
	else if (ev == BEVENT_CALL_ANSWERED || ev == BEVENT_CALL_ESTABLISHED ||
		 ev == BEVENT_CALL_CLOSED)
		atomic_store(&ring_command, STOP_RING);
}

static int handle_event(struct rtkfxs_event ev, bool *ringing)
{
	int rc = 0;

	switch (ev.type) {
	case RTKFXS_EV_FAULT:
		return -EIO;
	case RTKFXS_EV_RING_DONE:
		*ringing = false;
		return 0;
	case RTKFXS_EV_OFF_HOOK:
	case RTKFXS_EV_ON_HOOK:
		*ringing = false; /* driver trips ringing before OFF_HOOK */
		rc = rtkfxs_cli_set_linefeed(fd, ev.off_hook ?
					RTKFXS_LF_ACTIVE : RTKFXS_LF_STANDBY);
		break;
	case RTKFXS_EV_DTMF:
		if (!ev.off_hook)
			return 0;
		break;
	default:
		return 0;
	}
	if (rc)
		return rc;
	return -mqueue_push(events, ev.type, (void *)(uintptr_t)ev.code);
}

static int event_step(bool *ringing)
{
	struct rtkfxs_event ev;
	int rc = rtkfxs_cli_poll_event(fd, &ev);

	if (rc == -EAGAIN || rc == -EINTR)
		return 0;
	return rc ? rc : handle_event(ev, ringing);
}

static int ring_step(bool *ringing)
{
	int command = atomic_exchange(&ring_command, NO_CHANGE);

	if (command == START_RING) {
		int rc = rtkfxs_cli_set_ring(fd, true, RTKFXS_MAX_RING_BURST_MS);

		if (!rc)
			*ringing = true;
		return rc == -EBUSY ? 0 : rc;
	}
	if (command == STOP_RING && *ringing) {
		*ringing = false;
		return rtkfxs_cli_set_ring(fd, false, 0);
	}
	return 0;
}

static void *device_thread(void *arg)
{
	bool ringing = false;
	uint64_t next = tmr_jiffies();
	int rc;

	(void)arg;
	rc = rtkfxs_cli_set_linefeed(fd, RTKFXS_LF_STANDBY);
	while (!rc && atomic_load(&run)) {
		rc = event_step(&ringing);
		if (!rc)
			rc = ring_step(&ringing);
		if (!rc)
			rc = audio_step();

		/* The driver can advertise POLLIN/OUT even on empty/full queues. */
		uint64_t now = tmr_jiffies();
		next += RTKFXS_FRAME_MS;
		if (next > now)
			sys_msleep((unsigned int)(next - now));
		else
			next = now;
	}
	atomic_store(&run, false);
	if (rc) {
		warning("rtkfxs: device failed (%m)\n", -rc);
		mqueue_push(events, RTKFXS_EV_FAULT, NULL);
	}
	if (rtkfxs_cli_close(fd))
		warning("rtkfxs: device shutdown failed\n");
	return NULL;
}

static void unregister_module(void)
{
	bevent_unregister(call_event);
	player = mem_deref(player);
	source = mem_deref(source);
	events = mem_deref(events);
}

static int module_init(void)
{
	int err;

	fd = rtkfxs_cli_open();
	if (fd < 0)
		return -fd;
	err = mqueue_alloc(&events, handset_event, NULL);
	if (!err)
		err = bevent_register(call_event, NULL);
	if (!err)
		err = ausrc_register(&source, baresip_ausrcl(), "rtkfxs", alloc_source);
	if (!err)
		err = auplay_register(&player, baresip_auplayl(), "rtkfxs", alloc_player);
	if (!err) {
		atomic_store(&run, true);
		err = pthread_create(&worker, NULL, device_thread, NULL);
		started = !err;
	}
	if (err) {
		unregister_module();
		rtkfxs_cli_close(fd);
	}
	return err;
}

static int module_close(void)
{
	if (!started)
		return 0;
	atomic_store(&run, false);
	pthread_join(worker, NULL);
	started = false;
	unregister_module();
	return 0;
}

EXPORT_SYM const struct mod_export DECL_EXPORTS(rtkfxs) = {
	"rtkfxs", "audio", module_init, module_close
};
