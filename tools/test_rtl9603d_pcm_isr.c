/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-MMIO unit test for RTL9603CVD PCM DMA page OWN bits [1:0],
 * 100 Hz ping-pong ISR progression, PCMCR BIT(13) internal loopback,
 * W1C PCMISR03 teardown, and 1 kHz tone metric check.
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
#define PCMCHCNR_CH0_EN		(BIT(25) | BIT(24))
#define PCM_BSA_OWN_P0		BIT(0)
#define PCM_BSA_OWN_P1		BIT(1)
#define PCM_BSA_OWN_BOTH	(PCM_BSA_OWN_P0 | PCM_BSA_OWN_P1)
#define PCM_BSA_ADDR_MASK	(0x1fffffffU & ~0x3U)

#define PCMISR_CH0_MASK		0xff000000U
#define PCMISR_TX_P0_OK		BIT(31)
#define PCMISR_TX_P1_OK		BIT(30)
#define PCMISR_TX_P0_UA		BIT(29)
#define PCMISR_TX_P1_UA		BIT(28)
#define PCMISR_RX_P0_OK		BIT(27)
#define PCMISR_RX_P1_OK		BIT(26)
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
	bool int_lb;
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

static void mock_start(struct mock_pcm *m, bool int_lb)
{
	m->int_lb = int_lb;
	rwrite(m, PCM_CR, PCMCR_INIT_VAL);
	rwrite(m, PCM_CR, 0U);
	rwrite(m, PCM_CR, PCMCR_INIT_VAL | (int_lb ? PCMCR_INT_LOOPBACK : 0U));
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
	rwrite(m, PCM_CHCNR03, rread(m, PCM_CHCNR03) | PCMCHCNR_CH0_EN);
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

	rwrite(m, PCM_CHCNR03, rread(m, PCM_CHCNR03) & ~PCMCHCNR_CH0_EN);
	rwrite(m, PCM_IMR03, 0U);
	rwrite(m, PCM_CR, 0U);
	rwrite(m, PCM_ISR03, PCMISR_CH0_MASK);
	isr = rread(m, PCM_ISR03);
	if (isr & PCMISR_CH0_MASK)
		rwrite(m, PCM_ISR03, isr & PCMISR_CH0_MASK);
	m->isr_after_stop = rread(m, PCM_ISR03);
}

/* Simulate 10 ms HW tick across 2 s (200 ticks). */
static void hw_tick_10ms(struct mock_pcm *m, unsigned int page)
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
		if (m->int_lb)
			memcpy(m->rx_buf + page * PCM_SAMPLES,
			       m->tx_buf + page * PCM_SAMPLES,
			       PCM_SAMPLES * sizeof(int16_t));
		m->regs[PCM_CH0_RXBSA / 4] &= ~BIT(page);
		m->regs[PCM_ISR03 / 4] |= page ? PCMISR_RX_P1_OK : PCMISR_RX_P0_OK;
	} else {
		m->regs[PCM_ISR03 / 4] |= page ? PCMISR_RX_P1_UA : PCMISR_RX_P0_UA;
	}
	mock_isr(m);
}

int main(void)
{
	static struct mock_pcm m;
	unsigned int t;

	memset(&m, 0, sizeof(m));
	m.tx_dma = 0x02836000U;
	m.rx_dma = 0x027c4000U;
	m.tone_1khz = true;
	fill_sine(m.tx_buf);
	fill_sine(m.tx_buf + PCM_SAMPLES);

	mock_start(&m, true);
	assert((rread(&m, PCM_CR) & PCMCR_INT_LOOPBACK) != 0U);
	assert((rread(&m, PCM_CH0_TXBSA) & PCM_BSA_OWN_BOTH) == PCM_BSA_OWN_BOTH);
	assert((rread(&m, PCM_CH0_RXBSA) & PCM_BSA_OWN_BOTH) == PCM_BSA_OWN_BOTH);

	for (t = 0; t < 200U; t++)
		hw_tick_10ms(&m, t & 1U);

	assert(m.irq_cnt == 200U);
	assert(m.tx_ok[0] == 100U && m.tx_ok[1] == 100U);
	assert(m.rx_ok[0] == 100U && m.rx_ok[1] == 100U);
	assert(m.tx_ua == 0U && m.rx_ua == 0U);
	assert(memcmp(m.rx_snap, m.tx_buf, PCM_SAMPLES * sizeof(int16_t)) == 0);

	/* Simulate latched RX_P0_OK right before stop; stop must clear it to 0. */
	m.regs[PCM_ISR03 / 4] |= PCMISR_RX_P0_OK;
	mock_stop(&m);
	assert(m.isr_after_stop == 0U);
	assert(rread(&m, PCM_CR) == 0U && rread(&m, PCM_CHCNR03) == 0U);

	printf("PASS: test_rtl9603d_pcm_isr (200 ticks = 100 Hz tx/rx, 0 UA, PCMISR03=0 on stop)\n");
	return 0;
}
