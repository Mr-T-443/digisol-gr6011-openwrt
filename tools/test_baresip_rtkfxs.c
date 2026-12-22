// SPDX-License-Identifier: GPL-2.0-only
/*
 * From the repo root (GNU ld or lld, no device or SIP headers needed):
 * src=openwrt-port/package/baresip-mod-rtkfxs/src
 * uapi=openwrt-port/target/linux/realtek/files-6.18/include/uapi/linux
 * cc -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wframe-larger-than=256 \
 *    -fsanitize=address,undefined -I"$src" -I"$uapi" tools/test_baresip_rtkfxs.c \
 *    "$src/rtkfxs_core.c" -Wl,--wrap=open,--wrap=close,--wrap=ioctl,--wrap=poll,--wrap=read,--wrap=write \
 *    -o test_baresip_rtkfxs && ./test_baresip_rtkfxs
 * Note: -Wl,--wrap=... is REQUIRED so open() returns MOCK_FD=42 instead of ENOENT.
 */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "rtkfxs_core.h"

enum { MOCK_FD = 42 };

static struct {
	struct rtkfxs_status status;
	struct rtkfxs_event event;
	struct rtkfxs_ring_req ring;
	short revents;
	unsigned int starts, stops, disables, closes;
	bool fail_stop;
	int bytes;
	int16_t pcm[RTKFXS_PACKET_SAMPLES];
	size_t written, read;
} dev;

int __wrap_open(const char *path, int flags, ...)
{
	assert(!strcmp(path, RTKFXS_DEVICE));
	assert((flags & O_ACCMODE) == O_RDWR);
	assert(flags & O_NONBLOCK);
	assert(flags & O_CLOEXEC);
	memset(&dev, 0, sizeof(dev));
	dev.status.state = RTKFXS_ST_IDLE;
	dev.bytes = RTKFXS_FRAME_BYTES;
	return MOCK_FD;
}

int __wrap_close(int fd)
{
	assert(fd == MOCK_FD);
	assert(dev.stops && dev.disables);
	++dev.closes;
	return 0;
}

static int mock_ring(const struct rtkfxs_ring_req *req)
{
	dev.ring = *req;
	if (req->enable)
		++dev.starts;
	else {
		++dev.stops;
		if (dev.fail_stop) {
			errno = EIO;
			return -1;
		}
	}
	return 0;
}

int __wrap_ioctl(int fd, unsigned long cmd, ...)
{
	va_list ap;
	void *arg;

	assert(fd == MOCK_FD);
	va_start(ap, cmd);
	arg = va_arg(ap, void *);
	va_end(ap);
	switch (cmd) {
	case RTKFXS_IOC_GET_STATUS:
		*(struct rtkfxs_status *)arg = dev.status;
		return 0;
	case RTKFXS_IOC_SET_RING:
		return mock_ring(arg);
	case RTKFXS_IOC_SET_LINEFEED:
		assert(dev.stops);
		assert(((struct rtkfxs_linefeed_req *)arg)->mode == RTKFXS_LF_DISABLED);
		++dev.disables;
		return 0;
	case RTKFXS_IOC_GET_EVENT:
		assert(dev.revents == POLLPRI);
		*(struct rtkfxs_event *)arg = dev.event;
		dev.revents = 0;
		return 0;
	default:
		assert(0);
		return -1;
	}
}

int __wrap_poll(struct pollfd *pfd, nfds_t n, int timeout)
{
	assert(n == 1 && timeout == 0);
	assert(pfd->fd == MOCK_FD && pfd->events == POLLPRI);
	pfd->revents = dev.revents;
	return dev.revents != 0;
}

static ssize_t mock_transfer(int fd, size_t size)
{
	assert(fd == MOCK_FD && size == RTKFXS_FRAME_BYTES);
	if (dev.bytes < 0) {
		errno = -dev.bytes;
		return -1;
	}
	return dev.bytes;
}

ssize_t __wrap_read(int fd, void *buf, size_t size)
{
	ssize_t n = mock_transfer(fd, size);

	if (n == RTKFXS_FRAME_BYTES) {
		assert(dev.read + RTKFXS_FRAME_SAMPLES <= dev.written);
		memcpy(buf, dev.pcm + dev.read, size);
		dev.read += RTKFXS_FRAME_SAMPLES;
	}
	return n;
}

ssize_t __wrap_write(int fd, const void *buf, size_t size)
{
	ssize_t n = mock_transfer(fd, size);

	if (n == RTKFXS_FRAME_BYTES) {
		assert(dev.written + RTKFXS_FRAME_SAMPLES <= RTKFXS_PACKET_SAMPLES);
		memcpy(dev.pcm + dev.written, buf, size);
		dev.written += RTKFXS_FRAME_SAMPLES;
	}
	return n;
}

static void test_ring(void)
{
	int fd = rtkfxs_cli_open();

	assert(fd == MOCK_FD);
	assert(rtkfxs_cli_set_linefeed(fd, RTKFXS_LF_RINGING) == -EINVAL);
	assert(rtkfxs_cli_set_ring(fd, true, 0) == -EINVAL);
	assert(rtkfxs_cli_set_ring(fd, true, 10001) == -EINVAL);
	dev.status.state = RTKFXS_ST_OFFHOOK;
	assert(rtkfxs_cli_set_ring(fd, true, 1000) == -EBUSY);
	dev.status.state = RTKFXS_ST_CONNECTED;
	assert(rtkfxs_cli_set_ring(fd, true, 1000) == -EBUSY);
	assert(dev.starts == 0);
	dev.status.state = RTKFXS_ST_IDLE;
	assert(!rtkfxs_cli_set_ring(fd, true, 10000));
	assert(dev.starts == 1 && dev.ring.duration_ms == 10000);
	assert(dev.ring.freq_hz == 25 && dev.ring.cadence_on_ms == 1000);
	assert(dev.ring.cadence_off_ms == 2000);
	dev.status.state = RTKFXS_ST_RINGING;
	assert(!rtkfxs_cli_close(fd));
	assert(!dev.ring.enable && dev.stops == 1 && dev.closes == 1);
}

static void test_events(void)
{
	static const struct rtkfxs_event events[] = {
		{ .type = RTKFXS_EV_OFF_HOOK, .off_hook = 1 },
		{ .type = RTKFXS_EV_DTMF, .code = '#', .off_hook = 1 },
		{ .type = RTKFXS_EV_ON_HOOK },
		{ .type = RTKFXS_EV_FAULT, .code = RTKFXS_FLT_DMA },
		{ .type = RTKFXS_EV_RING_DONE }
	};
	struct rtkfxs_event event;
	int fd = rtkfxs_cli_open();

	for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); ++i) {
		assert(rtkfxs_cli_poll_event(fd, &event) == -EAGAIN);
		dev.revents = POLLPRI;
		dev.event = events[i];
		assert(!rtkfxs_cli_poll_event(fd, &event));
		assert(!memcmp(&event, &events[i], sizeof(event)));
	}
	dev.revents = POLLHUP | POLLPRI;
	assert(rtkfxs_cli_poll_event(fd, &event) == -ENODEV);
	dev.fail_stop = true;
	assert(rtkfxs_cli_close(fd) == -EIO);
	assert(dev.stops == 1 && dev.disables == 1 && dev.closes == 1);
}

static void test_packets(void)
{
	static struct rtkfxs_packet tx, rx;
	int fd = rtkfxs_cli_open();

	for (int i = 0; i < 160; ++i)
		tx.samples[i] = (int16_t)(i * 401 - 32000);

	assert(!rtkfxs_tx_step(fd, &tx));
	assert(tx.offset == 80 && dev.written == 80);
	assert(!rtkfxs_rx_step(fd, &rx));
	assert(rx.offset == 80 && dev.read == 80);

	dev.bytes = -EAGAIN;
	assert(rtkfxs_tx_step(fd, &tx) == -EAGAIN);
	assert(rtkfxs_rx_step(fd, &rx) == -EAGAIN);
	dev.bytes = RTKFXS_FRAME_BYTES;
	assert(!rtkfxs_tx_step(fd, &tx));
	assert(!rtkfxs_rx_step(fd, &rx));
	assert(rx.offset == 160 && tx.offset == 160);
	assert(!memcmp(tx.samples, rx.samples, sizeof(tx.samples)));
	assert(rtkfxs_tx_step(fd, &tx) == -EINVAL);
	assert(rtkfxs_rx_step(fd, &rx) == -EINVAL);
	assert(!rtkfxs_cli_close(fd));
}

static void test_errors(void)
{
	static struct rtkfxs_packet packet;
	int fd = rtkfxs_cli_open();

	dev.bytes = 79;
	assert(rtkfxs_rx_step(fd, &packet) == -EIO);
	assert(rtkfxs_tx_step(fd, &packet) == -EIO);
	dev.bytes = 0;
	assert(rtkfxs_rx_step(fd, &packet) == -ENODEV);
	dev.bytes = -ENODEV;
	assert(rtkfxs_tx_step(fd, &packet) == -ENODEV);
	assert(!packet.offset);
	assert(!rtkfxs_cli_close(fd));
}

int main(void)
{
	test_ring();
	test_events();
	test_packets();
	test_errors();
	puts("rtkfxs core tests passed");
	return 0;
}
