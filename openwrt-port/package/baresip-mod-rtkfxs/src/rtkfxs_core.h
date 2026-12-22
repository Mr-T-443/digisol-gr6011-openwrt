/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef RTKFXS_CORE_H
#define RTKFXS_CORE_H

#include <stdbool.h>
#include <stdint.h>
#include <rtkfxs.h>

#define RTKFXS_DEVICE "/dev/rtkfxs0"
#define RTKFXS_PACKET_SAMPLES (2 * RTKFXS_FRAME_SAMPLES)

/* open returns an fd. Other operations return zero on success.
 * All failures return negative errno. Frame operations never wait for data.
 */
int rtkfxs_cli_open(void);
int rtkfxs_cli_close(int fd);
int rtkfxs_cli_get_status(int fd, struct rtkfxs_status *status);
int rtkfxs_cli_set_linefeed(int fd, enum rtkfxs_linefeed mode);
int rtkfxs_cli_set_ring(int fd, bool enable, uint32_t duration_ms);
int rtkfxs_cli_poll_event(int fd, struct rtkfxs_event *event);
int rtkfxs_cli_read_frame(int fd, int16_t *samples);
int rtkfxs_cli_write_frame(int fd, const int16_t *samples);

/* One 10 ms transfer per step. Reset offset to zero after consuming
 * a full RX packet or filling a new TX packet. Errors preserve offset.
 */
struct rtkfxs_packet {
	int16_t samples[RTKFXS_PACKET_SAMPLES];
	unsigned int offset;
};

int rtkfxs_rx_step(int fd, struct rtkfxs_packet *rx);
int rtkfxs_tx_step(int fd, struct rtkfxs_packet *tx);

#endif
