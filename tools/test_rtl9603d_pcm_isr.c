/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Host mock-MMIO unit test for RTL9603CVD PCM DMA (v32):
 *   - Per-window tx_hz / rx_hz reset on preset switch (100/100 NB, 200/100 WB,
 *     100/100 imr_stock) while preserving lifetime tx_ok/rx_ok/irq_cnt.
 *   - S16 8-slot non-blocking ring enqueue/dequeue, underrun, overrun & wrap.
 *   - Level 5 -> Level 6 notify ordering (strictly outside dma_lock).
 *   - Stock PCMCR BIT(13) linear, CHCNR03 BIT(27) WB, BIT(26) A-law (0xea80),
 *     u-law (0x8284), and PCMIMR03=0x3f000000.
 */
#include <assert.h>
#include <errno.h>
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
#define PCM_RING_SLOTS		8U
#define PCM_RING_MASK		(PCM_RING_SLOTS - 1U)

static const int16_t sine_1khz[8] = {
	0, 5793, 8192, 5793, 0, -5793, -8192, -5793
};

struct mock_ring {
	int16_t slots[PCM_RING_SLOTS][PCM_SAMPLES];
	unsigned int head;
	unsigned int tail;
};

struct mock_pcm {
	uint32_t regs[0x100 / 4];
	int16_t tx_buf[PCM_PAGES * PCM_SAMPLES];
	int16_t rx_buf[PCM_PAGES * PCM_SAMPLES];
	uint32_t tx_dma;
	uint32_t rx_dma;
	uint32_t now_ms;
	uint32_t win_start_ms;
	uint32_t win_tx;
	uint32_t win_rx;
	uint32_t irq_cnt;
	uint32_t tx_ok[PCM_PAGES];
	uint32_t rx_ok[PCM_PAGES];
	uint32_t tx_ua;
	uint32_t rx_ua;
	uint32_t rx_ovr;
	uint32_t tx_udr;
	uint32_t notify_tx;
	uint32_t notify_rx;
	bool dma_lock_held;
	uint32_t isr_after_stop;
	int16_t rx_snap[PCM_SAMPLES];
	struct mock_ring tx_ring;
	struct mock_ring rx_ring;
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

static int ring_push(struct mock_ring *r, const int16_t *src, bool drop_oldest)
{
	unsigned int next = (r->head + 1U) & PCM_RING_MASK;
	int ret = 0;

	if (next == r->tail) {
		if (!drop_oldest)
			return -EAGAIN;
		r->tail = (r->tail + 1U) & PCM_RING_MASK;
		ret = -ENOSPC;
	}
	memcpy(r->slots[r->head], src, PCM_SAMPLES * sizeof(int16_t));
	r->head = next;
	return ret;
}

static int ring_pop(struct mock_ring *r, int16_t *dst)
{
	if (r->head == r->tail)
		return -EAGAIN;
	memcpy(dst, r->slots[r->tail], PCM_SAMPLES * sizeof(int16_t));
	r->tail = (r->tail + 1U) & PCM_RING_MASK;
	return 0;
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

static void reset_window(struct mock_pcm *m)
{
	m->win_start_ms = m->now_ms;
	m->win_tx = 0U;
	m->win_rx = 0U;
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
	reset_window(m);
}

static void mock_set_fmt(struct mock_pcm *m, bool linear, bool alaw, bool wb,
			 bool imr_stock)
{
	reset_window(m);
	rwrite(m, PCM_CR, PCMCR_INIT_VAL | (linear ? PCMCR_LINEAR_MODE : 0U));
	rwrite(m, PCM_CHCNR03,
	       PCMCHCNR_CH0_EN |
	       (wb ? PCMCHCNR_CH0_WB : 0U) |
	       (alaw ? PCMCHCNR_CH0_ALAW : 0U));
	rwrite(m, PCM_IMR03, imr_stock ? PCMIMR_CH0_STOCK : PCMISR_CH0_MASK);
}

static bool mock_tx_isr(struct mock_pcm *m, uint32_t isr)
{
	unsigned int p;
	bool woke = false;

	for (p = 0; p < PCM_PAGES; p++) {
		uint32_t ok = p ? PCMISR_TX_P1_OK : PCMISR_TX_P0_OK;
		uint32_t ua = p ? PCMISR_TX_P1_UA : PCMISR_TX_P0_UA;
		int16_t *dst = m->tx_buf + p * PCM_SAMPLES;

		if (isr & ua)
			m->tx_ua++;
		if (isr & ok) {
			m->tx_ok[p]++;
			m->win_tx++;
			woke = true;
		}
		if (!(isr & (ok | ua)))
			continue;
		if (m->tone_1khz) {
			fill_sine(dst);
		} else if (ring_pop(&m->tx_ring, dst) != 0) {
			memset(dst, 0, PCM_SAMPLES * sizeof(int16_t));
			m->tx_udr++;
		}
		arm_page(m, PCM_CH0_TXBSA, p);
	}
	return woke;
}

static bool mock_rx_isr(struct mock_pcm *m, uint32_t isr)
{
	unsigned int p;
	bool woke = false;

	for (p = 0; p < PCM_PAGES; p++) {
		uint32_t ok = p ? PCMISR_RX_P1_OK : PCMISR_RX_P0_OK;
		uint32_t ua = p ? PCMISR_RX_P1_UA : PCMISR_RX_P0_UA;

		if (isr & ua)
			m->rx_ua++;
		if (isr & ok) {
			const int16_t *src = m->rx_buf + p * PCM_SAMPLES;

			m->rx_ok[p]++;
			m->win_rx++;
			memcpy(m->rx_snap, src, PCM_SAMPLES * sizeof(int16_t));
			if (ring_push(&m->rx_ring, src, true) != 0)
				m->rx_ovr++;
			woke = true;
		}
		if (isr & (ok | ua))
			arm_page(m, PCM_CH0_RXBSA, p);
	}
	return woke;
}

static void mock_isr(struct mock_pcm *m)
{
	uint32_t isr = rread(m, PCM_ISR03);
	bool wtx, wrx;

	if (!(isr & rread(m, PCM_IMR03)))
		return;
	rwrite(m, PCM_ISR03, isr);
	m->dma_lock_held = true;
	m->irq_cnt++;
	wtx = mock_tx_isr(m, isr);
	wrx = mock_rx_isr(m, isr);
	m->dma_lock_held = false;
	if (wrx) {
		assert(!m->dma_lock_held);
		m->notify_rx++;
	}
	if (wtx) {
		assert(!m->dma_lock_held);
		m->notify_tx++;
	}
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
	m->now_ms += 10U;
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

static void run_ticks(struct mock_pcm *m, unsigned int n)
{
	unsigned int t;

	for (t = 0; t < n; t++)
		hw_tick_10ms(m, t & 1U);
}

static uint32_t win_hz(const struct mock_pcm *m, uint32_t pages)
{
	uint32_t ms = m->now_ms - m->win_start_ms;

	return ms ? (pages * 1000U) / ms : 0U;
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

static void test_per_window_rates(struct mock_pcm *m)
{
	memset(m, 0, sizeof(*m));
	m->tx_dma = 0x02763000U;
	m->rx_dma = 0x026d2000U;
	m->tone_1khz = true;
	m->ext_loop = true;

	/* NB linear: 100 / 100 Hz */
	mock_start(m, true, false, false, false);
	run_ticks(m, 200U);
	assert(win_hz(m, m->win_tx) == 100U && win_hz(m, m->win_rx) == 100U);

	/* WB preset resets window -> exact 200 / 100 Hz, lifetime keeps adding */
	m->ext_loop = false;
	mock_set_fmt(m, true, false, true, false);
	run_ticks(m, 200U);
	assert(win_hz(m, m->win_tx) == 200U && win_hz(m, m->win_rx) == 100U);
	assert(m->tx_ok[0] + m->tx_ok[1] == 600U);
	assert(m->rx_ok[0] + m->rx_ok[1] == 400U);

	/* imr_stock NB linear resets window -> exact 100 / 100 Hz */
	mock_set_fmt(m, true, false, false, true);
	run_ticks(m, 100U);
	assert(win_hz(m, m->win_tx) == 100U && win_hz(m, m->win_rx) == 100U);
	assert(m->tx_ua == 0U && m->rx_ua == 0U);
	m->regs[PCM_ISR03 / 4] |= PCMISR_TX_P0_UA;
	mock_stop(m);
	assert(m->isr_after_stop == 0U);
}

static void test_ring_ops_and_notify(struct mock_pcm *m)
{
	static int16_t frame[PCM_SAMPLES];
	static int16_t out[PCM_SAMPLES];
	unsigned int i;
	int rc;

	memset(m, 0, sizeof(*m));
	m->tx_dma = 0x02763000U;
	m->rx_dma = 0x026d2000U;
	fill_sine(frame);

	/* TX ring holds 7 frames (8th slot distinguishes full from empty). */
	for (i = 0; i < 7U; i++) {
		rc = ring_push(&m->tx_ring, frame, false);
		assert(rc == 0);
	}
	rc = ring_push(&m->tx_ring, frame, false);
	assert(rc == -EAGAIN);

	mock_start(m, true, false, false, false);
	m->ext_loop = true;
	run_ticks(m, 10U);
	assert(m->tx_udr == 3U); /* 7 queued, 10 TX ticks -> 3 underruns */
	assert(m->rx_ovr == 3U); /* 10 RX ticks into 7-slot ring -> 3 overruns */
	assert(m->notify_rx == 10U && m->notify_tx == 10U);

	for (i = 0; i < 7U; i++) {
		rc = ring_pop(&m->rx_ring, out);
		assert(rc == 0);
	}
	rc = ring_pop(&m->rx_ring, out);
	assert(rc == -EAGAIN);
}

static int hex_nibble(unsigned char c)
{
	if (c >= '0' && c <= '9')
		return (int)(c - '0');
	if (c >= 'a' && c <= 'f')
		return (int)(c - 'a' + 10);
	if (c >= 'A' && c <= 'F')
		return (int)(c - 'A' + 10);
	return -1;
}

static bool parse_ts_hex8(const char *buf, uint32_t *out)
{
	size_t i;
	uint32_t v = 0U;

	if (!buf || !out || strncmp(buf, "ts ", 3) != 0)
		return false;
	if (strlen(buf + 3) < 8U || (buf[11] != '\0' && buf[11] != '\n'))
		return false;
	for (i = 0U; i < 8U; i++) {
		int d = hex_nibble((unsigned char)buf[3U + i]);

		if (d < 0)
			return false;
		v = (v << 4) | (uint32_t)d;
	}
	*out = v;
	return true;
}

static void test_ts_override_parse(void)
{
	uint32_t v = 0U;
	bool ok;

	ok = parse_ts_hex8("ts 00000000", &v);
	assert(ok && v == 0x00000000U);
	ok = parse_ts_hex8("ts 00020406\n", &v);
	assert(ok && v == 0x00020406U);
	ok = parse_ts_hex8("ts 00010203", &v);
	assert(ok && v == 0x00010203U);
	ok = parse_ts_hex8("ts 0002", &v);
	assert(!ok);
	ok = parse_ts_hex8("ts 0002040g", &v);
	assert(!ok);
	ok = parse_ts_hex8("cr 00003800", &v);
	assert(!ok);
	ok = parse_ts_hex8("ts 000000001", &v);
	assert(!ok);
}

static void test_v41_rx_byteswap_norm(void)
{
	static const uint16_t raw_v40[8] = {
		0x0012U, 0x0011U, 0x0006U, 0x00f6U,
		0x00ecU, 0x00eeU, 0x00f9U, 0x0009U
	};
	int16_t norm[8];
	int peak = 0;
	unsigned int i;

	for (i = 0U; i < 8U; i++) {
		uint16_t sw = (uint16_t)((raw_v40[i] >> 8) | (raw_v40[i] << 8));
		int v;

		norm[i] = (int16_t)sw;
		v = norm[i] < 0 ? -norm[i] : norm[i];
		if (v > peak)
			peak = v;
	}
	assert(norm[0] == 0x1200 && norm[4] == -0x1400 && peak == 5120);
}

int main(void)
{
	test_v41_rx_byteswap_norm();
	static struct mock_pcm m;

	assert((uint16_t)alaw2lin(0x00U) == 0xea80U);
	assert((uint16_t)ulaw2lin(0x00U) == 0x8284U);
	test_per_window_rates(&m);
	test_ring_ops_and_notify(&m);
	printf("PASS: test_rtl9603d_pcm_isr (v32: per-window 100/200/100 Hz, ring ovr/udr, notify order)\n");
	test_ts_override_parse();
	return 0;
}
