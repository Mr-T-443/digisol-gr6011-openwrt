/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-SPI unit test for v33 RTL9603CVD VoIP HW SPI (0x18009000) &
 * DUSLIC XS mailbox framing:
 *   - Strict <= 4 payload bytes (tx_len <= 6) per [0x7e, 0x14, ...] write.
 *   - Corrected stock reg 0x20 polarity (0x80415ac0): DL=0x0003, RUN=0x0000.
 *   - Stock reg 0x06=0x0084 (0x80415cb4) and reg 0x08=0x0801/0x0a=0x0300.
 *   - Concatenated live v32 boot event stream (4 B + 8 B = 12 B) decode.
 *   - Immediate abort on 0xf1f1 / 0xffff wedge words.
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

static void wr_reg16_dup(struct mock_spi *m, uint8_t reg, uint16_t val)
{
	uint8_t tx[6] = {
		DXS_SPI_CMD_WRITE, reg,
		(uint8_t)(val >> 8), (uint8_t)(val & 0xffU),
		(uint8_t)(val >> 8), (uint8_t)(val & 0xffU),
	};

	spi_xfer(m, tx, sizeof(tx), NULL, 0U);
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

static void test_wedge_repro_and_4b_cap(struct mock_spi *m)
{
	static const uint8_t init_frame[8] = {
		0x01U, 0x00U, 0x07U, 0x04U, 0U, 0U, 0U, 0U,
	};
	static const uint8_t rd_cmd[2] = { DXS_SPI_CMD_READ, DXS_REG_MBX_STAT };
	uint8_t bad_tx[10];
	uint8_t rx[DXS_SPI_RX_MODE3_LEN];

	memset(m, 0, sizeof(*m));
	m->reply[1] = 0x06U;
	m->reply[2] = 0x10U;
	bad_tx[0] = DXS_SPI_CMD_WRITE;
	bad_tx[1] = DXS_REG_MBX_DATA;
	memcpy(bad_tx + 2U, init_frame, sizeof(init_frame));
	spi_xfer(m, bad_tx, sizeof(bad_tx), NULL, 0U);
	spi_xfer(m, rd_cmd, sizeof(rd_cmd), rx, sizeof(rx));
	assert(m->wedged_f1 && dxs_word_is_wedged(be16(rx + 1U)));

	memset(m, 0, sizeof(*m));
	m->ip_en_rst = 0xf400ffffU;
	m->reply[1] = 0x06U;
	m->reply[2] = 0x10U;
	assert((m->ip_en_rst & IP_EN_VOIP_MASK) == IP_EN_VOIP_MASK);
	mbx_write_4b(m, init_frame, sizeof(init_frame));
	assert(!m->wedged_f1 && m->max_tx_frame == 6U && m->tx_len == 12U);
	spi_xfer(m, rd_cmd, sizeof(rd_cmd), rx, sizeof(rx));
	assert(be16(rx + 1U) == 0x0610U);
	assert(dxs_mbx_inbox_free_bytes(0x0610U) == 32U);
	assert(dxs_mbx_outbox_bytes(0x0610U) == 12U);
}

static void test_v33_stock_pram_polarity_and_cfg(struct mock_spi *m)
{
	uint8_t pram_words[12];
	static const uint8_t evs[12] = {
		0x09U, 0x00U, 0xe0U, 0x00U,
		0x09U, 0x00U, 0x24U, 0x04U, 0x00U, 0x00U, 0x00U, 0x05U,
	};
	enum dxs_event_type ev = DXS_EV_NONE;
	uint8_t code = 0U;

	/* Exact v33 stock sequence: 0x20=0x0003 (DL), 0x06=0x0084, raw 4 B,
	 * 0x20=0x0000 (RUN), 0x08=0x0801, 0x0a=0x0300.
	 */
	memset(m, 0, sizeof(*m));
	memset(pram_words, 0xa5U, sizeof(pram_words));
	wr_reg16_dup(m, DXS_REG_FW_CTRL, DXS_FW_CTRL_DL);
	wr_reg16_dup(m, DXS_REG_ACCESS, DXS_ACCESS_MBX_INIT);
	mbx_write_4b(m, pram_words, sizeof(pram_words));
	wr_reg16_dup(m, DXS_REG_FW_CTRL, DXS_FW_CTRL_RUN);
	wr_reg16_dup(m, DXS_REG_IEN0, DXS_IEN0_INIT);
	wr_reg16_dup(m, DXS_REG_IEN1, DXS_IEN1_INIT);

	assert(!m->wedged_f1 && m->max_tx_frame == 6U);
	assert(m->tx_log[1] == DXS_REG_FW_CTRL && m->tx_log[3] == 0x03U);
	assert(m->tx_log[7] == DXS_REG_ACCESS && m->tx_log[9] == 0x84U);
	assert(m->tx_log[13] == DXS_REG_MBX_DATA && m->tx_log[14] == 0xa5U);
	assert(m->tx_log[31] == DXS_REG_FW_CTRL && m->tx_log[33] == 0x00U);
	assert(m->tx_log[37] == DXS_REG_IEN0 && m->tx_log[38] == 0x08U);
	assert(m->tx_log[43] == DXS_REG_IEN1 && m->tx_log[44] == 0x03U);

	assert(dxs_mbx_event_len(evs, sizeof(evs)) == 4U);
	assert(dxs_mbx_decode_event(evs, 4U, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_BOOT_READY);
	assert(dxs_mbx_event_len(evs + 4U, 8U) == 8U);
	assert(dxs_mbx_decode_event(evs + 4U, 8U, &ev, &code) == DXS_OK);
	assert(ev == DXS_EV_SDD && code == 5U);
}

static void test_v38_bbd_rmw(void)
{
	static const uint8_t z8[8] = { 0 };
	static const uint8_t z20[20] = { 0 };
	static const uint8_t ones24[24] = {
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
		0xffU, 0xffU, 0xffU, 0xffU, 0xffU, 0xffU,
	};
	uint8_t b8[12];
	uint8_t b24[24];

	assert(dxs_bbd_build_1008(z8, 8U, b8) == DXS_OK);
	assert(b8[2] == 0x06U);
	assert(dxs_bbd_build_1009(z8, 8U, b8) == DXS_OK);
	assert(b8[2] == 0x0cU);
	assert(dxs_bbd_merge_1005(z20, 20U, 4U, ones24, b24) == DXS_OK);
	assert(b24[2] == 0x04U);
	assert(b24[4] == 0xf0U);
	assert(b24[18] == 0xffU);
}

int main(void)
{
	static struct mock_spi m;

	assert(gpio_forbidden(0x3300U, 2U));
	assert(gpio_forbidden(0x331cU, 3U));
	assert(gpio_forbidden(0x331cU, 5U));
	assert(!gpio_forbidden(0x3300U, 5U));

	test_wedge_repro_and_4b_cap(&m);
	test_v33_stock_pram_polarity_and_cfg(&m);

	{
		static const uint8_t stale_plus_cap0[16] = {
			0x00U, 0x00U, 0x00U, 0x05U,
			0x09U, 0x00U, 0xe2U, 0x08U,
			0x32U, 0x01U, 0x00U, 0x0cU, 0x02U, 0x01U, 0x03U, 0x00U
		};
		enum dxs_event_type ev = DXS_EV_NONE;
		uint8_t code = 0U;
		size_t flen = dxs_mbx_event_len(stale_plus_cap0 + 4U, 12U);
		struct dxs_mbx_caps caps;

		assert(flen == 12U);
		assert(dxs_mbx_decode_event(stale_plus_cap0 + 4U, flen, &ev, &code) == DXS_OK);
		assert(ev == DXS_EV_CAP_RESP && code == 8U);
		assert(dxs_mbx_decode_caps(stale_plus_cap0 + 8U,
					   stale_plus_cap0 + 12U, &caps) == DXS_OK);
		assert(caps.prod_id == 0x3201U && caps.fw_ver == 0x02010300U);
	}
	/* v35: reject 00 00 00 01 01 false fault + verify stock pcm_ch_en + loop frames */
	{
		static const uint8_t bad_tail[5] = { 0x00U, 0x00U, 0x00U, 0x01U, 0x01U };
		enum dxs_event_type ev4 = DXS_EV_NONE;
		uint8_t code4 = 0U;
		uint8_t ch_en[8];
		uint8_t lp[8];

		assert(dxs_mbx_event_len(bad_tail, sizeof(bad_tail)) == 0U);
		assert(dxs_mbx_decode_event(bad_tail, sizeof(bad_tail), &ev4, &code4) == DXS_OK);
		assert(ev4 == DXS_EV_NONE);
		assert(dxs_build_pcm_ch_frame(0U, true, ch_en) == DXS_OK);
		assert(dxs_build_pcm_loop_frame(0U, 0U, true, lp) == DXS_OK);
		assert(ch_en[0] == 0x06U && ch_en[2] == 0x01U && ch_en[4] == 0x80U &&
		       lp[0] == 0x06U && lp[2] == 0x04U && lp[7] == 0x01U);
		test_v38_bbd_rmw();
	}
	{
		uint8_t rf[8];
		assert(dxs_build_lf_frame(0U, DXS_LF_RINGING, true, rf) == DXS_OK);
		assert(rf[5] == DXS_OPMODE_RING && DXS_RING_SAFE_BURST_MS == 2500U);
		assert(strcmp(dxs_sdd_code_name(0x11U), "sdd-11") == 0);
	}
	printf("PASS: test_rtl9603d_dxs_spi (v33: reg20 DL=3/RUN=0, reg06=84, reg08/0a, boot/SDD events)\n");
	return 0;
}
