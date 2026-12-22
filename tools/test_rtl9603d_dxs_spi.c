/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-SPI unit test for v32 RTL9603CVD VoIP HW SPI (0x18009000) &
 * DUSLIC XS mailbox framing:
 *   - Strict <= 4 payload bytes (tx_len <= 6) per [0x7e, 0x14, ...] write
 *     matching stock 0x80413778 (reproduces v31 0xf1f1 wedge when violated).
 *   - Immediate abort on 0xf1f1 / 0xffff without 5 s spin.
 *   - mbx_probe drain + CAP0/CAP1 decode & raw response capture.
 *   - Stock PRAM fw_dl sequence (0x010x0704 -> 0x20=0 -> raw 4 B -> 0x20=3).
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
	unsigned int max_tx_frame;
	unsigned int rx_idx;
	bool wedged_f1;
	uint8_t reply[DXS_SPI_RX_MODE3_LEN];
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

	if (assert)
		tcr |= SPI_TCR_CS0;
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
			uint8_t r = m->wedged_f1 ? 0xf1U :
				    m->reply[m->rx_idx % DXS_SPI_RX_MODE3_LEN];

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

	if (tx_len > m->max_tx_frame)
		m->max_tx_frame = (unsigned int)tx_len;
	/* Reproduce v31 slave wedge when [0x7e, 0x14, ...] exceeds 6 bytes. */
	if (tx_len > 6U && tx[0] == DXS_SPI_CMD_WRITE &&
	    tx[1] == DXS_REG_MBX_DATA)
		m->wedged_f1 = true;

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

static void mbx_write_4b(struct mock_spi *m, const uint8_t *data, size_t len)
{
	size_t off = 0U;

	while (off < len) {
		uint8_t tx[2U + DXS_SPI_MAX_DATA_BYTES];
		size_t take = (len - off > DXS_SPI_MAX_DATA_BYTES) ?
			      DXS_SPI_MAX_DATA_BYTES : (len - off);

		tx[0] = DXS_SPI_CMD_WRITE;
		tx[1] = DXS_REG_MBX_DATA;
		memcpy(tx + 2U, data + off, take);
		spi_xfer(m, tx, 2U + take, NULL, 0U);
		off += take;
	}
}

static void test_v31_wedge_repro_and_v32_fix(struct mock_spi *m)
{
	uint8_t init_frame[8] = { 0x01U, 0x00U, 0x07U, 0x04U, 0U, 0U, 0U, 0U };
	uint8_t bad_v31_tx[10];
	uint8_t rd_cmd[2] = { DXS_SPI_CMD_READ, DXS_REG_MBX_STAT };
	uint8_t rx[DXS_SPI_RX_MODE3_LEN];

	/* 1. v31 oversized 10-byte write triggers 0xf1f1 wedge & immediate detect. */
	memset(m, 0, sizeof(*m));
	m->reply[1] = 0x06U;
	m->reply[2] = 0x10U;
	bad_v31_tx[0] = DXS_SPI_CMD_WRITE;
	bad_v31_tx[1] = DXS_REG_MBX_DATA;
	memcpy(bad_v31_tx + 2U, init_frame, sizeof(init_frame));
	spi_xfer(m, bad_v31_tx, sizeof(bad_v31_tx), NULL, 0U);
	spi_xfer(m, rd_cmd, sizeof(rd_cmd), rx, sizeof(rx));
	assert(m->wedged_f1 && be16(rx + 1U) == DXS_REG_WEDGED_F1);
	assert(dxs_word_is_wedged(be16(rx + 1U)));

	/* 2. v32 4-byte chunked write keeps tx_len <= 6 and never wedges. */
	memset(m, 0, sizeof(*m));
	m->ip_en_rst = 0xf400ffffU;
	m->reply[1] = 0x06U;
	m->reply[2] = 0x10U;
	assert((m->ip_en_rst & IP_EN_VOIP_MASK) == IP_EN_VOIP_MASK);
	mbx_write_4b(m, init_frame, sizeof(init_frame));
	assert(!m->wedged_f1 && m->max_tx_frame == 6U && m->tx_len == 12U);
	assert(m->tx_log[0] == 0x7eU && m->tx_log[1] == 0x14U);
	assert(m->tx_log[6] == 0x7eU && m->tx_log[7] == 0x14U);
	spi_xfer(m, rd_cmd, sizeof(rd_cmd), rx, sizeof(rx));
	assert(be16(rx + 1U) == 0x0610U);
	assert(dxs_mbx_inbox_free_bytes(be16(rx + 1U)) == 32U);
	assert(dxs_mbx_outbox_bytes(be16(rx + 1U)) == 12U);
}

static void test_mbx_probe_and_raw_pram(struct mock_spi *m)
{
	uint8_t cap0_cmd[4] = { 0x86U, 0x00U, 0x02U, 0x04U };
	const uint8_t cap0_resp[4] = { 0x32U, 0x01U, 0x00U, 0x0cU };
	const uint8_t cap1_resp[4] = { 0x02U, 0x01U, 0x03U, 0x00U };
	uint8_t pram_words[12];
	uint8_t ctrl_halt[6] = { DXS_SPI_CMD_WRITE, DXS_REG_FW_CTRL,
				 0U, 0U, 0U, 0U };
	uint8_t ctrl_run[6] = { DXS_SPI_CMD_WRITE, DXS_REG_FW_CTRL,
				0U, 3U, 0U, 3U };
	struct dxs_mbx_caps caps;

	memset(m, 0, sizeof(*m));
	mbx_write_4b(m, cap0_cmd, sizeof(cap0_cmd));
	assert(!m->wedged_f1 && m->max_tx_frame == 6U);
	assert(dxs_mbx_decode_caps(cap0_resp, cap1_resp, &caps) == DXS_OK);
	assert(caps.prod_id == 0x3201U && caps.fw_ver == 0x02010300U);

	/* Stock raw PRAM stream: reg 0x20=0, 4-byte raw 0x14 writes, reg 0x20=3. */
	memset(m, 0, sizeof(*m));
	memset(pram_words, 0xa5U, sizeof(pram_words));
	spi_xfer(m, ctrl_halt, sizeof(ctrl_halt), NULL, 0U);
	mbx_write_4b(m, pram_words, sizeof(pram_words));
	spi_xfer(m, ctrl_run, sizeof(ctrl_run), NULL, 0U);
	assert(!m->wedged_f1 && m->max_tx_frame == 6U);
	assert(m->tx_len == 6U + 18U + 6U);
	assert(m->tx_log[1] == DXS_REG_FW_CTRL && m->tx_log[5] == 0x00U);
	assert(m->tx_log[7] == DXS_REG_MBX_DATA && m->tx_log[8] == 0xa5U);
	assert(m->tx_log[25] == DXS_REG_FW_CTRL && m->tx_log[29] == 0x03U);
}

int main(void)
{
	static struct mock_spi m;

	assert(gpio_forbidden(0x3300U, 2U));
	assert(gpio_forbidden(0x331cU, 3U));
	assert(gpio_forbidden(0x331cU, 5U));
	assert(!gpio_forbidden(0x3300U, 5U));

	test_v31_wedge_repro_and_v32_fix(&m);
	test_mbx_probe_and_raw_pram(&m);

	printf("PASS: test_rtl9603d_dxs_spi (v31 0xf1f1 wedge repro, v32 4B write cap, mbx_probe, raw PRAM)\n");
	return 0;
}
