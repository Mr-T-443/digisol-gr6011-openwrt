/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-MMIO unit test for RTL9603CVD PCM DMA page OWN bits [1:0],
 * verified stock PCMISR03 bit layout ([31:30] TX_OK, [29:28] RX_OK,
 * [27:26] TX_UA, [25:24] RX_UA), PCMCHCNR03 BIT(27) linear + BIT(26) ch0 LB,
 * W1C teardown, and reproduction of the v29 rx_ok=0 / tx_ua=rx_ua bug.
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

#define PCMCR_INIT_VAL		0x00001800U
#define PCMCR_INT_LOOPBACK	BIT(13)
#define PCMCHCNR_CH0_LINEAR	BIT(27)
#define PCMCHCNR_CH0_LB		BIT(26)
#define PCMCHCNR_CH0_EN		(BIT(25) | BIT(24))
#define PCMCHCNR_CH0_ALL	(PCMCHCNR_CH0_LINEAR | PCMCHCNR_CH0_LB | \
				 PCMCHCNR_CH0_EN)
#define PCM_BSA_OWN_P0		BIT(0)
#define PCM_BSA_OWN_P1		BIT(1)
#define PCM_BSA_OWN_BOTH	(PCM_BSA_OWN_P0 | PCM_BSA_OWN_P1)
#define PCM_BSA_ADDR_MASK	(0x1fffffffU & ~0x3U)

/* True RTL9603CVD stock layout (tables 0x80716790 / 0x807167b0). */
#define PCMISR_CH0_MASK		0xff000000U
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
	bool tone_1khz;
	bool ch_lb;
	bool cr_lb;
};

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

static void mock_start(struct mock_pcm *m, bool ch_lb, bool cr_lb)
{
	m->ch_lb = ch_lb;
	m->cr_lb = cr_lb;
	rwrite(m, PCM_CR, PCMCR_INIT_VAL);
	rwrite(m, PCM_CR, 0U);
	rwrite(m, PCM_CR, PCMCR_INIT_VAL | (cr_lb ? PCMCR_INT_LOOPBACK : 0U));
	rwrite(m, PCM_TSR03, 0x00020406U);
	rwrite(m, PCM_BSIZE03, 0x27000000U);
	rwrite(m, PCM_CH0_TXBSA, m->tx_dma & PCM_BSA_ADDR_MASK);
	rwrite(m, PCM_CH0_RXBSA, m->rx_dma & PCM_BSA_ADDR_MASK);
	arm_page(m, PCM_CH0_TXBSA, 0U);
	arm_page(m, PCM_CH0_RXBSA, 0U);
	arm_page(m, PCM_CH0_TXBSA, 1U);
	arm_page(m, PCM_CH0_RXBSA, 1U);
	rwrite(m, PCM_ISR03, PCMISR_CH0_MASK);
	rwrite(m, PCM_IMR03, PCMISR_CH0_MASK);
	rwrite(m, PCM_CHCNR03,
	       PCMCHCNR_CH0_EN | PCMCHCNR_CH0_LINEAR |
	       (ch_lb ? PCMCHCNR_CH0_LB : 0U));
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

	if (!isr)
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

static void buggy_v29_isr(struct mock_pcm *m, unsigned int page)
{
	uint32_t isr = rread(m, PCM_ISR03);
	uint32_t tx_ok_bit = page ? PCMISR_TX_P1_OK : PCMISR_TX_P0_OK;
	uint32_t rx_ok_bit = page ? PCMISR_RX_P1_OK : PCMISR_RX_P0_OK;
	uint32_t rx_ua_bit = page ? PCMISR_RX_P1_UA : PCMISR_RX_P0_UA;

	rwrite(m, PCM_ISR03, isr);
	m->irq_cnt++;
	if (isr & tx_ok_bit) {
		m->tx_ok[page]++;
		arm_page(m, PCM_CH0_TXBSA, page);
	}
	if (isr & rx_ok_bit) {
		m->tx_ua++;
		arm_page(m, PCM_CH0_TXBSA, page);
	}
	if (isr & rx_ua_bit) {
		m->rx_ua++;
		arm_page(m, PCM_CH0_RXBSA, page);
	}
}

static void hw_tick_10ms(struct mock_pcm *m, unsigned int page, bool buggy_v29)
{
	uint32_t tx_own = rread(m, PCM_CH0_TXBSA) & BIT(page);
	uint32_t rx_own = rread(m, PCM_CH0_RXBSA) & BIT(page);

	if (tx_own) {
		m->regs[PCM_CH0_TXBSA / 4] &= ~BIT(page);
		m->regs[PCM_ISR03 / 4] |= page ? PCMISR_TX_P1_OK : PCMISR_TX_P0_OK;
	} else {
		m->regs[PCM_ISR03 / 4] |= page ? PCMISR_TX_P1_UA : PCMISR_TX_P0_UA;
	}
	if (rx_own) {
		if (m->ch_lb && (rread(m, PCM_CHCNR03) & PCMCHCNR_CH0_LINEAR))
			memcpy(m->rx_buf + page * PCM_SAMPLES,
			       m->tx_buf + page * PCM_SAMPLES,
			       PCM_SAMPLES * sizeof(int16_t));
		m->regs[PCM_CH0_RXBSA / 4] &= ~BIT(page);
		m->regs[PCM_ISR03 / 4] |= page ? PCMISR_RX_P1_OK : PCMISR_RX_P0_OK;
	} else {
		m->regs[PCM_ISR03 / 4] |= page ? PCMISR_RX_P1_UA : PCMISR_RX_P0_UA;
	}
	if (buggy_v29)
		buggy_v29_isr(m, page);
	else
		mock_isr(m);
}

int main(void)
{
	static struct mock_pcm m;
	unsigned int t;

	/* 1. Verify fixed v30 driver: 200 ticks = 100/100 TX/RX, 0 UA, clean sine */
	memset(&m, 0, sizeof(m));
	m.tx_dma = 0x02763000U;
	m.rx_dma = 0x026d2000U;
	m.tone_1khz = true;
	fill_sine(m.tx_buf);
	fill_sine(m.tx_buf + PCM_SAMPLES);

	mock_start(&m, true, false);
	assert((rread(&m, PCM_CHCNR03) & (PCMCHCNR_CH0_LINEAR | PCMCHCNR_CH0_LB |
					  PCMCHCNR_CH0_EN)) == 0x0f000000U);
	assert((rread(&m, PCM_CR) & PCMCR_INT_LOOPBACK) == 0U);
	assert((rread(&m, PCM_CH0_TXBSA) & PCM_BSA_OWN_BOTH) == PCM_BSA_OWN_BOTH);
	assert((rread(&m, PCM_CH0_RXBSA) & PCM_BSA_OWN_BOTH) == PCM_BSA_OWN_BOTH);

	for (t = 0; t < 200U; t++)
		hw_tick_10ms(&m, t & 1U, false);

	assert(m.irq_cnt == 200U);
	assert(m.tx_ok[0] == 100U && m.tx_ok[1] == 100U);
	assert(m.rx_ok[0] == 100U && m.rx_ok[1] == 100U);
	assert(m.tx_ua == 0U && m.rx_ua == 0U);
	assert(memcmp(m.rx_snap, m.tx_buf, PCM_SAMPLES * sizeof(int16_t)) == 0);

	m.regs[PCM_ISR03 / 4] |= PCMISR_TX_P0_UA;
	mock_stop(&m);
	assert(m.isr_after_stop == 0U);
	assert(rread(&m, PCM_CR) == 0U && rread(&m, PCM_CHCNR03) == 0U);

	/* 2. Reproduce exact v29 symptom when bits [29:28] are treated as TX_UA */
	memset(&m, 0, sizeof(m));
	m.tx_dma = 0x02763000U;
	m.rx_dma = 0x026d2000U;
	mock_start(&m, true, false);
	for (t = 0; t < 200U; t++)
		hw_tick_10ms(&m, t & 1U, true);
	assert(m.tx_ok[0] == 100U && m.tx_ok[1] == 100U);
	assert(m.rx_ok[0] == 0U && m.rx_ok[1] == 0U);
	assert(m.tx_ua == 100U && m.rx_ua == 100U);

	printf("PASS: test_rtl9603d_pcm_isr (v30: 100/100 TX/RX, 0 UA, CH0_LB+LIN; v29 bug reproduced)\n");
	return 0;
}
