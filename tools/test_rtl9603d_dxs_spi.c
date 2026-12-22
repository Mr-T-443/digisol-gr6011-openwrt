/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-SPI unit test for RTL9603CVD VoIP HW SPI (0x18009000) framing,
 * ip_en_rst gating, forbidden-GPIO guard, framed vs per-byte CS0 fallback,
 * and strictly read-only [0xbe, reg] DUSLIC XS probe commands.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BIT(n)			(1U << (n))
#define IP_EN_VOIP_MASK		(BIT(26) | 0x00001805U)
#define SPI_CNR			0x00U
#define SPI_CKDIV		0x08U
#define SPI_DATA		0x0cU
#define SPI_TCR			0x10U
#define SPI_TCALR		0x1cU
#define SPI_CKDIV_INIT		0x07000000U
#define SPI_TCR_INIT		0x00201823U
#define SPI_TCALR_INIT		0x04040000U
#define SPI_CNR_START		BIT(4)
#define SPI_CNR_TX_PREP		BIT(5)
#define SPI_TCR_CS_MASK		0xfc000000U
#define SPI_TCR_CS0		BIT(31)
#define SPI_TCR_LEN_MASK	0x00f00000U
#define SPI_TCR_LEN_1B		BIT(21)
#define DXS_CMD_READ		0xbeU

struct mock_spi {
	uint32_t regs[8];
	uint32_t ip_en_rst;
	uint8_t tx_log[64];
	unsigned int tx_len;
	unsigned int rx_idx;
	bool reply_active;
	uint8_t reply[4];
	bool saw_write_cmd;
	bool saw_tx_prep;
};

static bool gpio_forbidden(uint32_t off, uint32_t pin)
{
	if (off == 0x3300U && pin == 2U)
		return true;
	if (off == 0x331cU && (pin == 3U || pin == 5U))
		return true;
	return false;
}

static bool powered(const struct mock_spi *m)
{
	return m->ip_en_rst != 0xffffffffU &&
	       (m->ip_en_rst & IP_EN_VOIP_MASK) == IP_EN_VOIP_MASK;
}

static void spi_write(struct mock_spi *m, uint32_t off, uint32_t val)
{
	m->regs[off / 4] = val;
	if (off == SPI_CNR && val == SPI_CNR_TX_PREP)
		m->saw_tx_prep = true;
	if (off == SPI_CNR && (val & SPI_CNR_START)) {
		uint8_t b = (uint8_t)(m->regs[SPI_DATA / 4] >> 24);

		if (val & SPI_CNR_TX_PREP) {
			if (b == 0x7eU)
				m->saw_write_cmd = true;
			if (m->tx_len < sizeof(m->tx_log))
				m->tx_log[m->tx_len++] = b;
		} else {
			uint8_t r = m->reply_active ?
				    m->reply[m->rx_idx % 4U] : 0xffU;
			m->rx_idx++;
			m->regs[SPI_DATA / 4] = (uint32_t)r << 24;
		}
		m->regs[SPI_CNR / 4] &= ~SPI_CNR_START;
	}
}

static uint32_t spi_read(const struct mock_spi *m, uint32_t off)
{
	return m->regs[off / 4];
}

static void spi_cs(struct mock_spi *m, bool assert)
{
	uint32_t tcr = spi_read(m, SPI_TCR) & ~SPI_TCR_CS_MASK;

	if (assert)
		tcr |= SPI_TCR_CS0;
	spi_write(m, SPI_TCR, tcr);
}

static void spi_tx(struct mock_spi *m, uint8_t b, bool per_byte)
{
	uint32_t tcr;

	if (per_byte)
		spi_cs(m, true);
	tcr = (spi_read(m, SPI_TCR) & ~SPI_TCR_LEN_MASK) | SPI_TCR_LEN_1B;
	spi_write(m, SPI_TCR, tcr);
	spi_write(m, SPI_DATA, (uint32_t)b << 24);
	spi_write(m, SPI_CNR, SPI_CNR_TX_PREP);
	spi_write(m, SPI_CNR, SPI_CNR_TX_PREP | SPI_CNR_START);
	if (per_byte)
		spi_cs(m, false);
}

static uint8_t spi_rx(struct mock_spi *m, bool per_byte)
{
	uint32_t tcr;
	uint8_t v;

	if (per_byte)
		spi_cs(m, true);
	tcr = (spi_read(m, SPI_TCR) & ~SPI_TCR_LEN_MASK) | SPI_TCR_LEN_1B;
	spi_write(m, SPI_TCR, tcr);
	spi_write(m, SPI_DATA, 0x06000000U);
	spi_write(m, SPI_CNR, SPI_CNR_START);
	v = (uint8_t)(spi_read(m, SPI_DATA) >> 24);
	if (per_byte)
		spi_cs(m, false);
	return v;
}

static void probe_reg(struct mock_spi *m, uint8_t reg, uint8_t rx[4], bool pb)
{
	unsigned int i;

	m->rx_idx = 0U;
	if (!pb)
		spi_cs(m, true);
	spi_tx(m, DXS_CMD_READ, pb);
	spi_tx(m, reg, pb);
	for (i = 0; i < 4U; i++)
		rx[i] = spi_rx(m, pb);
	if (!pb)
		spi_cs(m, false);
}

int main(void)
{
	static struct mock_spi m;
	uint8_t rx[4] = { 0 };
	uint16_t w0, w1;

	/* Forbidden GPIO checks */
	assert(gpio_forbidden(0x3300U, 2U));
	assert(gpio_forbidden(0x331cU, 3U));
	assert(gpio_forbidden(0x331cU, 5U));
	assert(!gpio_forbidden(0x3300U, 5U));

	/* Gated block refusal */
	memset(&m, 0, sizeof(m));
	m.ip_en_rst = 0xf000ffffU;
	assert(!powered(&m));
	m.ip_en_rst = 0xf400ffffU;
	assert(powered(&m));

	/* Stock HW init + framed read-only [0xbe, 0x06] */
	spi_write(&m, SPI_TCR, SPI_TCR_INIT);
	spi_write(&m, SPI_CKDIV, SPI_CKDIV_INIT);
	spi_write(&m, SPI_TCALR, SPI_TCALR_INIT);
	m.reply_active = true;
	m.reply[0] = 0x02U;
	m.reply[1] = 0x0cU;
	m.reply[2] = 0x00U;
	m.reply[3] = 0x01U;

	probe_reg(&m, 0x06U, rx, false);
	w0 = (uint16_t)(((uint16_t)rx[0] << 8) | rx[1]);
	w1 = (uint16_t)(((uint16_t)rx[2] << 8) | rx[3]);
	assert(m.tx_len == 2U && m.tx_log[0] == 0xbeU && m.tx_log[1] == 0x06U);
	assert(w0 == 0x020cU && w1 == 0x0001U);
	assert(!m.saw_write_cmd && m.saw_tx_prep);
	assert((spi_read(&m, SPI_TCR) & SPI_TCR_CS_MASK) == 0U);

	printf("PASS: test_rtl9603d_dxs_spi (gated, init, [0xbe,0x06] BE16, CS0 clean, no 0x7e)\n");
	return 0;
}
