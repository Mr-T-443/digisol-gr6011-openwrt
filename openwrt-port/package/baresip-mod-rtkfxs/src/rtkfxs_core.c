// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "rtkfxs_core.h"

int rtkfxs_cli_open(void)
{
	int fd = open(RTKFXS_DEVICE, O_RDWR | O_NONBLOCK | O_CLOEXEC);

	return fd < 0 ? -errno : fd;
}

static int control(int fd, unsigned long request, void *arg)
{
	int rc;

	do {
		rc = ioctl(fd, request, arg);
	} while (rc < 0 && errno == EINTR);
	return rc < 0 ? -errno : 0;
}

int rtkfxs_cli_get_status(int fd, struct rtkfxs_status *status)
{
	return control(fd, RTKFXS_IOC_GET_STATUS, status);
}

int rtkfxs_cli_set_linefeed(int fd, enum rtkfxs_linefeed mode)
{
	struct rtkfxs_linefeed_req req = { .mode = mode };

	/* Ringing must go through the bounded SET_RING path. */
	if (req.mode > RTKFXS_LF_ACTIVE)
		return -EINVAL;
	return control(fd, RTKFXS_IOC_SET_LINEFEED, &req);
}

static int check_idle(int fd)
{
	struct rtkfxs_status status;
	int rc = rtkfxs_cli_get_status(fd, &status);

	if (rc)
		return rc;
	return status.state == RTKFXS_ST_IDLE ? 0 : -EBUSY;
}

int rtkfxs_cli_set_ring(int fd, bool enable, uint32_t duration_ms)
{
	struct rtkfxs_ring_req req = { 0 };

	if (enable) {
		int rc;

		if (!duration_ms || duration_ms > RTKFXS_MAX_RING_BURST_MS)
			return -EINVAL;
		rc = check_idle(fd);
		if (rc)
			return rc;

		req.enable = 1;
		req.duration_ms = duration_ms;
		req.freq_hz = RTKFXS_IN_RING_FREQ_HZ;
		req.cadence_on_ms = RTKFXS_IN_RING_ON_MS;
		req.cadence_off_ms = RTKFXS_IN_RING_OFF_MS;
	}
	return control(fd, RTKFXS_IOC_SET_RING, &req);
}

int rtkfxs_cli_close(int fd)
{
	int ring = rtkfxs_cli_set_ring(fd, false, 0);
	int feed = rtkfxs_cli_set_linefeed(fd, RTKFXS_LF_DISABLED);
	int rc = close(fd) < 0 ? -errno : 0;

	if (ring)
		return ring;
	return feed ? feed : rc;
}

int rtkfxs_cli_poll_event(int fd, struct rtkfxs_event *event)
{
	struct pollfd pfd = { .fd = fd, .events = POLLPRI };

	if (poll(&pfd, 1, 0) < 0)
		return -errno;
	if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
		return -ENODEV;
	if (!(pfd.revents & POLLPRI))
		return -EAGAIN;
	return control(fd, RTKFXS_IOC_GET_EVENT, event);
}

static int frame_result(ssize_t bytes)
{
	if (bytes < 0)
		return -errno;
	if (!bytes)
		return -ENODEV;
	return bytes == RTKFXS_FRAME_BYTES ? 0 : -EIO;
}

int rtkfxs_cli_read_frame(int fd, int16_t *samples)
{
	return frame_result(read(fd, samples, RTKFXS_FRAME_BYTES));
}

int rtkfxs_cli_write_frame(int fd, const int16_t *samples)
{
	return frame_result(write(fd, samples, RTKFXS_FRAME_BYTES));
}

int rtkfxs_rx_step(int fd, struct rtkfxs_packet *rx)
{
	int rc;

	if (rx->offset > RTKFXS_PACKET_SAMPLES - RTKFXS_FRAME_SAMPLES)
		return -EINVAL;
	rc = rtkfxs_cli_read_frame(fd, rx->samples + rx->offset);
	if (!rc)
		rx->offset += RTKFXS_FRAME_SAMPLES;
	return rc;
}

int rtkfxs_tx_step(int fd, struct rtkfxs_packet *tx)
{
	int rc;

	if (tx->offset > RTKFXS_PACKET_SAMPLES - RTKFXS_FRAME_SAMPLES)
		return -EINVAL;
	rc = rtkfxs_cli_write_frame(fd, tx->samples + tx->offset);
	if (!rc)
		tx->offset += RTKFXS_FRAME_SAMPLES;
	return rc;
}
