// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9603CVD / RTL9601D-VD (chip id 0x96032000) PCM controller driver.
 *
 * Clean-room Phase 3 v32 driver for the DIGISOL DG-GR6011 FXS port
 * (MaxLinear DUSLIC XS / PEF32001 over standard PCM, GISR IRQ 17).
 *
 * Stock-verified register semantics (live-confirmed in v31):
 *   - ZERO active writes at probe(): no PCM/ip_en_rst MMIO writes, no regmap
 *     writes, no GPIO requests/toggles, no IRQ registration, no DMA allocs.
 *   - PCMISR03 ch0: [31:30] TX OK, [29:28] RX OK, [27:26] TX UA, [25:24] RX UA.
 *   - PCMCR (0x00): 0x1800 base; BIT(13) = 16-bit linear (0 = G.711 companded).
 *   - PCMCHCNR03 ch0: BIT(27) = wideband 16 kHz (0 = NB 8 kHz, 160 B/10 ms);
 *     BIT(26) = A-law when BIT(13)=0 (1 = A-law 0xea80, 0 = u-law 0x8284);
 *     [25:24] = TX/RX enable.
 *   - Binds to /dev/rtkfxs0 glue via struct rtl9603d_pcm_ops when
 *     CONFIG_REALTEK_RTL9603D_RTKFXS is enabled (notify calls run strictly
 *     outside pcm->dma_lock: Level 5 -> Level 6).
 *   - Per-window rate counters (win_ms, win_tx, win_rx, tx_hz, rx_hz) reset
 *     on every preset change while preserving lifetime irq_cnt/tx_ok/rx_ok.
 *   - ip_en_rst (0x18000600) is read BEFORE accessing 0x18008000..0x180080e0;
 *     IO_MODE_EN (0x1b023014) strictly RMWs GENMASK(14, 13) -> BIT(14);
 *     SDS_CFG (0x1b000200) is strictly read-only; forbidden GPIOs rejected.
 *   - Never embeds vendor firmware blobs (dxs/fw_dxs-2.1.3.bin, IBB12_R600.BIN).
 */

#include <linux/build_bug.h>
#include <linux/cpumask.h>
#include <linux/ctype.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/err.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/math64.h>
#include <linux/mfd/syscon.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/seq_file.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/swab.h>
#include <linux/uaccess.h>

#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
#include "rtl9603d_rtkfxs.h"
#endif

#define RTL9603D_PCM_MMIO_SPAN		0x100U
#define RTL9603D_PCM_MAX_REG_OFFSET	0xe0U

/* SoC IP enable/reset register (stock 0x801beb5c enables PCM/VoIP here). */
#define RTL9603D_IP_EN_RST_PHYS		0x18000600UL
#define RTL9603D_IP_EN_RST_SIZE		4U
#define RTL9603D_IP_EN_PCM_BIT26	BIT(26)
#define RTL9603D_IP_EN_PCM_BASE		0x00001805U
#define RTL9603D_IP_EN_PCM_MASK		(RTL9603D_IP_EN_PCM_BIT26 | \
					 RTL9603D_IP_EN_PCM_BASE)

/* Switch syscon registers (base 0x1b000000). */
#define RTL9603D_SW_SDS_CFG		0x00200U
#define RTL9603D_SW_SDS_MODE_MASK	0x1fU
#define RTL9603D_SW_SDS_MODE_FIBER_1G	0x04U
#define RTL9603D_SW_SDS_MODE_GPON	0x08U
#define RTL9603D_SW_SDS_MODE_EPON	0x0cU
#define RTL9603D_SW_SDS_MODE_OFF	0x1fU

#define RTL9603D_SW_IO_MODE_EN		0x23014U
#define RTL9603D_SW_IO_MODE_I2C_MST1	BIT(12)
#define RTL9603D_SW_IO_MODE_SLIC_9603D	BIT(14)
#define RTL9603D_SW_IO_MODE_9603D_MASK	GENMASK(14, 13)
#define RTL9603D_SW_IO_MODE_SLIC_ZSI	BIT(16)
#define RTL9603D_SW_IO_MODE_SLIC_PCM	BIT(17)
#define RTL9603D_SW_IO_MODE_PROT_MASK	(RTL9603D_SW_IO_MODE_I2C_MST1 | \
					 GENMASK(17, 15))

/* Forbidden SoC GPIO bank/pin addresses (never claim or drive). */
#define RTL9603D_GPIO0_OFF		0x3300U
#define RTL9603D_GPIO1_OFF		0x331cU
#define RTL9603D_GPIO_PON_TXDIS_PIN	2U	/* gpio0-2: &pon laser gate */
#define RTL9603D_GPIO_PWR_LED_PIN	3U	/* gpio1-3 (35): green:power */
#define RTL9603D_GPIO_BTN_RESET_PIN	5U	/* gpio1-5 (37): btn:reset */
#define RTL9603D_GPIO_RESET_HOLD_MS	200U
#define RTL9603D_IP_EN_SETTLE_MS	100U

/* PCM controller registers (0x18008000..0x180080e0, 4 banks x 4 channels). */
#define RTL9603D_PCM_CR			0x00U
#define RTL9603D_PCM_CHCNR03		0x04U
#define RTL9603D_PCM_TSR03		0x08U
#define RTL9603D_PCM_BSIZE03		0x0cU
#define RTL9603D_PCM_CH0_TXBSA		0x10U
#define RTL9603D_PCM_CH1_TXBSA		0x14U
#define RTL9603D_PCM_CH2_TXBSA		0x18U
#define RTL9603D_PCM_CH3_TXBSA		0x1cU
#define RTL9603D_PCM_CH0_RXBSA		0x20U
#define RTL9603D_PCM_CH1_RXBSA		0x24U
#define RTL9603D_PCM_CH2_RXBSA		0x28U
#define RTL9603D_PCM_CH3_RXBSA		0x2cU
#define RTL9603D_PCM_IMR03		0x30U
#define RTL9603D_PCM_ISR03		0x34U

#define RTL9603D_PCM_CHCNR47		0x38U
#define RTL9603D_PCM_TSR47		0x3cU
#define RTL9603D_PCM_BSIZE47		0x40U
#define RTL9603D_PCM_CH4_TXBSA		0x44U
#define RTL9603D_PCM_CH5_TXBSA		0x48U
#define RTL9603D_PCM_CH6_TXBSA		0x4cU
#define RTL9603D_PCM_CH7_TXBSA		0x50U
#define RTL9603D_PCM_CH4_RXBSA		0x54U
#define RTL9603D_PCM_CH5_RXBSA		0x58U
#define RTL9603D_PCM_CH6_RXBSA		0x5cU
#define RTL9603D_PCM_CH7_RXBSA		0x60U
#define RTL9603D_PCM_IMR47		0x64U
#define RTL9603D_PCM_ISR47		0x68U

#define RTL9603D_PCM_CHCNR811		0x6cU
#define RTL9603D_PCM_TSR811		0x70U
#define RTL9603D_PCM_BSIZE811		0x74U
#define RTL9603D_PCM_CH8_TXBSA		0x78U
#define RTL9603D_PCM_CH9_TXBSA		0x7cU
#define RTL9603D_PCM_CH10_TXBSA		0x80U
#define RTL9603D_PCM_CH11_TXBSA		0x84U
#define RTL9603D_PCM_CH8_RXBSA		0x88U
#define RTL9603D_PCM_CH9_RXBSA		0x8cU
#define RTL9603D_PCM_CH10_RXBSA		0x90U
#define RTL9603D_PCM_CH11_RXBSA		0x94U
#define RTL9603D_PCM_IMR811		0x98U
#define RTL9603D_PCM_ISR811		0x9cU

#define RTL9603D_PCM_CHCNR1215		0xa0U
#define RTL9603D_PCM_TSR1215		0xa4U
#define RTL9603D_PCM_BSIZE1215		0xa8U
#define RTL9603D_PCM_CH12_TXBSA		0xacU
#define RTL9603D_PCM_CH13_TXBSA		0xb0U
#define RTL9603D_PCM_CH14_TXBSA		0xb4U
#define RTL9603D_PCM_CH15_TXBSA		0xb8U
#define RTL9603D_PCM_CH12_RXBSA		0xbcU
#define RTL9603D_PCM_CH13_RXBSA		0xc0U
#define RTL9603D_PCM_CH14_RXBSA		0xc4U
#define RTL9603D_PCM_CH15_RXBSA		0xc8U
#define RTL9603D_PCM_IMR1215		0xccU
#define RTL9603D_PCM_ISR1215		0xd0U

#define RTL9603D_PCM_INTMAP		0xd4U
#define RTL9603D_PCM_WTSR03		0xd8U
#define RTL9603D_PCM_WTSR47		0xdcU
#define RTL9603D_PCM_BUFOWCHK		0xe0U

#define RTL9603D_PCMCR_INIT_VAL		0x00001800U
#define RTL9603D_PCMCR_LINEAR_MODE	BIT(13)
#define RTL9603D_PCMTSR_DEFAULT		0x00020406U
#define RTL9603D_PCMCHCNR_CH0_WB	BIT(27)
#define RTL9603D_PCMCHCNR_CH0_ALAW	BIT(26)
#define RTL9603D_PCMCHCNR_CH0_EN	(BIT(25) | BIT(24))
#define RTL9603D_PCMCHCNR_CH0_ALL	(RTL9603D_PCMCHCNR_CH0_WB | \
					 RTL9603D_PCMCHCNR_CH0_ALAW | \
					 RTL9603D_PCMCHCNR_CH0_EN)
#define RTL9603D_PCM_DMA_ADDR_MASK	0x1fffffffU
#define RTL9603D_PCM_BSA_OWN_P0		BIT(0)
#define RTL9603D_PCM_BSA_OWN_P1		BIT(1)
#define RTL9603D_PCM_BSA_OWN_BOTH	(RTL9603D_PCM_BSA_OWN_P0 | \
					 RTL9603D_PCM_BSA_OWN_P1)
#define RTL9603D_PCM_BSA_ADDR_MASK	(RTL9603D_PCM_DMA_ADDR_MASK & ~0x3U)

#define RTL9603D_PCMISR_CH0_MASK	0xff000000U
#define RTL9603D_PCMIMR_CH0_STOCK	0x3f000000U
#define RTL9603D_PCMISR_CH0_TX_P0_OK	BIT(31)
#define RTL9603D_PCMISR_CH0_TX_P1_OK	BIT(30)
#define RTL9603D_PCMISR_CH0_RX_P0_OK	BIT(29)
#define RTL9603D_PCMISR_CH0_RX_P1_OK	BIT(28)
#define RTL9603D_PCMISR_CH0_TX_P0_UA	BIT(27)
#define RTL9603D_PCMISR_CH0_TX_P1_UA	BIT(26)
#define RTL9603D_PCMISR_CH0_RX_P0_UA	BIT(25)
#define RTL9603D_PCMISR_CH0_RX_P1_UA	BIT(24)

/* Ping-pong DMA geometry: 10 ms @ 8 kHz, 16-bit linear mono (80 samples). */
#define RTL9603D_PCM_PAGES		2U
#define RTL9603D_PCM_SAMPLES		80U
#define RTL9603D_PCM_PAGE_BYTES		(RTL9603D_PCM_SAMPLES * sizeof(s16))
#define RTL9603D_PCM_DMA_BYTES		(RTL9603D_PCM_PAGES * \
					 RTL9603D_PCM_PAGE_BYTES)
#define RTL9603D_PCM_RING_SLOTS		8U
#define RTL9603D_PCM_RING_MASK		(RTL9603D_PCM_RING_SLOTS - 1U)
#define RTL9603D_PCM_BSIZE_CH0_VAL	(((RTL9603D_PCM_PAGE_BYTES >> 2) - 1U) << 24)
#define RTL9603D_PCM_LOOP_PERIOD	8U
#define RTL9603D_PCM_LOOP_WAIT_MS	120U
#define RTL9603D_PCM_PASS_PERMILLE	995U
#define RTL9603D_PCM_DUMP_COUNT		57U

struct rtl9603d_pcm_reg_desc {
	const char *name;
	u16 offset;
};

static const struct rtl9603d_pcm_reg_desc rtl9603d_pcm_reg_table[] = {
	{ "PCMCR",        RTL9603D_PCM_CR },
	{ "PCMCHCNR03",   RTL9603D_PCM_CHCNR03 },
	{ "PCMTSR03",     RTL9603D_PCM_TSR03 },
	{ "PCMBSIZE03",   RTL9603D_PCM_BSIZE03 },
	{ "CH0TXBSA",     RTL9603D_PCM_CH0_TXBSA },
	{ "CH1TXBSA",     RTL9603D_PCM_CH1_TXBSA },
	{ "CH2TXBSA",     RTL9603D_PCM_CH2_TXBSA },
	{ "CH3TXBSA",     RTL9603D_PCM_CH3_TXBSA },
	{ "CH0RXBSA",     RTL9603D_PCM_CH0_RXBSA },
	{ "CH1RXBSA",     RTL9603D_PCM_CH1_RXBSA },
	{ "CH2RXBSA",     RTL9603D_PCM_CH2_RXBSA },
	{ "CH3RXBSA",     RTL9603D_PCM_CH3_RXBSA },
	{ "PCMIMR03",     RTL9603D_PCM_IMR03 },
	{ "PCMISR03",     RTL9603D_PCM_ISR03 },
	{ "PCMCHCNR47",   RTL9603D_PCM_CHCNR47 },
	{ "PCMTSR47",     RTL9603D_PCM_TSR47 },
	{ "PCMBSIZE47",   RTL9603D_PCM_BSIZE47 },
	{ "CH4TXBSA",     RTL9603D_PCM_CH4_TXBSA },
	{ "CH5TXBSA",     RTL9603D_PCM_CH5_TXBSA },
	{ "CH6TXBSA",     RTL9603D_PCM_CH6_TXBSA },
	{ "CH7TXBSA",     RTL9603D_PCM_CH7_TXBSA },
	{ "CH4RXBSA",     RTL9603D_PCM_CH4_RXBSA },
	{ "CH5RXBSA",     RTL9603D_PCM_CH5_RXBSA },
	{ "CH6RXBSA",     RTL9603D_PCM_CH6_RXBSA },
	{ "CH7RXBSA",     RTL9603D_PCM_CH7_RXBSA },
	{ "PCMIMR47",     RTL9603D_PCM_IMR47 },
	{ "PCMISR47",     RTL9603D_PCM_ISR47 },
	{ "PCMCHCNR811",  RTL9603D_PCM_CHCNR811 },
	{ "PCMTSR811",    RTL9603D_PCM_TSR811 },
	{ "PCMBSIZE811",  RTL9603D_PCM_BSIZE811 },
	{ "CH8TXBSA",     RTL9603D_PCM_CH8_TXBSA },
	{ "CH9TXBSA",     RTL9603D_PCM_CH9_TXBSA },
	{ "CH10TXBSA",    RTL9603D_PCM_CH10_TXBSA },
	{ "CH11TXBSA",    RTL9603D_PCM_CH11_TXBSA },
	{ "CH8RXBSA",     RTL9603D_PCM_CH8_RXBSA },
	{ "CH9RXBSA",     RTL9603D_PCM_CH9_RXBSA },
	{ "CH10RXBSA",    RTL9603D_PCM_CH10_RXBSA },
	{ "CH11RXBSA",    RTL9603D_PCM_CH11_RXBSA },
	{ "PCMIMR811",    RTL9603D_PCM_IMR811 },
	{ "PCMISR811",    RTL9603D_PCM_ISR811 },
	{ "PCMCHCNR1215", RTL9603D_PCM_CHCNR1215 },
	{ "PCMTSR1215",   RTL9603D_PCM_TSR1215 },
	{ "PCMBSIZE1215", RTL9603D_PCM_BSIZE1215 },
	{ "CH12TXBSA",    RTL9603D_PCM_CH12_TXBSA },
	{ "CH13TXBSA",    RTL9603D_PCM_CH13_TXBSA },
	{ "CH14TXBSA",    RTL9603D_PCM_CH14_TXBSA },
	{ "CH15TXBSA",    RTL9603D_PCM_CH15_TXBSA },
	{ "CH12RXBSA",    RTL9603D_PCM_CH12_RXBSA },
	{ "CH13RXBSA",    RTL9603D_PCM_CH13_RXBSA },
	{ "CH14RXBSA",    RTL9603D_PCM_CH14_RXBSA },
	{ "CH15RXBSA",    RTL9603D_PCM_CH15_RXBSA },
	{ "PCMIMR1215",   RTL9603D_PCM_IMR1215 },
	{ "PCMISR1215",   RTL9603D_PCM_ISR1215 },
	{ "PCMINTMAP",    RTL9603D_PCM_INTMAP },
	{ "PCMWTSR03",    RTL9603D_PCM_WTSR03 },
	{ "PCMWTSR47",    RTL9603D_PCM_WTSR47 },
	{ "PCMBUFOWCHK",  RTL9603D_PCM_BUFOWCHK },
};

/* Exact 1 kHz sine @ 8 kHz (peak = 8192) and Q14 DFT basis. */
static const s16 rtl9603d_sine_1khz[RTL9603D_PCM_LOOP_PERIOD] = {
	0, 5793, 8192, 5793, 0, -5793, -8192, -5793
};

static const s32 rtl9603d_cos_q14[RTL9603D_PCM_LOOP_PERIOD] = {
	16384, 11585, 0, -11585, -16384, -11585, 0, 11585
};

static const s32 rtl9603d_sin_q14[RTL9603D_PCM_LOOP_PERIOD] = {
	0, 11585, 16384, 11585, 0, -11585, -16384, -11585
};

static_assert(ARRAY_SIZE(rtl9603d_pcm_reg_table) == RTL9603D_PCM_DUMP_COUNT,
	      "PCM register table count mismatch");
static_assert((RTL9603D_SW_IO_MODE_9603D_MASK & RTL9603D_SW_IO_MODE_PROT_MASK) == 0U,
	      "RTL9603CVD SLIC IO_MODE_EN mask must not overlap protected bits");
static_assert(RTL9603D_PCM_BSIZE_CH0_VAL == 0x27000000U,
	      "160 B PCM page must encode PCMBSIZE03 ch0 = 0x27");
static_assert(RTL9603D_PCM_BSA_OWN_BOTH == 0x3U,
	      "PCM page OWN bits must occupy BSA[1:0]");
static_assert(RTL9603D_PCMCR_LINEAR_MODE == 0x2000U,
	      "PCMCR linear mode must match stock 0x803ea0b8 BIT(13)");
static_assert(RTL9603D_PCMCHCNR_CH0_WB == 0x08000000U,
	      "CH0 wideband mode must match stock 0x803e9110 BIT(27)");
static_assert(RTL9603D_PCMCHCNR_CH0_ALAW == 0x04000000U,
	      "CH0 A-law select must match stock 0x803ea184 BIT(26)");
static_assert(RTL9603D_PCMIMR_CH0_STOCK == 0x3f000000U,
	      "Stock PCMIMR03 mask must match 0x803e7c54");
static_assert((RTL9603D_PCM_RING_SLOTS & RTL9603D_PCM_RING_MASK) == 0U,
	      "PCM ring slot count must be a power of two");

struct rtl9603d_pcm_tone_metrics {
	u32 peak;
	u32 energy_1khz_pm;
	u64 total_energy;
};

struct rtl9603d_pcm_loop_stats {
	bool valid;
	bool byteswap;
	u32 frames_captured;
	struct rtl9603d_pcm_tone_metrics raw;
	struct rtl9603d_pcm_tone_metrics swapped;
};

struct rtl9603d_pcm_mode_cmd {
	const char *name;
	bool linear_mode;
	bool alaw_mode;
	bool wideband;
};

static const struct rtl9603d_pcm_mode_cmd rtl9603d_pcm_loop_modes[] = {
	{ "1khz_int",     true,  false, false },
	{ "1khz_nb_lin",  true,  false, false },
	{ "1khz_cr_lb",   true,  false, false },
	{ "1khz_both_lb", true,  true,  false },
	{ "1khz_alaw",    false, true,  false },
	{ "1khz_ulaw",    false, false, false },
	{ "1khz_wb",      true,  false, true  },
};

struct rtl9603d_pcm_fmt_snap {
	u32 cr;
	u32 chcnr;
	u32 tsr;
	u32 bsize;
	u32 imr;
	u32 wtsr;
	u32 bufow;
};

struct rtl9603d_pcm_ring {
	s16 slots[RTL9603D_PCM_RING_SLOTS][RTL9603D_PCM_SAMPLES];
	unsigned int head;
	unsigned int tail;
};

struct rtl9603d_pcm {
	struct device *dev;
	struct mutex lock;		/* Level 3 */
	spinlock_t dma_lock;		/* Level 5 */
	void __iomem *base;
	void __iomem *ip_en_rst;
	resource_size_t span;
	struct regmap *switch_regmap;
	struct gpio_desc *reset_gpio;
	struct dentry *dbg_dir;
	int irq;

	bool has_switch_snap;
	bool has_ip_en;
	bool mmio_readable;
	bool ip_en_modified;
	bool iomode_applied;
	bool reset_pulsed;
	bool irq_requested;
	bool dma_active;
	bool tone_1khz;
	bool linear_mode;	/* PCMCR BIT(13): 1=16-bit linear, 0=G.711 */
	bool alaw_mode;		/* PCMCHCNR03 BIT(26): 1=A-law, 0=u-law */
	bool wideband;		/* PCMCHCNR03 BIT(27): 1=WB 16kHz, 0=NB 8kHz */
	bool imr_stock;		/* true: 0x3f000000; false: 0xff000000 */
	bool has_tsr_override;
	u32 tsr_override;
	bool rx_byteswap;
	bool has_active_snap;
	bool rtkfxs_bound;

	u32 ip_en_rst_boot;
	u32 ip_en_added_bits;
	u32 io_mode_en_boot;
	u32 iomode_saved_bits;
	u32 sds_cfg_boot;
	u32 isr_after_stop;
	u32 tx_bsa_active;
	u32 rx_bsa_active;
	struct rtl9603d_pcm_fmt_snap active_fmt;
	u32 boot_regs[RTL9603D_PCM_DUMP_COUNT];
	u32 active_regs[RTL9603D_PCM_DUMP_COUNT];

	void *tx_buf;
	void *rx_buf;
	dma_addr_t tx_dma;
	dma_addr_t rx_dma;

	/* Lifetime counters + per-window rate tracking (reset per preset). */
	unsigned long run_start_jiffies;
	unsigned long win_start_jiffies;
	u32 run_elapsed_ms;
	u32 win_elapsed_ms;
	u32 win_tx_pages;
	u32 win_rx_pages;
	u32 irq_cnt;
	u32 tx_ok[RTL9603D_PCM_PAGES];
	u32 rx_ok[RTL9603D_PCM_PAGES];
	u32 tx_ua;
	u32 rx_ua;
	u32 rx_overruns;
	u32 tx_underruns;

	struct rtl9603d_pcm_ring tx_ring;
	struct rtl9603d_pcm_ring rx_ring;
	s16 tx_snap[RTL9603D_PCM_LOOP_PERIOD];
	s16 rx_snap[RTL9603D_PCM_SAMPLES];
	struct rtl9603d_pcm_loop_stats loop;
};

static inline u32 rtl9603d_pcm_read(const struct rtl9603d_pcm *pcm, u16 offset)
{
	return readl((const u8 __iomem *)pcm->base + offset);
}

static inline void rtl9603d_pcm_write(const struct rtl9603d_pcm *pcm,
				      u16 offset, u32 val)
{
	writel(val, (u8 __iomem *)pcm->base + offset);
}

static bool rtl9603d_pcm_block_powered(u32 ip_en_val)
{
	return ip_en_val != 0xffffffffU &&
	       (ip_en_val & RTL9603D_IP_EN_PCM_MASK) == RTL9603D_IP_EN_PCM_MASK;
}

static u32 rtl9603d_pcm_cr_val(const struct rtl9603d_pcm *pcm)
{
	return (u32)RTL9603D_PCMCR_INIT_VAL |
	       (pcm->linear_mode ? (u32)RTL9603D_PCMCR_LINEAR_MODE : 0U);
}

static u32 rtl9603d_pcm_chcnr_bits(const struct rtl9603d_pcm *pcm)
{
	return (u32)RTL9603D_PCMCHCNR_CH0_EN |
	       (pcm->wideband ? (u32)RTL9603D_PCMCHCNR_CH0_WB : 0U) |
	       (pcm->alaw_mode ? (u32)RTL9603D_PCMCHCNR_CH0_ALAW : 0U);
}

static u32 rtl9603d_pcm_imr_val(const struct rtl9603d_pcm *pcm)
{
	return pcm->imr_stock ? (u32)RTL9603D_PCMIMR_CH0_STOCK :
				(u32)RTL9603D_PCMISR_CH0_MASK;
}

static void rtl9603d_pcm_ring_reset(struct rtl9603d_pcm_ring *r)
{
	r->head = 0U;
	r->tail = 0U;
}

/* Caller holds dma_lock. Returns 0 on push, -ENOSPC if full. */
static int rtl9603d_pcm_ring_push(struct rtl9603d_pcm_ring *r, const s16 *src,
				  bool drop_oldest, bool swap_bytes)
{
	unsigned int next = (r->head + 1U) & RTL9603D_PCM_RING_MASK;
	int ret = 0;

	if (next == r->tail) {
		if (!drop_oldest)
			return -EAGAIN;
		r->tail = (r->tail + 1U) & RTL9603D_PCM_RING_MASK;
		ret = -ENOSPC;
	}
	if (swap_bytes) {
		unsigned int i;

		for (i = 0U; i < RTL9603D_PCM_SAMPLES; i++)
			r->slots[r->head][i] = (s16)swab16((u16)src[i]);
	} else {
		memcpy(r->slots[r->head], src, RTL9603D_PCM_PAGE_BYTES);
	}
	r->head = next;
	return ret;
}

/* Caller holds dma_lock. Returns 0 on pop, -EAGAIN if empty. */
static int rtl9603d_pcm_ring_pop(struct rtl9603d_pcm_ring *r, s16 *dst)
{
	if (r->head == r->tail)
		return -EAGAIN;
	memcpy(dst, r->slots[r->tail], RTL9603D_PCM_PAGE_BYTES);
	r->tail = (r->tail + 1U) & RTL9603D_PCM_RING_MASK;
	return 0;
}

static void rtl9603d_pcm_reset_window(struct rtl9603d_pcm *pcm)
{
	unsigned long flags;

	spin_lock_irqsave(&pcm->dma_lock, flags);
	pcm->win_start_jiffies = jiffies;
	pcm->win_elapsed_ms = 0U;
	pcm->win_tx_pages = 0U;
	pcm->win_rx_pages = 0U;
	spin_unlock_irqrestore(&pcm->dma_lock, flags);
}

static const char *rtl9603d_pcm_sds_mode_name(u32 mode)
{
	switch (mode & RTL9603D_SW_SDS_MODE_MASK) {
	case RTL9603D_SW_SDS_MODE_OFF:
		return "off";
	case RTL9603D_SW_SDS_MODE_FIBER_1G:
		return "fiber-1g-voip-clk";
	case RTL9603D_SW_SDS_MODE_GPON:
		return "gpon";
	case RTL9603D_SW_SDS_MODE_EPON:
		return "epon";
	default:
		return "other";
	}
}

static int rtl9603d_pcm_read_switch_snap(struct rtl9603d_pcm *pcm)
{
	struct regmap *rm;
	u32 io_val = 0U, sds_val = 0U;
	int ret;

	rm = syscon_regmap_lookup_by_phandle(pcm->dev->of_node,
					     "realtek,switch");
	if (IS_ERR(rm)) {
		pcm->switch_regmap = NULL;
		pcm->has_switch_snap = false;
		return 0;
	}

	pcm->switch_regmap = rm;
	ret = regmap_read(rm, RTL9603D_SW_IO_MODE_EN, &io_val);
	if (ret)
		return ret;
	ret = regmap_read(rm, RTL9603D_SW_SDS_CFG, &sds_val);
	if (ret)
		return ret;

	pcm->io_mode_en_boot = io_val;
	pcm->sds_cfg_boot = sds_val;
	pcm->has_switch_snap = true;
	return 0;
}

static void rtl9603d_pcm_read_ip_en(struct rtl9603d_pcm *pcm)
{
	if (!pcm->ip_en_rst) {
		pcm->has_ip_en = false;
		pcm->mmio_readable = false;
		return;
	}
	pcm->ip_en_rst_boot = readl(pcm->ip_en_rst);
	pcm->has_ip_en = true;
	pcm->mmio_readable = rtl9603d_pcm_block_powered(pcm->ip_en_rst_boot);
}

static void rtl9603d_pcm_snapshot_array(const struct rtl9603d_pcm *pcm, u32 *dst)
{
	size_t i;

	if (!pcm->mmio_readable)
		return;
	for (i = 0; i < ARRAY_SIZE(rtl9603d_pcm_reg_table); i++) {
		u16 off = rtl9603d_pcm_reg_table[i].offset;

		if (off + sizeof(u32) <= pcm->span)
			dst[i] = rtl9603d_pcm_read(pcm, off);
	}
}

static void rtl9603d_pcm_snapshot_regs(struct rtl9603d_pcm *pcm)
{
	rtl9603d_pcm_snapshot_array(pcm, pcm->boot_regs);
}

static void rtl9603d_pcm_snapshot_active(struct rtl9603d_pcm *pcm)
{
	if (!pcm->mmio_readable)
		return;
	rtl9603d_pcm_snapshot_array(pcm, pcm->active_regs);
	pcm->tx_bsa_active = rtl9603d_pcm_read(pcm, RTL9603D_PCM_CH0_TXBSA);
	pcm->rx_bsa_active = rtl9603d_pcm_read(pcm, RTL9603D_PCM_CH0_RXBSA);
	pcm->active_fmt.cr = rtl9603d_pcm_read(pcm, RTL9603D_PCM_CR);
	pcm->active_fmt.chcnr = rtl9603d_pcm_read(pcm, RTL9603D_PCM_CHCNR03);
	pcm->active_fmt.tsr = rtl9603d_pcm_read(pcm, RTL9603D_PCM_TSR03);
	pcm->active_fmt.bsize = rtl9603d_pcm_read(pcm, RTL9603D_PCM_BSIZE03);
	pcm->active_fmt.imr = rtl9603d_pcm_read(pcm, RTL9603D_PCM_IMR03);
	pcm->active_fmt.wtsr = rtl9603d_pcm_read(pcm, RTL9603D_PCM_WTSR03);
	pcm->active_fmt.bufow = rtl9603d_pcm_read(pcm, RTL9603D_PCM_BUFOWCHK);
	pcm->has_active_snap = true;
}

static inline void rtl9603d_pcm_arm_page(const struct rtl9603d_pcm *pcm,
					 u16 bsa_off, unsigned int page)
{
	u32 val = rtl9603d_pcm_read(pcm, bsa_off);

	rtl9603d_pcm_write(pcm, bsa_off, val | (u32)BIT(page & 1U));
}

static bool rtl9603d_pcm_gpio_is_forbidden(u32 gpio_off, u32 pin)
{
	if (gpio_off == RTL9603D_GPIO0_OFF && pin == RTL9603D_GPIO_PON_TXDIS_PIN)
		return true;
	return gpio_off == RTL9603D_GPIO1_OFF &&
	       (pin == RTL9603D_GPIO_PWR_LED_PIN ||
		pin == RTL9603D_GPIO_BTN_RESET_PIN);
}

static int rtl9603d_pcm_check_reset_dt(struct device *dev)
{
	struct of_phandle_args args;
	u32 gpio_off = 0U;
	int ret;

	ret = of_parse_phandle_with_args(dev->of_node, "reset-gpios",
					 "#gpio-cells", 0, &args);
	if (ret)
		return ret;
	if (args.args_count < 1 || of_property_read_u32(args.np, "reg", &gpio_off)) {
		of_node_put(args.np);
		return -EINVAL;
	}
	of_node_put(args.np);

	if (rtl9603d_pcm_gpio_is_forbidden(gpio_off, args.args[0])) {
		dev_err(dev, "refusing forbidden reset GPIO (reg=0x%x pin=%u)\n",
			(u32)gpio_off, (unsigned int)args.args[0]);
		return -EACCES;
	}
	return 0;
}

static int rtl9603d_pcm_apply_iomode(struct rtl9603d_pcm *pcm)
{
	u32 before = 0U, after = 0U;
	int ret;

	if (!pcm->switch_regmap)
		return -ENODEV;
	ret = regmap_read(pcm->switch_regmap, RTL9603D_SW_IO_MODE_EN, &before);
	if (ret)
		return ret;
	ret = regmap_update_bits(pcm->switch_regmap, RTL9603D_SW_IO_MODE_EN,
				 RTL9603D_SW_IO_MODE_9603D_MASK,
				 RTL9603D_SW_IO_MODE_SLIC_9603D);
	if (ret)
		return ret;
	ret = regmap_read(pcm->switch_regmap, RTL9603D_SW_IO_MODE_EN, &after);
	if (ret)
		goto restore;

	if ((after & RTL9603D_SW_IO_MODE_PROT_MASK) !=
	    (before & RTL9603D_SW_IO_MODE_PROT_MASK)) {
		dev_err(pcm->dev, "IO_MODE_EN guard violation: 0x%08x -> 0x%08x\n",
			(u32)before, (u32)after);
		ret = -EIO;
		goto restore;
	}
	if (!pcm->iomode_applied)
		pcm->iomode_saved_bits = before & RTL9603D_SW_IO_MODE_9603D_MASK;
	pcm->iomode_applied = true;
	dev_info(pcm->dev, "IO_MODE_EN updated: 0x%08x -> 0x%08x (BIT12=%u)\n",
		 (u32)before, (u32)after, !!(after & RTL9603D_SW_IO_MODE_I2C_MST1));
	return 0;

restore:
	regmap_update_bits(pcm->switch_regmap, RTL9603D_SW_IO_MODE_EN,
			   RTL9603D_SW_IO_MODE_9603D_MASK,
			   before & RTL9603D_SW_IO_MODE_9603D_MASK);
	return ret;
}

static void rtl9603d_pcm_restore_iomode(struct rtl9603d_pcm *pcm)
{
	if (!pcm->iomode_applied || !pcm->switch_regmap)
		return;
	regmap_update_bits(pcm->switch_regmap, RTL9603D_SW_IO_MODE_EN,
			   RTL9603D_SW_IO_MODE_9603D_MASK,
			   pcm->iomode_saved_bits);
	pcm->iomode_applied = false;
}

static int rtl9603d_pcm_pulse_reset(struct rtl9603d_pcm *pcm)
{
	int ret;

	if (!pcm->reset_gpio) {
		ret = rtl9603d_pcm_check_reset_dt(pcm->dev);
		if (ret)
			return ret;
		pcm->reset_gpio = gpiod_get_optional(pcm->dev, "reset",
						     GPIOD_ASIS);
		if (IS_ERR(pcm->reset_gpio)) {
			ret = PTR_ERR(pcm->reset_gpio);
			pcm->reset_gpio = NULL;
			return ret;
		}
		if (!pcm->reset_gpio)
			return -ENODEV;
	}

	ret = gpiod_direction_output_raw(pcm->reset_gpio, 1);
	if (ret)
		return ret;
	msleep(RTL9603D_GPIO_RESET_HOLD_MS);
	gpiod_set_raw_value_cansleep(pcm->reset_gpio, 0);
	msleep(RTL9603D_GPIO_RESET_HOLD_MS);
	gpiod_set_raw_value_cansleep(pcm->reset_gpio, 1);
	pcm->reset_pulsed = true;
	dev_info(pcm->dev, "DXS reset pulse complete (released HIGH)\n");
	return 0;
}

static void rtl9603d_pcm_fill_sine(s16 *dst)
{
	unsigned int i;

	for (i = 0; i < RTL9603D_PCM_SAMPLES; i++)
		dst[i] = rtl9603d_sine_1khz[i % RTL9603D_PCM_LOOP_PERIOD];
}

static void rtl9603d_pcm_analyze_tone(const s16 *buf, bool swap_bytes,
				      struct rtl9603d_pcm_tone_metrics *out)
{
	s32 folded[RTL9603D_PCM_LOOP_PERIOD] = { 0 };
	u64 total_e = 0U, bin_e;
	s64 re_q = 0, im_q = 0, re, im;
	u32 peak = 0U;
	unsigned int i;

	for (i = 0; i < RTL9603D_PCM_SAMPLES; i++) {
		s16 s = swap_bytes ? (s16)swab16((u16)buf[i]) : buf[i];
		u32 mag = (s < 0) ? (u32)(-(s32)s) : (u32)s;

		if (mag > peak)
			peak = mag;
		total_e += (u64)mag * mag;
		folded[i % RTL9603D_PCM_LOOP_PERIOD] += s;
	}
	for (i = 0; i < RTL9603D_PCM_LOOP_PERIOD; i++) {
		re_q += (s64)folded[i] * rtl9603d_cos_q14[i];
		im_q += (s64)folded[i] * rtl9603d_sin_q14[i];
	}
	re = div_s64(re_q, 1024);
	im = div_s64(im_q, 1024);
	bin_e = div64_u64(2ULL * (u64)(re * re + im * im),
			  (u64)RTL9603D_PCM_SAMPLES * 256ULL);

	out->peak = peak;
	out->total_energy = total_e;
	out->energy_1khz_pm = total_e ?
		min_t(u32, 1000U, (u32)div64_u64(bin_e * 1000ULL, total_e)) : 0U;
}

static void rtl9603d_pcm_refill_tx_page(struct rtl9603d_pcm *pcm,
					unsigned int page)
{
	s16 *dst = (s16 *)pcm->tx_buf + page * RTL9603D_PCM_SAMPLES;

	if (pcm->tone_1khz) {
		rtl9603d_pcm_fill_sine(dst);
	} else if (rtl9603d_pcm_ring_pop(&pcm->tx_ring, dst) != 0) {
		memset(dst, 0, RTL9603D_PCM_PAGE_BYTES);
		if (pcm->rtkfxs_bound)
			pcm->tx_underruns++;
	}
	memcpy(pcm->tx_snap, dst, sizeof(pcm->tx_snap));
	dma_wmb();
	rtl9603d_pcm_arm_page(pcm, RTL9603D_PCM_CH0_TXBSA, page);
}

static bool rtl9603d_pcm_handle_tx_isr(struct rtl9603d_pcm *pcm, u32 isr)
{
	unsigned int page;
	bool woke = false;

	for (page = 0; page < RTL9603D_PCM_PAGES; page++) {
		u32 ok_bit = page ? RTL9603D_PCMISR_CH0_TX_P1_OK :
				    RTL9603D_PCMISR_CH0_TX_P0_OK;
		u32 ua_bit = page ? RTL9603D_PCMISR_CH0_TX_P1_UA :
				    RTL9603D_PCMISR_CH0_TX_P0_UA;

		if (isr & ua_bit)
			pcm->tx_ua++;
		if (isr & ok_bit) {
			pcm->tx_ok[page]++;
			pcm->win_tx_pages++;
			woke = true;
		}
		if ((isr & (ok_bit | ua_bit)) && pcm->tx_buf)
			rtl9603d_pcm_refill_tx_page(pcm, page);
	}
	return woke;
}

static void rtl9603d_pcm_copy_samples(s16 *dst, const s16 *src, bool swap)
{
	if (swap) {
		unsigned int i;

		for (i = 0U; i < RTL9603D_PCM_SAMPLES; i++)
			dst[i] = (s16)swab16((u16)src[i]);
	} else {
		memcpy(dst, src, RTL9603D_PCM_PAGE_BYTES);
	}
}

static void rtl9603d_pcm_rx_capture_page(struct rtl9603d_pcm *pcm,
					 unsigned int page)
{
	const s16 *src = (const s16 *)pcm->rx_buf + page * RTL9603D_PCM_SAMPLES;

	dma_rmb();
	pcm->rx_ok[page]++;
	pcm->win_rx_pages++;
	rtl9603d_pcm_copy_samples(pcm->rx_snap, src, pcm->rx_byteswap);
	if (rtl9603d_pcm_ring_push(&pcm->rx_ring, src, true,
				   pcm->rx_byteswap) != 0 &&
	    pcm->rtkfxs_bound)
		pcm->rx_overruns++;
}

static bool rtl9603d_pcm_handle_rx_isr(struct rtl9603d_pcm *pcm, u32 isr)
{
	unsigned int page;
	bool woke = false;

	for (page = 0; page < RTL9603D_PCM_PAGES; page++) {
		u32 ok_bit = page ? RTL9603D_PCMISR_CH0_RX_P1_OK :
				    RTL9603D_PCMISR_CH0_RX_P0_OK;
		u32 ua_bit = page ? RTL9603D_PCMISR_CH0_RX_P1_UA :
				    RTL9603D_PCMISR_CH0_RX_P0_UA;

		if (isr & ua_bit)
			pcm->rx_ua++;
		if ((isr & ok_bit) && pcm->rx_buf) {
			rtl9603d_pcm_rx_capture_page(pcm, page);
			woke = true;
		}
		if ((isr & (ok_bit | ua_bit)) && pcm->rx_buf)
			rtl9603d_pcm_arm_page(pcm, RTL9603D_PCM_CH0_RXBSA, page);
	}
	return woke;
}

static irqreturn_t rtl9603d_pcm_isr(int irq, void *dev_id)
{
	struct rtl9603d_pcm *pcm = dev_id;
	unsigned long flags;
	bool wake_tx, wake_rx;
	u32 isr;

	(void)irq;
	isr = rtl9603d_pcm_read(pcm, RTL9603D_PCM_ISR03);
	if (!isr)
		return IRQ_NONE;

	/* W1C status bits immediately as stock 0x803e8764 does. */
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_ISR03, isr);

	spin_lock_irqsave(&pcm->dma_lock, flags);
	pcm->irq_cnt++;
	wake_tx = rtl9603d_pcm_handle_tx_isr(pcm, isr);
	wake_rx = rtl9603d_pcm_handle_rx_isr(pcm, isr);
	spin_unlock_irqrestore(&pcm->dma_lock, flags);

#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
	/* Strict Level 5 -> Level 6 order: wake strictly outside dma_lock. */
	if (wake_rx)
		rtl9603d_rtkfxs_notify_pcm_rx();
	if (wake_tx)
		rtl9603d_rtkfxs_notify_pcm_tx();
#else
	(void)wake_rx;
	(void)wake_tx;
#endif
	return IRQ_HANDLED;
}

static int rtl9603d_pcm_ungate_block(struct rtl9603d_pcm *pcm)
{
	u32 val, added;

	if (!pcm->ip_en_rst)
		return -ENODEV;
	val = readl(pcm->ip_en_rst);
	if (val == 0xffffffffU)
		return -EIO;
	added = RTL9603D_IP_EN_PCM_MASK & ~val;
	if (added) {
		writel(val | added, pcm->ip_en_rst);
		pcm->ip_en_added_bits |= added;
		pcm->ip_en_modified = true;
		msleep(RTL9603D_IP_EN_SETTLE_MS);
		val = readl(pcm->ip_en_rst);
		if (!rtl9603d_pcm_block_powered(val))
			return -EIO;
	}
	pcm->mmio_readable = true;
	return 0;
}

static void rtl9603d_pcm_restore_ip_en(struct rtl9603d_pcm *pcm)
{
	if (!pcm->ip_en_modified || !pcm->ip_en_rst || !pcm->ip_en_added_bits)
		return;
	writel(readl(pcm->ip_en_rst) & ~pcm->ip_en_added_bits, pcm->ip_en_rst);
	pcm->ip_en_added_bits = 0U;
	pcm->ip_en_modified = false;
	pcm->mmio_readable = rtl9603d_pcm_block_powered(pcm->ip_en_rst_boot);
}

static int rtl9603d_pcm_alloc_dma(struct rtl9603d_pcm *pcm)
{
	pcm->tx_buf = dma_alloc_coherent(pcm->dev, RTL9603D_PCM_DMA_BYTES,
					 &pcm->tx_dma, GFP_KERNEL);
	if (!pcm->tx_buf)
		return -ENOMEM;

	pcm->rx_buf = dma_alloc_coherent(pcm->dev, RTL9603D_PCM_DMA_BYTES,
					 &pcm->rx_dma, GFP_KERNEL);
	if (!pcm->rx_buf)
		goto err_free_tx;

	if (pcm->tx_dma > RTL9603D_PCM_DMA_ADDR_MASK ||
	    pcm->rx_dma > RTL9603D_PCM_DMA_ADDR_MASK ||
	    ((pcm->tx_dma | pcm->rx_dma) & RTL9603D_PCM_BSA_OWN_BOTH)) {
		dev_err(pcm->dev, "DMA address invalid for PCM BSA (tx=0x%08x rx=0x%08x)\n",
			(u32)pcm->tx_dma, (u32)pcm->rx_dma);
		goto err_free_rx;
	}
	memset(pcm->tx_buf, 0, RTL9603D_PCM_DMA_BYTES);
	memset(pcm->rx_buf, 0, RTL9603D_PCM_DMA_BYTES);
	return 0;

err_free_rx:
	dma_free_coherent(pcm->dev, RTL9603D_PCM_DMA_BYTES,
			  pcm->rx_buf, pcm->rx_dma);
	pcm->rx_buf = NULL;
err_free_tx:
	dma_free_coherent(pcm->dev, RTL9603D_PCM_DMA_BYTES,
			  pcm->tx_buf, pcm->tx_dma);
	pcm->tx_buf = NULL;
	return -ERANGE;
}

static void rtl9603d_pcm_free_dma(struct rtl9603d_pcm *pcm)
{
	if (pcm->rx_buf) {
		dma_free_coherent(pcm->dev, RTL9603D_PCM_DMA_BYTES,
				  pcm->rx_buf, pcm->rx_dma);
		pcm->rx_buf = NULL;
	}
	if (pcm->tx_buf) {
		dma_free_coherent(pcm->dev, RTL9603D_PCM_DMA_BYTES,
				  pcm->tx_buf, pcm->tx_dma);
		pcm->tx_buf = NULL;
	}
}

static void rtl9603d_pcm_clear_isr(struct rtl9603d_pcm *pcm)
{
	u32 isr;

	rtl9603d_pcm_write(pcm, RTL9603D_PCM_ISR03,
			   (u32)RTL9603D_PCMISR_CH0_MASK);
	isr = rtl9603d_pcm_read(pcm, RTL9603D_PCM_ISR03);
	if (isr & (u32)RTL9603D_PCMISR_CH0_MASK)
		rtl9603d_pcm_write(pcm, RTL9603D_PCM_ISR03,
				   isr & (u32)RTL9603D_PCMISR_CH0_MASK);
	pcm->isr_after_stop = rtl9603d_pcm_read(pcm, RTL9603D_PCM_ISR03);
}

static void rtl9603d_pcm_reset_counters(struct rtl9603d_pcm *pcm)
{
	unsigned long now = jiffies;

	pcm->run_start_jiffies = now;
	pcm->win_start_jiffies = now;
	pcm->run_elapsed_ms = 0U;
	pcm->win_elapsed_ms = 0U;
	pcm->win_tx_pages = 0U;
	pcm->win_rx_pages = 0U;
	pcm->irq_cnt = 0U;
	pcm->tx_ok[0] = 0U;
	pcm->tx_ok[1] = 0U;
	pcm->rx_ok[0] = 0U;
	pcm->rx_ok[1] = 0U;
	pcm->tx_ua = 0U;
	pcm->rx_ua = 0U;
	pcm->rx_overruns = 0U;
	pcm->tx_underruns = 0U;
	pcm->isr_after_stop = 0U;
	memset(pcm->tx_snap, 0, sizeof(pcm->tx_snap));
	rtl9603d_pcm_ring_reset(&pcm->tx_ring);
	rtl9603d_pcm_ring_reset(&pcm->rx_ring);
}

static void rtl9603d_pcm_stop_hw(struct rtl9603d_pcm *pcm, bool stop_cr)
{
	if (pcm->dma_active && pcm->mmio_readable) {
		unsigned long now = jiffies;

		pcm->run_elapsed_ms = jiffies_to_msecs(now -
						       pcm->run_start_jiffies);
		pcm->win_elapsed_ms = jiffies_to_msecs(now -
						       pcm->win_start_jiffies);
		rtl9603d_pcm_snapshot_active(pcm);
		rtl9603d_pcm_write(pcm, RTL9603D_PCM_CHCNR03,
				   rtl9603d_pcm_read(pcm, RTL9603D_PCM_CHCNR03) &
				   ~(u32)RTL9603D_PCMCHCNR_CH0_ALL);
		rtl9603d_pcm_write(pcm, RTL9603D_PCM_IMR03, 0U);
		if (stop_cr)
			rtl9603d_pcm_write(pcm, RTL9603D_PCM_CR, 0U);
		udelay(50);
		rtl9603d_pcm_clear_isr(pcm);
	}
	if (pcm->irq_requested) {
		irq_set_affinity_hint(pcm->irq, NULL);
		free_irq(pcm->irq, pcm);
		pcm->irq_requested = false;
	}
	rtl9603d_pcm_free_dma(pcm);
	pcm->tone_1khz = false;
	pcm->dma_active = false;
}

static u32 rtl9603d_pcm_tsr_val(const struct rtl9603d_pcm *pcm)
{
	return pcm->has_tsr_override ? pcm->tsr_override :
	       (u32)RTL9603D_PCMTSR_DEFAULT;
}

static void rtl9603d_pcm_set_tsr(struct rtl9603d_pcm *pcm, u32 val)
{
	pcm->has_tsr_override = true;
	pcm->tsr_override = val;
	if (!pcm->dma_active || !pcm->mmio_readable)
		return;
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_TSR03, val);
	rtl9603d_pcm_snapshot_active(pcm);
}

static int rtl9603d_pcm_start_dma(struct rtl9603d_pcm *pcm)
{
	int ret;

	if (pcm->dma_active)
		return 0;
	if (pcm->irq <= 0)
		return -ENODEV;

	ret = rtl9603d_pcm_ungate_block(pcm);
	if (ret)
		goto err_restore_ip;
	ret = rtl9603d_pcm_alloc_dma(pcm);
	if (ret)
		goto err_restore_ip;

	rtl9603d_pcm_reset_counters(pcm);

	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CR, (u32)RTL9603D_PCMCR_INIT_VAL);
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CR, 0U);
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CR, rtl9603d_pcm_cr_val(pcm));
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_TSR03, rtl9603d_pcm_tsr_val(pcm));
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_WTSR03, 0U);
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_BSIZE03, (u32)RTL9603D_PCM_BSIZE_CH0_VAL);

	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CH0_TXBSA,
			   (u32)pcm->tx_dma & (u32)RTL9603D_PCM_BSA_ADDR_MASK);
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CH0_RXBSA,
			   (u32)pcm->rx_dma & (u32)RTL9603D_PCM_BSA_ADDR_MASK);
	dma_wmb();
	rtl9603d_pcm_arm_page(pcm, RTL9603D_PCM_CH0_TXBSA, 0U);
	rtl9603d_pcm_arm_page(pcm, RTL9603D_PCM_CH0_RXBSA, 0U);
	rtl9603d_pcm_arm_page(pcm, RTL9603D_PCM_CH0_TXBSA, 1U);
	rtl9603d_pcm_arm_page(pcm, RTL9603D_PCM_CH0_RXBSA, 1U);
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_ISR03, (u32)RTL9603D_PCMISR_CH0_MASK);

	ret = request_irq(pcm->irq, rtl9603d_pcm_isr, 0, "pcm0", pcm);
	if (ret)
		goto err_stop;
	pcm->irq_requested = true;
	irq_set_affinity_hint(pcm->irq, cpumask_of(0));

	pcm->dma_active = true;
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_IMR03, rtl9603d_pcm_imr_val(pcm));
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CHCNR03,
			   (rtl9603d_pcm_read(pcm, RTL9603D_PCM_CHCNR03) &
			    ~(u32)RTL9603D_PCMCHCNR_CH0_ALL) |
			   rtl9603d_pcm_chcnr_bits(pcm));
	rtl9603d_pcm_snapshot_active(pcm);
	dev_info(pcm->dev, "PCM ch0 DMA active (lin=%u alaw=%u wb=%u imr=0x%08x irq=%d CPU0)\n",
		 pcm->linear_mode, pcm->alaw_mode, pcm->wideband,
		 (u32)pcm->active_fmt.imr, pcm->irq);
	return 0;

err_stop:
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CR, 0U);
	rtl9603d_pcm_free_dma(pcm);
err_restore_ip:
	rtl9603d_pcm_restore_ip_en(pcm);
	return ret;
}

static void rtl9603d_pcm_apply_fmt(struct rtl9603d_pcm *pcm, bool linear,
				   bool alaw, bool wb)
{
	pcm->linear_mode = linear;
	pcm->alaw_mode = alaw;
	pcm->wideband = wb;
	rtl9603d_pcm_reset_window(pcm);
	if (!pcm->dma_active || !pcm->mmio_readable)
		return;

	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CR, rtl9603d_pcm_cr_val(pcm));
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_CHCNR03,
			   (rtl9603d_pcm_read(pcm, RTL9603D_PCM_CHCNR03) &
			    ~(u32)RTL9603D_PCMCHCNR_CH0_ALL) |
			   rtl9603d_pcm_chcnr_bits(pcm));
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_IMR03, rtl9603d_pcm_imr_val(pcm));
	rtl9603d_pcm_snapshot_active(pcm);
}

static void rtl9603d_pcm_set_imr_mode(struct rtl9603d_pcm *pcm, bool stock)
{
	pcm->imr_stock = stock;
	rtl9603d_pcm_reset_window(pcm);
	if (!pcm->dma_active || !pcm->mmio_readable)
		return;
	rtl9603d_pcm_write(pcm, RTL9603D_PCM_IMR03, rtl9603d_pcm_imr_val(pcm));
	rtl9603d_pcm_snapshot_active(pcm);
}

static int rtl9603d_pcm_run_loopback_1khz(struct rtl9603d_pcm *pcm)
{
	unsigned long flags;
	u32 rx_before;

	if (!pcm->dma_active || !pcm->tx_buf)
		return -ENOLINK;

	rtl9603d_pcm_reset_window(pcm);
	spin_lock_irqsave(&pcm->dma_lock, flags);
	rtl9603d_pcm_fill_sine(pcm->tx_buf);
	rtl9603d_pcm_fill_sine((s16 *)pcm->tx_buf + RTL9603D_PCM_SAMPLES);
	dma_wmb();
	memcpy(pcm->tx_snap, pcm->tx_buf, sizeof(pcm->tx_snap));
	memset(pcm->rx_snap, 0, sizeof(pcm->rx_snap));
	rx_before = pcm->rx_ok[0] + pcm->rx_ok[1];
	pcm->tone_1khz = true;
	spin_unlock_irqrestore(&pcm->dma_lock, flags);

	msleep(RTL9603D_PCM_LOOP_WAIT_MS);

	spin_lock_irqsave(&pcm->dma_lock, flags);
	pcm->loop.frames_captured = (pcm->rx_ok[0] + pcm->rx_ok[1]) - rx_before;
	rtl9603d_pcm_analyze_tone(pcm->rx_snap, false, &pcm->loop.raw);
	rtl9603d_pcm_analyze_tone(pcm->rx_snap, true, &pcm->loop.swapped);
	pcm->loop.byteswap = (pcm->loop.swapped.energy_1khz_pm >
			      pcm->loop.raw.energy_1khz_pm);
	pcm->loop.valid = true;
	spin_unlock_irqrestore(&pcm->dma_lock, flags);
	rtl9603d_pcm_snapshot_active(pcm);
	return 0;
}

static void rtl9603d_pcm_stop_loopback(struct rtl9603d_pcm *pcm)
{
	unsigned long flags;

	spin_lock_irqsave(&pcm->dma_lock, flags);
	pcm->tone_1khz = false;
	if (pcm->tx_buf) {
		memset(pcm->tx_buf, 0, RTL9603D_PCM_DMA_BYTES);
		dma_wmb();
	}
	memset(pcm->tx_snap, 0, sizeof(pcm->tx_snap));
	spin_unlock_irqrestore(&pcm->dma_lock, flags);
	rtl9603d_pcm_snapshot_active(pcm);
}

/* ---- /dev/rtkfxs0 glue callbacks (struct rtl9603d_pcm_ops) ---- */
#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
static int rtl9603d_pcm_ops_start(void *ctx, bool int_loopback)
{
	struct rtl9603d_pcm *pcm = ctx;
	int ret;

	/* RTL9603CVD has no verified PCMCR internal loopback bit; use DXS loop. */
	if (int_loopback)
		return -EOPNOTSUPP;
	mutex_lock(&pcm->lock);
	pcm->linear_mode = true;
	pcm->alaw_mode = false;
	pcm->wideband = false;
	ret = rtl9603d_pcm_start_dma(pcm);
	mutex_unlock(&pcm->lock);
	return ret;
}

static void rtl9603d_pcm_ops_stop(void *ctx)
{
	struct rtl9603d_pcm *pcm = ctx;

	/* Keep PCMCR clocked on close: live v37 proved PCMCR=0 triggers 0xf1f1 wedge. */
	mutex_lock(&pcm->lock);
	rtl9603d_pcm_stop_hw(pcm, false);
	mutex_unlock(&pcm->lock);
}

static int rtl9603d_pcm_ops_tx_enqueue(void *ctx, const s16 *samples_80)
{
	struct rtl9603d_pcm *pcm = ctx;
	unsigned long flags;
	int ret;

	if (!samples_80)
		return -EINVAL;
	spin_lock_irqsave(&pcm->dma_lock, flags);
	if (!pcm->dma_active) {
		ret = -ENODEV;
	} else {
		ret = rtl9603d_pcm_ring_push(&pcm->tx_ring, samples_80, false,
					     false);
	}
	spin_unlock_irqrestore(&pcm->dma_lock, flags);
	return ret;
}

static int rtl9603d_pcm_ops_rx_dequeue(void *ctx, s16 *samples_80)
{
	struct rtl9603d_pcm *pcm = ctx;
	unsigned long flags;
	int ret;

	if (!samples_80)
		return -EINVAL;
	spin_lock_irqsave(&pcm->dma_lock, flags);
	if (!pcm->dma_active)
		ret = -ENODEV;
	else
		ret = rtl9603d_pcm_ring_pop(&pcm->rx_ring, samples_80);
	spin_unlock_irqrestore(&pcm->dma_lock, flags);
	return ret;
}

static int rtl9603d_pcm_ops_set_fmt(void *ctx, const struct rtkfxs_pcm_fmt *fmt)
{
	struct rtl9603d_pcm *pcm = ctx;
	bool lin, alaw;

	if (!fmt || fmt->sample_rate_hz != RTKFXS_SAMPLE_RATE_HZ ||
	    fmt->coding > (u32)RTKFXS_PCM_ULAW ||
	    (fmt->dcl_khz != 2048U && fmt->dcl_khz != 4096U))
		return -EINVAL;

	lin = (fmt->coding == (u32)RTKFXS_PCM_S16_LINEAR);
	alaw = (fmt->coding == (u32)RTKFXS_PCM_ALAW);
	mutex_lock(&pcm->lock);
	pcm->rx_byteswap = (fmt->rx_byteswap != 0U);
	rtl9603d_pcm_apply_fmt(pcm, lin, alaw, false);
	mutex_unlock(&pcm->lock);
	return 0;
}

static int rtl9603d_pcm_ops_loopback(void *ctx, bool enable,
				     u32 *energy_share_pm)
{
	struct rtl9603d_pcm *pcm = ctx;
	int ret = 0;

	if (!energy_share_pm)
		return -EINVAL;
	*energy_share_pm = 0U;

	mutex_lock(&pcm->lock);
	if (!enable) {
		rtl9603d_pcm_stop_loopback(pcm);
		mutex_unlock(&pcm->lock);
		return 0;
	}
	if (!pcm->dma_active)
		ret = rtl9603d_pcm_start_dma(pcm);
	if (!ret)
		ret = rtl9603d_pcm_run_loopback_1khz(pcm);
	if (!ret) {
		*energy_share_pm = pcm->loop.byteswap ?
				   pcm->loop.swapped.energy_1khz_pm :
				   pcm->loop.raw.energy_1khz_pm;
	}
	mutex_unlock(&pcm->lock);
	return ret;
}

static void rtl9603d_pcm_ops_get_counters(void *ctx, u32 *rx_ovr, u32 *tx_udr,
					  u32 *dma_err)
{
	struct rtl9603d_pcm *pcm = ctx;
	unsigned long flags;

	spin_lock_irqsave(&pcm->dma_lock, flags);
	if (rx_ovr)
		*rx_ovr = pcm->rx_overruns;
	if (tx_udr)
		*tx_udr = pcm->tx_underruns;
	if (dma_err)
		*dma_err = pcm->tx_ua + pcm->rx_ua;
	spin_unlock_irqrestore(&pcm->dma_lock, flags);
}

static void rtl9603d_pcm_ops_get_hw_info(void *ctx, u32 *io_mode_en,
					 u32 *sds_cfg)
{
	struct rtl9603d_pcm *pcm = ctx;
	u32 io_val = 0U, sds_val = 0U;

	if (pcm->has_switch_snap && pcm->switch_regmap) {
		if (regmap_read(pcm->switch_regmap, RTL9603D_SW_IO_MODE_EN, &io_val))
			io_val = pcm->io_mode_en_boot;
		if (regmap_read(pcm->switch_regmap, RTL9603D_SW_SDS_CFG, &sds_val))
			sds_val = pcm->sds_cfg_boot;
	}
	if (io_mode_en)
		*io_mode_en = io_val;
	if (sds_cfg)
		*sds_cfg = sds_val;
}

static const struct rtl9603d_pcm_ops rtl9603d_pcm_rtkfxs_ops = {
	.start = rtl9603d_pcm_ops_start,
	.stop = rtl9603d_pcm_ops_stop,
	.tx_enqueue = rtl9603d_pcm_ops_tx_enqueue,
	.rx_dequeue = rtl9603d_pcm_ops_rx_dequeue,
	.set_fmt = rtl9603d_pcm_ops_set_fmt,
	.loopback_1khz = rtl9603d_pcm_ops_loopback,
	.get_counters = rtl9603d_pcm_ops_get_counters,
	.get_hw_info = rtl9603d_pcm_ops_get_hw_info,
};
#endif

static int rtl9603d_pcm_regs_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pcm *pcm = s->private;
	size_t i;

	(void)unused;
	if (!pcm->mmio_readable) {
		seq_printf(s, "pcm_block_gated ip_en_rst=0x%08x (need 0x%08x)\n",
			   (u32)pcm->ip_en_rst_boot, (u32)RTL9603D_IP_EN_PCM_MASK);
		return 0;
	}

	seq_puts(s, "offset name          boot       active     live\n");
	for (i = 0; i < ARRAY_SIZE(rtl9603d_pcm_reg_table); i++) {
		u16 off = rtl9603d_pcm_reg_table[i].offset;

		if (off + sizeof(u32) <= pcm->span)
			seq_printf(s, "0x%02x   %-12s  0x%08x 0x%08x 0x%08x\n",
				   (unsigned int)off,
				   rtl9603d_pcm_reg_table[i].name,
				   (u32)pcm->boot_regs[i],
				   (u32)(pcm->has_active_snap ?
					 pcm->active_regs[i] : 0U),
				   (u32)rtl9603d_pcm_read(pcm, off));
	}
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_pcm_regs);

static void rtl9603d_pcm_show_switch_status(struct seq_file *s,
					    const struct rtl9603d_pcm *pcm)
{
	u32 io_live = 0U, sds_live = 0U;

	if (!pcm->has_switch_snap || !pcm->switch_regmap) {
		seq_puts(s, "switch_syscon=unavailable\n");
		return;
	}
	if (regmap_read(pcm->switch_regmap, RTL9603D_SW_IO_MODE_EN, &io_live) ||
	    regmap_read(pcm->switch_regmap, RTL9603D_SW_SDS_CFG, &sds_live)) {
		seq_puts(s, "switch_syscon=read_err\n");
		return;
	}
	seq_printf(s, "io_mode_en_boot=0x%08x io_mode_en_live=0x%08x iomode_applied=%u\n",
		   (u32)pcm->io_mode_en_boot, (u32)io_live, pcm->iomode_applied);
	seq_printf(s, "i2c_mst1_bit12=%u slic_9603d_bit14=%u bit13=%u zsi_bit16=%u pcm_bit17=%u\n",
		   !!(io_live & RTL9603D_SW_IO_MODE_I2C_MST1),
		   !!(io_live & RTL9603D_SW_IO_MODE_SLIC_9603D),
		   !!(io_live & BIT(13)),
		   !!(io_live & RTL9603D_SW_IO_MODE_SLIC_ZSI),
		   !!(io_live & RTL9603D_SW_IO_MODE_SLIC_PCM));
	seq_printf(s, "sds_cfg_boot=0x%08x (%s) sds_cfg_live=0x%08x (%s)\n",
		   (u32)pcm->sds_cfg_boot, rtl9603d_pcm_sds_mode_name(pcm->sds_cfg_boot),
		   (u32)sds_live, rtl9603d_pcm_sds_mode_name(sds_live));
}

static void rtl9603d_pcm_show_loop(struct seq_file *s,
				   const struct rtl9603d_pcm_loop_stats *l)
{
	u32 best_pm = l->byteswap ? l->swapped.energy_1khz_pm :
				    l->raw.energy_1khz_pm;

	if (!l->valid) {
		seq_puts(s, "loopback=idle\n");
		return;
	}
	seq_printf(s, "loopback_frames=%u pass=%u byteswap_rec=%u\n",
		   l->frames_captured, best_pm >= RTL9603D_PCM_PASS_PERMILLE,
		   l->byteswap);
	seq_printf(s, "raw_peak=%u raw_1khz_pm=%u swap_peak=%u swap_1khz_pm=%u\n",
		   l->raw.peak, l->raw.energy_1khz_pm,
		   l->swapped.peak, l->swapped.energy_1khz_pm);
}

static void rtl9603d_pcm_show_samples(struct seq_file *s, const char *label,
				      const s16 *snap)
{
	unsigned int i;

	seq_printf(s, "%s=", label);
	for (i = 0; i < RTL9603D_PCM_LOOP_PERIOD; i++)
		seq_printf(s, "%s%04x", i ? " " : "", (unsigned int)(u16)snap[i]);
	seq_puts(s, "\n");
}

static void rtl9603d_pcm_show_active_fmt(struct seq_file *s,
					 const struct rtl9603d_pcm *pcm)
{
	const struct rtl9603d_pcm_fmt_snap *f = &pcm->active_fmt;

	seq_printf(s, "tx_bsa_active=0x%08x rx_bsa_active=0x%08x isr_after_stop=0x%08x\n",
		   (u32)pcm->tx_bsa_active, (u32)pcm->rx_bsa_active,
		   (u32)pcm->isr_after_stop);
	if (!pcm->has_active_snap)
		return;
	seq_printf(s, "active_fmt cr=0x%08x chcnr=0x%08x tsr=0x%08x bsize=0x%08x imr=0x%08x wtsr=0x%08x bufow=0x%08x\n",
		   (u32)f->cr, (u32)f->chcnr, (u32)f->tsr, (u32)f->bsize,
		   (u32)f->imr, (u32)f->wtsr, (u32)f->bufow);
	seq_printf(s, "active_tsr=0x%08x active_cr=0x%08x active_chcnr=0x%08x tsr_ovr=%u\n",
		   (u32)f->tsr, (u32)f->cr, (u32)f->chcnr, pcm->has_tsr_override);
}

static int rtl9603d_pcm_status_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pcm *pcm = s->private;
	struct rtl9603d_pcm_loop_stats loop_snap;
	s16 tx_head[RTL9603D_PCM_LOOP_PERIOD];
	s16 rx_head[RTL9603D_PCM_LOOP_PERIOD];
	unsigned long flags;
	u32 ip_live = pcm->has_ip_en ? readl(pcm->ip_en_rst) : 0U;
	u32 irq_cnt, tx0, tx1, rx0, rx1, tx_ua, rx_ua, ovr, udr;
	u32 win_tx, win_rx, run_ms, win_ms, tx_hz, rx_hz;

	(void)unused;
	spin_lock_irqsave(&pcm->dma_lock, flags);
	irq_cnt = pcm->irq_cnt;
	tx0 = pcm->tx_ok[0];
	tx1 = pcm->tx_ok[1];
	rx0 = pcm->rx_ok[0];
	rx1 = pcm->rx_ok[1];
	tx_ua = pcm->tx_ua;
	rx_ua = pcm->rx_ua;
	ovr = pcm->rx_overruns;
	udr = pcm->tx_underruns;
	win_tx = pcm->win_tx_pages;
	win_rx = pcm->win_rx_pages;
	loop_snap = pcm->loop;
	memcpy(tx_head, pcm->tx_snap, sizeof(tx_head));
	memcpy(rx_head, pcm->rx_snap, sizeof(rx_head));
	spin_unlock_irqrestore(&pcm->dma_lock, flags);

	run_ms = pcm->dma_active ?
		 jiffies_to_msecs(jiffies - pcm->run_start_jiffies) :
		 pcm->run_elapsed_ms;
	win_ms = pcm->dma_active ?
		 jiffies_to_msecs(jiffies - pcm->win_start_jiffies) :
		 pcm->win_elapsed_ms;
	tx_hz = win_ms ? (u32)div_u64((u64)win_tx * 1000ULL, win_ms) : 0U;
	rx_hz = win_ms ? (u32)div_u64((u64)win_rx * 1000ULL, win_ms) : 0U;

	seq_printf(s, "mode=%s mmio_span=0x%zx irq=%d irq_active=%u rtkfxs_bound=%u\n",
		   pcm->dma_active ? "active-dma" : "read-only-idle",
		   (size_t)pcm->span, pcm->irq, pcm->irq_requested,
		   pcm->rtkfxs_bound);
	seq_printf(s, "pcm_off_gates_ip_en=0 tsr_cfg=0x%08x rx_byteswap=%u\n",
		   (u32)rtl9603d_pcm_tsr_val(pcm), pcm->rx_byteswap);
	seq_printf(s, "ip_en_rst_boot=0x%08x ip_en_rst_live=0x%08x bit26=%u base_1805=%u mmio_readable=%u\n",
		   (u32)pcm->ip_en_rst_boot, (u32)ip_live,
		   !!(ip_live & RTL9603D_IP_EN_PCM_BIT26),
		   (ip_live & RTL9603D_IP_EN_PCM_BASE) == RTL9603D_IP_EN_PCM_BASE,
		   pcm->mmio_readable);
	seq_printf(s, "reset_pulsed=%u dma_active=%u tone_1khz=%u lin=%u alaw=%u wb=%u imr_stock=%u\n",
		   pcm->reset_pulsed, pcm->dma_active, pcm->tone_1khz,
		   pcm->linear_mode, pcm->alaw_mode, pcm->wideband,
		   pcm->imr_stock);
	seq_printf(s, "irq_cnt=%u tx_ok=%u/%u rx_ok=%u/%u tx_ua=%u rx_ua=%u rx_ovr=%u tx_udr=%u\n",
		   (u32)irq_cnt, (u32)tx0, (u32)tx1, (u32)rx0, (u32)rx1,
		   (u32)tx_ua, (u32)rx_ua, (u32)ovr, (u32)udr);
	seq_printf(s, "run_ms=%u win_ms=%u win_tx=%u win_rx=%u tx_hz=%u rx_hz=%u\n",
		   (u32)run_ms, (u32)win_ms, (u32)win_tx, (u32)win_rx,
		   (u32)tx_hz, (u32)rx_hz);
	rtl9603d_pcm_show_active_fmt(s, pcm);
	rtl9603d_pcm_show_switch_status(s, pcm);
	rtl9603d_pcm_show_loop(s, &loop_snap);
	if (loop_snap.valid) {
		rtl9603d_pcm_show_samples(s, "tx_sample_hex", tx_head);
		rtl9603d_pcm_show_samples(s, "rx_sample_hex", rx_head);
	}
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_pcm_status);

static ssize_t rtl9603d_pcm_enable_read(struct file *file, char __user *ubuf,
					size_t count, loff_t *ppos)
{
	struct rtl9603d_pcm *pcm = file->private_data;
	char buf[80];
	int len;

	mutex_lock(&pcm->lock);
	len = scnprintf(buf, sizeof(buf),
			"iomode=%u reset=%u pcm=%u lin=%u alaw=%u wb=%u imr_stock=%u\n",
			pcm->iomode_applied, pcm->reset_pulsed, pcm->dma_active,
			pcm->linear_mode, pcm->alaw_mode, pcm->wideband,
			pcm->imr_stock);
	mutex_unlock(&pcm->lock);
	return simple_read_from_buffer(ubuf, count, ppos, buf, len);
}

static int rtl9603d_pcm_fmt_cmd(struct rtl9603d_pcm *pcm, const char *buf)
{
	if (sysfs_streq(buf, "nb_lin") || sysfs_streq(buf, "int_lb_off"))
		rtl9603d_pcm_apply_fmt(pcm, true, false, false);
	else if (sysfs_streq(buf, "nb_alaw"))
		rtl9603d_pcm_apply_fmt(pcm, false, true, false);
	else if (sysfs_streq(buf, "nb_ulaw"))
		rtl9603d_pcm_apply_fmt(pcm, false, false, false);
	else if (sysfs_streq(buf, "wb_lin"))
		rtl9603d_pcm_apply_fmt(pcm, true, false, true);
	else if (sysfs_streq(buf, "imr_stock"))
		rtl9603d_pcm_set_imr_mode(pcm, true);
	else if (sysfs_streq(buf, "imr_all"))
		rtl9603d_pcm_set_imr_mode(pcm, false);
	else
		return -EINVAL;
	return 0;
}

static int rtl9603d_pcm_parse_ts_cmd(const char *buf, u32 *val_out)
{
	char hex[9];
	size_t i;

	if (strncmp(buf, "ts ", 3) != 0 || strlen(buf + 3) < 8U)
		return -EINVAL;
	if (buf[11] != '\0' && buf[11] != '\n')
		return -EINVAL;
	for (i = 0U; i < 8U; i++) {
		if (!isxdigit((unsigned char)buf[3U + i]))
			return -EINVAL;
		hex[i] = buf[3U + i];
	}
	hex[8] = '\0';
	return kstrtou32(hex, 16, val_out);
}

static int rtl9603d_pcm_enable_cmd(struct rtl9603d_pcm *pcm, const char *buf)
{
	u32 ts_val = 0U;

	if (rtl9603d_pcm_parse_ts_cmd(buf, &ts_val) == 0) {
		rtl9603d_pcm_set_tsr(pcm, ts_val);
		return 0;
	}
	if (sysfs_streq(buf, "iomode"))
		return rtl9603d_pcm_apply_iomode(pcm);
	if (sysfs_streq(buf, "reset"))
		return rtl9603d_pcm_pulse_reset(pcm);
	if (sysfs_streq(buf, "swap_on")) {
		pcm->rx_byteswap = true;
		return 0;
	}
	if (sysfs_streq(buf, "swap_off")) {
		pcm->rx_byteswap = false;
		return 0;
	}
	if (sysfs_streq(buf, "pcm_on") || sysfs_streq(buf, "pcm_on_lb"))
		return rtl9603d_pcm_start_dma(pcm);
	if (sysfs_streq(buf, "pcm_idle")) {
		/* Stop DMA/IRQs while keeping PCMCR clocked to avoid DXS 0xf1f1 wedge. */
		rtl9603d_pcm_stop_hw(pcm, false);
		return 0;
	}
	if (sysfs_streq(buf, "pcm_off")) {
		dev_warn(pcm->dev, "pcm_off clears PCMCR (known v37 0xf1f1 DXS SPI wedge trigger)\n");
		rtl9603d_pcm_stop_hw(pcm, true);
		return 0;
	}
	return rtl9603d_pcm_fmt_cmd(pcm, buf);
}

static ssize_t rtl9603d_pcm_enable_write(struct file *file,
					 const char __user *ubuf,
					 size_t count, loff_t *ppos)
{
	struct rtl9603d_pcm *pcm = file->private_data;
	char buf[24];
	int ret;

	(void)ppos;
	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	mutex_lock(&pcm->lock);
	ret = rtl9603d_pcm_enable_cmd(pcm, buf);
	mutex_unlock(&pcm->lock);
	return ret ?: (ssize_t)count;
}

static const struct file_operations rtl9603d_pcm_enable_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = rtl9603d_pcm_enable_read,
	.write = rtl9603d_pcm_enable_write,
	.llseek = default_llseek,
};

static int rtl9603d_pcm_loop_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pcm *pcm = s->private;
	struct rtl9603d_pcm_loop_stats snap;
	s16 tx_head[RTL9603D_PCM_LOOP_PERIOD];
	s16 rx_head[RTL9603D_PCM_LOOP_PERIOD];
	unsigned long flags;

	(void)unused;
	spin_lock_irqsave(&pcm->dma_lock, flags);
	snap = pcm->loop;
	memcpy(tx_head, pcm->tx_snap, sizeof(tx_head));
	memcpy(rx_head, pcm->rx_snap, sizeof(rx_head));
	spin_unlock_irqrestore(&pcm->dma_lock, flags);
	rtl9603d_pcm_show_active_fmt(s, pcm);
	rtl9603d_pcm_show_loop(s, &snap);
	if (snap.valid) {
		rtl9603d_pcm_show_samples(s, "tx_sample_hex", tx_head);
		rtl9603d_pcm_show_samples(s, "rx_sample_hex", rx_head);
	}
	return 0;
}

static int rtl9603d_pcm_loop_open(struct inode *inode, struct file *file)
{
	return single_open(file, rtl9603d_pcm_loop_show, inode->i_private);
}

static int rtl9603d_pcm_loop_cmd(struct rtl9603d_pcm *pcm, const char *buf)
{
	size_t i;

	if (sysfs_streq(buf, "1khz"))
		return rtl9603d_pcm_run_loopback_1khz(pcm);
	if (sysfs_streq(buf, "off")) {
		rtl9603d_pcm_stop_loopback(pcm);
		return 0;
	}
	for (i = 0; i < ARRAY_SIZE(rtl9603d_pcm_loop_modes); i++) {
		const struct rtl9603d_pcm_mode_cmd *m = &rtl9603d_pcm_loop_modes[i];

		if (!sysfs_streq(buf, m->name))
			continue;
		rtl9603d_pcm_apply_fmt(pcm, m->linear_mode, m->alaw_mode,
				       m->wideband);
		return rtl9603d_pcm_run_loopback_1khz(pcm);
	}
	return -EINVAL;
}

static ssize_t rtl9603d_pcm_loop_write(struct file *file,
				       const char __user *ubuf,
				       size_t count, loff_t *ppos)
{
	struct seq_file *sf = file->private_data;
	struct rtl9603d_pcm *pcm = sf->private;
	char buf[16];
	int ret;

	(void)ppos;
	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	mutex_lock(&pcm->lock);
	ret = rtl9603d_pcm_loop_cmd(pcm, buf);
	mutex_unlock(&pcm->lock);
	return ret ?: (ssize_t)count;
}

static const struct file_operations rtl9603d_pcm_loop_fops = {
	.owner = THIS_MODULE,
	.open = rtl9603d_pcm_loop_open,
	.read = seq_read,
	.write = rtl9603d_pcm_loop_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static void rtl9603d_pcm_debugfs_init(struct rtl9603d_pcm *pcm)
{
	struct dentry *dir;

	dir = debugfs_create_dir("rtl9603d-pcm", NULL);
	if (IS_ERR_OR_NULL(dir))
		return;

	pcm->dbg_dir = dir;
	debugfs_create_file("regs", 0444, dir, pcm, &rtl9603d_pcm_regs_fops);
	debugfs_create_file("status", 0444, dir, pcm, &rtl9603d_pcm_status_fops);
	debugfs_create_file("enable", 0600, dir, pcm, &rtl9603d_pcm_enable_fops);
	debugfs_create_file("loopback", 0600, dir, pcm, &rtl9603d_pcm_loop_fops);
}

static int rtl9603d_pcm_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rtl9603d_pcm *pcm;
	struct resource *res;

	pcm = devm_kzalloc(dev, sizeof(*pcm), GFP_KERNEL);
	if (!pcm)
		return -ENOMEM;

	pcm->dev = dev;
	pcm->linear_mode = true;
	pcm->rx_byteswap = true;
	mutex_init(&pcm->lock);
	spin_lock_init(&pcm->dma_lock);

	pcm->base = devm_platform_get_and_ioremap_resource(pdev, 0, &res);
	if (IS_ERR(pcm->base))
		return PTR_ERR(pcm->base);

	pcm->span = resource_size(res);
	if (pcm->span < RTL9603D_PCM_MAX_REG_OFFSET + sizeof(u32))
		return -EINVAL;

	pcm->ip_en_rst = devm_ioremap(dev, RTL9603D_IP_EN_RST_PHYS,
				      RTL9603D_IP_EN_RST_SIZE);
	pcm->irq = platform_get_irq_optional(pdev, 0);
	if (pcm->irq < 0 && pcm->irq != -ENXIO)
		return dev_err_probe(dev, pcm->irq, "failed to get PCM IRQ\n");

	/* Strictly read-only at probe: check ip_en_rst BEFORE PCM MMIO reads. */
	rtl9603d_pcm_read_ip_en(pcm);
	if (rtl9603d_pcm_read_switch_snap(pcm))
		dev_warn(dev, "switch syscon read failed\n");
	rtl9603d_pcm_snapshot_regs(pcm);

	rtl9603d_pcm_debugfs_init(pcm);
	platform_set_drvdata(pdev, pcm);

#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
	if (rtl9603d_rtkfxs_register_pcm(&rtl9603d_pcm_rtkfxs_ops, pcm) == 0)
		pcm->rtkfxs_bound = true;
#endif
	dev_info(dev,
		 "read-only probe ok: ip_en_rst=0x%08x mmio_ok=%u irq=%d rtkfxs=%u (all off)\n",
		 (u32)pcm->ip_en_rst_boot, pcm->mmio_readable, pcm->irq,
		 pcm->rtkfxs_bound);
	return 0;
}

static void rtl9603d_pcm_remove(struct platform_device *pdev)
{
	struct rtl9603d_pcm *pcm = platform_get_drvdata(pdev);

	debugfs_remove_recursive(pcm->dbg_dir);
#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
	/* Unregister outside pcm->lock to respect Level 1 -> Level 3 order. */
	if (pcm->rtkfxs_bound) {
		rtl9603d_rtkfxs_unregister_pcm(pcm);
		pcm->rtkfxs_bound = false;
	}
#endif
	mutex_lock(&pcm->lock);
	rtl9603d_pcm_stop_hw(pcm, true);
	rtl9603d_pcm_restore_iomode(pcm);
	rtl9603d_pcm_restore_ip_en(pcm);
	if (pcm->reset_gpio) {
		gpiod_put(pcm->reset_gpio);
		pcm->reset_gpio = NULL;
	}
	mutex_unlock(&pcm->lock);
}

static const struct of_device_id rtl9603d_pcm_of_match[] = {
	{ .compatible = "realtek,rtl9603d-pcm" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, rtl9603d_pcm_of_match);

static struct platform_driver rtl9603d_pcm_driver = {
	.probe = rtl9603d_pcm_probe,
	.remove = rtl9603d_pcm_remove,
	.driver = {
		.name = "rtl9603d-pcm",
		.of_match_table = rtl9603d_pcm_of_match,
	},
};
module_platform_driver(rtl9603d_pcm_driver);

MODULE_AUTHOR("DIGISOL DG-GR6011 OpenWrt contributors");
MODULE_DESCRIPTION("Realtek RTL9603CVD PCM controller (opt-in DMA + rtkfxs bind)");
MODULE_LICENSE("GPL");
