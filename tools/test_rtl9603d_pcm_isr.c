/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-MMIO unit test for RTL9603CVD PCM DMA (v31):
 *   - Stock PCMCR BIT(13) = 16-bit linear (0 = G.711 companded)
 *   - Stock PCMCHCNR03 BIT(27) = wideband 16 kHz (2x TX rate with 160 B page)
 *   - Stock PCMCHCNR03 BIT(26) = A-law select (1 = A-law, 0 = u-law)
 *   - Stock PCMISR03 [31:30] TX_OK, [29:28] RX_OK, [27:26] TX_UA, [25:24] RX_UA
 *   - Exact reproduction of v30 live bugs (tx_ok=2x rx_ok, 0xea80 = alaw2lin(0))
 *     and v29 ISR bit-layout bug, plus stock PCMIMR03=0x3f000000 check.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BIT(n) (1U << (n))

#define PCM_CR			0x00U
#define PCM_CHCNR03		0x04U
#define PCM_TSR03		0x08U
#define PCM_BSIZE03		0x0cU
#define PCM_CH0_TXBSA		0x10U
#define PCM_CH0_RXBSA		0x20U
#define PCM_IMR03		0x30U
#define PCM_ISR03		0x34U
#define PCM_WTSR03		0xd8U

#define PCMCR_INIT_VAL		0x00001800U
#define PCMCR_LINEAR_MODE	BIT(13)
#define PCMCHCNR_CH0_WB		BIT(27)
#define PCMCHCNR_CH0_ALAW	BIT(26)
#define PCMCHCNR_CH0_EN		(BIT(25) | BIT(24))
#define PCMCHCNR_CH0_ALL	(PCMCHCNR_CH0_WB | PCMCHCNR_CH0_ALAW | \
				 PCMCHCNR_CH0_EN)
#define PCM_BSA_OWN_P0		BIT(0)
#define PCM_BSA_OWN_P1		BIT(1)
#define PCM_BSA_OWN_BOTH	(PCM_BSA_OWN_P0 | PCM_BSA_OWN_P1)
#define PCM_BSA_ADDR_MASK	(0x1fffffffU & ~0x3U)

/* True RTL9603CVD stock layout (tables 0x80716790 / 0x807167b0). */
#define PCMISR_CH0_MASK		0xff000000U
#define PCMIMR_CH0_STOCK	0x3f000000U
#define PCMISR_TX_P0_OK		BIT(31)
#define PCMISR_TX_P1_OK		BIT(30)
#define PCMISR_RX_P0_OK		BIT(29)
#define PCMISR_RX_P1_OK		BIT(28)
#define PCMISR_TX_P0_UA		BIT(27)
#define PCMISR_TX_P1_UA		BIT(26)
#define PCMISR_RX_P0_UA		BIT(25)
#define PCMISR_RX_P1_UA		BIT(24)

#define PCM_PAGES		2U
#define PCM_SAMPLES		80U

static const int16_t sine_1khz[8] = {
	0, 5793, 8192, 5793, 0, -5793, -8192, -5793
};

struct mock_pcm {
	uint32_t regs[0x100 / 4];
	int16_t tx_buf[PCM_PAGES * PCM_SAMPLES];
	int16_t rx_buf[PCM_PAGES * PCM_SAMPLES];
	uint32_t tx_dma;
	uint32_t rx_dma;
	uint32_t irq_cnt;
	uint32_t tx_ok[PCM_PAGES];
	uint32_t rx_ok[PCM_PAGES];
	uint32_t tx_ua;
	uint32_t rx_ua;
	uint32_t isr_after_stop;
	int16_t rx_snap[PCM_SAMPLES];
	unsigned int tx_page_idx;
	bool tone_1khz;
	bool ext_loop;
};

static int16_t alaw2lin(uint8_t a)
{
	uint8_t v = (uint8_t)(a ^ 0x55U);
	int seg = (v & 0x70U) >> 4;
	int t = (v & 0x0fU) << 4;

	if (seg == 0) {
		t += 8;
	} else {
		t += 0x108;
		if (seg > 1)
			t <<= (seg - 1);
	}
	return (int16_t)((v & 0x80U) ? t : -t);
}

static int16_t ulaw2lin(uint8_t u)
{
	uint8_t v = (uint8_t)(~u);
	int t = (((v & 0x0fU) << 3) + 0x84) << ((v & 0x70U) >> 4);

	return (int16_t)((v & 0x80U) ? (0x84 - t) : (t - 0x84));
}

static uint32_t rread(const struct mock_pcm *m, uint32_t off)
{
	return m->regs[off / 4];
}

static void rwrite(struct mock_pcm *m, uint32_t off, uint32_t val)
{
	if (off == PCM_ISR03)
		m->regs[off / 4] &= ~val;
	else
		m->regs[off / 4] = val;
}

static void arm_page(struct mock_pcm *m, uint32_t bsa_off, unsigned int page)
{
	rwrite(m, bsa_off, rread(m, bsa_off) | BIT(page & 1U));
}

static void fill_sine(int16_t *dst)
{
	unsigned int i;

	for (i = 0; i < PCM_SAMPLES; i++)
		dst[i] = sine_1khz[i % 8U];
}

static void mock_start(struct mock_pcm *m, bool linear, bool alaw,
		       bool wb, bool imr_stock)
{
	rwrite(m, PCM_CR, PCMCR_INIT_VAL);
	rwrite(m, PCM_CR, 0U);
	rwrite(m, PCM_CR, PCMCR_INIT_VAL | (linear ? PCMCR_LINEAR_MODE : 0U));
	rwrite(m, PCM_TSR03, 0x00020406U);
	rwrite(m, PCM_WTSR03, 0U);
	rwrite(m, PCM_BSIZE03, 0x27000000U);
	rwrite(m, PCM_CH0_TXBSA, m->tx_dma & PCM_BSA_ADDR_MASK);
	rwrite(m, PCM_CH0_RXBSA, m->rx_dma & PCM_BSA_ADDR_MASK);
	arm_page(m, PCM_CH0_TXBSA, 0U);
	arm_page(m, PCM_CH0_RXBSA, 0U);
	arm_page(m, PCM_CH0_TXBSA, 1U);
	arm_page(m, PCM_CH0_RXBSA, 1U);
	rwrite(m, PCM_ISR03, PCMISR_CH0_MASK);
	rwrite(m, PCM_IMR03, imr_stock ? PCMIMR_CH0_STOCK : PCMISR_CH0_MASK);
	rwrite(m, PCM_CHCNR03,
	       PCMCHCNR_CH0_EN |
	       (wb ? PCMCHCNR_CH0_WB : 0U) |
	       (alaw ? PCMCHCNR_CH0_ALAW : 0U));
}

static void mock_tx_isr(struct mock_pcm *m, uint32_t isr)
{
	unsigned int p;

	for (p = 0; p < PCM_PAGES; p++) {
		uint32_t ok = p ? PCMISR_TX_P1_OK : PCMISR_TX_P0_OK;
		uint32_t ua = p ? PCMISR_TX_P1_UA : PCMISR_TX_P0_UA;
		int16_t *dst = m->tx_buf + p * PCM_SAMPLES;

		if (isr & ua)
			m->tx_ua++;
		if (isr & ok)
			m->tx_ok[p]++;
		if (!(isr & (ok | ua)))
			continue;
		if (m->tone_1khz)
			fill_sine(dst);
		else
			memset(dst, 0, PCM_SAMPLES * sizeof(int16_t));
		arm_page(m, PCM_CH0_TXBSA, p);
	}
}

static void mock_rx_isr(struct mock_pcm *m, uint32_t isr)
{
	unsigned int p;

	for (p = 0; p < PCM_PAGES; p++) {
		uint32_t ok = p ? PCMISR_RX_P1_OK : PCMISR_RX_P0_OK;
		uint32_t ua = p ? PCMISR_RX_P1_UA : PCMISR_RX_P0_UA;

		if (isr & ua)
			m->rx_ua++;
		if (isr & ok) {
			m->rx_ok[p]++;
			memcpy(m->rx_snap, m->rx_buf + p * PCM_SAMPLES,
			       PCM_SAMPLES * sizeof(int16_t));
		}
		if (isr & (ok | ua))
			arm_page(m, PCM_CH0_RXBSA, p);
	}
}

static void mock_isr(struct mock_pcm *m)
{
	uint32_t isr = rread(m, PCM_ISR03);

	if (!(isr & rread(m, PCM_IMR03)))
		return;
	rwrite(m, PCM_ISR03, isr);
	m->irq_cnt++;
	mock_tx_isr(m, isr);
	mock_rx_isr(m, isr);
}

static void mock_stop(struct mock_pcm *m)
{
	uint32_t isr;

	rwrite(m, PCM_CHCNR03, rread(m, PCM_CHCNR03) & ~PCMCHCNR_CH0_ALL);
	rwrite(m, PCM_IMR03, 0U);
	rwrite(m, PCM_CR, 0U);
	rwrite(m, PCM_ISR03, PCMISR_CH0_MASK);
	isr = rread(m, PCM_ISR03);
	if (isr & PCMISR_CH0_MASK)
		rwrite(m, PCM_ISR03, isr & PCMISR_CH0_MASK);
	m->isr_after_stop = rread(m, PCM_ISR03);
}

static void hw_tx_step(struct mock_pcm *m)
{
	unsigned int p = m->tx_page_idx & 1U;

	m->tx_page_idx++;
	if (rread(m, PCM_CH0_TXBSA) & BIT(p)) {
		m->regs[PCM_CH0_TXBSA / 4] &= ~BIT(p);
		m->regs[PCM_ISR03 / 4] |= p ? PCMISR_TX_P1_OK : PCMISR_TX_P0_OK;
	} else {
		m->regs[PCM_ISR03 / 4] |= p ? PCMISR_TX_P1_UA : PCMISR_TX_P0_UA;
	}
	mock_isr(m);
}

static void hw_fill_rx(const struct mock_pcm *m, int16_t *dst)
{
	bool linear = (rread(m, PCM_CR) & PCMCR_LINEAR_MODE) != 0U;
	bool alaw = (rread(m, PCM_CHCNR03) & PCMCHCNR_CH0_ALAW) != 0U;
	int16_t idle;
	unsigned int i;

	if (m->ext_loop && linear) {
		memcpy(dst, m->tx_buf + (size_t)(dst - m->rx_buf),
		       PCM_SAMPLES * sizeof(int16_t));
		return;
	}
	idle = linear ? 0 : (alaw ? alaw2lin(0x00U) : ulaw2lin(0x00U));
	for (i = 0; i < PCM_SAMPLES; i++)
		dst[i] = idle;
}

static void hw_tick_10ms(struct mock_pcm *m, unsigned int rx_page)
{
	/* CH0_WB (BIT(27)) with 160 B pages fetches TX at 2x RX rate (as in v30). */
	hw_tx_step(m);
	if (rread(m, PCM_CHCNR03) & PCMCHCNR_CH0_WB)
		hw_tx_step(m);

	if (rread(m, PCM_CH0_RXBSA) & BIT(rx_page)) {
		hw_fill_rx(m, m->rx_buf + rx_page * PCM_SAMPLES);
		m->regs[PCM_CH0_RXBSA / 4] &= ~BIT(rx_page);
		m->regs[PCM_ISR03 / 4] |= rx_page ? PCMISR_RX_P1_OK :
						    PCMISR_RX_P0_OK;
	} else {
		m->regs[PCM_ISR03 / 4] |= rx_page ? PCMISR_RX_P1_UA :
						    PCMISR_RX_P0_UA;
	}
	mock_isr(m);
}

static void init_mock(struct mock_pcm *m, bool ext_loop)
{
	memset(m, 0, sizeof(*m));
	m->tx_dma = 0x02763000U;
	m->rx_dma = 0x026d2000U;
	m->tone_1khz = true;
	m->ext_loop = ext_loop;
	fill_sine(m->tx_buf);
	fill_sine(m->tx_buf + PCM_SAMPLES);
}

static void run_200_ticks(struct mock_pcm *m)
{
	unsigned int t;

	for (t = 0; t < 200U; t++)
		hw_tick_10ms(m, t & 1U);
}

static void assert_counts(const struct mock_pcm *m, uint32_t tx_each,
			  uint32_t rx_each)
{
	assert(m->tx_ok[0] == tx_each);
	assert(m->tx_ok[1] == tx_each);
	assert(m->rx_ok[0] == rx_each);
	assert(m->rx_ok[1] == rx_each);
	assert(m->tx_ua == 0U);
	assert(m->rx_ua == 0U);
}

static void test_v31_nb_linear(struct mock_pcm *m)
{
	/* External/DXS loopback: 1:1 TX=RX (100/100), 0 UA, clean sine. */
	init_mock(m, true);
	mock_start(m, true, false, false, false);
	assert(rread(m, PCM_CR) == 0x3800U);
	assert(rread(m, PCM_CHCNR03) == 0x03000000U);
	assert(rread(m, PCM_WTSR03) == 0U);
	run_200_ticks(m);
	assert_counts(m, 100U, 100U);
	assert(memcmp(m->rx_snap, m->tx_buf, PCM_SAMPLES * sizeof(int16_t)) == 0);
	mock_stop(m);
	assert(m->isr_after_stop == 0U);

	/* Idle external PCM_RX: 1:1 rate, 0x0000. */
	init_mock(m, false);
	mock_start(m, true, false, false, false);
	run_200_ticks(m);
	assert_counts(m, 100U, 100U);
	assert((uint16_t)m->rx_snap[0] == 0x0000U);
}

static void test_v30_repro_and_g711(struct mock_pcm *m)
{
	/* Live v30 1khz_int (CR=0x1800, CHCNR=0x0f000000): 2:1 + 0xea80. */
	init_mock(m, false);
	mock_start(m, false, true, true, false);
	run_200_ticks(m);
	assert_counts(m, 200U, 100U);
	assert(m->irq_cnt == 600U);
	assert((uint16_t)m->rx_snap[0] == 0xea80U);

	/* Live v30 1khz_both_lb (CR=0x3800, CHCNR=0x0f000000): 2:1 + 0x0000. */
	init_mock(m, false);
	mock_start(m, true, true, true, false);
	run_200_ticks(m);
	assert_counts(m, 200U, 100U);
	assert((uint16_t)m->rx_snap[0] == 0x0000U);

	/* NB u-law idle pin -> 0x8284, 1:1 rate. */
	init_mock(m, false);
	mock_start(m, false, false, false, false);
	run_200_ticks(m);
	assert_counts(m, 100U, 100U);
	assert((uint16_t)m->rx_snap[0] == 0x8284U);
}

static void test_stock_imr_rx_only(struct mock_pcm *m)
{
	init_mock(m, true);
	mock_start(m, true, false, false, true);
	run_200_ticks(m);
	assert(m->irq_cnt == 200U);
	assert_counts(m, 100U, 100U);
	assert(memcmp(m->rx_snap, m->tx_buf, PCM_SAMPLES * sizeof(int16_t)) == 0);
}

int main(void)
{
	static struct mock_pcm m;

	assert((uint16_t)alaw2lin(0x00U) == 0xea80U);
	assert((uint16_t)ulaw2lin(0x00U) == 0x8284U);
	test_v31_nb_linear(&m);
	test_v30_repro_and_g711(&m);
	test_stock_imr_rx_only(&m);
	printf("PASS: test_rtl9603d_pcm_isr (v31: 1:1 NB linear, stock IMR 0x3f000000, v30 2:1+0xea80 reproduced)\n");
	return 0;
}
