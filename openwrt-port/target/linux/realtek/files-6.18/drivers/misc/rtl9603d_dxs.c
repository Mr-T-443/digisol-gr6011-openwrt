// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9603CVD / RTL9601D-VD (chip id 0x96032000) dedicated VoIP HW SPI
 * master (0x18009000..0x1800901c) + DUSLIC XS (PEF32001) probe & opt-in loader.
 *
 * Clean-room Phase 3 v30 driver for DIGISOL DG-GR6011:
 *   - ZERO writes at probe(): maps 0x18009000..0x1800901f and 0x18000600,
 *     reads ip_en_rst (and optional switch syscon IO_MODE_EN) only.
 *   - Refuses all 0x18009000 MMIO accesses unless ip_en_rst has
 *     BIT(26) | 0x00001805 set (stock 0x801beb5c VoIP/PCM block gate).
 *   - Stock 0x804134a4/0x804208ac findings applied in v30:
 *       * Stock HW CS0 (type=1) toggles CS0 per byte (0x804224ac/0x80422104).
 *       * With *(u8 *)0x80716be0 == 3, stock reads 10 bytes and SKIPS rx[0]
 *         (dummy byte) before big-endian u16 decoding (0x80413580).
 *       * Live v29 reads decoded with skip1: 0x06->0x0004, 0x18->0x0610,
 *         0x24->0x0012 (18 >= 16 inbox free, matching 0x80415b68), 0x48->0x0202.
 *   - Debugfs /sys/kernel/debug/rtl9603d-dxs/:
 *       status    (0444): gating, IO_MODE_EN, framed + per_byte raw/skip1, fw state.
 *       regs      (0444): 0x18009000..0x1800901c (gated read-only).
 *       identify  (0600): opt-in strictly read-only [0xbe, r] probe of
 *                         0x06, 0x10, 0x12, 0x18, 0x24, 0x48 in BOTH framed
 *                         and per-byte CS0 modes (zero 0x7e writes!).
 *       echo_test (0600): explicit opt-in stock 0x80413694 access check
 *                         ([0x7e, 0x06, 0x00, 0x06, 0x00, 0x06] + readback).
 *       fw_load   (0600): explicit opt-in request_firmware() loader/validator
 *                         for dxs/fw_dxs-2.1.3.bin + dxs/IBB12_R600.BIN with
 *                         5000 ms timeout -> safe POWER_DOWN. Zero proprietary
 *                         bytes embedded; mailbox opcodes stay unbound until
 *                         paired with dual GPL-2.0/BSD-2 drv_tapi_dxs-1.0.0.0.
 *       reset     (0200): optional DT reset-gpios pulse (forbidden-GPIO guarded;
 *                         reset-gpios stays commented out in DTS until verified).
 *   - Forbidden GPIOs: gpio0-2 (tx-disable), gpio1-3 (green:power), gpio1-5 (btn).
 */

#include <linux/build_bug.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/jiffies.h>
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

/* VoIP/PCM SoC IP enable/reset gate (stock 0x801beb5c). */
#define RTL9603D_IP_EN_RST_PHYS		0x18000600UL
#define RTL9603D_IP_EN_RST_SIZE		4U
#define RTL9603D_IP_EN_VOIP_MASK	(BIT(26) | 0x00001805U)

/* Switch syscon pinmux register (read-only here; never written). */
#define RTL9603D_SW_IO_MODE_EN		0x23014U
#define RTL9603D_SW_IO_MODE_I2C_MST1	BIT(12)
#define RTL9603D_SW_IO_MODE_SLIC_9603D	BIT(14)

/* Dedicated VoIP HW SPI Master offsets (0x18009000..0x1800901c). */
#define RTL9603D_SPI_SPAN		0x20U
#define RTL9603D_SPI_CNR		0x00U
#define RTL9603D_SPI_STR		0x04U
#define RTL9603D_SPI_CKDIV		0x08U
#define RTL9603D_SPI_DATA		0x0cU	/* SPITDR / SPIRDR, byte in [31:24] */
#define RTL9603D_SPI_TCR		0x10U
#define RTL9603D_SPI_CDTCR0		0x14U
#define RTL9603D_SPI_CDTCR1		0x18U
#define RTL9603D_SPI_TCALR		0x1cU

/* Stock HW SPI init constants (0x804228a0..0x804228c0, CS0 poll mode). */
#define RTL9603D_SPI_CKDIV_INIT		0x07000000U
#define RTL9603D_SPI_TCR_INIT		0x00201823U
#define RTL9603D_SPI_TCALR_INIT		0x04040000U

/* Stock HW SPI transfer bits (0x80421fb8..0x80422040, 0x8042236c..0x80422400). */
#define RTL9603D_SPI_CNR_START		BIT(4)	/* 0x10 */
#define RTL9603D_SPI_CNR_TX_PREP	BIT(5)	/* 0x20 */
#define RTL9603D_SPI_TCR_CS_MASK	GENMASK(31, 26)
#define RTL9603D_SPI_TCR_CS0		BIT(31)
#define RTL9603D_SPI_TCR_LEN_MASK	GENMASK(23, 20)
#define RTL9603D_SPI_TCR_LEN_1B		BIT(21)	/* 0x00200000 */
#define RTL9603D_SPI_RX_DUMMY_WORD	0x06000000U
#define RTL9603D_SPI_POLL_US		1000U
#define RTL9603D_SPI_POLL_STEP_US	5U

/* Stock DUSLIC XS direct commands (0x804134f0 read, 0x804137dc write). */
#define RTL9603D_DXS_CMD_READ		0xbeU
#define RTL9603D_DXS_CMD_WRITE		0x7eU
#define RTL9603D_DXS_REG_ACCESS		0x06U
#define RTL9603D_DXS_REG_INBOX_FREE	0x24U
#define RTL9603D_DXS_ACCESS_TEST_VAL	0x0006U
#define RTL9603D_DXS_INBOX_MIN_FREE	0x10U	/* stock 0x80415b68: slti 0x10 */
#define RTL9603D_DXS_PROBE_COUNT	6U
#define RTL9603D_DXS_RX_LEN		10U	/* stock 0x80413528 when mode==3 */

/* Firmware container rules & opt-in loader safety guards (zero blobs embedded). */
#define RTL9603D_DXS_FW_PATH		"dxs/fw_dxs-2.1.3.bin"
#define RTL9603D_DXS_BBD_PATH		"dxs/IBB12_R600.BIN"
#define RTL9603D_DXS_FW_MIN_SIZE	0x24U
#define RTL9603D_DXS_FW_MAX_SIZE	(64U * 1024U)
#define RTL9603D_DXS_FW_WRAP_OFF	0x08U
#define RTL9603D_DXS_FW_WRAP_END	0x2cU
#define RTL9603D_DXS_FW_TRAILER_LEN	12U
#define RTL9603D_DXS_BBD_MIN_SIZE	12U
#define RTL9603D_DXS_BBD_MAX_SIZE	(4U * 1024U)
#define RTL9603D_DXS_BBD_WRAP_OFF	0x08U
#define RTL9603D_DXS_BBD_MAGIC_LEN	8U
#define RTL9603D_DXS_CAL_TIMEOUT_MS	5000U
#define RTL9603D_DXS_CAL_POLL_MS	5U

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
	DXS_FW_ST_ERR_FMT = 2,
	DXS_FW_ST_ERR_IO = 3,
	DXS_FW_ST_FAULT_POWER_DOWN = 4,
};

struct rtl9603d_dxs_reg_desc {
	const char *name;
	u8 offset;
};

static const struct rtl9603d_dxs_reg_desc rtl9603d_spi_reg_table[] = {
	{ "SPICNR",    RTL9603D_SPI_CNR },
	{ "SPISTR",    RTL9603D_SPI_STR },
	{ "SPICKDIV",  RTL9603D_SPI_CKDIV },
	{ "SPIDATA",   RTL9603D_SPI_DATA },
	{ "SPITCR",    RTL9603D_SPI_TCR },
	{ "SPICDTCR0", RTL9603D_SPI_CDTCR0 },
	{ "SPICDTCR1", RTL9603D_SPI_CDTCR1 },
	{ "SPITCALR",  RTL9603D_SPI_TCALR },
};

/* Stock-verified direct-register probe list (0x804136e4, 0x80416dc0/e8, 0x80413d08, 0x80415b58, 0x80413928). */
static const u8 rtl9603d_dxs_probe_regs[RTL9603D_DXS_PROBE_COUNT] = {
	0x06U, 0x10U, 0x12U, 0x18U, 0x24U, 0x48U
};

static_assert(ARRAY_SIZE(rtl9603d_spi_reg_table) == 8U,
	      "VoIP SPI controller must expose 8 registers (0x00..0x1c)");
static_assert(RTL9603D_SPI_TCR_CS0 == 0x80000000U,
	      "HW CS0 must sit at SPITCR bit 31");
static_assert(RTL9603D_DXS_RX_LEN == 10U,
	      "Stock mode-3 DXS read must clock 10 bytes (skip rx[0])");

struct rtl9603d_dxs_probe_res {
	bool valid;
	bool per_byte_cs;
	u8 rx[RTL9603D_DXS_PROBE_COUNT][RTL9603D_DXS_RX_LEN];
	u16 raw_w0[RTL9603D_DXS_PROBE_COUNT];
	u16 raw_w1[RTL9603D_DXS_PROBE_COUNT];
	u16 skip1_w0[RTL9603D_DXS_PROBE_COUNT];
	u16 skip1_w1[RTL9603D_DXS_PROBE_COUNT];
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
	u16 echo_readback;
	u32 ip_en_boot;
	u32 fw_size;
	u32 fw_ver;
	u32 bbd_size;
	enum rtl9603d_dxs_fw_state fw_state;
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

static inline u32 rtl9603d_dxs_be32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) |
	       ((u32)p[2] << 8) | (u32)p[3];
}

static inline u16 rtl9603d_dxs_be16(const u8 *p)
{
	return (u16)(((u16)p[0] << 8) | (u16)p[1]);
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
	switch (st) {
	case DXS_FW_ST_IDLE:
		return "idle";
	case DXS_FW_ST_STAGED:
		return "validated-staged";
	case DXS_FW_ST_ERR_FMT:
		return "err-bad-format";
	case DXS_FW_ST_ERR_IO:
		return "err-spi-io";
	case DXS_FW_ST_FAULT_POWER_DOWN:
		return "fault-power-down";
	default:
		return "unknown";
	}
}

static void rtl9603d_spi_hw_init(struct rtl9603d_dxs *d)
{
	rtl9603d_spi_write(d, RTL9603D_SPI_TCR, RTL9603D_SPI_TCR_INIT);
	rtl9603d_spi_write(d, RTL9603D_SPI_CKDIV, RTL9603D_SPI_CKDIV_INIT);
	rtl9603d_spi_write(d, RTL9603D_SPI_TCALR, RTL9603D_SPI_TCALR_INIT);
	(void)rtl9603d_spi_read(d, RTL9603D_SPI_CKDIV);
	(void)rtl9603d_spi_read(d, RTL9603D_SPI_TCR);
	(void)rtl9603d_spi_read(d, RTL9603D_SPI_TCALR);
	d->spi_inited = true;
}

static void rtl9603d_spi_cs_set(const struct rtl9603d_dxs *d, bool assert)
{
	u32 tcr = rtl9603d_spi_read(d, RTL9603D_SPI_TCR);

	tcr &= ~(u32)RTL9603D_SPI_TCR_CS_MASK;
	if (assert)
		tcr |= (u32)RTL9603D_SPI_TCR_CS0;
	rtl9603d_spi_write(d, RTL9603D_SPI_TCR, tcr);
}

static void rtl9603d_spi_set_1b_mode(const struct rtl9603d_dxs *d)
{
	u32 tcr = rtl9603d_spi_read(d, RTL9603D_SPI_TCR);

	tcr = (tcr & ~(u32)RTL9603D_SPI_TCR_LEN_MASK) |
	      (u32)RTL9603D_SPI_TCR_LEN_1B;
	rtl9603d_spi_write(d, RTL9603D_SPI_TCR, tcr);
}

static int rtl9603d_spi_wait_idle(const struct rtl9603d_dxs *d)
{
	u32 val = 0U;

	return readl_poll_timeout_atomic((u8 __iomem *)d->base +
					 RTL9603D_SPI_CNR,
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
	rtl9603d_spi_write(d, RTL9603D_SPI_DATA, (u32)b << 24);
	rtl9603d_spi_write(d, RTL9603D_SPI_CNR, (u32)RTL9603D_SPI_CNR_TX_PREP);
	rtl9603d_spi_write(d, RTL9603D_SPI_CNR,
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
	rtl9603d_spi_write(d, RTL9603D_SPI_DATA, RTL9603D_SPI_RX_DUMMY_WORD);
	rtl9603d_spi_write(d, RTL9603D_SPI_CNR, (u32)RTL9603D_SPI_CNR_START);
	ret = rtl9603d_spi_wait_idle(d);
	if (!ret)
		*out = (u8)(rtl9603d_spi_read(d, RTL9603D_SPI_DATA) >> 24);
	if (toggle_cs)
		rtl9603d_spi_cs_set(d, false);
	return ret;
}

static int rtl9603d_dxs_xfer(const struct rtl9603d_dxs *d,
			     const u8 *tx, size_t tx_len,
			     u8 *rx, size_t rx_len, bool per_byte)
{
	size_t i;
	int ret = 0;

	if (!per_byte)
		rtl9603d_spi_cs_set(d, true);
	for (i = 0; i < tx_len; i++) {
		ret = rtl9603d_spi_tx_byte(d, tx[i], per_byte);
		if (ret)
			goto out;
	}
	for (i = 0; i < rx_len; i++) {
		ret = rtl9603d_spi_rx_byte(d, &rx[i], per_byte);
		if (ret)
			goto out;
	}
out:
	if (!per_byte)
		rtl9603d_spi_cs_set(d, false);
	return ret;
}

static int rtl9603d_dxs_read_reg(const struct rtl9603d_dxs *d, u8 reg,
				 u8 rx[RTL9603D_DXS_RX_LEN], bool per_byte)
{
	u8 cmd[2] = { RTL9603D_DXS_CMD_READ, reg };

	return rtl9603d_dxs_xfer(d, cmd, sizeof(cmd), rx,
				 RTL9603D_DXS_RX_LEN, per_byte);
}

static int rtl9603d_dxs_write_reg16_dup(const struct rtl9603d_dxs *d,
					u8 reg, u16 val, bool per_byte)
{
	u8 frame[6] = {
		RTL9603D_DXS_CMD_WRITE, reg,
		(u8)(val >> 8), (u8)(val & 0xffU),
		(u8)(val >> 8), (u8)(val & 0xffU),
	};

	/* Stock 0x804138b4 duplicates the 16-bit word across 4 payload bytes. */
	return rtl9603d_dxs_xfer(d, frame, sizeof(frame), NULL, 0U, per_byte);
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

static int rtl9603d_dxs_probe_mode(const struct rtl9603d_dxs *d,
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
		res->raw_w0[i] = rtl9603d_dxs_be16(res->rx[i]);
		res->raw_w1[i] = rtl9603d_dxs_be16(res->rx[i] + 2U);
		/* Stock 0x80413580 skips dummy rx[0] when mode == 3. */
		res->skip1_w0[i] = rtl9603d_dxs_be16(res->rx[i] + 1U);
		res->skip1_w1[i] = rtl9603d_dxs_be16(res->rx[i] + 3U);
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
			 res->rx[i],
			 (unsigned int)res->raw_w0[i],
			 (unsigned int)res->raw_w1[i],
			 (unsigned int)res->skip1_w0[i],
			 (unsigned int)res->skip1_w1[i]);
	}
}

static int rtl9603d_dxs_run_identify(struct rtl9603d_dxs *d)
{
	u32 ip_val = 0U;
	int ret;

	if (!rtl9603d_dxs_powered(d, &ip_val)) {
		dev_warn(d->dev, "VoIP SPI gated (ip_en_rst=0x%08x); run pcm_on first\n",
			 (u32)ip_val);
		return -ENOLINK;
	}

	rtl9603d_spi_hw_init(d);
	/* Run BOTH framed and stock per-byte CS0 so v30 confirms alignment. */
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
	u8 rx[RTL9603D_DXS_RX_LEN] = { 0 };
	u32 ip_val = 0U;
	u16 rd;
	int ret;

	if (!rtl9603d_dxs_powered(d, &ip_val))
		return -ENOLINK;
	if (!d->spi_inited)
		rtl9603d_spi_hw_init(d);

	ret = rtl9603d_dxs_write_reg16_dup(d, RTL9603D_DXS_REG_ACCESS,
					   RTL9603D_DXS_ACCESS_TEST_VAL,
					   per_byte);
	if (ret)
		return ret;
	ret = rtl9603d_dxs_read_reg(d, RTL9603D_DXS_REG_ACCESS, rx, per_byte);
	if (ret)
		return ret;

	rd = rtl9603d_dxs_be16(rx + 1U);
	d->echo_valid = true;
	d->echo_readback = rd;
	d->echo_pass = (rd == RTL9603D_DXS_ACCESS_TEST_VAL);
	dev_info(d->dev, "DXS echo_test (%s): wr=0x%04x skip1_rd=0x%04x pass=%u\n",
		 per_byte ? "perbyte" : "framed",
		 (unsigned int)RTL9603D_DXS_ACCESS_TEST_VAL,
		 (unsigned int)rd, d->echo_pass);
	return d->echo_pass ? 0 : -EIO;
}

static bool rtl9603d_dxs_sec_fit(size_t total, u32 s1, u32 s2, u32 s3)
{
	if (s1 > total || s2 > total - s1)
		return false;
	return s3 <= total - (s1 + s2);
}

static int rtl9603d_dxs_validate_fw(const u8 *buf, size_t len, u32 *ver_out)
{
	static const u8 dxsf[4] = { 'D', 'X', 'S', 'F' };
	size_t base = 0U;
	u32 s1, s2, s3;

	if (!buf || len < RTL9603D_DXS_FW_MIN_SIZE ||
	    len > RTL9603D_DXS_FW_MAX_SIZE)
		return -EBADMSG;

	if (memcmp(buf, dxsf, 4) == 0) {
		base = 0U;
	} else if (len >= RTL9603D_DXS_FW_WRAP_END &&
		   memcmp(buf + RTL9603D_DXS_FW_WRAP_OFF, dxsf, 4) == 0) {
		if (rtl9603d_dxs_be32(buf + 4U) !=
		    (u32)(len - RTL9603D_DXS_FW_WRAP_END))
			return -EBADMSG;
		base = RTL9603D_DXS_FW_WRAP_OFF;
	} else {
		return -EBADMSG;
	}

	s1 = rtl9603d_dxs_be32(buf + base + 0x10U);
	s2 = rtl9603d_dxs_be32(buf + base + 0x18U);
	s3 = rtl9603d_dxs_be32(buf + base + 0x20U);
	if (!rtl9603d_dxs_sec_fit(len, s1, s2, s3))
		return -EBADMSG;
	if (ver_out)
		*ver_out = rtl9603d_dxs_be32(buf + base + 0x04U);
	return 0;
}

static int rtl9603d_dxs_validate_bbd(const u8 *buf, size_t len)
{
	static const u8 magic[RTL9603D_DXS_BBD_MAGIC_LEN] = {
		'!', 'b', 'b', 'd', 'D', 'X', 'S', '!'
	};
	static const u8 end_mk[4] = { 0x55U, 0x55U, 0x33U, 0x33U };
	size_t base = 0U;
	size_t i;

	if (!buf || len < RTL9603D_DXS_BBD_MIN_SIZE ||
	    len > RTL9603D_DXS_BBD_MAX_SIZE)
		return -EBADMSG;

	if (memcmp(buf, magic, RTL9603D_DXS_BBD_MAGIC_LEN) == 0)
		base = 0U;
	else if (len >= RTL9603D_DXS_BBD_WRAP_OFF + RTL9603D_DXS_BBD_MAGIC_LEN &&
		 memcmp(buf + RTL9603D_DXS_BBD_WRAP_OFF, magic,
			RTL9603D_DXS_BBD_MAGIC_LEN) == 0)
		base = RTL9603D_DXS_BBD_WRAP_OFF;
	else
		return -EBADMSG;

	for (i = base + RTL9603D_DXS_BBD_MAGIC_LEN; i + 4U <= len; i++) {
		if (memcmp(buf + i, end_mk, 4) == 0)
			return 0;
	}
	return -EBADMSG;
}

static void rtl9603d_dxs_power_down_safe(struct rtl9603d_dxs *d)
{
	/* Safe fallback on cal timeout/fault: leave linefeed unpowered & mark fault. */
	d->fw_state = DXS_FW_ST_FAULT_POWER_DOWN;
	d->power_down_safe = true;
	dev_err(d->dev, "DXS entered safe POWER_DOWN fault state\n");
}

static int rtl9603d_dxs_wait_inbox_free(struct rtl9603d_dxs *d)
{
	unsigned long deadline = jiffies + msecs_to_jiffies(RTL9603D_DXS_CAL_TIMEOUT_MS);
	u8 rx[RTL9603D_DXS_RX_LEN] = { 0 };

	for (;;) {
		int ret = rtl9603d_dxs_read_reg(d, RTL9603D_DXS_REG_INBOX_FREE,
						rx, true);
		if (ret) {
			rtl9603d_dxs_power_down_safe(d);
			return ret;
		}
		if (rx[2] >= RTL9603D_DXS_INBOX_MIN_FREE && rx[2] != 0xffU)
			return 0;
		if (time_after_eq(jiffies, deadline)) {
			rtl9603d_dxs_power_down_safe(d);
			return -ETIMEDOUT;
		}
		msleep(RTL9603D_DXS_CAL_POLL_MS);
	}
}

static int rtl9603d_dxs_run_fw_load(struct rtl9603d_dxs *d)
{
	const struct firmware *fw = NULL;
	const struct firmware *bbd = NULL;
	u32 ip_val = 0U, ver = 0U;
	int ret;

	if (!rtl9603d_dxs_powered(d, &ip_val))
		return -ENOLINK;
	if (!d->spi_inited)
		rtl9603d_spi_hw_init(d);

	d->power_down_safe = false;
	ret = request_firmware(&fw, RTL9603D_DXS_FW_PATH, d->dev);
	if (ret) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		return ret;
	}
	ret = request_firmware(&bbd, RTL9603D_DXS_BBD_PATH, d->dev);
	if (ret) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		goto out_rel_fw;
	}

	ret = rtl9603d_dxs_validate_fw(fw->data, fw->size, &ver);
	if (ret || rtl9603d_dxs_validate_bbd(bbd->data, bbd->size)) {
		d->fw_state = DXS_FW_ST_ERR_FMT;
		ret = -EBADMSG;
		goto out_rel_both;
	}

	ret = rtl9603d_dxs_wait_inbox_free(d);
	if (ret)
		goto out_rel_both;

	d->fw_size = (u32)fw->size;
	d->fw_ver = ver;
	d->bbd_size = (u32)bbd->size;
	d->fw_state = DXS_FW_ST_STAGED;
	dev_info(d->dev,
		 "DXS fw validated & staged (fw=%u B ver=0x%08x bbd=%u B; inbox ready, mailbox opcodes await drv_tapi_dxs)\n",
		 (u32)d->fw_size, (u32)d->fw_ver, (u32)d->bbd_size);

out_rel_both:
	release_firmware(bbd);
out_rel_fw:
	release_firmware(fw);
	return ret;
}

static bool rtl9603d_dxs_gpio_is_forbidden(u32 gpio_off, u32 pin)
{
	if (gpio_off == RTL9603D_GPIO0_OFF && pin == RTL9603D_GPIO_PON_TXDIS_PIN)
		return true;
	if (gpio_off == RTL9603D_GPIO1_OFF &&
	    (pin == RTL9603D_GPIO_PWR_LED_PIN ||
	     pin == RTL9603D_GPIO_BTN_RESET_PIN))
		return true;
	return false;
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
			   r->rx[i],
			   (unsigned int)r->raw_w0[i],
			   (unsigned int)r->raw_w1[i],
			   (unsigned int)r->skip1_w0[i],
			   (unsigned int)r->skip1_w1[i]);
	}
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
	seq_printf(s, "fw_state=%s fw_size=%u fw_ver=0x%08x bbd_size=%u power_down_safe=%u\n",
		   rtl9603d_dxs_fw_state_name(d->fw_state),
		   (u32)d->fw_size, (u32)d->fw_ver, (u32)d->bbd_size,
		   d->power_down_safe);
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

static int rtl9603d_dxs_status_open(struct inode *inode, struct file *file)
{
	return single_open(file, rtl9603d_dxs_status_show, inode->i_private);
}

static ssize_t rtl9603d_dxs_cmd_write(struct file *file,
				      const char __user *ubuf,
				      size_t count, loff_t *ppos,
				      int (*handler)(struct rtl9603d_dxs *,
						     const char *))
{
	struct seq_file *sf = file->private_data;
	struct rtl9603d_dxs *d = sf->private;
	char buf[16];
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

static int rtl9603d_dxs_identify_cmd(struct rtl9603d_dxs *d, const char *buf)
{
	if (!sysfs_streq(buf, "1") && !sysfs_streq(buf, "identify"))
		return -EINVAL;
	return rtl9603d_dxs_run_identify(d);
}

static int rtl9603d_dxs_echo_cmd(struct rtl9603d_dxs *d, const char *buf)
{
	if (sysfs_streq(buf, "1") || sysfs_streq(buf, "perbyte"))
		return rtl9603d_dxs_run_echo_test(d, true);
	if (sysfs_streq(buf, "framed"))
		return rtl9603d_dxs_run_echo_test(d, false);
	return -EINVAL;
}

static int rtl9603d_dxs_fw_cmd(struct rtl9603d_dxs *d, const char *buf)
{
	if (!sysfs_streq(buf, "1") && !sysfs_streq(buf, "load"))
		return -EINVAL;
	return rtl9603d_dxs_run_fw_load(d);
}

static ssize_t rtl9603d_dxs_identify_write(struct file *f, const char __user *b,
					   size_t c, loff_t *p)
{
	return rtl9603d_dxs_cmd_write(f, b, c, p, rtl9603d_dxs_identify_cmd);
}

static ssize_t rtl9603d_dxs_echo_write(struct file *f, const char __user *b,
				       size_t c, loff_t *p)
{
	return rtl9603d_dxs_cmd_write(f, b, c, p, rtl9603d_dxs_echo_cmd);
}

static ssize_t rtl9603d_dxs_fw_write(struct file *f, const char __user *b,
				     size_t c, loff_t *p)
{
	return rtl9603d_dxs_cmd_write(f, b, c, p, rtl9603d_dxs_fw_cmd);
}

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

static const struct file_operations rtl9603d_dxs_identify_fops = {
	.owner = THIS_MODULE,
	.open = rtl9603d_dxs_status_open,
	.read = seq_read,
	.write = rtl9603d_dxs_identify_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static const struct file_operations rtl9603d_dxs_echo_fops = {
	.owner = THIS_MODULE,
	.open = rtl9603d_dxs_status_open,
	.read = seq_read,
	.write = rtl9603d_dxs_echo_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static const struct file_operations rtl9603d_dxs_fw_fops = {
	.owner = THIS_MODULE,
	.open = rtl9603d_dxs_status_open,
	.read = seq_read,
	.write = rtl9603d_dxs_fw_write,
	.llseek = seq_lseek,
	.release = single_release,
};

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
	debugfs_create_file("identify", 0600, dir, d,
			    &rtl9603d_dxs_identify_fops);
	debugfs_create_file("echo_test", 0600, dir, d,
			    &rtl9603d_dxs_echo_fops);
	debugfs_create_file("fw_load", 0600, dir, d, &rtl9603d_dxs_fw_fops);
	debugfs_create_file("reset", 0200, dir, d, &rtl9603d_dxs_reset_fops);
}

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
	mutex_init(&d->lock);

	d->base = devm_platform_get_and_ioremap_resource(pdev, 0, &res);
	if (IS_ERR(d->base))
		return PTR_ERR(d->base);
	if (resource_size(res) < RTL9603D_SPI_SPAN)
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

	/* Strictly zero MMIO/regmap/GPIO/firmware actions at probe. */
	rtl9603d_dxs_debugfs_init(d);
	platform_set_drvdata(pdev, d);
	dev_info(dev, "read-only probe ok: ip_en_rst=0x%08x (no SPI writes, fw idle)\n",
		 (u32)d->ip_en_boot);
	return 0;
}

static void rtl9603d_dxs_remove(struct platform_device *pdev)
{
	struct rtl9603d_dxs *d = platform_get_drvdata(pdev);

	debugfs_remove_recursive(d->dbg_dir);
	mutex_lock(&d->lock);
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
MODULE_DESCRIPTION("Realtek RTL9603CVD VoIP HW SPI (0x18009000) + DUSLIC XS probe & opt-in fw validator");
MODULE_LICENSE("GPL");
