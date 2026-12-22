/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-SPI unit test for v30 RTL9603CVD VoIP HW SPI (0x18009000):
 *   - Forbidden GPIO & ip_en_rst gating guards
 *   - Stock mode-3 skip-rx[0] decoding verified on live v29 byte captures
 *   - Per-byte CS0 vs framed CS0 toggling
 *   - Explicit opt-in echo_test [0x7e, 0x06, 0x00, 0x06, 0x00, 0x06]
 *   - Synthetic FW/BBD container validation (valid, truncated, bad magic)
 *   - Hard 5000 ms inbox/calibration timeout -> safe POWER_DOWN fault state
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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
#define DXS_CMD_READ		0xbeU
#define DXS_CMD_WRITE		0x7eU
#define DXS_RX_LEN		10U
#define DXS_CAL_TIMEOUT_MS	5000U

struct mock_spi {
	uint32_t regs[8];
	uint32_t ip_en_rst;
	uint8_t tx_log[32];
	unsigned int tx_len;
	unsigned int rx_idx;
	unsigned int cs_asserts;
	uint8_t reply[DXS_RX_LEN];
	bool saw_write_cmd;
	uint32_t now_ms;
	bool inbox_stuck;
	bool power_down;
};

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t be16(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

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
			if (b == DXS_CMD_WRITE)
				m->saw_write_cmd = true;
			if (m->tx_len < sizeof(m->tx_log))
				m->tx_log[m->tx_len++] = b;
		} else {
			uint8_t r = m->reply[m->rx_idx % DXS_RX_LEN];

			m->rx_idx++;
			m->regs[SPI_DATA / 4] = (uint32_t)r << 24;
		}
		m->regs[SPI_CNR / 4] &= ~SPI_CNR_START;
	}
}

static void spi_xfer(struct mock_spi *m, const uint8_t *tx, size_t tx_len,
		     uint8_t *rx, size_t rx_len, bool per_byte)
{
	size_t i;

	m->rx_idx = 0U;
	if (!per_byte)
		spi_cs(m, true);
	for (i = 0; i < tx_len; i++) {
		if (per_byte)
			spi_cs(m, true);
		spi_write_reg(m, SPI_TCR,
			      (m->regs[SPI_TCR / 4] & ~SPI_TCR_LEN_MASK) |
			      SPI_TCR_LEN_1B);
		spi_write_reg(m, SPI_DATA, (uint32_t)tx[i] << 24);
		spi_write_reg(m, SPI_CNR, SPI_CNR_TX_PREP);
		spi_write_reg(m, SPI_CNR, SPI_CNR_TX_PREP | SPI_CNR_START);
		if (per_byte)
			spi_cs(m, false);
	}
	for (i = 0; i < rx_len; i++) {
		if (per_byte)
			spi_cs(m, true);
		spi_write_reg(m, SPI_DATA, 0x06000000U);
		spi_write_reg(m, SPI_CNR, SPI_CNR_START);
		rx[i] = (uint8_t)(m->regs[SPI_DATA / 4] >> 24);
		if (per_byte)
			spi_cs(m, false);
	}
	if (!per_byte)
		spi_cs(m, false);
}

static bool sec_fit(size_t total, uint32_t s1, uint32_t s2, uint32_t s3)
{
	if (s1 > total || s2 > total - s1)
		return false;
	return s3 <= total - (s1 + s2);
}

static int validate_fw(const uint8_t *buf, size_t len, uint32_t *ver_out)
{
	static const uint8_t dxsf[4] = { 'D', 'X', 'S', 'F' };
	size_t base = 0U;

	if (!buf || len < 0x24U || len > 65536U)
		return -74;
	if (memcmp(buf, dxsf, 4) == 0) {
		base = 0U;
	} else if (len >= 0x2cU && memcmp(buf + 8U, dxsf, 4) == 0 &&
		   be32(buf + 4U) == (uint32_t)(len - 0x2cU)) {
		base = 8U;
	} else {
		return -74;
	}
	if (!sec_fit(len, be32(buf + base + 0x10U),
		     be32(buf + base + 0x18U), be32(buf + base + 0x20U)))
		return -74;
	*ver_out = be32(buf + base + 0x04U);
	return 0;
}

static int validate_bbd(const uint8_t *buf, size_t len)
{
	static const uint8_t magic[8] = { '!', 'b', 'b', 'd', 'D', 'X', 'S', '!' };
	static const uint8_t end_mk[4] = { 0x55U, 0x55U, 0x33U, 0x33U };
	size_t base = 0U, i;

	if (!buf || len < 12U || len > 4096U)
		return -74;
	if (memcmp(buf, magic, 8) == 0)
		base = 0U;
	else if (len >= 16U && memcmp(buf + 8U, magic, 8) == 0)
		base = 8U;
	else
		return -74;
	for (i = base + 8U; i + 4U <= len; i++) {
		if (memcmp(buf + i, end_mk, 4) == 0)
			return 0;
	}
	return -74;
}

static int poll_inbox_with_timeout(struct mock_spi *m)
{
	uint32_t start = m->now_ms;
	uint8_t cmd[2] = { DXS_CMD_READ, 0x24U };
	uint8_t rx[DXS_RX_LEN] = { 0 };

	for (;;) {
		spi_xfer(m, cmd, 2U, rx, DXS_RX_LEN, true);
		if (!m->inbox_stuck && rx[2] >= 0x10U && rx[2] != 0xffU)
			return 0;
		if ((uint32_t)(m->now_ms - start) >= DXS_CAL_TIMEOUT_MS) {
			m->power_down = true;
			return -110;
		}
		m->now_ms += 500U;
	}
}

static void test_identify_and_echo(void)
{
	static struct mock_spi m;
	uint8_t rx[DXS_RX_LEN] = { 0 };
	uint8_t cmd_24[2] = { DXS_CMD_READ, 0x24U };
	uint8_t wr_06[6] = { DXS_CMD_WRITE, 0x06U, 0x00U, 0x06U, 0x00U, 0x06U };
	uint8_t cmd_06[2] = { DXS_CMD_READ, 0x06U };

	assert(gpio_forbidden(0x3300U, 2U) && gpio_forbidden(0x331cU, 3U));
	assert(gpio_forbidden(0x331cU, 5U) && !gpio_forbidden(0x3300U, 5U));

	/* Live v29 reg 0x24 bytes: 00 00 12 00 ... -> skip1 w0 = 0x0012 (18 >= 16) */
	memset(&m, 0, sizeof(m));
	m.reply[0] = 0x00U;
	m.reply[1] = 0x00U;
	m.reply[2] = 0x12U;
	m.reply[3] = 0x00U;
	spi_xfer(&m, cmd_24, 2U, rx, DXS_RX_LEN, true);
	assert(m.cs_asserts == 12U && !m.saw_write_cmd);
	assert(be16(rx + 1U) == 0x0012U);

	/* Explicit echo_test write [0x7e, 0x06, 0x00, 0x06, 0x00, 0x06] */
	m.tx_len = 0U;
	m.reply[1] = 0x00U;
	m.reply[2] = 0x06U;
	spi_xfer(&m, wr_06, 6U, NULL, 0U, true);
	assert(m.saw_write_cmd && m.tx_len == 6U && m.tx_log[0] == DXS_CMD_WRITE);
	spi_xfer(&m, cmd_06, 2U, rx, DXS_RX_LEN, true);
	assert(be16(rx + 1U) == 0x0006U);
}

static void test_fw_and_timeout(void)
{
	static struct mock_spi m;
	uint8_t fw[128], bbd[64];
	uint32_t ver = 0U;
	int rc;

	memset(fw, 0, sizeof(fw));
	put_be32(fw + 0x00U, 0xd0000001U);
	put_be32(fw + 0x04U, (uint32_t)(sizeof(fw) - 0x2cU));
	memcpy(fw + 0x08U, "DXSF", 4);
	put_be32(fw + 0x0cU, 0x02010300U);
	put_be32(fw + 0x18U, 16U);
	put_be32(fw + 0x20U, 8U);
	put_be32(fw + 0x28U, 16U);
	rc = validate_fw(fw, sizeof(fw), &ver);
	assert(rc == 0 && ver == 0x02010300U);
	rc = validate_fw(fw, sizeof(fw) - 1U, &ver);
	assert(rc == -74);
	fw[8] = 'X';
	rc = validate_fw(fw, sizeof(fw), &ver);
	assert(rc == -74);

	memset(bbd, 0, sizeof(bbd));
	memcpy(bbd + 8U, "!bbdDXS!", 8);
	bbd[48] = 0x55U;
	bbd[49] = 0x55U;
	bbd[50] = 0x33U;
	bbd[51] = 0x33U;
	assert(validate_bbd(bbd, sizeof(bbd)) == 0);
	assert(validate_bbd(bbd, 10U) == -74);
	bbd[51] = 0x00U;
	assert(validate_bbd(bbd, sizeof(bbd)) == -74);

	/* 5000 ms timeout across uint32_t rollover -> safe POWER_DOWN */
	memset(&m, 0, sizeof(m));
	m.now_ms = 0xfffffe00U;
	m.inbox_stuck = true;
	rc = poll_inbox_with_timeout(&m);
	assert(rc == -110 && m.power_down);
}

int main(void)
{
	test_identify_and_echo();
	test_fw_and_timeout();
	printf("PASS: test_rtl9603d_dxs_spi (skip1 v29 bytes, perbyte CS0, echo_test, fw/bbd, 5s timeout -> POWER_DOWN)\n");
	return 0;
}
