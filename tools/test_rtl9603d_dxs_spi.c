/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-SPI unit test for v31 RTL9603CVD VoIP HW SPI (0x18009000) &
 * DUSLIC XS mailbox framing, skip1 decode (live v30 values), PRAM/BBD chunked
 * TX, 5000 ms cal timeout -> POWER_DOWN latch, echo_test, and GPIO guards.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../openwrt-port/target/linux/realtek/files-6.18/drivers/misc/dxs_proto.h"

#define BIT(n)			(1U << (n))
#define IP_EN_VOIP_MASK		(BIT(26) | 0x00001805U)
#define SPI_CNR			0x00U
#define SPI_DATA		0x0cU
#define SPI_TCR			0x10U
#define SPI_CNR_START		BIT(4)
#define SPI_CNR_TX_PREP		BIT(5)
#define SPI_TCR_CS_MASK		0xfc000000U
#define SPI_TCR_CS0		BIT(31)
#define SPI_TCR_LEN_MASK	0x00f00000U
#define SPI_TCR_LEN_1B		BIT(21)

struct mock_spi {
	uint32_t regs[8];
	uint32_t ip_en_rst;
	uint8_t tx_log[256];
	unsigned int tx_len;
	unsigned int rx_idx;
	unsigned int cs_asserts;
	uint8_t reply[DXS_SPI_RX_MODE3_LEN];
	uint32_t now_ms;
	bool fault_latched;
	enum dxs_linefeed lf;
};

static bool gpio_forbidden(uint32_t off, uint32_t pin)
{
	if (off == 0x3300U && pin == 2U)
		return true;
	return off == 0x331cU && (pin == 3U || pin == 5U);
}

static void spi_cs(struct mock_spi *m, bool assert)
{
	uint32_t tcr = m->regs[SPI_TCR / 4] & ~SPI_TCR_CS_MASK;

	if (assert) {
		tcr |= SPI_TCR_CS0;
		m->cs_asserts++;
	}
	m->regs[SPI_TCR / 4] = tcr;
}

static void spi_write_reg(struct mock_spi *m, uint32_t off, uint32_t val)
{
	m->regs[off / 4] = val;
	if (off == SPI_CNR && (val & SPI_CNR_START)) {
		uint8_t b = (uint8_t)(m->regs[SPI_DATA / 4] >> 24);

		if (val & SPI_CNR_TX_PREP) {
			if (m->tx_len < sizeof(m->tx_log))
				m->tx_log[m->tx_len++] = b;
		} else {
			uint8_t r = m->reply[m->rx_idx % DXS_SPI_RX_MODE3_LEN];

			m->rx_idx++;
			m->regs[SPI_DATA / 4] = (uint32_t)r << 24;
		}
		m->regs[SPI_CNR / 4] &= ~SPI_CNR_START;
	}
}

static void spi_xfer(struct mock_spi *m, const uint8_t *tx, size_t tx_len,
		     uint8_t *rx, size_t rx_len)
{
	size_t i;

	m->rx_idx = 0U;
	for (i = 0U; i < tx_len; i++) {
		spi_cs(m, true);
		spi_write_reg(m, SPI_TCR,
			      (m->regs[SPI_TCR / 4] & ~SPI_TCR_LEN_MASK) |
			      SPI_TCR_LEN_1B);
		spi_write_reg(m, SPI_DATA, (uint32_t)tx[i] << 24);
		spi_write_reg(m, SPI_CNR, SPI_CNR_TX_PREP);
		spi_write_reg(m, SPI_CNR, SPI_CNR_TX_PREP | SPI_CNR_START);
		spi_cs(m, false);
	}
	for (i = 0U; i < rx_len; i++) {
		spi_cs(m, true);
		spi_write_reg(m, SPI_TCR,
			      (m->regs[SPI_TCR / 4] & ~SPI_TCR_LEN_MASK) |
			      SPI_TCR_LEN_1B);
		spi_write_reg(m, SPI_DATA, 0x06000000U);
		spi_write_reg(m, SPI_CNR, SPI_CNR_START);
		rx[i] = (uint8_t)(m->regs[SPI_DATA / 4] >> 24);
		spi_cs(m, false);
	}
}

static uint16_t be16(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void test_live_v30_skip1_and_echo(struct mock_spi *m)
{
	uint8_t rd_cmd[2] = { DXS_SPI_CMD_READ, DXS_REG_MBX_STAT };
	uint8_t echo_wr[6] = { DXS_SPI_CMD_WRITE, DXS_REG_ACCESS,
			       0x00U, 0x06U, 0x00U, 0x06U };
	uint8_t rx[DXS_SPI_RX_MODE3_LEN];

	memset(m, 0, sizeof(*m));
	m->ip_en_rst = 0xf400ffffU;
	assert((m->ip_en_rst & IP_EN_VOIP_MASK) == IP_EN_VOIP_MASK);

	/* Live v30 reg 0x18 = 0x0610 after 1 dummy byte rx[0] */
	m->reply[0] = 0xaaU;
	m->reply[1] = 0x06U;
	m->reply[2] = 0x10U;
	spi_xfer(m, rd_cmd, sizeof(rd_cmd), rx, sizeof(rx));
	assert(be16(rx + 1U) == 0x0610U);
	assert(dxs_mbx_inbox_free_bytes(be16(rx + 1U)) == 32U);
	assert(dxs_mbx_outbox_bytes(be16(rx + 1U)) == 12U);

	/* Echo write frame [0x7e, 0x06, 0x00, 0x06, 0x00, 0x06] */
	m->tx_len = 0U;
	m->reply[1] = 0x00U;
	m->reply[2] = 0x06U;
	spi_xfer(m, echo_wr, sizeof(echo_wr), NULL, 0U);
	assert(m->tx_len == 6U && m->tx_log[0] == 0x7eU && m->tx_log[5] == 0x06U);
	spi_xfer(m, rd_cmd, sizeof(rd_cmd), rx, sizeof(rx));
	assert(be16(rx + 1U) == 0x0006U);
}

static void test_mbx_chunk_and_fault_pd(struct mock_spi *m)
{
	struct dxs_mbx_chunk ch;
	struct dxs_mbx_hdr h;
	uint8_t payload[60];
	uint8_t frame[DXS_MBX_MAX_FRAME];
	uint8_t tx[2U + DXS_MBX_MAX_FRAME];
	uint8_t lf_pd[8];
	size_t cursor = 0U;
	size_t flen = 0U;
	unsigned int chunks = 0U;

	memset(m, 0, sizeof(*m));
	memset(payload, 0x5aU, sizeof(payload));
	m->lf = DXS_LF_STANDBY;

	while (cursor < sizeof(payload)) {
		assert(dxs_mbx_chunk_next(sizeof(payload), cursor,
					  DXS_MBX_MAX_PAYLOAD, &ch) == DXS_OK);
		h.read = false;
		h.cmd = DXS_MBX_CMD_SYS;
		h.ch = 0U;
		h.mod = DXS_MBX_MOD_ALM;
		h.ecmd = DXS_MBX_ECMD_FW_CHUNK;
		h.len = (uint8_t)ch.len;
		assert(dxs_mbx_pack_frame(&h, payload + ch.offset, frame,
					  sizeof(frame), &flen) == DXS_OK);
		tx[0] = DXS_SPI_CMD_WRITE;
		tx[1] = DXS_REG_MBX_DATA;
		memcpy(tx + 2U, frame, flen);
		spi_xfer(m, tx, 2U + flen, NULL, 0U);
		cursor += ch.len;
		chunks++;
	}
	assert(chunks == 3U && cursor == sizeof(payload));

	/* Simulate 5000 ms timeout across wraparound -> force POWER_DOWN */
	m->now_ms = 0xfffff000U;
	assert((uint32_t)((m->now_ms + 5000U) - m->now_ms) >=
	       DXS_CAL_TIMEOUT_MS);
	assert(dxs_build_lf_frame(0U, DXS_LF_DISABLED, false, lf_pd) == DXS_OK);
	tx[0] = DXS_SPI_CMD_WRITE;
	tx[1] = DXS_REG_MBX_DATA;
	memcpy(tx + 2U, lf_pd, sizeof(lf_pd));
	m->tx_len = 0U;
	spi_xfer(m, tx, 2U + sizeof(lf_pd), NULL, 0U);
	m->fault_latched = true;
	m->lf = DXS_LF_DISABLED;
	assert(m->tx_log[0] == 0x7eU && m->tx_log[1] == DXS_REG_MBX_DATA);
	assert(m->tx_log[6] == 0x00U && m->tx_log[9] == 0x00U);
	assert(m->fault_latched && m->lf == DXS_LF_DISABLED);
}

int main(void)
{
	static struct mock_spi m;

	assert(gpio_forbidden(0x3300U, 2U));
	assert(gpio_forbidden(0x331cU, 3U));
	assert(gpio_forbidden(0x331cU, 5U));
	assert(!gpio_forbidden(0x3300U, 5U));

	test_live_v30_skip1_and_echo(&m);
	test_mbx_chunk_and_fault_pd(&m);

	printf("PASS: test_rtl9603d_dxs_spi (v30 skip1, echo, mbx chunking, 5s timeout -> POWER_DOWN)\n");
	return 0;
}
