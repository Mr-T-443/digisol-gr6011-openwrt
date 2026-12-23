// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9603CVD / RTL9601D-VD (chip id 0x96032000) dedicated VoIP HW SPI
 * master (0x18009000..0x1800901c) + DUSLIC XS (PEF32001) mailbox driver.
 *
 * Clean-room Phase 3 v33 driver for DIGISOL DG-GR6011:
 *   - ZERO active writes at probe(): read-only ip_en_rst + IO_MODE_EN snapshot.
 *   - All 0x18009000 MMIO gated behind ip_en_rst & (BIT(26) | 0x00001805).
 *   - Never modifies IO_MODE_EN BIT(12), SDS_CFG, gpio0-2, gpio1-3, or gpio1-5.
 *   - Stock-verified SPI framing (0x80413778 / 0x804134a4): EVERY write/read to
 *     DXS_REG_MBX_DATA (0x14) is strictly <= 4 payload bytes (tx_len <= 6 B).
 *   - Stock reg 0x20 polarity (0x80415ac0 movn): mode 2 (PRAM dl) = 0x0003,
 *     mode 0 (normal run / post-dl) = 0x0000. v32 had these inverted.
 *   - Stock mailbox enable writes: reg 0x06 = 0x0084 (0x80415cb4), reg 0x08 =
 *     0x0801 and reg 0x0a = 0x0300 (0x80415d68) before CAP0/CAP1.
 *   - Live v32 boot events (09 00 e0 00 = BOOT_READY, 09 00 24 04 00 00 00 05
 *     = SDD event) decoded cleanly without false fault latching.
 *   - First-error latch preserves failing fail_step, fail_tx, and fail_rx;
 *     power_down_safe() skips redundant LF_DISABLED when already POWER_DOWN.
 *   - Opt-in debugfs /sys/kernel/debug/rtl9603d-dxs/:
 *       status, regs, telemetry, identify, echo_test, mbx_probe, mbx_step,
 *       fw_load, fw_dl, bbd_cal, pcm_cfg, dxs_loop, lf_state (no ring), reset.
 *   - Zero proprietary firmware bytes embedded anywhere in source.
 */

#include <linux/build_bug.h>
#include <linux/ctype.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/ktime.h>
#include <linux/mfd/syscon.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/seq_file.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>

#include "dxs_proto.c"
#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
#include "rtl9603d_rtkfxs.h"
#endif

/* VoIP/PCM SoC IP enable/reset gate (stock 0x801beb5c). */
#define RTL9603D_IP_EN_RST_PHYS		0x18000600UL
#define RTL9603D_IP_EN_RST_SIZE		4U
#define RTL9603D_IP_EN_VOIP_MASK	(BIT(26) | 0x00001805U)

/* Switch syscon pinmux register (read-only here; never written). */
#define RTL9603D_SW_IO_MODE_EN		0x23014U
#define RTL9603D_SW_IO_MODE_I2C_MST1	BIT(12)
#define RTL9603D_SW_IO_MODE_SLIC_9603D	BIT(14)

/* Stock HW SPI transfer bits (0x80421fb8..0x80422040, 0x8042236c..0x80422400). */
#define RTL9603D_SPI_CNR_START		BIT(4)
#define RTL9603D_SPI_CNR_TX_PREP	BIT(5)
#define RTL9603D_SPI_TCR_CS_MASK	GENMASK(31, 26)
#define RTL9603D_SPI_TCR_CS0		BIT(31)
#define RTL9603D_SPI_TCR_LEN_MASK	GENMASK(23, 20)
#define RTL9603D_SPI_TCR_LEN_1B		BIT(21)
#define RTL9603D_SPI_RX_DUMMY_WORD	0x06000000U
#define RTL9603D_SPI_POLL_US		1000U
#define RTL9603D_SPI_POLL_STEP_US	5U

#define RTL9603D_DXS_ACCESS_TEST_VAL	0x0006U
#define RTL9603D_DXS_PROBE_COUNT	6U
#define RTL9603D_DXS_STEP_REG_COUNT	9U
#define RTL9603D_DXS_CAL_POLL_MS	10U
#define RTL9603D_DXS_CAL_TIMEOUT_NS	((u64)DXS_CAL_TIMEOUT_MS * 1000000ULL)
#define RTL9603D_DXS_MBX_PROBE_NS	(500ULL * 1000000ULL)
#define RTL9603D_DXS_FW_INIT_DELAY_MS	100U
#define RTL9603D_DXS_EV_DRAIN_MAX	8U
#define RTL9603D_DXS_HEX_CAP		16U

/* Forbidden SoC GPIOs (never request or toggle). */
#define RTL9603D_GPIO0_OFF		0x3300U
#define RTL9603D_GPIO1_OFF		0x331cU
#define RTL9603D_GPIO_PON_TXDIS_PIN	2U
#define RTL9603D_GPIO_PWR_LED_PIN	3U
#define RTL9603D_GPIO_BTN_RESET_PIN	5U
#define RTL9603D_GPIO_RESET_HOLD_MS	200U

enum rtl9603d_dxs_fw_state {
	DXS_FW_ST_IDLE = 0,
	DXS_FW_ST_STAGED = 1,
	DXS_FW_ST_PRAM_LOADED = 2,
	DXS_FW_ST_CAL_DONE = 3,
	DXS_FW_ST_ERR_FMT = 4,
	DXS_FW_ST_ERR_IO = 5,
	DXS_FW_ST_FAULT_POWER_DOWN = 6,
};

struct rtl9603d_dxs_reg_desc {
	const char *name;
	u8 offset;
};

static const struct rtl9603d_dxs_reg_desc rtl9603d_spi_reg_table[] = {
	{ "SPICNR",    RTL9603D_VOIP_SPICNR },
	{ "SPISTR",    RTL9603D_VOIP_SPISTR },
	{ "SPICKDIV",  RTL9603D_VOIP_SPICKDIV },
	{ "SPIDATA",   RTL9603D_VOIP_SPITDR },
	{ "SPITCR",    RTL9603D_VOIP_SPITCR },
	{ "SPICDTCR0", RTL9603D_VOIP_SPICDTCR0 },
	{ "SPICDTCR1", RTL9603D_VOIP_SPICDTCR1 },
	{ "SPITCALR",  RTL9603D_VOIP_SPITCALR },
};

static const u8 rtl9603d_dxs_probe_regs[RTL9603D_DXS_PROBE_COUNT] = {
	DXS_REG_ACCESS, DXS_REG_STAT0, DXS_REG_STAT1,
	DXS_REG_MBX_STAT, DXS_REG_INBOX_FREE, DXS_REG_SCRATCH,
};

static const u8 rtl9603d_dxs_step_regs[RTL9603D_DXS_STEP_REG_COUNT] = {
	DXS_REG_ACCESS, DXS_REG_IEN0, DXS_REG_IEN1,
	DXS_REG_STAT0, DXS_REG_STAT1, DXS_REG_MBX_STAT,
	DXS_REG_FW_CTRL, DXS_REG_INBOX_FREE, DXS_REG_SCRATCH,
};

static_assert(ARRAY_SIZE(rtl9603d_spi_reg_table) == 8U,
	      "VoIP SPI controller must expose 8 registers (0x00..0x1c)");
static_assert(RTL9603D_SPI_TCR_CS0 == 0x80000000U,
	      "HW CS0 must sit at SPITCR bit 31");
static_assert(DXS_SPI_RX_MODE3_LEN == 10U,
	      "Stock mode-3 DXS read must clock 10 bytes (skip rx[0])");
static_assert(DXS_SPI_MAX_DATA_BYTES == 4U,
	      "Stock 0x80413778 caps DXS_REG_MBX_DATA writes at 4 payload bytes");
static_assert(DXS_FW_CTRL_RUN == 0x0000U && DXS_FW_CTRL_DL == 0x0003U,
	      "Stock 0x80415ac0 movn: mode 2 -> 0x0003 (DL), mode 0 -> 0x0000 (RUN)");

struct rtl9603d_dxs_probe_res {
	bool valid;
	bool per_byte_cs;
	u8 rx[RTL9603D_DXS_PROBE_COUNT][DXS_SPI_RX_MODE3_LEN];
	u16 raw_w0[RTL9603D_DXS_PROBE_COUNT];
	u16 raw_w1[RTL9603D_DXS_PROBE_COUNT];
	u16 skip1_w0[RTL9603D_DXS_PROBE_COUNT];
	u16 skip1_w1[RTL9603D_DXS_PROBE_COUNT];
};

struct rtl9603d_dxs_mbx_diag {
	bool valid;
	u16 reg18_before;
	u16 reg24_before;
	u16 reg18_after;
	u16 reg24_after;
	u8 drain_len;
	u8 drain_buf[RTL9603D_DXS_HEX_CAP];
	u8 cap0_len;
	u8 cap0_buf[16];
	u8 cap1_len;
	u8 cap1_buf[16];
	const char *result;
};

struct rtl9603d_dxs_step_diag {
	bool valid;
	bool has_regs;
	const char *step;
	int rc;
	u16 r18_before;
	u16 r24_before;
	u16 r18_after;
	u16 r24_after;
	u8 resp_len;
	u8 resp[DXS_MBX_MAX_FRAME];
	u16 reg_vals[RTL9603D_DXS_STEP_REG_COUNT];
};

struct rtl9603d_dxs {
	struct device *dev;
	struct mutex lock;
	void __iomem *base;
	void __iomem *ip_en_rst;
	struct regmap *switch_regmap;
	struct gpio_desc *reset_gpio;
	struct dentry *dbg_dir;

	bool has_ip_en;
	bool spi_inited;
	bool reset_pulsed;
	bool echo_valid;
	bool echo_pass;
	bool power_down_safe;
	bool pcm_configured;
	bool dxs_loop_en;
	bool ring_active;
	u64 ring_start_ns;
	u32 ring_limit_ms;
	struct delayed_work ring_stop_work;
	u16 echo_readback;
	u32 ip_en_boot;
	u32 fw_size;
	u32 fw_ver;
	u32 bbd_size;
	u32 fw_chunks_sent;
	u32 bbd_chunks_sent;
	u32 fw_sec_mode;
	u32 fw_sec_len;
	u32 bbd_tlv_count;
	bool has_async_cap0;
	u8 async_cap0[12];
	bool cal_in_progress;
	bool cal_entered;
	bool cal_finished;
	u8 sdd_opmode;
	u8 dcdc_type;
	u32 pcm_dcl_khz;
	u8 pcm_edge;
	u8 pcm_tx_off;
	u8 pcm_rx_off;
	u8 loop_ch_b4;
	enum dxs_event_type last_ev;
	u8 last_ev_code;
	bool last_ev_pending;

	const char *fail_step;
	u8 fail_tx_len;
	u8 fail_tx[RTL9603D_DXS_HEX_CAP];
	u8 fail_rx_len;
	u8 fail_rx[DXS_SPI_RX_MODE3_LEN];
	u8 last_tx_len;
	u8 last_tx[RTL9603D_DXS_HEX_CAP];
	u8 last_rx_len;
	u8 last_rx[DXS_SPI_RX_MODE3_LEN];

	enum rtl9603d_dxs_fw_state fw_state;
	enum dxs_linefeed linefeed;
	struct dxs_mbx_caps caps;
	struct dxs_telemetry telem;
	struct rtl9603d_dxs_mbx_diag mbx_diag;
	struct rtl9603d_dxs_step_diag step_diag;
	struct rtl9603d_dxs_probe_res framed;
	struct rtl9603d_dxs_probe_res per_byte;
};

static inline u32 rtl9603d_spi_read(const struct rtl9603d_dxs *d, u8 off)
{
	return readl((const u8 __iomem *)d->base + off);
}

static inline void rtl9603d_spi_write(const struct rtl9603d_dxs *d,
				      u8 off, u32 val)
{
	writel(val, (u8 __iomem *)d->base + off);
}

static void rtl9603d_dxs_note_tx(struct rtl9603d_dxs *d, const u8 *tx, size_t n)
{
	size_t take = min_t(size_t, n, sizeof(d->last_tx));

	d->last_tx_len = (u8)take;
	if (take)
		memcpy(d->last_tx, tx, take);
}

static void rtl9603d_dxs_note_rx(struct rtl9603d_dxs *d, const u8 *rx, size_t n)
{
	size_t take = min_t(size_t, n, sizeof(d->last_rx));

	d->last_rx_len = (u8)take;
	if (take)
		memcpy(d->last_rx, rx, take);
}

static void rtl9603d_dxs_clear_fail(struct rtl9603d_dxs *d)
{
	d->fail_step = NULL;
	d->fail_tx_len = 0U;
	d->fail_rx_len = 0U;
}

/* First error wins: preserve failing step, TX, and RX bytes. */
static void rtl9603d_dxs_set_fail(struct rtl9603d_dxs *d, const char *step)
{
	if (d->fail_step)
		return;
	d->fail_step = step;
	d->fail_tx_len = d->last_tx_len;
	memcpy(d->fail_tx, d->last_tx, d->last_tx_len);
	d->fail_rx_len = d->last_rx_len;
	memcpy(d->fail_rx, d->last_rx, d->last_rx_len);
}

static bool rtl9603d_dxs_powered(const struct rtl9603d_dxs *d, u32 *out)
{
	u32 val;

	if (!d->ip_en_rst) {
		if (out)
			*out = 0U;
		return false;
	}
	val = readl(d->ip_en_rst);
	if (out)
		*out = val;
	return val != 0xffffffffU &&
	       (val & (u32)RTL9603D_IP_EN_VOIP_MASK) ==
	       (u32)RTL9603D_IP_EN_VOIP_MASK;
}

static u32 rtl9603d_dxs_read_iomode(const struct rtl9603d_dxs *d)
{
	u32 val = 0U;

	if (!d->switch_regmap)
		return 0U;
	if (regmap_read(d->switch_regmap, RTL9603D_SW_IO_MODE_EN, &val))
		return 0xffffffffU;
	return val;
}

static const char *rtl9603d_dxs_fw_state_name(enum rtl9603d_dxs_fw_state st)
{
	static const char *const names[] = {
		"idle", "validated-staged", "pram-loaded", "cal-done",
		"err-bad-format", "err-spi-io", "fault-power-down",
	};

	if ((unsigned int)st < (unsigned int)ARRAY_SIZE(names))
		return names[st];
	return "unknown";
}

static const char *rtl9603d_dxs_lf_name(enum dxs_linefeed lf)
{
	static const char *const names[] = {
		"power_down", "standby", "active", "ringing",
	};

	if ((unsigned int)lf < (unsigned int)ARRAY_SIZE(names))
		return names[lf];
	return "unknown";
}

static const char *rtl9603d_dxs_ev_name(enum dxs_event_type ev)
{
	static const char *const names[] = {
		"none", "on-hook", "off-hook", "flash",
		"dtmf", "fault", "boot-ready", "sdd", "cap_resp",
	};

	if ((unsigned int)ev < (unsigned int)ARRAY_SIZE(names))
		return names[ev];
	return "unknown";
}

static void rtl9603d_spi_hw_init(struct rtl9603d_dxs *d)
{
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPITCR, RTL9603D_VOIP_SPITCR_INIT);
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPICKDIV, RTL9603D_VOIP_SPICKDIV_INIT);
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPITCALR, RTL9603D_VOIP_SPITCALR_INIT);
	(void)rtl9603d_spi_read(d, RTL9603D_VOIP_SPICKDIV);
	(void)rtl9603d_spi_read(d, RTL9603D_VOIP_SPITCR);
	(void)rtl9603d_spi_read(d, RTL9603D_VOIP_SPITCALR);
	d->spi_inited = true;
}

static void rtl9603d_spi_cs_set(const struct rtl9603d_dxs *d, bool assert)
{
	u32 tcr = rtl9603d_spi_read(d, RTL9603D_VOIP_SPITCR);

	tcr &= ~(u32)RTL9603D_SPI_TCR_CS_MASK;
	if (assert)
		tcr |= (u32)RTL9603D_SPI_TCR_CS0;
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPITCR, tcr);
}

static void rtl9603d_spi_set_1b_mode(const struct rtl9603d_dxs *d)
{
	u32 tcr = rtl9603d_spi_read(d, RTL9603D_VOIP_SPITCR);

	tcr = (tcr & ~(u32)RTL9603D_SPI_TCR_LEN_MASK) |
	      (u32)RTL9603D_SPI_TCR_LEN_1B;
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPITCR, tcr);
}

static int rtl9603d_spi_wait_idle(const struct rtl9603d_dxs *d)
{
	u32 val = 0U;

	return readl_poll_timeout_atomic((u8 __iomem *)d->base +
					 RTL9603D_VOIP_SPICNR,
					 val, !(val & RTL9603D_SPI_CNR_START),
					 RTL9603D_SPI_POLL_STEP_US,
					 RTL9603D_SPI_POLL_US);
}

static int rtl9603d_spi_tx_byte(const struct rtl9603d_dxs *d, u8 b,
				bool toggle_cs)
{
	int ret;

	if (toggle_cs)
		rtl9603d_spi_cs_set(d, true);
	rtl9603d_spi_set_1b_mode(d);
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPITDR, (u32)b << 24);
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPICNR, (u32)RTL9603D_SPI_CNR_TX_PREP);
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPICNR,
			   (u32)(RTL9603D_SPI_CNR_TX_PREP |
				 RTL9603D_SPI_CNR_START));
	ret = rtl9603d_spi_wait_idle(d);
	if (toggle_cs)
		rtl9603d_spi_cs_set(d, false);
	return ret;
}

static int rtl9603d_spi_rx_byte(const struct rtl9603d_dxs *d, u8 *out,
				bool toggle_cs)
{
	int ret;

	if (toggle_cs)
		rtl9603d_spi_cs_set(d, true);
	rtl9603d_spi_set_1b_mode(d);
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPITDR, RTL9603D_SPI_RX_DUMMY_WORD);
	rtl9603d_spi_write(d, RTL9603D_VOIP_SPICNR, (u32)RTL9603D_SPI_CNR_START);
	ret = rtl9603d_spi_wait_idle(d);
	if (!ret)
		*out = (u8)(rtl9603d_spi_read(d, RTL9603D_VOIP_SPIRDR) >> 24);
	if (toggle_cs)
		rtl9603d_spi_cs_set(d, false);
	return ret;
}

static int rtl9603d_dxs_xfer_tx(struct rtl9603d_dxs *d, const u8 *tx,
				size_t tx_len, bool per_byte)
{
	size_t i;

	if (!tx || !tx_len)
		return 0;
	rtl9603d_dxs_note_tx(d, tx, tx_len);
	for (i = 0; i < tx_len; i++) {
		int ret = rtl9603d_spi_tx_byte(d, tx[i], per_byte);

		if (ret)
			return ret;
	}
	return 0;
}

static int rtl9603d_dxs_xfer_rx(struct rtl9603d_dxs *d, u8 *rx,
				size_t rx_len, bool per_byte)
{
	size_t i;

	if (!rx || !rx_len)
		return 0;
	for (i = 0; i < rx_len; i++) {
		int ret = rtl9603d_spi_rx_byte(d, &rx[i], per_byte);

		if (ret)
			return ret;
	}
	rtl9603d_dxs_note_rx(d, rx, rx_len);
	return 0;
}

static int rtl9603d_dxs_xfer(struct rtl9603d_dxs *d,
			     const u8 *tx, size_t tx_len,
			     u8 *rx, size_t rx_len, bool per_byte)
{
	int ret;

	if (!per_byte)
		rtl9603d_spi_cs_set(d, true);
	ret = rtl9603d_dxs_xfer_tx(d, tx, tx_len, per_byte);
	if (!ret)
		ret = rtl9603d_dxs_xfer_rx(d, rx, rx_len, per_byte);
	if (!per_byte)
		rtl9603d_spi_cs_set(d, false);
	return ret;
}

static int rtl9603d_dxs_read_reg(struct rtl9603d_dxs *d, u8 reg,
				 u8 rx[DXS_SPI_RX_MODE3_LEN], bool per_byte)
{
	u8 cmd[2] = { DXS_SPI_CMD_READ, reg };

	return rtl9603d_dxs_xfer(d, cmd, sizeof(cmd), rx,
				 DXS_SPI_RX_MODE3_LEN, per_byte);
}

static int rtl9603d_dxs_read_reg16(struct rtl9603d_dxs *d, u8 reg, u16 *out)
{
	u8 rx[DXS_SPI_RX_MODE3_LEN] = { 0 };
	int ret = rtl9603d_dxs_read_reg(d, reg, rx, true);

	if (ret)
		return ret;
	*out = dxs_be16(rx + 1U);
	return 0;
}

static int rtl9603d_dxs_snap_r18_r24(struct rtl9603d_dxs *d, u16 *r18, u16 *r24)
{
	int ret = rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, r18);

	if (ret)
		return ret;
	ret = rtl9603d_dxs_read_reg16(d, DXS_REG_INBOX_FREE, r24);
	if (ret)
		return ret;
	if (dxs_word_is_wedged(*r18) || dxs_word_is_wedged(*r24)) {
		rtl9603d_dxs_set_fail(d, "reg_wedged");
		return -EIO;
	}
	return 0;
}

static int rtl9603d_dxs_write_reg16_dup(struct rtl9603d_dxs *d,
					u8 reg, u16 val, bool per_byte)
{
	u8 frame[6] = {
		DXS_SPI_CMD_WRITE, reg,
		(u8)(val >> 8), (u8)(val & 0xffU),
		(u8)(val >> 8), (u8)(val & 0xffU),
	};

	return rtl9603d_dxs_xfer(d, frame, sizeof(frame), NULL, 0U, per_byte);
}

/*
 * Stock 0x80413778: split ALL DXS_REG_MBX_DATA (0x14) writes into <= 4 payload
 * bytes per transaction ([0x7e, 0x14, b0, b1, b2, b3], tx_len <= 6).
 */
static int rtl9603d_dxs_mbx_write_bytes(struct rtl9603d_dxs *d,
					const u8 *frame, size_t len)
{
	size_t off = 0U;

	if (!frame || len == 0U || len > DXS_MBX_MAX_FRAME)
		return -EINVAL;
	while (off < len) {
		u8 tx[2U + DXS_SPI_MAX_DATA_BYTES];
		size_t take = min_t(size_t, DXS_SPI_MAX_DATA_BYTES, len - off);
		int ret;

		tx[0] = DXS_SPI_CMD_WRITE;
		tx[1] = DXS_REG_MBX_DATA;
		memcpy(tx + 2U, frame + off, take);
		ret = rtl9603d_dxs_xfer(d, tx, 2U + take, NULL, 0U, true);
		if (ret)
			return ret;
		off += take;
	}
	return 0;
}

static int rtl9603d_dxs_mbx_read_words(struct rtl9603d_dxs *d,
				       u8 *out, size_t len)
{
	size_t off = 0U;

	while (off < len) {
		u8 rx[DXS_SPI_RX_MODE3_LEN] = { 0 };
		size_t take = min_t(size_t, DXS_SPI_MAX_DATA_BYTES, len - off);
		int ret = rtl9603d_dxs_read_reg(d, DXS_REG_MBX_DATA, rx, true);

		if (ret)
			return ret;
		if (dxs_word_is_wedged(dxs_be16(rx + 1U))) {
			rtl9603d_dxs_set_fail(d, "mbx_rd_wedged");
			return -EIO;
		}
		memcpy(out + off, rx + 1U, take);
		off += take;
	}
	return 0;
}

static bool rtl9603d_dxs_deadline_hit(u64 start_ns, u64 limit_ns)
{
	return (u64)(ktime_get_boottime_ns() - start_ns) >= limit_ns;
}

static int rtl9603d_dxs_wait_mbx_space(struct rtl9603d_dxs *d, size_t need_b,
				       u64 limit_ns, u16 *stat_out)
{
	u64 start_ns = ktime_get_boottime_ns();

	for (;;) {
		u16 st = 0U;
		int ret = rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &st);

		if (ret)
			return ret;
		if (stat_out)
			*stat_out = st;
		if (dxs_word_is_wedged(st)) {
			rtl9603d_dxs_set_fail(d, "reg18_wedged_tx");
			return -EIO;
		}
		d->telem.inbox_free_bytes = dxs_mbx_inbox_free_bytes(st);
		d->telem.outbox_bytes = dxs_mbx_outbox_bytes(st);
		if (d->telem.inbox_free_bytes >= need_b)
			return 0;
		if (rtl9603d_dxs_deadline_hit(start_ns, limit_ns)) {
			rtl9603d_dxs_set_fail(d, "wait_inbox_timeout");
			return -ETIMEDOUT;
		}
		msleep(RTL9603D_DXS_CAL_POLL_MS);
	}
}

static int rtl9603d_dxs_send_mbx(struct rtl9603d_dxs *d, const u8 *frame,
				 size_t len, u64 limit_ns)
{
	int ret = rtl9603d_dxs_wait_mbx_space(d, len, limit_ns, NULL);

	if (ret)
		return ret;
	return rtl9603d_dxs_mbx_write_bytes(d, frame, len);
}

static void rtl9603d_dxs_peek_partial_outbox(struct rtl9603d_dxs *d, u16 st)
{
	size_t avail = dxs_mbx_outbox_bytes(st);
	u8 partial[RTL9603D_DXS_HEX_CAP] = { 0 };
	size_t take = min_t(size_t, avail, sizeof(partial));

	if (take < DXS_MBX_HDR_LEN || dxs_word_is_wedged(st))
		return;
	if (rtl9603d_dxs_mbx_read_words(d, partial, take) == 0)
		dev_warn(d->dev, "DXS partial outbox on timeout (%u B)=%*ph\n",
			 (unsigned int)take, (int)take, partial);
}

static int rtl9603d_dxs_wait_outbox(struct rtl9603d_dxs *d, size_t need_b,
				    u64 start_ns, u64 limit_ns)
{
	for (;;) {
		u16 last_st = 0U;
		int ret = rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &last_st);

		if (ret)
			return ret;
		if (dxs_word_is_wedged(last_st)) {
			rtl9603d_dxs_set_fail(d, "reg18_wedged_rx");
			return -EIO;
		}
		d->telem.outbox_bytes = dxs_mbx_outbox_bytes(last_st);
		if (d->telem.outbox_bytes >= need_b)
			return 0;
		if (rtl9603d_dxs_deadline_hit(start_ns, limit_ns)) {
			rtl9603d_dxs_set_fail(d, "wait_outbox_timeout");
			rtl9603d_dxs_peek_partial_outbox(d, last_st);
			return -ETIMEDOUT;
		}
		msleep(RTL9603D_DXS_CAL_POLL_MS);
	}
}

static int rtl9603d_dxs_read_mbx_dyn(struct rtl9603d_dxs *d, u32 hdr_word,
				     u8 *resp, size_t resp_cap,
				     size_t *out_len, u64 limit_ns)
{
	u8 hdr[DXS_MBX_HDR_LEN];
	u64 start_ns = ktime_get_boottime_ns();
	size_t want;
	int ret;

	dxs_put_be32(hdr, hdr_word);
	ret = rtl9603d_dxs_send_mbx(d, hdr, sizeof(hdr), limit_ns);
	if (!ret)
		ret = rtl9603d_dxs_wait_outbox(d, DXS_MBX_HDR_LEN, start_ns, limit_ns);
	if (!ret)
		ret = rtl9603d_dxs_mbx_read_words(d, resp, DXS_MBX_HDR_LEN);
	if (ret)
		return ret;

	want = min_t(size_t, DXS_MBX_HDR_LEN + (size_t)resp[3], resp_cap);
	if (want > DXS_MBX_HDR_LEN) {
		ret = rtl9603d_dxs_wait_outbox(d, want - DXS_MBX_HDR_LEN,
						start_ns, limit_ns);
		if (!ret)
			ret = rtl9603d_dxs_mbx_read_words(d, resp + DXS_MBX_HDR_LEN,
							  want - DXS_MBX_HDR_LEN);
		if (ret)
			return ret;
	}
	*out_len = want;
	return 0;
}

static int rtl9603d_dxs_read_mbx(struct rtl9603d_dxs *d, u32 hdr_word,
				 u8 *resp, size_t resp_len, u64 limit_ns)
{
	u8 hdr[DXS_MBX_HDR_LEN];
	u64 start_ns = ktime_get_boottime_ns();
	u16 last_st = 0U;
	int ret;

	dxs_put_be32(hdr, hdr_word);
	ret = rtl9603d_dxs_send_mbx(d, hdr, sizeof(hdr), limit_ns);
	if (ret)
		return ret;

	for (;;) {
		ret = rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &last_st);
		if (ret)
			return ret;
		if (dxs_word_is_wedged(last_st)) {
			rtl9603d_dxs_set_fail(d, "reg18_wedged_rx");
			return -EIO;
		}
		d->telem.outbox_bytes = dxs_mbx_outbox_bytes(last_st);
		if (d->telem.outbox_bytes >= resp_len)
			return rtl9603d_dxs_mbx_read_words(d, resp, resp_len);
		if (rtl9603d_dxs_deadline_hit(start_ns, limit_ns)) {
			rtl9603d_dxs_set_fail(d, "wait_outbox_timeout");
			rtl9603d_dxs_peek_partial_outbox(d, last_st);
			return -ETIMEDOUT;
		}
		msleep(RTL9603D_DXS_CAL_POLL_MS);
	}
}

/* Stock 0x80415b30: poll reg 0x24 low byte >= 16 halfwords (2 ms step). */
static int rtl9603d_dxs_wait_reg24_ready(struct rtl9603d_dxs *d,
					 unsigned int max_polls)
{
	unsigned int i;

	for (i = 0U; i < max_polls; i++) {
		u16 st = 0U;
		int ret = rtl9603d_dxs_read_reg16(d, DXS_REG_INBOX_FREE, &st);

		if (ret)
			return ret;
		if (dxs_word_is_wedged(st)) {
			rtl9603d_dxs_set_fail(d, "reg24_wedged");
			return -EIO;
		}
		if ((st & 0x00ffU) >= 16U)
			return 0;
		msleep(2);
	}
	rtl9603d_dxs_set_fail(d, "wait_reg24_timeout");
	return -ETIMEDOUT;
}

static void rtl9603d_dxs_stop_ring_locked(struct rtl9603d_dxs *d, enum dxs_linefeed target_lf);

static void rtl9603d_dxs_power_down_safe(struct rtl9603d_dxs *d, u8 flt_code)
{
	u8 frame[8];
	u16 st = 0U;

	/* Skip LF_DISABLED write when already POWER_DOWN and not calibrating. */
	if (d->spi_inited && (d->linefeed != DXS_LF_DISABLED || d->cal_in_progress) &&
	    rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &st) == 0 &&
	    !dxs_word_is_wedged(st) &&
	    dxs_build_lf_frame(0U, DXS_LF_DISABLED, false, frame) == DXS_OK)
		(void)rtl9603d_dxs_mbx_write_bytes(d, frame, sizeof(frame));

	d->cal_in_progress = false;
	d->cal_entered = false;
	d->fw_state = DXS_FW_ST_FAULT_POWER_DOWN;
	d->linefeed = DXS_LF_DISABLED;
	d->dxs_loop_en = false;
	d->ring_active = false;
	d->ring_limit_ms = 0U;
	d->power_down_safe = true;
	d->telem.fault_latched = true;
	d->telem.dcdc_ok = false;
	d->telem.dcdc_fault = true;
	d->telem.last_fault_code = flt_code;
	d->telem.fault_events++;
	dev_err(d->dev, "DXS fault (code=%u step=%s): forced POWER_DOWN and latched\n",
		(unsigned int)flt_code, d->fail_step ? d->fail_step : "none");
}

static void rtl9603d_dxs_queue_ev(struct rtl9603d_dxs *d,
				  enum dxs_event_type ev, u8 code)
{
	d->last_ev = ev;
	d->last_ev_code = code;
	d->last_ev_pending = true;
}

static void rtl9603d_dxs_record_hook(struct rtl9603d_dxs *d, bool off_hook)
{
	d->telem.off_hook = off_hook;
	d->telem.hook_events++;
	if (off_hook && d->ring_active) {
		dev_info(d->dev, "DXS hook OFF_HOOK during ring -> instant ring-trip!\n");
		rtl9603d_dxs_stop_ring_locked(d, DXS_LF_ACTIVE);
	} else {
		dev_info(d->dev, "DXS hook %s (cnt=%u)\n",
			 off_hook ? "OFF_HOOK" : "ON_HOOK",
			 (u32)d->telem.hook_events);
	}
	rtl9603d_dxs_queue_ev(d, off_hook ? DXS_EV_OFF_HOOK : DXS_EV_ON_HOOK, 0U);
}

static void rtl9603d_dxs_record_sdd(struct rtl9603d_dxs *d, u8 code)
{
	d->telem.sdd_events++;
	d->telem.last_sdd_code = code;
	if ((code & 0x1fU) == DXS_SDD_CODE_EVENT_11)
		dev_info(d->dev, "DXS SDD event 0x%02x (%s, cnt=%u)\n",
			 (unsigned int)code, dxs_sdd_code_name(code),
			 (u32)d->telem.sdd_events);
}

static void rtl9603d_dxs_record_dtmf(struct rtl9603d_dxs *d, u8 code)
{
	char ch = (code >= 0x20U && code <= 0x7eU) ? (char)code : '.';

	d->telem.last_dtmf = code;
	d->telem.dtmf_events++;
	dev_info(d->dev, "DXS DTMF 0x%02x ('%c', cnt=%u)\n",
		 (unsigned int)code, ch, (u32)d->telem.dtmf_events);
	rtl9603d_dxs_queue_ev(d, DXS_EV_DTMF, code);
}

static void rtl9603d_dxs_record_event(struct rtl9603d_dxs *d,
				      enum dxs_event_type ev, u8 code)
{
	switch (ev) {
	case DXS_EV_BOOT_READY:
	case DXS_EV_CAP_RESP:
		d->telem.boot_ready = true;
		break;
	case DXS_EV_SDD:
		rtl9603d_dxs_record_sdd(d, code);
		break;
	case DXS_EV_OFF_HOOK:
		rtl9603d_dxs_record_hook(d, true);
		break;
	case DXS_EV_ON_HOOK:
		rtl9603d_dxs_record_hook(d, false);
		break;
	case DXS_EV_HOOK_FLASH:
		d->telem.hook_events++;
		dev_info(d->dev, "DXS hook FLASH (cnt=%u)\n", (u32)d->telem.hook_events);
		rtl9603d_dxs_queue_ev(d, DXS_EV_HOOK_FLASH, 0U);
		break;
	case DXS_EV_DTMF:
		rtl9603d_dxs_record_dtmf(d, code);
		break;
	case DXS_EV_FAULT: {
		u8 flt = code ? code : 1U;

		rtl9603d_dxs_queue_ev(d, DXS_EV_FAULT, flt);
		rtl9603d_dxs_power_down_safe(d, flt);
		break;
	}
	default:
		break;
	}
}

static void rtl9603d_dxs_note_sdd_opmode(struct rtl9603d_dxs *d, u8 opmode,
					 bool log)
{
	d->sdd_opmode = opmode;
	if (log)
		dev_info(d->dev, "DXS SDD opmode=0x%02x (cal_in_prog=%u entered=%u)\n",
			 (unsigned int)opmode, d->cal_in_progress,
			 d->cal_entered);
	if (!d->cal_in_progress)
		return;
	if (opmode == DXS_OPMODE_CALIBRATE) {
		d->cal_entered = true;
	} else if (d->cal_entered || opmode == DXS_OPMODE_POWER_DOWN) {
		d->cal_finished = true;
		d->cal_in_progress = false;
	}
}

static int rtl9603d_dxs_commit_caps(struct rtl9603d_dxs *d,
				    const u8 *w0_be4, const u8 *w1_be4);

static void rtl9603d_dxs_handle_ev_frame(struct rtl9603d_dxs *d,
					 const u8 *evb, size_t elen, bool log)
{
	enum dxs_event_type ev = DXS_EV_NONE;
	u8 code = 0U;

	if (dxs_mbx_decode_event(evb, elen, &ev, &code) != DXS_OK)
		return;
	if (log)
		dev_info(d->dev, "DXS ev(%s code=0x%02x len=%u)=%*ph\n",
			 rtl9603d_dxs_ev_name(ev), (unsigned int)code,
			 (unsigned int)elen, (int)elen, evb);
	if (ev == DXS_EV_CAP_RESP && elen == 12U &&
	    evb[2] == DXS_EV_CLS_CAP0_RESP) {
		memcpy(d->async_cap0, evb, 12U);
		d->has_async_cap0 = true;
		(void)rtl9603d_dxs_commit_caps(d, evb + DXS_MBX_HDR_LEN,
						evb + DXS_MBX_HDR_LEN + 4U);
	}
	if (ev == DXS_EV_SDD && elen >= 8U &&
	    (code & 0x1fU) == DXS_SDD_CODE_OPMODE)
		rtl9603d_dxs_note_sdd_opmode(d, evb[6], log);
	rtl9603d_dxs_record_event(d, ev, code);
}

static void rtl9603d_dxs_decode_ev_stream(struct rtl9603d_dxs *d,
					  const u8 *buf, size_t len, bool log)
{
	size_t off = 0U;

	while (off + DXS_MBX_HDR_LEN <= len) {
		size_t elen = dxs_mbx_event_len(buf + off, len - off);

		if (!elen)
			break;
		rtl9603d_dxs_handle_ev_frame(d, buf + off, elen, log);
		off += elen;
	}
}

/* Stream raw PRAM words (stock 0x804141c8: 4 B per 0x14 write, NO mbx header). */
static int rtl9603d_dxs_stream_raw_pram(struct rtl9603d_dxs *d,
					const u8 *data, size_t len)
{
	size_t off = 0U;

	d->fw_chunks_sent = 0U;
	while (off < len) {
		size_t take = min_t(size_t, DXS_SPI_MAX_DATA_BYTES, len - off);
		u16 st = 0U;
		int ret;

		if ((d->fw_chunks_sent & 0x3fU) == 0U) {
			ret = rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &st);
			if (ret || dxs_word_is_wedged(st)) {
				rtl9603d_dxs_set_fail(d, "fw_pram_wedged");
				return ret ? ret : -EIO;
			}
		}
		ret = rtl9603d_dxs_mbx_write_bytes(d, data + off, take);
		if (ret) {
			rtl9603d_dxs_set_fail(d, "fw_pram_wr");
			return ret;
		}
		off += take;
		d->fw_chunks_sent++;
	}
	return 0;
}

static void rtl9603d_dxs_drain_events(struct rtl9603d_dxs *d, bool log);

static int rtl9603d_dxs_commit_caps(struct rtl9603d_dxs *d,
				    const u8 *w0_be4, const u8 *w1_be4)
{
	struct dxs_mbx_caps caps;

	if (dxs_mbx_decode_caps(w0_be4, w1_be4, &caps) != DXS_OK) {
		rtl9603d_dxs_set_fail(d, "cap_decode");
		return -EIO;
	}
	if (caps.cap0 != 0U)
		d->caps.cap0 = caps.cap0;
	if (caps.cap1 != 0U)
		d->caps.cap1 = caps.cap1;
	if (caps.prod_id != 0U)
		d->caps.prod_id = caps.prod_id;
	if (caps.hw_rev != 0U)
		d->caps.hw_rev = caps.hw_rev;
	if (d->fw_ver != 0U)
		d->caps.fw_ver = d->fw_ver;
	else if (caps.fw_ver != 0U)
		d->caps.fw_ver = caps.fw_ver;
	d->telem.mbx_cap0 = d->caps.cap0;
	d->telem.mbx_cap1 = d->caps.cap1;
	d->telem.mbx_fw_ver = d->caps.fw_ver;
	return 0;
}

static int rtl9603d_dxs_read_caps(struct rtl9603d_dxs *d, u64 limit_ns)
{
	u8 c0[16] = { 0 };
	size_t c0_len = 0U;
	int ret;

	rtl9603d_dxs_drain_events(d, true);
	if (d->has_async_cap0) {
		memcpy(c0, d->async_cap0, 12U);
		memcpy(d->mbx_diag.cap0_buf, c0, 12U);
		d->mbx_diag.cap0_len = 12U;
		dev_info(d->dev, "DXS CAP0(async 12 B)=%12ph w0=%04x w1=%04x w2=%04x w3=%04x\n",
			 c0, (unsigned int)dxs_be16(c0 + 4U),
			 (unsigned int)dxs_be16(c0 + 6U),
			 (unsigned int)dxs_be16(c0 + 8U),
			 (unsigned int)dxs_be16(c0 + 10U));
		return rtl9603d_dxs_commit_caps(d, c0 + DXS_MBX_HDR_LEN,
						c0 + DXS_MBX_HDR_LEN + 4U);
	}

	ret = rtl9603d_dxs_read_mbx_dyn(d, DXS_MBX_HDR_DEV_CAP_RD, c0,
					sizeof(c0), &c0_len, limit_ns);
	if (ret) {
		rtl9603d_dxs_set_fail(d, "dev_cap_rd");
		return ret;
	}
	memcpy(d->mbx_diag.cap0_buf, c0, min_t(size_t, c0_len, sizeof(d->mbx_diag.cap0_buf)));
	d->mbx_diag.cap0_len = (u8)min_t(size_t, c0_len, sizeof(d->mbx_diag.cap0_buf));
	dev_info(d->dev, "DXS DEV_CAP(%u B)=%*ph\n", (unsigned int)c0_len, (int)c0_len, c0);
	if (c0_len >= 12U)
		return rtl9603d_dxs_commit_caps(d, c0 + DXS_MBX_HDR_LEN,
						c0 + DXS_MBX_HDR_LEN + 4U);
	if (c0_len < 8U)
		return -EIO;
	/* 8 B DEV_CAP_RD (0x8600e704 -> e.g. 0x7b) is not CAP0/CAP1; preserve valid CAP0. */
	if (d->has_async_cap0) {
		memcpy(c0, d->async_cap0, 12U);
		return rtl9603d_dxs_commit_caps(d, c0 + DXS_MBX_HDR_LEN,
						c0 + DXS_MBX_HDR_LEN + 4U);
	}
	if (d->caps.fw_ver == 0U && d->fw_ver != 0U) {
		d->caps.fw_ver = d->fw_ver;
		d->telem.mbx_fw_ver = d->fw_ver;
	}
	if (d->telem.mbx_cap0 != 0U && d->telem.mbx_cap0 != 0x7bU)
		return 0;
	dev_info(d->dev, "DXS DEV_CAP=0x%08x (no async CAP0 yet; keeping cap0/cap1 untouched)\n",
		 (u32)dxs_be32(c0 + DXS_MBX_HDR_LEN));
	return 0;
}

static void rtl9603d_dxs_drain_events(struct rtl9603d_dxs *d, bool log)
{
	unsigned int i;

	if (!d->spi_inited)
		return;
	if (d->ring_active &&
	    (u64)(ktime_get_boottime_ns() - d->ring_start_ns) >=
	    (u64)d->ring_limit_ms * 1000000ULL)
		rtl9603d_dxs_stop_ring_locked(d, DXS_LF_STANDBY);
	for (i = 0; i < RTL9603D_DXS_EV_DRAIN_MAX; i++) {
		u16 st = 0U;
		u8 buf[RTL9603D_DXS_HEX_CAP] = { 0 };
		size_t avail;

		if (rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &st) ||
		    dxs_word_is_wedged(st))
			return;
		d->telem.inbox_free_bytes = dxs_mbx_inbox_free_bytes(st);
		avail = dxs_mbx_outbox_bytes(st);
		d->telem.outbox_bytes = (u16)avail;
		if (avail < DXS_MBX_HDR_LEN)
			return;
		if (avail > sizeof(buf))
			avail = sizeof(buf);
		if (rtl9603d_dxs_mbx_read_words(d, buf, avail))
			return;
		rtl9603d_dxs_decode_ev_stream(d, buf, avail, log);
	}
}

static int rtl9603d_dxs_ensure_ready(struct rtl9603d_dxs *d)
{
	u32 ip_val = 0U;

	if (!rtl9603d_dxs_powered(d, &ip_val)) {
		dev_warn(d->dev, "VoIP SPI gated (ip_en_rst=0x%08x); run pcm_on first\n",
			 (u32)ip_val);
		return -ENOLINK;
	}
	if (!d->spi_inited)
		rtl9603d_spi_hw_init(d);
	return 0;
}

static bool rtl9603d_dxs_all_blank(const struct rtl9603d_dxs_probe_res *res)
{
	unsigned int i;

	for (i = 0; i < RTL9603D_DXS_PROBE_COUNT; i++) {
		if ((res->skip1_w0[i] != 0x0000U && res->skip1_w0[i] != 0xffffU) ||
		    (res->skip1_w1[i] != 0x0000U && res->skip1_w1[i] != 0xffffU))
			return false;
	}
	return true;
}

static int rtl9603d_dxs_probe_mode(struct rtl9603d_dxs *d,
				   struct rtl9603d_dxs_probe_res *res,
				   bool per_byte)
{
	unsigned int i;

	memset(res, 0, sizeof(*res));
	res->per_byte_cs = per_byte;

	for (i = 0; i < RTL9603D_DXS_PROBE_COUNT; i++) {
		u8 reg = rtl9603d_dxs_probe_regs[i];
		int ret = rtl9603d_dxs_read_reg(d, reg, res->rx[i], per_byte);

		if (ret)
			return ret;
		res->raw_w0[i] = dxs_be16(res->rx[i]);
		res->raw_w1[i] = dxs_be16(res->rx[i] + 2U);
		res->skip1_w0[i] = dxs_be16(res->rx[i] + 1U);
		res->skip1_w1[i] = dxs_be16(res->rx[i] + 3U);
	}
	res->valid = true;
	return 0;
}

static void rtl9603d_dxs_log_probe(const struct rtl9603d_dxs *d,
				   const char *label,
				   const struct rtl9603d_dxs_probe_res *res)
{
	unsigned int i;

	for (i = 0; i < RTL9603D_DXS_PROBE_COUNT; i++) {
		dev_info(d->dev, "DXS rd 0x%02x %s=%10ph raw=%04x/%04x skip1=%04x/%04x\n",
			 (unsigned int)rtl9603d_dxs_probe_regs[i], label,
			 res->rx[i], (unsigned int)res->raw_w0[i],
			 (unsigned int)res->raw_w1[i],
			 (unsigned int)res->skip1_w0[i],
			 (unsigned int)res->skip1_w1[i]);
	}
}

static int rtl9603d_dxs_run_identify(struct rtl9603d_dxs *d)
{
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	ret = rtl9603d_dxs_probe_mode(d, &d->framed, false);
	if (ret)
		return ret;
	ret = rtl9603d_dxs_probe_mode(d, &d->per_byte, true);
	if (ret)
		return ret;

	rtl9603d_dxs_log_probe(d, "framed", &d->framed);
	rtl9603d_dxs_log_probe(d, "perbyte", &d->per_byte);
	return 0;
}

static int rtl9603d_dxs_run_echo_test(struct rtl9603d_dxs *d, bool per_byte)
{
	u8 rx[DXS_SPI_RX_MODE3_LEN] = { 0 };
	u16 rd;
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	ret = rtl9603d_dxs_write_reg16_dup(d, DXS_REG_ACCESS,
					   RTL9603D_DXS_ACCESS_TEST_VAL,
					   per_byte);
	if (ret)
		return ret;
	ret = rtl9603d_dxs_read_reg(d, DXS_REG_ACCESS, rx, per_byte);
	if (ret)
		return ret;

	rd = dxs_be16(rx + 1U);
	d->echo_valid = true;
	d->echo_readback = rd;
	d->echo_pass = (rd == RTL9603D_DXS_ACCESS_TEST_VAL);
	dev_info(d->dev, "DXS echo_test (%s): wr=0x%04x skip1_rd=0x%04x pass=%u\n",
		 per_byte ? "perbyte" : "framed",
		 (unsigned int)RTL9603D_DXS_ACCESS_TEST_VAL,
		 (unsigned int)rd, d->echo_pass);
	return d->echo_pass ? 0 : -EIO;
}

static int rtl9603d_dxs_drain_diag(struct rtl9603d_dxs *d)
{
	struct rtl9603d_dxs_mbx_diag *m = &d->mbx_diag;
	size_t avail = dxs_mbx_outbox_bytes(m->reg18_before);
	size_t take = min_t(size_t, avail, sizeof(m->drain_buf));
	int ret;

	if (take < DXS_MBX_HDR_LEN)
		return 0;
	ret = rtl9603d_dxs_mbx_read_words(d, m->drain_buf, take);
	if (ret)
		return ret;
	m->drain_len = (u8)take;
	dev_info(d->dev, "DXS mbx_probe drain(%u B)=%*ph\n",
		 (unsigned int)take, (int)take, m->drain_buf);
	rtl9603d_dxs_decode_ev_stream(d, m->drain_buf, take, true);
	return 0;
}

/* Safe, low-voltage single-shot mailbox probe (no fw/bbd/linefeed changes). */
static int rtl9603d_dxs_run_mbx_probe(struct rtl9603d_dxs *d, bool drain_only)
{
	struct rtl9603d_dxs_mbx_diag *m = &d->mbx_diag;
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;

	rtl9603d_dxs_clear_fail(d);
	memset(m, 0, sizeof(*m));
	m->result = "err";
	ret = rtl9603d_dxs_probe_mode(d, &d->per_byte, true);
	if (ret)
		return ret;
	m->reg18_before = d->per_byte.skip1_w0[3];
	m->reg24_before = d->per_byte.skip1_w0[4];
	m->valid = true;

	if (dxs_word_is_wedged(m->reg18_before) ||
	    dxs_word_is_wedged(m->reg24_before)) {
		m->result = "wedged";
		rtl9603d_dxs_set_fail(d, "mbx_probe_wedged");
		return -EIO;
	}

	ret = rtl9603d_dxs_drain_diag(d);
	if (!ret && !drain_only)
		ret = rtl9603d_dxs_read_caps(d, RTL9603D_DXS_MBX_PROBE_NS);

	(void)rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &m->reg18_after);
	(void)rtl9603d_dxs_read_reg16(d, DXS_REG_INBOX_FREE, &m->reg24_after);
	m->result = ret ? "fail" : (drain_only ? "drain-ok" : "cap-ok");
	dev_info(d->dev, "DXS mbx_probe %s: r18=%04x->%04x r24=%04x->%04x cap0=%*ph cap1=%*ph\n",
		 m->result, (unsigned int)m->reg18_before,
		 (unsigned int)m->reg18_after, (unsigned int)m->reg24_before,
		 (unsigned int)m->reg24_after, (int)m->cap0_len, m->cap0_buf,
		 (int)m->cap1_len, m->cap1_buf);
	return ret;
}

static int rtl9603d_dxs_trace_step(struct rtl9603d_dxs *d, const char *name,
				   int (*op)(struct rtl9603d_dxs *))
{
	struct rtl9603d_dxs_step_diag *sd = &d->step_diag;
	u16 r18_b = 0U, r24_b = 0U, r18_a = 0U, r24_a = 0U;
	int ret;

	sd->valid = true;
	sd->has_regs = false;
	sd->step = name;
	sd->resp_len = 0U;
	ret = rtl9603d_dxs_snap_r18_r24(d, &r18_b, &r24_b);
	sd->r18_before = r18_b;
	sd->r24_before = r24_b;
	if (!ret)
		ret = op(d);
	if (ret)
		rtl9603d_dxs_set_fail(d, name);
	if (rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &r18_a) == 0)
		sd->r18_after = r18_a;
	if (rtl9603d_dxs_read_reg16(d, DXS_REG_INBOX_FREE, &r24_a) == 0)
		sd->r24_after = r24_a;
	sd->rc = ret;
	dev_info(d->dev, "DXS step %s: rc=%d r18=%04x->%04x r24=%04x->%04x\n",
		 name, ret, (unsigned int)r18_b, (unsigned int)sd->r18_after,
		 (unsigned int)r24_b, (unsigned int)sd->r24_after);
	return ret;
}

static int rtl9603d_dxs_op_ch0(struct rtl9603d_dxs *d)
{
	static const u8 init0[8] = { 0x01U, 0x00U, 0x07U, 0x04U, 0U, 0U, 0U, 0U };

	return rtl9603d_dxs_send_mbx(d, init0, sizeof(init0),
				     RTL9603D_DXS_MBX_PROBE_NS);
}

static int rtl9603d_dxs_op_ch1(struct rtl9603d_dxs *d)
{
	static const u8 init1[8] = { 0x01U, 0x01U, 0x07U, 0x04U, 0U, 0U, 0U, 0U };

	return rtl9603d_dxs_send_mbx(d, init1, sizeof(init1),
				     RTL9603D_DXS_MBX_PROBE_NS);
}

static int rtl9603d_dxs_op_dl_ctrl(struct rtl9603d_dxs *d)
{
	/* Stock 0x80415ac0(dev, 2) -> reg 0x20 = 0x0003 (PRAM download). */
	return rtl9603d_dxs_write_reg16_dup(d, DXS_REG_FW_CTRL,
					    DXS_FW_CTRL_DL, true);
}

static int rtl9603d_dxs_op_run_ctrl(struct rtl9603d_dxs *d)
{
	/* Stock 0x80415ac0(dev, 0) -> reg 0x20 = 0x0000 (normal run). */
	return rtl9603d_dxs_write_reg16_dup(d, DXS_REG_FW_CTRL,
					    DXS_FW_CTRL_RUN, true);
}

static int rtl9603d_dxs_op_access_init(struct rtl9603d_dxs *d)
{
	/* Stock 0x80415cb4: reg 0x06 = 0x0084. */
	return rtl9603d_dxs_write_reg16_dup(d, DXS_REG_ACCESS,
					    DXS_ACCESS_MBX_INIT, true);
}

static int rtl9603d_dxs_op_ien_cfg(struct rtl9603d_dxs *d)
{
	int ret;

	/* Stock 0x80415d68: reg 0x08 = 0x0801, reg 0x0a = 0x0300. */
	ret = rtl9603d_dxs_write_reg16_dup(d, DXS_REG_IEN0,
					   DXS_IEN0_INIT, true);
	if (ret)
		return ret;
	return rtl9603d_dxs_write_reg16_dup(d, DXS_REG_IEN1,
					    DXS_IEN1_INIT, true);
}

static int rtl9603d_dxs_op_step_regs(struct rtl9603d_dxs *d)
{
	struct rtl9603d_dxs_step_diag *sd = &d->step_diag;
	unsigned int i;

	for (i = 0U; i < RTL9603D_DXS_STEP_REG_COUNT; i++) {
		int ret = rtl9603d_dxs_read_reg16(d, rtl9603d_dxs_step_regs[i],
						  &sd->reg_vals[i]);

		if (ret)
			return ret;
		dev_info(d->dev, "DXS step_reg 0x%02x=0x%04x\n",
			 (unsigned int)rtl9603d_dxs_step_regs[i],
			 (unsigned int)sd->reg_vals[i]);
	}
	sd->has_regs = true;
	return 0;
}

static int rtl9603d_dxs_op_step_drain(struct rtl9603d_dxs *d)
{
	struct rtl9603d_dxs_step_diag *sd = &d->step_diag;
	u16 st = sd->r18_before;
	size_t avail = dxs_mbx_outbox_bytes(st);
	size_t take = min_t(size_t, avail, sizeof(sd->resp));
	int ret;

	if (take < DXS_MBX_HDR_LEN)
		return 0;
	ret = rtl9603d_dxs_mbx_read_words(d, sd->resp, take);
	if (ret)
		return ret;
	sd->resp_len = (u8)take;
	rtl9603d_dxs_decode_ev_stream(d, sd->resp, take, true);
	return 0;
}

static int rtl9603d_dxs_step_read_mbx(struct rtl9603d_dxs *d, u32 hdr,
				      size_t expect_len)
{
	struct rtl9603d_dxs_step_diag *sd = &d->step_diag;
	int ret = rtl9603d_dxs_read_mbx(d, hdr, sd->resp, expect_len,
					RTL9603D_DXS_MBX_PROBE_NS);

	if (!ret) {
		sd->resp_len = (u8)expect_len;
		dev_info(d->dev, "DXS mbx_step resp(%u B)=%*ph\n",
			 (unsigned int)expect_len, (int)expect_len, sd->resp);
	}
	return ret;
}

static int rtl9603d_dxs_op_step_mode(struct rtl9603d_dxs *d)
{
	return rtl9603d_dxs_step_read_mbx(d, DXS_MBX_HDR_FW_MODE_RD, 16U);
}

static int rtl9603d_dxs_step_read_dyn(struct rtl9603d_dxs *d, u32 hdr,
				      bool drain_first)
{
	struct rtl9603d_dxs_step_diag *sd = &d->step_diag;
	size_t got = 0U;
	int ret;

	if (drain_first)
		rtl9603d_dxs_drain_events(d, true);
	memset(sd->resp, 0, sizeof(sd->resp));
	ret = rtl9603d_dxs_read_mbx_dyn(d, hdr, sd->resp, sizeof(sd->resp),
					&got, RTL9603D_DXS_MBX_PROBE_NS);
	if (!ret) {
		sd->resp_len = (u8)got;
		dev_info(d->dev, "DXS mbx_step resp(%u B)=%*ph\n",
			 (unsigned int)got, (int)got, sd->resp);
		rtl9603d_dxs_decode_ev_stream(d, sd->resp, got, true);
	}
	return ret;
}

static int rtl9603d_dxs_op_step_cap0(struct rtl9603d_dxs *d)
{
	return rtl9603d_dxs_step_read_dyn(d, DXS_MBX_HDR_CAP0_RD, true);
}

static int rtl9603d_dxs_op_step_cap1(struct rtl9603d_dxs *d)
{
	return rtl9603d_dxs_step_read_dyn(d, DXS_MBX_HDR_CAP1_RD, true);
}

static int rtl9603d_dxs_op_step_cfg(struct rtl9603d_dxs *d)
{
	int ret = rtl9603d_dxs_op_access_init(d);

	return ret ? ret : rtl9603d_dxs_op_ien_cfg(d);
}

struct rtl9603d_dxs_step_entry {
	const char *name;
	int (*op)(struct rtl9603d_dxs *);
};

static const struct rtl9603d_dxs_step_entry rtl9603d_dxs_steps[] = {
	{ "regs",  rtl9603d_dxs_op_step_regs },
	{ "drain", rtl9603d_dxs_op_step_drain },
	{ "ch0",   rtl9603d_dxs_op_ch0 },
	{ "ch1",   rtl9603d_dxs_op_ch1 },
	{ "cfg",   rtl9603d_dxs_op_step_cfg },
	{ "run",   rtl9603d_dxs_op_run_ctrl },
	{ "halt",  rtl9603d_dxs_op_dl_ctrl },
	{ "mode",  rtl9603d_dxs_op_step_mode },
	{ "cap0",  rtl9603d_dxs_op_step_cap0 },
	{ "cap1",  rtl9603d_dxs_op_step_cap1 },
};

static bool rtl9603d_dxs_is_hex4(const char *s)
{
	size_t i;

	if (strlen(s) < 4U || (s[4] != '\0' && s[4] != '\n'))
		return false;
	for (i = 0U; i < 4U; i++) {
		if (!isxdigit((unsigned char)s[i]))
			return false;
	}
	return true;
}

static int rtl9603d_dxs_parse_wreg_cmd(const char *cmd, u8 *reg_out, u16 *val_out)
{
	char hex[5];
	u8 reg;
	u16 val = 0U;

	if (strncmp(cmd, "w06 ", 4) == 0)
		reg = DXS_REG_ACCESS;
	else if (strncmp(cmd, "w20 ", 4) == 0)
		reg = DXS_REG_FW_CTRL;
	else
		return -EINVAL;

	if (!rtl9603d_dxs_is_hex4(cmd + 4))
		return -EINVAL;
	memcpy(hex, cmd + 4, 4);
	hex[4] = '\0';
	if (kstrtou16(hex, 16, &val))
		return -EINVAL;
	*reg_out = reg;
	*val_out = val;
	return 0;
}

static int rtl9603d_dxs_trace_wreg(struct rtl9603d_dxs *d, u8 reg, u16 val)
{
	struct rtl9603d_dxs_step_diag *sd = &d->step_diag;
	u16 r18_b = 0U, r24_b = 0U, r18_a = 0U, r24_a = 0U;
	int ret;

	rtl9603d_dxs_snap_r18_r24(d, &r18_b, &r24_b);
	memset(sd, 0, sizeof(*sd));
	sd->valid = true;
	sd->step = (reg == DXS_REG_ACCESS) ? "w06" : "w20";
	sd->r18_before = r18_b;
	sd->r24_before = r24_b;
	ret = rtl9603d_dxs_write_reg16_dup(d, reg, val, true);
	if (ret)
		rtl9603d_dxs_set_fail(d, sd->step);
	if (rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &r18_a) == 0)
		sd->r18_after = r18_a;
	if (rtl9603d_dxs_read_reg16(d, DXS_REG_INBOX_FREE, &r24_a) == 0)
		sd->r24_after = r24_a;
	sd->rc = ret;
	dev_info(d->dev, "DXS step %s(0x%04x): rc=%d r18=%04x->%04x r24=%04x->%04x\n",
		 sd->step, (unsigned int)val, ret,
		 (unsigned int)r18_b, (unsigned int)sd->r18_after,
		 (unsigned int)r24_b, (unsigned int)sd->r24_after);
	return ret;
}

static int rtl9603d_dxs_run_mbx_step(struct rtl9603d_dxs *d, const char *cmd)
{
	size_t i;
	u8 wreg = 0U;
	u16 wval = 0U;
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	rtl9603d_dxs_clear_fail(d);
	if (rtl9603d_dxs_parse_wreg_cmd(cmd, &wreg, &wval) == 0)
		return rtl9603d_dxs_trace_wreg(d, wreg, wval);
	for (i = 0U; i < ARRAY_SIZE(rtl9603d_dxs_steps); i++) {
		if (sysfs_streq(cmd, rtl9603d_dxs_steps[i].name))
			return rtl9603d_dxs_trace_step(d,
						       rtl9603d_dxs_steps[i].name,
						       rtl9603d_dxs_steps[i].op);
	}
	return -EINVAL;
}

static int rtl9603d_dxs_run_fw_load(struct rtl9603d_dxs *d)
{
	const struct firmware *fw = NULL;
	const struct firmware *bbd = NULL;
	struct dxs_fw_info fwi;
	struct dxs_bbd_info bbdi;
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	ret = request_firmware(&fw, DXS_FW_PATCH_PATH, d->dev);
	if (ret) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		return ret;
	}
	ret = request_firmware(&bbd, DXS_FW_BBD_PATH, d->dev);
	if (ret) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		goto out_fw;
	}
	if (dxs_parse_fw_header(fw->data, fw->size, &fwi) != DXS_OK ||
	    dxs_parse_bbd_header(bbd->data, bbd->size, &bbdi) != DXS_OK) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		ret = -EBADMSG;
		goto out_both;
	}
	ret = rtl9603d_dxs_wait_mbx_space(d, DXS_INBOX_MIN_BYTES,
					  RTL9603D_DXS_CAL_TIMEOUT_NS, NULL);
	if (ret) {
		rtl9603d_dxs_power_down_safe(d, 2U);
		goto out_both;
	}

	d->fw_size = (u32)fw->size;
	d->fw_ver = fwi.version;
	d->bbd_size = (u32)bbd->size;
	d->fw_state = DXS_FW_ST_STAGED;
	d->linefeed = DXS_LF_DISABLED;
	dev_info(d->dev, "DXS fw validated & staged (fw=%u B ver=0x%08x bbd=%u B, line POWER_DOWN)\n",
		 (u32)d->fw_size, (u32)d->fw_ver, (u32)d->bbd_size);
out_both:
	release_firmware(bbd);
out_fw:
	release_firmware(fw);
	return ret;
}

/*
 * Stock 0x80415e14 call order:
 *   1) 0x80415ba0(0): ch0/ch1, msleep(100), reg 0x20=0x0000, reg 0x06=0x0084,
 *      poll reg 0x24 >= 16 (500 * 2 ms).
 *   2) 0x80416110 (0x8600e60c fw_mode_rd) WHILE reg 0x24 >= 16!
 *   3) Enter reg 0x20=0x0003 right before PRAM stream in fw_commit().
 */
static int rtl9603d_dxs_fw_prep(struct rtl9603d_dxs *d, u8 *mode_out,
				bool *ext_out)
{
	int ret;

	ret = rtl9603d_dxs_trace_step(d, "fw_init_ch0", rtl9603d_dxs_op_ch0);
	if (ret)
		return ret;
	ret = rtl9603d_dxs_trace_step(d, "fw_init_ch1", rtl9603d_dxs_op_ch1);
	if (ret)
		return ret;
	msleep(RTL9603D_DXS_FW_INIT_DELAY_MS);
	ret = rtl9603d_dxs_trace_step(d, "fw_reg20_run0", rtl9603d_dxs_op_run_ctrl);
	if (ret)
		return ret;
	ret = rtl9603d_dxs_trace_step(d, "fw_reg06_84",
				      rtl9603d_dxs_op_access_init);
	if (ret)
		return ret;
	rtl9603d_dxs_drain_events(d, true);
	ret = rtl9603d_dxs_wait_reg24_ready(d, 500U);
	if (ret)
		return ret;
	rtl9603d_dxs_drain_events(d, true);
	ret = rtl9603d_dxs_trace_step(d, "fw_mode_rd", rtl9603d_dxs_op_step_mode);
	if (ret)
		return ret;
	*mode_out = (u8)(d->step_diag.resp[8] & 0x7fU);
	*ext_out = (d->step_diag.resp[6] & 0x01U) != 0U;
	d->fw_sec_mode = *mode_out;
	return 0;
}

static int rtl9603d_dxs_fw_commit(struct rtl9603d_dxs *d, const u8 *sec_ptr,
				  size_t sec_len)
{
	int ret, wret;

	d->fw_sec_len = (u32)sec_len;
	ret = rtl9603d_dxs_trace_step(d, "fw_reg20_dl", rtl9603d_dxs_op_dl_ctrl);
	if (ret)
		return ret;
	ret = rtl9603d_dxs_stream_raw_pram(d, sec_ptr, sec_len);
	/* Stock 0x80426238..0x804262a8: poll reg 0x24 BEFORE clearing reg 0x20=0. */
	wret = ret ? ret : rtl9603d_dxs_wait_reg24_ready(d, 500U);
	(void)rtl9603d_dxs_trace_step(d, "fw_reg20_run",
				      rtl9603d_dxs_op_run_ctrl);
	return wret;
}

static void rtl9603d_dxs_fw_finish(struct rtl9603d_dxs *d, size_t fw_size,
				   const struct dxs_fw_info *fwi)
{
	u8 sys_cfg[8];

	d->fw_size = (u32)fw_size;
	d->fw_ver = fwi->version;
	d->telem.fw_downloaded = true;
	d->fw_state = DXS_FW_ST_PRAM_LOADED;
	d->linefeed = DXS_LF_DISABLED;
	/* Probe mode readback BEFORE reg 0x08/0x0a (matches stock 0x804162b0). */
	(void)rtl9603d_dxs_trace_step(d, "fw_post_mode", rtl9603d_dxs_op_step_mode);
	(void)rtl9603d_dxs_trace_step(d, "fw_reg08_0a", rtl9603d_dxs_op_ien_cfg);
	if (rtl9603d_dxs_read_caps(d, RTL9603D_DXS_MBX_PROBE_NS) != 0)
		dev_warn(d->dev, "DXS fw_dl ok but cap readback failed (POWER_DOWN)\n");
	else
		dev_info(d->dev, "DXS fw_dl ok: mode=%u sec=%u B chunks=%u cap0=0x%08x cap1=0x%08x\n",
			 (u32)d->fw_sec_mode, (u32)d->fw_sec_len,
			 (u32)d->fw_chunks_sent, (u32)d->caps.cap0,
			 (u32)d->caps.cap1);
	/* Stock DEV_START 0x804167c4: 06 00 e8 04 00 00 00 4c (safe POWER_DOWN). */
	if (dxs_build_sys_cfg_frame(false, 3U, sys_cfg) == DXS_OK)
		(void)rtl9603d_dxs_send_mbx(d, sys_cfg, sizeof(sys_cfg),
					    RTL9603D_DXS_MBX_PROBE_NS);
}

static int rtl9603d_dxs_fw_exec(struct rtl9603d_dxs *d,
				const struct firmware *fw,
				const struct dxs_fw_info *fwi, bool force)
{
	size_t sec_off = 0U, sec_len = 0U;
	u8 boot_mode = 0U;
	bool ext_flag = false;
	int ret;

	rtl9603d_dxs_clear_fail(d);
	d->fw_chunks_sent = 0U;
	ret = rtl9603d_dxs_fw_prep(d, &boot_mode, &ext_flag);
	if (ret)
		return ret;
	/* v39 live silicon: mode=2 runs cleanly without PRAM upload; skip unless forced. */
	if (!force && boot_mode == 2U) {
		dev_info(d->dev, "DXS fw_dl skipped: ROM mode=2 alive (use 'force' to stream PRAM)\n");
		return 0;
	}
	if (dxs_select_fw_section(fwi, fw->size, boot_mode, ext_flag,
				  &sec_off, &sec_len) != DXS_OK) {
		rtl9603d_dxs_set_fail(d, "fw_sec_select");
		return -EBADMSG;
	}
	return rtl9603d_dxs_fw_commit(d, fw->data + sec_off, sec_len);
}

static int rtl9603d_dxs_run_fw_dl(struct rtl9603d_dxs *d, bool force)
{
	const struct firmware *fw = NULL;
	struct dxs_fw_info fwi;
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	if (d->telem.fault_latched)
		return -EPERM;

	ret = request_firmware(&fw, DXS_FW_PATCH_PATH, d->dev);
	if (ret) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		return ret;
	}
	if (dxs_parse_fw_header(fw->data, fw->size, &fwi) != DXS_OK) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		ret = -EBADMSG;
		goto out_rel;
	}
	ret = rtl9603d_dxs_fw_exec(d, fw, &fwi, force);
	if (ret)
		rtl9603d_dxs_power_down_safe(d, 3U);
	else
		rtl9603d_dxs_fw_finish(d, fw->size, &fwi);

out_rel:
	release_firmware(fw);
	return ret;
}

static int rtl9603d_dxs_poll_cal_hw(struct rtl9603d_dxs *d)
{
	u64 start_ns = ktime_get_boottime_ns();

	/* Stock 0x80419b64 / 0x8041904c: wait up to 5 s for SDD opmode=6 -> !6. */
	for (;;) {
		rtl9603d_dxs_drain_events(d, true);
		if (d->telem.fault_latched)
			return -EIO;
		if (d->cal_finished)
			return 0;
		if (rtl9603d_dxs_deadline_hit(start_ns,
					      RTL9603D_DXS_CAL_TIMEOUT_NS)) {
			rtl9603d_dxs_set_fail(d, "cal_sdd_timeout");
			return -ETIMEDOUT;
		}
		msleep(RTL9603D_DXS_CAL_POLL_MS);
	}
}

static bool rtl9603d_dxs_dcdc_needs_ramp(u8 dcdc_type)
{
	return dcdc_type == 3U || dcdc_type == 4U ||
	       dcdc_type == 7U || dcdc_type == 8U;
}

static int rtl9603d_dxs_dcdc_softstart(struct rtl9603d_dxs *d)
{
	u8 step;

	if (!rtl9603d_dxs_dcdc_needs_ramp(d->dcdc_type))
		return 0;
	for (step = 0U; step < 4U; step++) {
		u8 f[8];
		int ret;

		if (dxs_build_sys_cfg_frame(true, step, f) != DXS_OK)
			return -EINVAL;
		ret = rtl9603d_dxs_send_mbx(d, f, sizeof(f),
					    RTL9603D_DXS_CAL_TIMEOUT_NS);
		if (ret)
			return ret;
	}
	return 0;
}

static int rtl9603d_dxs_trigger_cal(struct rtl9603d_dxs *d, bool stay_off)
{
	u8 cal_frame[8];
	u8 lf_frame[8];
	int ret;

	if (!stay_off) {
		ret = rtl9603d_dxs_dcdc_softstart(d);
		if (ret) {
			rtl9603d_dxs_power_down_safe(d, 5U);
			return ret;
		}
	}
	if (dxs_build_cal_frame(0U, true, cal_frame) != DXS_OK) {
		rtl9603d_dxs_power_down_safe(d, 5U);
		return -EINVAL;
	}
	d->cal_in_progress = true;
	d->cal_entered = false;
	d->cal_finished = false;
	ret = rtl9603d_dxs_send_mbx(d, cal_frame, sizeof(cal_frame),
				    RTL9603D_DXS_CAL_TIMEOUT_NS);
	if (!ret)
		ret = rtl9603d_dxs_poll_cal_hw(d);
	if (ret) {
		rtl9603d_dxs_power_down_safe(d, ret == -ETIMEDOUT ? 6U : 7U);
		return ret;
	}

	d->cal_in_progress = false;
	d->telem.cal_done = true;
	d->telem.dcdc_ok = true;
	d->telem.dcdc_fault = false;
	d->fw_state = DXS_FW_ST_CAL_DONE;
	d->linefeed = stay_off ? DXS_LF_DISABLED : DXS_LF_STANDBY;
	if (dxs_build_lf_frame(0U, d->linefeed, false, lf_frame) == DXS_OK) {
		(void)rtl9603d_dxs_send_mbx(d, lf_frame, sizeof(lf_frame),
					    RTL9603D_DXS_CAL_TIMEOUT_NS);
		msleep(RTL9603D_DXS_CAL_POLL_MS);
		rtl9603d_dxs_drain_events(d, true);
	}
	dev_warn(d->dev, "DXS bbd_cal done (chunks=%u, line=%s, opmode=0x%02x)\n",
		 (u32)d->bbd_chunks_sent, rtl9603d_dxs_lf_name(d->linefeed),
		 (unsigned int)d->sdd_opmode);
	return 0;
}

static int rtl9603d_dxs_send_coeff_tlv(struct rtl9603d_dxs *d,
				       const u8 *p, size_t plen, bool is_ext,
				       u32 *chunks_out)
{
	u16 hw_cur = 0U;
	u8 frame[DXS_MBX_MAX_FRAME];
	size_t flen = 0U;

	for (;;) {
		int ret = dxs_bbd_coeff_next(p, plen, is_ext, &hw_cur, frame, &flen);
		if (ret != DXS_OK)
			return -EBADMSG;
		if (flen == 0U)
			return 0;
		dev_info(d->dev, "DXS BBD coeff pkt hdr=%02x%02x%02x%02x %02x%02x len=%u\n",
			 frame[0], frame[1], frame[2], frame[3],
			 frame[4], frame[5], (unsigned int)flen);
		ret = rtl9603d_dxs_send_mbx(d, frame, flen,
					    RTL9603D_DXS_CAL_TIMEOUT_NS);
		if (ret)
			return ret;
		(*chunks_out)++;
	}
}

static int rtl9603d_dxs_rmw_read(struct rtl9603d_dxs *d, u32 rd_hdr,
				 u8 *cur, size_t flen, u16 tag)
{
	int ret;

	rtl9603d_dxs_drain_events(d, true);
	ret = rtl9603d_dxs_read_mbx(d, rd_hdr, cur, flen,
				    RTL9603D_DXS_CAL_TIMEOUT_NS);
	if (ret) {
		dev_err(d->dev, "DXS BBD RMW read tag=0x%04x hdr=0x%08x failed: %d\n",
			(unsigned int)tag, (u32)rd_hdr, ret);
		return ret;
	}
	dev_info(d->dev, "DXS BBD RMW RD tag=0x%04x hdr=0x%08x got=%08x len=%u\n",
		 (unsigned int)tag, (u32)rd_hdr, (u32)dxs_be32(cur),
		 (unsigned int)flen);
	return 0;
}

static int rtl9603d_dxs_pack_1009(struct rtl9603d_dxs *d,
				  const struct dxs_bbd_tlv *tlv,
				  const u8 *p, u8 frame[24])
{
	u8 cur[12] = { 0 };
	int rc = rtl9603d_dxs_rmw_read(d, DXS_MBX_HDR_1009_RD, cur,
				       12U, tlv->tag);

	if (rc)
		return rc;
	if (tlv->len >= 2U)
		d->dcdc_type = (u8)(((p[1] >> 4) & 0x0fU) + 1U);
	return dxs_bbd_merge_1009(p, tlv->len, cur, frame);
}

static int rtl9603d_dxs_pack_fixed_tlv(struct rtl9603d_dxs *d,
				       const struct dxs_bbd_tlv *tlv,
				       const u8 *p, u8 frame[24],
				       size_t *flen_out)
{
	u8 cur[24] = { 0 };
	int rc;

	if (tlv->tag == DXS_BBD_TAG_MAGIC) {
		*flen_out = 24U;
		return dxs_bbd_build_1003(p, tlv->len, frame);
	}
	if (tlv->tag == DXS_BBD_TAG_BASIC_CFG) {
		*flen_out = 24U;
		rc = rtl9603d_dxs_rmw_read(d, DXS_MBX_HDR_CH_STATUS_RD, cur,
					   24U, tlv->tag);
		return rc ? rc : dxs_bbd_merge_1005(p, tlv->len, tlv->w1,
						    cur, frame);
	}
	if (tlv->tag == DXS_BBD_TAG_RING_CFG) {
		*flen_out = 12U;
		rc = rtl9603d_dxs_rmw_read(d, DXS_MBX_HDR_1008_RD, cur,
					   12U, tlv->tag);
		return rc ? rc : dxs_bbd_build_1008(p, tlv->len, frame);
	}
	if (tlv->tag == DXS_BBD_TAG_EXT_CFG) {
		*flen_out = 12U;
		return rtl9603d_dxs_pack_1009(d, tlv, p, frame);
	}
	*flen_out = 0U;
	return 0;
}

static int rtl9603d_dxs_send_fixed_tlv(struct rtl9603d_dxs *d,
				       const struct dxs_bbd_tlv *tlv,
				       const u8 *p, u32 *chunks_out)
{
	u8 frame[24];
	size_t flen = 0U;
	int rc;

	rc = rtl9603d_dxs_pack_fixed_tlv(d, tlv, p, frame, &flen);
	if (rc == DXS_ERR_BADFMT)
		return -EBADMSG;
	if (rc)
		return rc;
	if (flen == 0U)
		return 0;
	rc = rtl9603d_dxs_send_mbx(d, frame, flen, RTL9603D_DXS_CAL_TIMEOUT_NS);
	if (!rc) {
		dev_info(d->dev, "DXS BBD TX tag=0x%04x hdr=0x%08x len=%u\n",
			 (unsigned int)tlv->tag, (u32)dxs_be32(frame),
			 (unsigned int)flen);
		(*chunks_out)++;
	}
	return rc;
}

static int rtl9603d_dxs_send_one_tlv(struct rtl9603d_dxs *d,
				     const u8 *buf,
				     const struct dxs_bbd_tlv *tlv,
				     u32 *chunks_out)
{
	if (tlv->tag == DXS_BBD_TAG_COEFF || tlv->tag == DXS_BBD_TAG_COEFF_EXT)
		return rtl9603d_dxs_send_coeff_tlv(
			d, buf + tlv->val_offset, tlv->len,
			tlv->tag == DXS_BBD_TAG_COEFF_EXT, chunks_out);
	return rtl9603d_dxs_send_fixed_tlv(d, tlv, buf + tlv->val_offset,
					   chunks_out);
}

struct rtl9603d_bbd_filter {
	u32 max_tlv;
	u16 only_tag;
	u16 skip_tag;
};

static bool rtl9603d_dxs_bbd_want(const struct rtl9603d_bbd_filter *flt,
				  u16 tag, u32 sent_cnt)
{
	if (!flt)
		return true;
	if (flt->max_tlv && sent_cnt >= flt->max_tlv)
		return false;
	if (flt->only_tag && tag != flt->only_tag)
		return false;
	if (flt->skip_tag && tag == flt->skip_tag)
		return false;
	return true;
}

static void rtl9603d_dxs_bbd_post_check(struct rtl9603d_dxs *d, u16 tag)
{
	u16 r18 = 0U, r24 = 0U;
	int rc = rtl9603d_dxs_snap_r18_r24(d, &r18, &r24);

	dev_info(d->dev, "DXS BBD post tag=0x%04x rc=%d r18=0x%04x r24=0x%04x\n",
		 (unsigned int)tag, rc, (unsigned int)r18, (unsigned int)r24);
}

static int rtl9603d_dxs_upload_bbd_tag(struct rtl9603d_dxs *d,
				       const u8 *buf, size_t len,
				       size_t start_off, u16 want_tag,
				       bool send_hw, u32 *tlv_cnt_out,
				       u32 *chunks_out)
{
	size_t cur = start_off;
	u32 seen = 0U;

	while (cur + 4U <= len && seen < 64U) {
		struct dxs_bbd_tlv tlv;
		size_t next = 0U;

		if (dxs_bbd_iter_next(buf, len, cur, &tlv, &next) != DXS_OK)
			break;
		if (next >= len)
			break;
		if (tlv.tag == want_tag) {
			dev_info(d->dev, "DXS BBD TLV[%u]: tag=0x%04x w1=0x%04x len=%u\n",
				 (unsigned int)*tlv_cnt_out,
				 (unsigned int)tlv.tag, (unsigned int)tlv.w1,
				 (unsigned int)tlv.len);
			if (send_hw) {
				int ret = rtl9603d_dxs_send_one_tlv(
					d, buf, &tlv, chunks_out);
				rtl9603d_dxs_bbd_post_check(d, tlv.tag);
				if (ret)
					return ret;
			}
			(*tlv_cnt_out)++;
		}
		cur = next;
		seen++;
	}
	return 0;
}

static int rtl9603d_dxs_upload_bbd_tlvs(struct rtl9603d_dxs *d,
					const u8 *buf, size_t len,
					size_t start_off, bool send_hw,
					const struct rtl9603d_bbd_filter *flt,
					u32 *tlv_cnt_out, u32 *chunks_out)
{
	/* Stock 0x805e23c8 order: 0x1008 MUST precede 0x1009 (dcdc_type enable). */
	static const u16 order[6] = {
		DXS_BBD_TAG_COEFF, DXS_BBD_TAG_COEFF_EXT,
		DXS_BBD_TAG_MAGIC, DXS_BBD_TAG_BASIC_CFG,
		DXS_BBD_TAG_RING_CFG, DXS_BBD_TAG_EXT_CFG,
	};
	size_t i;
	u32 cnt = 0U, chunks = 0U;

	for (i = 0U; i < ARRAY_SIZE(order); i++) {
		int ret;

		if (!rtl9603d_dxs_bbd_want(flt, order[i], cnt))
			continue;
		ret = rtl9603d_dxs_upload_bbd_tag(d, buf, len, start_off,
						  order[i], send_hw,
						  &cnt, &chunks);
		if (ret)
			return ret;
	}
	*tlv_cnt_out = cnt;
	*chunks_out = chunks;
	return 0;
}

static int rtl9603d_dxs_check_mbx_alive(struct rtl9603d_dxs *d)
{
	u16 r18 = 0U, r24 = 0U;

	if (rtl9603d_dxs_snap_r18_r24(d, &r18, &r24) != 0 ||
	    r18 == 0x0000U || dxs_word_is_wedged(r18) ||
	    dxs_word_is_wedged(r24) || (r24 & 0x00ffU) < 16U) {
		rtl9603d_dxs_set_fail(d, "bbd_mbx_not_ready");
		dev_err(d->dev, "DXS bbd_cal aborted: mbx not ready r18=0x%04x r24=0x%04x\n",
			(unsigned int)r18, (unsigned int)r24);
		return -EIO;
	}
	return 0;
}

static int rtl9603d_dxs_run_bbd_cal_flt(struct rtl9603d_dxs *d,
					bool stay_off,
					const struct rtl9603d_bbd_filter *flt)
{
	const struct firmware *bbd = NULL;
	struct dxs_bbd_info bbdi;
	u32 tlv_cnt = 0U, chunks = 0U;
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	if (d->telem.fault_latched)
		return -EPERM;

	rtl9603d_dxs_clear_fail(d);
	ret = rtl9603d_dxs_check_mbx_alive(d);
	if (ret) {
		rtl9603d_dxs_power_down_safe(d, 4U);
		return ret;
	}

	ret = request_firmware(&bbd, DXS_FW_BBD_PATH, d->dev);
	if (ret) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		return ret;
	}
	if (dxs_parse_bbd_header(bbd->data, bbd->size, &bbdi) != DXS_OK) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		ret = -EBADMSG;
		goto out_rel;
	}

	if (!stay_off)
		dev_warn(d->dev, "WARNING: bbd_cal standby enables DC/DC line battery (keep hands clear of RJ11!)\n");

	rtl9603d_dxs_drain_events(d, true);
	ret = rtl9603d_dxs_upload_bbd_tlvs(d, bbd->data, bbd->size,
					   bbdi.body_offset, true, flt,
					   &tlv_cnt, &chunks);
	d->bbd_size = (u32)bbd->size;
	d->bbd_tlv_count = tlv_cnt;
	d->bbd_chunks_sent = chunks;
	release_firmware(bbd);
	if (ret) {
		rtl9603d_dxs_power_down_safe(d, 4U);
		return ret;
	}
	if (stay_off) {
		d->linefeed = DXS_LF_DISABLED;
		d->power_down_safe = true;
		dev_info(d->dev, "DXS bbd_cal safe: uploaded %u TLVs (%u mbx frames), line stays POWER_DOWN\n",
			 (u32)tlv_cnt, (u32)chunks);
		return 0;
	}
	return rtl9603d_dxs_trigger_cal(d, false);

out_rel:
	release_firmware(bbd);
	return ret;
}

static int rtl9603d_dxs_run_pcm_cfg(struct rtl9603d_dxs *d, u32 dcl_khz,
				    u8 edge, u8 tx_off, u8 rx_off)
{
	struct dxs_pcm_cfg cfg;
	u8 if_frame[8];
	u8 ch_frame[8];
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	if (d->telem.fault_latched)
		return -EPERM;

	cfg.dcl_khz = dcl_khz;
	cfg.rx_slot = 0U;
	cfg.tx_slot = 0U;
	cfg.coding = DXS_PCM_LINEAR_16;
	cfg.tx_rising = (edge & 1U) != 0U;
	cfg.rx_falling = (edge & 2U) != 0U;
	if (dxs_build_pcm_if_frame(&cfg, tx_off, rx_off, if_frame) != DXS_OK ||
	    dxs_build_pcm_frame(0U, &cfg, ch_frame) != DXS_OK)
		return -EINVAL;

	ret = rtl9603d_dxs_send_mbx(d, if_frame, sizeof(if_frame),
				    RTL9603D_DXS_MBX_PROBE_NS);
	if (ret)
		return ret;
	ret = rtl9603d_dxs_send_mbx(d, ch_frame, sizeof(ch_frame),
				    RTL9603D_DXS_MBX_PROBE_NS);
	if (ret)
		return ret;
	d->pcm_dcl_khz = dcl_khz;
	d->pcm_edge = edge;
	d->pcm_tx_off = tx_off;
	d->pcm_rx_off = rx_off;
	d->pcm_configured = true;
	dev_info(d->dev, "DXS pcm_cfg sent (if=%8ph ch=%8ph dcl=%u edge=%u xof=%u rof=%u)\n",
		 if_frame, ch_frame, (u32)dcl_khz, (unsigned int)edge,
		 (unsigned int)tx_off, (unsigned int)rx_off);
	return 0;
}

static int rtl9603d_dxs_send_loop_ch(struct rtl9603d_dxs *d, bool enable,
				     u8 tx_slot, u8 rx_slot)
{
	u8 ch_frame[8];

	if (enable) {
		struct dxs_pcm_cfg cfg;

		if (!d->pcm_configured) {
			int ret = rtl9603d_dxs_run_pcm_cfg(
				d, 2048U, 3U, DXS_PCM_IF_TX_OFF_STOCK,
				DXS_PCM_IF_RX_OFF_STOCK);
			if (ret)
				return ret;
		}
		cfg.dcl_khz = d->pcm_dcl_khz ? d->pcm_dcl_khz : 2048U;
		cfg.rx_slot = rx_slot;
		cfg.tx_slot = tx_slot;
		cfg.coding = DXS_PCM_LINEAR_16;
		cfg.tx_rising = (d->pcm_edge & 1U) != 0U;
		cfg.rx_falling = (d->pcm_edge & 2U) != 0U;
		if (dxs_build_pcm_frame(0U, &cfg, ch_frame) != DXS_OK)
			return -EINVAL;
		if (d->loop_ch_b4)
			ch_frame[4] = d->loop_ch_b4;
	} else {
		if (dxs_build_pcm_ch_frame(0U, false, ch_frame) != DXS_OK)
			return -EINVAL;
	}
	return rtl9603d_dxs_send_mbx(d, ch_frame, sizeof(ch_frame),
				     RTL9603D_DXS_MBX_PROBE_NS);
}

static int rtl9603d_dxs_run_dxs_loop(struct rtl9603d_dxs *d, bool enable,
				     u8 tx_slot, u8 rx_slot)
{
	u8 frame[8];
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	if (d->telem.fault_latched)
		return -EPERM;
	if (dxs_build_pcm_loop_frame(tx_slot, rx_slot, enable, frame) != DXS_OK)
		return -EINVAL;

	rtl9603d_dxs_drain_events(d, false);
	/* Stock 0x8041c674 -> 0x8041c60c: configure PCM_LOOP BEFORE enabling PCM_CH. */
	ret = rtl9603d_dxs_send_mbx(d, frame, sizeof(frame),
				    RTL9603D_DXS_MBX_PROBE_NS);
	if (ret)
		return ret;
	/* Keep PCM_CH enabled when disabling digital loop so voice/active loopback stays live. */
	if (enable || !d->pcm_configured) {
		ret = rtl9603d_dxs_send_loop_ch(d, enable, tx_slot, rx_slot);
		if (ret)
			return ret;
	}
	d->dxs_loop_en = enable;
	dev_info(d->dev, "DXS digital PCM loop %s (tx=%u rx=%u frame=%8ph line=%s)\n",
		 enable ? "ON" : "OFF", (unsigned int)tx_slot,
		 (unsigned int)rx_slot, frame,
		 rtl9603d_dxs_lf_name(d->linefeed));
	return 0;
}

static int rtl9603d_dxs_ensure_voice_pcm(struct rtl9603d_dxs *d)
{
	u8 loop_off[8];
	int ret;

	if (!d->pcm_configured) {
		ret = rtl9603d_dxs_run_pcm_cfg(d, 2048U, 3U,
					       DXS_PCM_IF_TX_OFF_STOCK,
					       DXS_PCM_IF_RX_OFF_STOCK);
		if (ret)
			return ret;
	}
	if (!d->dxs_loop_en &&
	    dxs_build_pcm_loop_frame(0U, 0U, false, loop_off) == DXS_OK) {
		ret = rtl9603d_dxs_send_mbx(d, loop_off, sizeof(loop_off),
					    RTL9603D_DXS_MBX_PROBE_NS);
		if (ret)
			return ret;
	}
	return 0;
}

static int rtl9603d_dxs_run_lf_state(struct rtl9603d_dxs *d,
				     enum dxs_linefeed lf)
{
	u8 frame[8];
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	if (lf == DXS_LF_RINGING)
		return -EPERM;
	if (lf != DXS_LF_DISABLED &&
	    (d->telem.fault_latched || !d->telem.cal_done))
		return -EPERM;
	if (dxs_build_lf_frame(0U, lf, false, frame) != DXS_OK)
		return -EPERM;
	if (lf == DXS_LF_ACTIVE) {
		ret = rtl9603d_dxs_ensure_voice_pcm(d);
		if (ret)
			return ret;
	}

	ret = rtl9603d_dxs_send_mbx(d, frame, sizeof(frame),
				    RTL9603D_DXS_MBX_PROBE_NS);
	if (ret) {
		rtl9603d_dxs_power_down_safe(d, 8U);
		return ret;
	}
	d->ring_active = false;
	d->ring_limit_ms = 0U;
	d->linefeed = lf;
	d->power_down_safe = (lf == DXS_LF_DISABLED);
	dev_info(d->dev, "DXS linefeed set to %s\n", rtl9603d_dxs_lf_name(lf));
	return 0;
}

static void rtl9603d_dxs_stop_ring_locked(struct rtl9603d_dxs *d,
					  enum dxs_linefeed target_lf)
{
	u8 frame[8];

	d->ring_active = false;
	d->ring_limit_ms = 0U;
	if (!d->spi_inited || !rtl9603d_dxs_powered(d, NULL))
		return;
	if (target_lf == DXS_LF_RINGING)
		target_lf = DXS_LF_STANDBY;
	if (dxs_build_lf_frame(0U, target_lf, false, frame) == DXS_OK)
		(void)rtl9603d_dxs_send_mbx(d, frame, sizeof(frame),
					    RTL9603D_DXS_MBX_PROBE_NS);
	d->linefeed = target_lf;
	d->power_down_safe = (target_lf == DXS_LF_DISABLED);
	dev_info(d->dev, "DXS ring stopped -> %s\n", rtl9603d_dxs_lf_name(target_lf));
}

static void rtl9603d_dxs_ring_stop_work(struct work_struct *work)
{
	struct rtl9603d_dxs *d = container_of(to_delayed_work(work),
					      struct rtl9603d_dxs,
					      ring_stop_work);

	mutex_lock(&d->lock);
	if (d->ring_active) {
		dev_info(d->dev, "DXS ring burst expired (%u ms cap) -> STANDBY\n",
			 (u32)d->ring_limit_ms);
		rtl9603d_dxs_stop_ring_locked(d, DXS_LF_STANDBY);
	}
	mutex_unlock(&d->lock);
}

static int rtl9603d_dxs_start_ring_locked(struct rtl9603d_dxs *d, u32 dur_ms)
{
	u8 frame[8];
	u32 cap_ms;
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	if (d->telem.fault_latched || !d->telem.cal_done)
		return -EPERM;
	if (d->telem.off_hook)
		return -EBUSY;

	cap_ms = (dur_ms == 0U || dur_ms > DXS_RING_SAFE_BURST_MS) ?
		 DXS_RING_SAFE_BURST_MS : dur_ms;
	dev_warn(d->dev, "WARNING: energizing RJ11 with 25 Hz AC ring burst (capped <= %u ms; keep hands clear!)\n",
		 (u32)cap_ms);
	if (dxs_build_lf_frame(0U, DXS_LF_RINGING, true, frame) != DXS_OK)
		return -EPERM;

	ret = rtl9603d_dxs_send_mbx(d, frame, sizeof(frame),
				    RTL9603D_DXS_MBX_PROBE_NS);
	if (ret) {
		rtl9603d_dxs_power_down_safe(d, 9U);
		return ret;
	}
	d->ring_active = true;
	d->ring_start_ns = ktime_get_boottime_ns();
	d->ring_limit_ms = cap_ms;
	d->linefeed = DXS_LF_RINGING;
	d->power_down_safe = false;
	mod_delayed_work(system_wq, &d->ring_stop_work, msecs_to_jiffies(cap_ms));
	return 0;
}

static int rtl9603d_dxs_run_recover(struct rtl9603d_dxs *d)
{
	u8 frame[8];
	u16 st = 0U;

	d->telem.fault_latched = false;
	d->telem.dcdc_fault = false;
	d->telem.cal_done = false;
	d->telem.dcdc_ok = false;
	d->linefeed = DXS_LF_DISABLED;
	d->dxs_loop_en = false;
	d->fw_state = DXS_FW_ST_IDLE;
	rtl9603d_dxs_clear_fail(d);
	d->power_down_safe = true;
	if (d->spi_inited &&
	    rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &st) == 0 &&
	    !dxs_word_is_wedged(st) &&
	    dxs_build_lf_frame(0U, DXS_LF_DISABLED, false, frame) == DXS_OK)
		(void)rtl9603d_dxs_mbx_write_bytes(d, frame, sizeof(frame));
	dev_info(d->dev, "DXS fault cleared; line stays POWER_DOWN\n");
	return 0;
}

static bool rtl9603d_dxs_gpio_is_forbidden(u32 gpio_off, u32 pin)
{
	if (gpio_off == RTL9603D_GPIO0_OFF && pin == RTL9603D_GPIO_PON_TXDIS_PIN)
		return true;
	return gpio_off == RTL9603D_GPIO1_OFF &&
	       (pin == RTL9603D_GPIO_PWR_LED_PIN ||
		pin == RTL9603D_GPIO_BTN_RESET_PIN);
}

static int rtl9603d_dxs_check_reset_dt(struct device *dev)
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

	if (rtl9603d_dxs_gpio_is_forbidden(gpio_off, args.args[0])) {
		dev_err(dev, "refusing forbidden reset GPIO (reg=0x%x pin=%u)\n",
			(u32)gpio_off, (unsigned int)args.args[0]);
		return -EACCES;
	}
	return 0;
}

static int rtl9603d_dxs_pulse_reset(struct rtl9603d_dxs *d)
{
	int ret;

	if (!d->reset_gpio) {
		ret = rtl9603d_dxs_check_reset_dt(d->dev);
		if (ret)
			return ret;
		d->reset_gpio = gpiod_get_optional(d->dev, "reset", GPIOD_ASIS);
		if (IS_ERR(d->reset_gpio)) {
			ret = PTR_ERR(d->reset_gpio);
			d->reset_gpio = NULL;
			return ret;
		}
		if (!d->reset_gpio)
			return -ENODEV;
	}

	ret = gpiod_direction_output_raw(d->reset_gpio, 1);
	if (ret)
		return ret;
	msleep(RTL9603D_GPIO_RESET_HOLD_MS);
	gpiod_set_raw_value_cansleep(d->reset_gpio, 0);
	msleep(RTL9603D_GPIO_RESET_HOLD_MS);
	gpiod_set_raw_value_cansleep(d->reset_gpio, 1);
	d->reset_pulsed = true;
	return 0;
}

static void rtl9603d_dxs_show_probe_res(struct seq_file *s, const char *label,
					const struct rtl9603d_dxs_probe_res *r)
{
	unsigned int i;

	if (!r->valid)
		return;
	seq_printf(s, "probe_%s_blank=%u\n", label,
		   rtl9603d_dxs_all_blank(r));
	for (i = 0; i < RTL9603D_DXS_PROBE_COUNT; i++) {
		seq_printf(s, "  %s reg_0x%02x rx=%10ph raw=%04x/%04x skip1=%04x/%04x\n",
			   label, (unsigned int)rtl9603d_dxs_probe_regs[i],
			   r->rx[i], (unsigned int)r->raw_w0[i],
			   (unsigned int)r->raw_w1[i],
			   (unsigned int)r->skip1_w0[i],
			   (unsigned int)r->skip1_w1[i]);
	}
}

static void rtl9603d_dxs_show_step_diag(struct seq_file *s,
					const struct rtl9603d_dxs *d)
{
	const struct rtl9603d_dxs_step_diag *sd = &d->step_diag;
	unsigned int i;

	if (!sd->valid) {
		seq_printf(s, "step=idle\n");
		return;
	}
	seq_printf(s, "step=%s rc=%d r18=%04x->%04x r24=%04x->%04x resp=%*ph\n",
		   sd->step ? sd->step : "none", sd->rc,
		   (unsigned int)sd->r18_before, (unsigned int)sd->r18_after,
		   (unsigned int)sd->r24_before, (unsigned int)sd->r24_after,
		   (int)sd->resp_len, sd->resp);
	if (!sd->has_regs)
		return;
	for (i = 0U; i < RTL9603D_DXS_STEP_REG_COUNT; i++) {
		seq_printf(s, "  reg_0x%02x=0x%04x\n",
			   (unsigned int)rtl9603d_dxs_step_regs[i],
			   (unsigned int)sd->reg_vals[i]);
	}
}

static void rtl9603d_dxs_show_diag(struct seq_file *s,
				   const struct rtl9603d_dxs *d)
{
	const struct rtl9603d_dxs_mbx_diag *m = &d->mbx_diag;

	seq_printf(s, "fail_step=%s fail_tx=%*ph fail_rx=%*ph\n",
		   d->fail_step ? d->fail_step : "none",
		   (int)d->fail_tx_len, d->fail_tx,
		   (int)d->fail_rx_len, d->fail_rx);
	seq_printf(s, "last_tx=%*ph last_rx=%*ph\n",
		   (int)d->last_tx_len, d->last_tx,
		   (int)d->last_rx_len, d->last_rx);
	if (m->valid)
		seq_printf(s, "mbx_probe=%s r18=%04x->%04x r24=%04x->%04x drain=%*ph cap0=%*ph cap1=%*ph\n",
			   m->result ? m->result : "none",
			   (unsigned int)m->reg18_before,
			   (unsigned int)m->reg18_after,
			   (unsigned int)m->reg24_before,
			   (unsigned int)m->reg24_after,
			   (int)m->drain_len, m->drain_buf,
			   (int)m->cap0_len, m->cap0_buf,
			   (int)m->cap1_len, m->cap1_buf);
	rtl9603d_dxs_show_step_diag(s, d);
}

static int rtl9603d_dxs_status_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_dxs *d = s->private;
	u32 ip_live = 0U, io_mode;
	bool powered;

	(void)unused;
	powered = rtl9603d_dxs_powered(d, &ip_live);
	io_mode = rtl9603d_dxs_read_iomode(d);

	mutex_lock(&d->lock);
	seq_printf(s, "ip_en_rst_boot=0x%08x ip_en_rst_live=0x%08x powered=%u\n",
		   (u32)d->ip_en_boot, (u32)ip_live, powered);
	seq_printf(s, "io_mode_en=0x%08x i2c_mst1_bit12=%u slic_bit14=%u\n",
		   (u32)io_mode, !!(io_mode & RTL9603D_SW_IO_MODE_I2C_MST1),
		   !!(io_mode & RTL9603D_SW_IO_MODE_SLIC_9603D));
	seq_printf(s, "spi_inited=%u reset_pulsed=%u echo_valid=%u echo_rd=0x%04x echo_pass=%u\n",
		   d->spi_inited, d->reset_pulsed, d->echo_valid,
		   (unsigned int)d->echo_readback, d->echo_pass);
	seq_printf(s, "fw_state=%s fw_size=%u fw_ver=0x%08x fw_mode=%u fw_sec=%u bbd_size=%u bbd_tlvs=%u fw_chunks=%u bbd_chunks=%u\n",
		   rtl9603d_dxs_fw_state_name(d->fw_state),
		   (u32)d->fw_size, (u32)d->fw_ver,
		   (u32)d->fw_sec_mode, (u32)d->fw_sec_len,
		   (u32)d->bbd_size, (u32)d->bbd_tlv_count, (u32)d->fw_chunks_sent,
		   (u32)d->bbd_chunks_sent);
	seq_printf(s, "linefeed=%s pcm_cfg=%u dxs_loop=%u boot_ready=%u cal_done=%u fault_latched=%u power_down_safe=%u\n",
		   rtl9603d_dxs_lf_name(d->linefeed), d->pcm_configured,
		   d->dxs_loop_en, d->telem.boot_ready, d->telem.cal_done,
		   d->telem.fault_latched, d->power_down_safe);
	rtl9603d_dxs_show_diag(s, d);
	rtl9603d_dxs_show_probe_res(s, "framed", &d->framed);
	rtl9603d_dxs_show_probe_res(s, "per_byte", &d->per_byte);
	mutex_unlock(&d->lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_dxs_status);

static int rtl9603d_dxs_regs_show(struct seq_file *s, void *unused)
{
	const struct rtl9603d_dxs *d = s->private;
	u32 ip_live = 0U;
	size_t i;

	(void)unused;
	if (!rtl9603d_dxs_powered(d, &ip_live)) {
		seq_printf(s, "voip_spi_gated ip_en_rst=0x%08x (need 0x%08x)\n",
			   (u32)ip_live, (u32)RTL9603D_IP_EN_VOIP_MASK);
		return 0;
	}
	for (i = 0; i < ARRAY_SIZE(rtl9603d_spi_reg_table); i++) {
		u8 off = rtl9603d_spi_reg_table[i].offset;

		seq_printf(s, "0x%02x  %-10s 0x%08x\n", (unsigned int)off,
			   rtl9603d_spi_reg_table[i].name,
			   (u32)rtl9603d_spi_read(d, off));
	}
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_dxs_regs);

static int rtl9603d_dxs_telemetry_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_dxs *d = s->private;
	u32 ip_live = 0U;
	bool powered = false, bus_wedged = false;
	u16 reg10 = 0U, reg12 = 0U, reg24 = 0U;

	(void)unused;
	mutex_lock(&d->lock);
	powered = rtl9603d_dxs_powered(d, &ip_live);
	if (powered && d->spi_inited) {
		(void)rtl9603d_dxs_read_reg16(d, DXS_REG_STAT0, &reg10);
		(void)rtl9603d_dxs_read_reg16(d, DXS_REG_STAT1, &reg12);
		(void)rtl9603d_dxs_read_reg16(d, DXS_REG_INBOX_FREE, &reg24);
		bus_wedged = dxs_word_is_wedged(reg10) ||
			     dxs_word_is_wedged(reg12) ||
			     dxs_word_is_wedged(reg24);
		if (!bus_wedged)
			rtl9603d_dxs_drain_events(d, false);
	}
	seq_printf(s, "ip_en_rst=0x%08x powered=%u bus_wedged=%u ring_active=%u ring_cap_ms=%u\n",
		   (u32)ip_live, powered, bus_wedged, d->ring_active, (u32)DXS_RING_SAFE_BURST_MS);
	seq_printf(s, "hook=%s linefeed=%s boot_ready=%u dcdc_ok=%u dcdc_fault=%u fault_latched=%u last_fault=%u\n",
		   d->telem.off_hook ? "off-hook" : "on-hook",
		   rtl9603d_dxs_lf_name(d->linefeed), d->telem.boot_ready,
		   d->telem.dcdc_ok, d->telem.dcdc_fault,
		   d->telem.fault_latched,
		   (unsigned int)d->telem.last_fault_code);
	seq_printf(s, "mbx_cap0=0x%08x mbx_cap1=0x%08x prod_id=0x%04x hw_rev=0x%04x mbx_fw_ver=0x%08x\n",
		   (u32)d->caps.cap0, (u32)d->caps.cap1,
		   (unsigned int)d->caps.prod_id, (unsigned int)d->caps.hw_rev,
		   (u32)d->caps.fw_ver);
	seq_printf(s, "inbox_free_b=%u outbox_b=%u reg10=0x%04x reg12=0x%04x reg24=0x%04x\n",
		   (unsigned int)d->telem.inbox_free_bytes,
		   (unsigned int)d->telem.outbox_bytes,
		   (unsigned int)reg10, (unsigned int)reg12,
		   (unsigned int)reg24);
	seq_printf(s, "hook_events=%u dtmf_events=%u last_dtmf=0x%02x sdd_events=%u last_sdd=0x%02x sdd_opmode=0x%02x fault_events=%u\n",
		   (u32)d->telem.hook_events, (u32)d->telem.dtmf_events,
		   (unsigned int)d->telem.last_dtmf, (u32)d->telem.sdd_events,
		   (unsigned int)d->telem.last_sdd_code,
		   (unsigned int)d->sdd_opmode,
		   (u32)d->telem.fault_events);
	mutex_unlock(&d->lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_dxs_telemetry);

static int rtl9603d_dxs_step_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_dxs *d = s->private;

	(void)unused;
	mutex_lock(&d->lock);
	rtl9603d_dxs_show_step_diag(s, d);
	mutex_unlock(&d->lock);
	return 0;
}

static int rtl9603d_dxs_step_open(struct inode *inode, struct file *file)
{
	return single_open(file, rtl9603d_dxs_step_show, inode->i_private);
}

static ssize_t rtl9603d_dxs_cmd_write(const struct file *file,
				      const char __user *ubuf,
				      size_t count, loff_t *ppos,
				      int (*handler)(struct rtl9603d_dxs *,
						     const char *))
{
	const struct seq_file *sf = file->private_data;
	struct rtl9603d_dxs *d = sf->private;
	char buf[24];
	int ret;

	(void)ppos;
	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	mutex_lock(&d->lock);
	ret = handler(d, buf);
	mutex_unlock(&d->lock);
	return ret ?: (ssize_t)count;
}

static int rtl9603d_dxs_identify_cmd(struct rtl9603d_dxs *d, const char *b)
{
	return (sysfs_streq(b, "1") || sysfs_streq(b, "identify")) ?
	       rtl9603d_dxs_run_identify(d) : -EINVAL;
}

static int rtl9603d_dxs_echo_cmd(struct rtl9603d_dxs *d, const char *b)
{
	if (sysfs_streq(b, "1") || sysfs_streq(b, "perbyte"))
		return rtl9603d_dxs_run_echo_test(d, true);
	if (sysfs_streq(b, "framed"))
		return rtl9603d_dxs_run_echo_test(d, false);
	return -EINVAL;
}

static int rtl9603d_dxs_mbx_probe_cmd(struct rtl9603d_dxs *d, const char *b)
{
	if (sysfs_streq(b, "1") || sysfs_streq(b, "cap0"))
		return rtl9603d_dxs_run_mbx_probe(d, false);
	if (sysfs_streq(b, "drain"))
		return rtl9603d_dxs_run_mbx_probe(d, true);
	return -EINVAL;
}

static int rtl9603d_dxs_hex_nib(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static int rtl9603d_dxs_mbx_raw_hex(const char *s, u8 *out, size_t cap,
				    size_t *out_len)
{
	size_t hlen = 0U, i;

	while (s[hlen] != '\0' && s[hlen] != '\n' && s[hlen] != '\r')
		hlen++;
	if (hlen < 8U || (hlen & 1U) != 0U || (hlen >> 1) > cap)
		return -EINVAL;
	for (i = 0U; i < (hlen >> 1); i++) {
		int hi = rtl9603d_dxs_hex_nib(s[i * 2U]);
		int lo = rtl9603d_dxs_hex_nib(s[i * 2U + 1U]);

		if (hi < 0 || lo < 0)
			return -EINVAL;
		out[i] = (u8)((hi << 4) | lo);
	}
	*out_len = hlen >> 1;
	return 0;
}

static int rtl9603d_dxs_mbx_raw_rd(struct rtl9603d_dxs *d, const char *hex)
{
	u8 hdr_b[4] = { 0 };
	size_t n = 0U, got = 0U;
	u32 hdr;
	int ret;

	if (rtl9603d_dxs_mbx_raw_hex(hex, hdr_b, 4U, &n) != 0 || n != 4U)
		return -EINVAL;
	hdr = dxs_be32(hdr_b);
	rtl9603d_dxs_drain_events(d, true);
	ret = rtl9603d_dxs_read_mbx_dyn(d, hdr, d->step_diag.resp,
					sizeof(d->step_diag.resp), &got,
					RTL9603D_DXS_MBX_PROBE_NS);
	d->step_diag.valid = true;
	d->step_diag.step = "mbx_raw_r";
	d->step_diag.rc = ret;
	d->step_diag.resp_len = (u8)got;
	if (!ret)
		dev_info(d->dev, "DXS mbx_raw RD %08x (%u B)=%*ph\n",
			 (u32)hdr, (unsigned int)got, (int)got,
			 d->step_diag.resp);
	return ret;
}

static int rtl9603d_dxs_mbx_raw_wr(struct rtl9603d_dxs *d, const char *hex)
{
	u8 frame[DXS_MBX_MAX_FRAME] = { 0 };
	size_t n = 0U;
	int ret;

	if (rtl9603d_dxs_mbx_raw_hex(hex, frame, sizeof(frame), &n) != 0)
		return -EINVAL;
	if (n >= 6U && frame[0] == 0x01U && frame[2] == 0x07U &&
	    frame[5] == DXS_OPMODE_RING)
		return -EPERM;
	ret = rtl9603d_dxs_send_mbx(d, frame, n, RTL9603D_DXS_MBX_PROBE_NS);
	if (!ret) {
		msleep(RTL9603D_DXS_CAL_POLL_MS);
		rtl9603d_dxs_drain_events(d, true);
		dev_info(d->dev, "DXS mbx_raw WR hdr=%08x len=%u\n",
			 (u32)dxs_be32(frame), (unsigned int)n);
	}
	return ret;
}

static int rtl9603d_dxs_mbx_raw_cmd(struct rtl9603d_dxs *d, const char *b)
{
	int ret = rtl9603d_dxs_ensure_ready(d);

	if (ret)
		return ret;
	if (strncmp(b, "r ", 2) == 0)
		return rtl9603d_dxs_mbx_raw_rd(d, b + 2);
	if (strncmp(b, "w ", 2) == 0)
		return rtl9603d_dxs_mbx_raw_wr(d, b + 2);
	return -EINVAL;
}

static int rtl9603d_dxs_mbx_step_cmd(struct rtl9603d_dxs *d, const char *b)
{
	return rtl9603d_dxs_run_mbx_step(d, b);
}

static int rtl9603d_dxs_fw_cmd(struct rtl9603d_dxs *d, const char *b)
{
	return (sysfs_streq(b, "1") || sysfs_streq(b, "load")) ?
	       rtl9603d_dxs_run_fw_load(d) : -EINVAL;
}

static int rtl9603d_dxs_fw_dl_cmd(struct rtl9603d_dxs *d, const char *b)
{
	if (sysfs_streq(b, "force"))
		return rtl9603d_dxs_run_fw_dl(d, true);
	return (sysfs_streq(b, "1") || sysfs_streq(b, "dl")) ?
	       rtl9603d_dxs_run_fw_dl(d, false) : -EINVAL;
}

static bool rtl9603d_dxs_parse_bbd_flt(const char *b,
				       struct rtl9603d_bbd_filter *flt)
{
	unsigned int val = 0U;

	if (sscanf(b, "max %u", &val) == 1 && val >= 1U && val <= 6U) {
		flt->max_tlv = val;
		return true;
	}
	if (sscanf(b, "only %x", &val) == 1 && val <= 0xffffU) {
		flt->only_tag = (u16)val;
		return true;
	}
	if (sscanf(b, "skip %x", &val) == 1 && val <= 0xffffU) {
		flt->skip_tag = (u16)val;
		return true;
	}
	return false;
}

static int rtl9603d_dxs_bbd_cal_cmd(struct rtl9603d_dxs *d, const char *b)
{
	struct rtl9603d_bbd_filter flt = { 0 };

	if (sysfs_streq(b, "1") || sysfs_streq(b, "standby"))
		return rtl9603d_dxs_run_bbd_cal_flt(d, false, NULL);
	if (sysfs_streq(b, "safe") || sysfs_streq(b, "power_down"))
		return rtl9603d_dxs_run_bbd_cal_flt(d, true, NULL);
	if (rtl9603d_dxs_parse_bbd_flt(b, &flt))
		return rtl9603d_dxs_run_bbd_cal_flt(d, true, &flt);
	return -EINVAL;
}

static bool rtl9603d_dxs_pcm_args_ok(unsigned int dcl, unsigned int edge,
				     unsigned int xof, unsigned int rof)
{
	return (dcl == 2048U || dcl == 4096U) && edge <= 3U &&
	       xof <= 7U && rof <= 7U;
}

static int rtl9603d_dxs_pcm_cfg_cmd(struct rtl9603d_dxs *d, const char *b)
{
	unsigned int dcl = 2048U, edge = 3U;
	unsigned int xof = DXS_PCM_IF_TX_OFF_STOCK, rof = DXS_PCM_IF_RX_OFF_STOCK;
	int n;

	if (sysfs_streq(b, "1") || sysfs_streq(b, "2048") ||
	    sysfs_streq(b, "linear16"))
		return rtl9603d_dxs_run_pcm_cfg(d, 2048U, 3U, (u8)xof, (u8)rof);
	if (sysfs_streq(b, "4096"))
		return rtl9603d_dxs_run_pcm_cfg(d, 4096U, 3U, (u8)xof, (u8)rof);
	n = sscanf(b, "%u %u %u %u", &dcl, &edge, &xof, &rof);
	if ((n == 2 || n == 4) && rtl9603d_dxs_pcm_args_ok(dcl, edge, xof, rof))
		return rtl9603d_dxs_run_pcm_cfg(d, (u32)dcl, (u8)edge,
						(u8)xof, (u8)rof);
	return -EINVAL;
}

static bool rtl9603d_dxs_parse_loop(const char *b, bool *en_out,
				    u8 *tx_out, u8 *rx_out, u8 *cb_out)
{
	unsigned int en = 0U, tx = 0U, rx = 0U, cb = 0U;
	int n = sscanf(b, "%u %u %u %x", &en, &tx, &rx, &cb);

	if ((n != 3 && n != 4) || en > 1U || tx > 31U || rx > 15U)
		return false;
	if (n == 4 && cb > 0xffU)
		return false;
	*en_out = (en != 0U);
	*tx_out = (u8)tx;
	*rx_out = (u8)rx;
	*cb_out = (n == 4) ? (u8)cb : 0U;
	return true;
}

static int rtl9603d_dxs_loop_cmd(struct rtl9603d_dxs *d, const char *b)
{
	bool en = false;
	u8 tx = 0U, rx = 0U, cb = 0U;

	d->loop_ch_b4 = 0U;
	if (sysfs_streq(b, "1") || sysfs_streq(b, "on"))
		return rtl9603d_dxs_run_dxs_loop(d, true, 0U, 0U);
	if (sysfs_streq(b, "0") || sysfs_streq(b, "off"))
		return rtl9603d_dxs_run_dxs_loop(d, false, 0U, 0U);
	if (rtl9603d_dxs_parse_loop(b, &en, &tx, &rx, &cb)) {
		d->loop_ch_b4 = cb;
		return rtl9603d_dxs_run_dxs_loop(d, en, tx, rx);
	}
	return -EINVAL;
}

static int rtl9603d_dxs_lf_cmd(struct rtl9603d_dxs *d, const char *b)
{
	if (sysfs_streq(b, "power_down") || sysfs_streq(b, "off"))
		return rtl9603d_dxs_run_lf_state(d, DXS_LF_DISABLED);
	if (sysfs_streq(b, "standby"))
		return rtl9603d_dxs_run_lf_state(d, DXS_LF_STANDBY);
	if (sysfs_streq(b, "active"))
		return rtl9603d_dxs_run_lf_state(d, DXS_LF_ACTIVE);
	if (sysfs_streq(b, "recover"))
		return rtl9603d_dxs_run_recover(d);
	if (sysfs_streq(b, "ring_test"))
		return rtl9603d_dxs_start_ring_locked(d, DXS_RING_SAFE_BURST_MS);
	if (sysfs_streq(b, "ring") || sysfs_streq(b, "ringing"))
		return -EPERM;
	return -EINVAL;
}

#define DXS_RW_FOPS(name, handler_fn)					\
static ssize_t rtl9603d_dxs_##name##_write(struct file *f,		\
					   const char __user *b,	\
					   size_t c, loff_t *p)		\
{									\
	return rtl9603d_dxs_cmd_write(f, b, c, p, handler_fn);		\
}									\
static const struct file_operations rtl9603d_dxs_##name##_fops = {	\
	.owner = THIS_MODULE,						\
	.open = rtl9603d_dxs_status_open,				\
	.read = seq_read,						\
	.write = rtl9603d_dxs_##name##_write,				\
	.llseek = seq_lseek,						\
	.release = single_release,					\
}

DXS_RW_FOPS(identify, rtl9603d_dxs_identify_cmd);
DXS_RW_FOPS(echo, rtl9603d_dxs_echo_cmd);
DXS_RW_FOPS(mbx_probe, rtl9603d_dxs_mbx_probe_cmd);
DXS_RW_FOPS(fw, rtl9603d_dxs_fw_cmd);
DXS_RW_FOPS(fw_dl, rtl9603d_dxs_fw_dl_cmd);
DXS_RW_FOPS(bbd_cal, rtl9603d_dxs_bbd_cal_cmd);
DXS_RW_FOPS(pcm_cfg, rtl9603d_dxs_pcm_cfg_cmd);
DXS_RW_FOPS(dxs_loop, rtl9603d_dxs_loop_cmd);
DXS_RW_FOPS(lf, rtl9603d_dxs_lf_cmd);

/* Dedicated 80 B buffer allows "w " + 64 hex chars (32 B frame) + newline. */
static ssize_t rtl9603d_dxs_mbx_raw_write(struct file *f,
					  const char __user *ubuf,
					  size_t count, loff_t *ppos)
{
	const struct seq_file *sf = f->private_data;
	struct rtl9603d_dxs *d = sf->private;
	char buf[80];
	int ret;

	(void)ppos;
	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';
	mutex_lock(&d->lock);
	ret = rtl9603d_dxs_mbx_raw_cmd(d, buf);
	mutex_unlock(&d->lock);
	return ret ?: (ssize_t)count;
}

static const struct file_operations rtl9603d_dxs_mbx_raw_fops = {
	.owner = THIS_MODULE,
	.open = rtl9603d_dxs_step_open,
	.read = seq_read,
	.write = rtl9603d_dxs_mbx_raw_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static ssize_t rtl9603d_dxs_mbx_step_write(struct file *f,
					   const char __user *b,
					   size_t c, loff_t *p)
{
	return rtl9603d_dxs_cmd_write(f, b, c, p, rtl9603d_dxs_mbx_step_cmd);
}

static const struct file_operations rtl9603d_dxs_mbx_step_fops = {
	.owner = THIS_MODULE,
	.open = rtl9603d_dxs_step_open,
	.read = seq_read,
	.write = rtl9603d_dxs_mbx_step_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static ssize_t rtl9603d_dxs_reset_write(struct file *file,
					const char __user *ubuf,
					size_t count, loff_t *ppos)
{
	struct rtl9603d_dxs *d = file->private_data;
	char buf[16];
	int ret;

	(void)ppos;
	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';
	if (!sysfs_streq(buf, "1") && !sysfs_streq(buf, "reset"))
		return -EINVAL;

	mutex_lock(&d->lock);
	ret = rtl9603d_dxs_pulse_reset(d);
	mutex_unlock(&d->lock);
	return ret ?: (ssize_t)count;
}

static const struct file_operations rtl9603d_dxs_reset_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.write = rtl9603d_dxs_reset_write,
	.llseek = noop_llseek,
};

static void rtl9603d_dxs_debugfs_init(struct rtl9603d_dxs *d)
{
	struct dentry *dir = debugfs_create_dir("rtl9603d-dxs", NULL);

	if (IS_ERR_OR_NULL(dir))
		return;
	d->dbg_dir = dir;
	debugfs_create_file("status", 0444, dir, d, &rtl9603d_dxs_status_fops);
	debugfs_create_file("regs", 0444, dir, d, &rtl9603d_dxs_regs_fops);
	debugfs_create_file("telemetry", 0444, dir, d,
			    &rtl9603d_dxs_telemetry_fops);
	debugfs_create_file("identify", 0600, dir, d,
			    &rtl9603d_dxs_identify_fops);
	debugfs_create_file("echo_test", 0600, dir, d,
			    &rtl9603d_dxs_echo_fops);
	debugfs_create_file("mbx_probe", 0600, dir, d,
			    &rtl9603d_dxs_mbx_probe_fops);
	debugfs_create_file("mbx_step", 0600, dir, d,
			    &rtl9603d_dxs_mbx_step_fops);
	debugfs_create_file("mbx_raw", 0600, dir, d,
			    &rtl9603d_dxs_mbx_raw_fops);
	debugfs_create_file("fw_load", 0600, dir, d, &rtl9603d_dxs_fw_fops);
	debugfs_create_file("fw_dl", 0600, dir, d, &rtl9603d_dxs_fw_dl_fops);
	debugfs_create_file("bbd_cal", 0600, dir, d, &rtl9603d_dxs_bbd_cal_fops);
	debugfs_create_file("pcm_cfg", 0600, dir, d, &rtl9603d_dxs_pcm_cfg_fops);
	debugfs_create_file("dxs_loop", 0600, dir, d,
			    &rtl9603d_dxs_dxs_loop_fops);
	debugfs_create_file("lf_state", 0600, dir, d, &rtl9603d_dxs_lf_fops);
	debugfs_create_file("reset", 0200, dir, d, &rtl9603d_dxs_reset_fops);
}


#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
static void rtl9603d_dxs_sync_async_caps(struct rtl9603d_dxs *d)
{
	if (!d->has_async_cap0 || d->caps.prod_id != 0U || d->caps.hw_rev != 0U)
		return;
	(void)rtl9603d_dxs_commit_caps(d, d->async_cap0 + DXS_MBX_HDR_LEN,
					d->async_cap0 + DXS_MBX_HDR_LEN + 4U);
}

static int rtl9603d_dxs_glue_identify(void *ctx, struct dxs_chip_id *out)
{
	struct rtl9603d_dxs *d = ctx;
	int ret;

	if (!d || !out)
		return -EINVAL;
	mutex_lock(&d->lock);
	rtl9603d_dxs_sync_async_caps(d);
	if (d->caps.fw_ver != 0U || d->fw_ver != 0U) {
		out->prod_id = d->caps.prod_id;
		out->hw_rev = d->caps.hw_rev;
		out->fw_ver = d->caps.fw_ver ? d->caps.fw_ver : d->fw_ver;
		ret = 0;
	} else if (!d->spi_inited || !rtl9603d_dxs_powered(d, NULL)) {
		ret = -ENOLINK;
	} else {
		ret = rtl9603d_dxs_read_caps(d, RTL9603D_DXS_MBX_PROBE_NS);
		if (!ret) {
			out->prod_id = d->caps.prod_id;
			out->hw_rev = d->caps.hw_rev;
			out->fw_ver = d->caps.fw_ver ? d->caps.fw_ver : d->fw_ver;
		}
	}
	mutex_unlock(&d->lock);
	return ret;
}

static int rtl9603d_dxs_glue_fw_step(struct rtl9603d_dxs *d,
				     const u8 *fw, size_t fw_len)
{
	u8 sys_cfg[8];
	int ret;

	(void)fw;
	(void)fw_len;
	/* Proven live v39 path: w20 0000 + w06 0084 + caps + SYS_CFG (skip PRAM upload). */
	ret = rtl9603d_dxs_trace_step(d, "glue_w20_0", rtl9603d_dxs_op_run_ctrl);
	if (ret)
		return ret;
	ret = rtl9603d_dxs_trace_step(d, "glue_w06_84", rtl9603d_dxs_op_access_init);
	if (ret)
		return ret;
	msleep(RTL9603D_DXS_CAL_POLL_MS);
	ret = rtl9603d_dxs_wait_reg24_ready(d, 500U);
	if (ret)
		return ret;
	(void)rtl9603d_dxs_read_caps(d, RTL9603D_DXS_MBX_PROBE_NS);
	if (dxs_build_sys_cfg_frame(false, 3U, sys_cfg) == DXS_OK)
		(void)rtl9603d_dxs_send_mbx(d, sys_cfg, sizeof(sys_cfg),
					    RTL9603D_DXS_MBX_PROBE_NS);
	/* Pre-stage proven v40 PCM voice path: c701 / cb=80 / tx=0, rx=0 / LOOP=0. */
	return rtl9603d_dxs_ensure_voice_pcm(d);
}

static int rtl9603d_dxs_glue_load(void *ctx, const u8 *fw, size_t fw_len,
				  const u8 *bbd, size_t bbd_len)
{
	struct rtl9603d_dxs *d = ctx;
	struct dxs_bbd_info bbdi;
	u32 tlv_cnt = 0U, chunks = 0U;
	int ret;

	if (!d || !bbd || dxs_parse_bbd_header(bbd, bbd_len, &bbdi) != DXS_OK)
		return -EBADMSG;
	mutex_lock(&d->lock);
	ret = rtl9603d_dxs_ensure_ready(d);
	if (!ret && d->telem.fault_latched)
		ret = -EPERM;
	if (!ret)
		ret = rtl9603d_dxs_glue_fw_step(d, fw, fw_len);
	if (!ret)
		ret = rtl9603d_dxs_check_mbx_alive(d);
	if (!ret) {
		ret = rtl9603d_dxs_upload_bbd_tlvs(d, bbd, bbd_len,
						   bbdi.body_offset, true, NULL,
						   &tlv_cnt, &chunks);
		d->bbd_size = (u32)bbd_len;
		d->bbd_tlv_count = tlv_cnt;
		d->bbd_chunks_sent = chunks;
	}
	mutex_unlock(&d->lock);
	return ret;
}

static int rtl9603d_dxs_glue_cal_start(void *ctx)
{
	struct rtl9603d_dxs *d = ctx;
	u8 cal_frame[8];
	int ret;

	mutex_lock(&d->lock);
	ret = rtl9603d_dxs_ensure_ready(d);
	if (!ret && d->telem.fault_latched)
		ret = -EPERM;
	if (!ret)
		ret = rtl9603d_dxs_check_mbx_alive(d);
	if (!ret)
		ret = rtl9603d_dxs_dcdc_softstart(d);
	if (!ret && dxs_build_cal_frame(0U, true, cal_frame) != DXS_OK)
		ret = -EINVAL;
	if (!ret) {
		d->cal_in_progress = true;
		d->cal_entered = false;
		d->cal_finished = false;
		ret = rtl9603d_dxs_send_mbx(d, cal_frame, sizeof(cal_frame),
					    RTL9603D_DXS_CAL_TIMEOUT_NS);
	}
	if (ret && ret != -EPERM)
		rtl9603d_dxs_power_down_safe(d, 5U);
	mutex_unlock(&d->lock);
	return ret;
}

static int rtl9603d_dxs_glue_cal_poll(void *ctx, bool *done, bool *fault)
{
	struct rtl9603d_dxs *d = ctx;

	mutex_lock(&d->lock);
	if (rtl9603d_dxs_powered(d, NULL) && d->spi_inited)
		rtl9603d_dxs_drain_events(d, true);
	if (d->cal_finished && !d->telem.cal_done) {
		d->cal_in_progress = false;
		d->telem.cal_done = true;
		d->telem.dcdc_ok = true;
		d->telem.dcdc_fault = false;
		d->fw_state = DXS_FW_ST_CAL_DONE;
	}
	*done = d->telem.cal_done;
	*fault = d->telem.fault_latched;
	mutex_unlock(&d->lock);
	return 0;
}

static enum rtkfxs_event_type rtl9603d_dxs_ev_to_rtkfxs(enum dxs_event_type ev)
{
	switch (ev) {
	case DXS_EV_ON_HOOK:
		return RTKFXS_EV_ON_HOOK;
	case DXS_EV_OFF_HOOK:
		return RTKFXS_EV_OFF_HOOK;
	case DXS_EV_HOOK_FLASH:
		return RTKFXS_EV_HOOK_FLASH;
	case DXS_EV_DTMF:
		return RTKFXS_EV_DTMF;
	case DXS_EV_FAULT:
		return RTKFXS_EV_FAULT;
	default:
		return RTKFXS_EV_NONE;
	}
}

static int rtl9603d_dxs_glue_set_lf(void *ctx, enum rtkfxs_linefeed lf)
{
	struct rtl9603d_dxs *d = ctx;
	int ret;

	if (lf == RTKFXS_LF_RINGING)
		return -EPERM;
	mutex_lock(&d->lock);
	ret = rtl9603d_dxs_run_lf_state(d, (enum dxs_linefeed)lf);
	mutex_unlock(&d->lock);
	return ret;
}

static int rtl9603d_dxs_glue_set_ring(void *ctx,
				      const struct rtkfxs_ring_req *req)
{
	struct rtl9603d_dxs *d = ctx;
	int ret = 0;

	if (!d || !req)
		return -EINVAL;
	mutex_lock(&d->lock);
	if (req->enable == 0U)
		rtl9603d_dxs_stop_ring_locked(d, DXS_LF_STANDBY);
	else
		ret = rtl9603d_dxs_start_ring_locked(d, req->duration_ms);
	mutex_unlock(&d->lock);
	return ret;
}

static int rtl9603d_dxs_glue_poll_ev(void *ctx, enum rtkfxs_event_type *ev,
				     u8 *code)
{
	struct rtl9603d_dxs *d = ctx;

	*ev = RTKFXS_EV_NONE;
	*code = 0U;
	mutex_lock(&d->lock);
	if (rtl9603d_dxs_powered(d, NULL) && d->spi_inited)
		rtl9603d_dxs_drain_events(d, false);
	if (d->last_ev_pending) {
		*ev = rtl9603d_dxs_ev_to_rtkfxs(d->last_ev);
		*code = d->last_ev_code;
		d->last_ev_pending = false;
	}
	mutex_unlock(&d->lock);
	return 0;
}

static const struct rtl9603d_dxs_ops rtl9603d_dxs_glue_ops = {
	.identify = rtl9603d_dxs_glue_identify,
	.load_fw_and_bbd = rtl9603d_dxs_glue_load,
	.cal_start = rtl9603d_dxs_glue_cal_start,
	.cal_poll = rtl9603d_dxs_glue_cal_poll,
	.set_linefeed = rtl9603d_dxs_glue_set_lf,
	.set_ring = rtl9603d_dxs_glue_set_ring,
	.poll_event = rtl9603d_dxs_glue_poll_ev,
};
#endif /* CONFIG_REALTEK_RTL9603D_RTKFXS */

static int rtl9603d_dxs_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rtl9603d_dxs *d;
	struct resource *res;
	struct regmap *rm;

	d = devm_kzalloc(dev, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;

	d->dev = dev;
	d->linefeed = DXS_LF_DISABLED;
	d->power_down_safe = true;
	mutex_init(&d->lock);
	INIT_DELAYED_WORK(&d->ring_stop_work, rtl9603d_dxs_ring_stop_work);

	d->base = devm_platform_get_and_ioremap_resource(pdev, 0, &res);
	if (IS_ERR(d->base))
		return PTR_ERR(d->base);
	if (resource_size(res) < RTL9603D_VOIP_SPI_SPAN)
		return -EINVAL;

	d->ip_en_rst = devm_ioremap(dev, RTL9603D_IP_EN_RST_PHYS,
				    RTL9603D_IP_EN_RST_SIZE);
	if (d->ip_en_rst) {
		d->ip_en_boot = readl(d->ip_en_rst);
		d->has_ip_en = true;
	}

	rm = syscon_regmap_lookup_by_phandle(dev->of_node, "realtek,switch");
	if (!IS_ERR(rm))
		d->switch_regmap = rm;

	/* Strictly zero MMIO/regmap/GPIO/firmware writes at probe. */
	rtl9603d_dxs_debugfs_init(d);
	platform_set_drvdata(pdev, d);
#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
	(void)rtl9603d_rtkfxs_register_dxs(&rtl9603d_dxs_glue_ops, d);
#endif
	dev_info(dev, "read-only probe ok: ip_en_rst=0x%08x (no SPI writes, POWER_DOWN)\n",
		 (u32)d->ip_en_boot);
	return 0;
}

static void rtl9603d_dxs_remove(struct platform_device *pdev)
{
	struct rtl9603d_dxs *d = platform_get_drvdata(pdev);

	debugfs_remove_recursive(d->dbg_dir);
	cancel_delayed_work_sync(&d->ring_stop_work);
#if IS_ENABLED(CONFIG_REALTEK_RTL9603D_RTKFXS)
	rtl9603d_rtkfxs_unregister_dxs(d);
#endif
	mutex_lock(&d->lock);
	if (d->spi_inited && rtl9603d_dxs_powered(d, NULL) &&
	    d->linefeed != DXS_LF_DISABLED) {
		u8 frame[8];
		u16 st = 0U;

		if (rtl9603d_dxs_read_reg16(d, DXS_REG_MBX_STAT, &st) == 0 &&
		    !dxs_word_is_wedged(st) &&
		    dxs_build_lf_frame(0U, DXS_LF_DISABLED, false, frame) ==
		    DXS_OK)
			(void)rtl9603d_dxs_mbx_write_bytes(d, frame,
							   sizeof(frame));
	}
	if (d->reset_gpio) {
		gpiod_put(d->reset_gpio);
		d->reset_gpio = NULL;
	}
	mutex_unlock(&d->lock);
}

static const struct of_device_id rtl9603d_dxs_of_match[] = {
	{ .compatible = "realtek,rtl9603d-dxs" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, rtl9603d_dxs_of_match);

static struct platform_driver rtl9603d_dxs_driver = {
	.probe = rtl9603d_dxs_probe,
	.remove = rtl9603d_dxs_remove,
	.driver = {
		.name = "rtl9603d-dxs",
		.of_match_table = rtl9603d_dxs_of_match,
	},
};
module_platform_driver(rtl9603d_dxs_driver);

MODULE_AUTHOR("DIGISOL DG-GR6011 OpenWrt contributors");
MODULE_DESCRIPTION("Realtek RTL9603CVD VoIP HW SPI (0x18009000) + DUSLIC XS mailbox driver (v33)");
MODULE_LICENSE("GPL");
