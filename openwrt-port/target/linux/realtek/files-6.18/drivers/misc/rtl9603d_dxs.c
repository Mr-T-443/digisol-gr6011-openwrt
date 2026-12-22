// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9603CVD / RTL9601D-VD (chip id 0x96032000) dedicated VoIP HW SPI
 * master (0x18009000..0x1800901c) + read-only DUSLIC XS (PEF32001) probe.
 *
 * Clean-room Phase 3 v29 driver for DIGISOL DG-GR6011:
 *   - ZERO writes at probe(): maps 0x18009000..0x1800901f and 0x18000600,
 *     reads ip_en_rst (and optional switch syscon IO_MODE_EN) only.
 *   - Refuses all 0x18009000 MMIO accesses unless ip_en_rst has
 *     BIT(26) | 0x00001805 set (stock 0x801beb5c VoIP/PCM block gate).
 *   - Debugfs /sys/kernel/debug/rtl9603d-dxs/:
 *       status   (0444): gating, IO_MODE_EN, last identify result + raw hex.
 *       regs     (0444): 0x18009000..0x1800901c (gated read-only).
 *       identify (0600): explicit opt-in HW SPI CS0 init + read-only [0xbe, r]
 *                        reads of stock-verified regs 0x06, 0x18, 0x24, 0x48
 *                        (tries framed CS0; falls back to per-byte CS0 if blank).
 *       reset    (0200): optional DT reset-gpios pulse (forbidden-GPIO guarded;
 *                        reset-gpios stays commented out in DTS until verified).
 *   - Zero DXS write opcodes (0x7e), zero firmware/BBD/DC-DC writes!
 *   - Forbidden GPIOs: gpio0-2 (tx-disable), gpio1-3 (green:power), gpio1-5 (btn).
 */

#include <linux/build_bug.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/gpio/consumer.h>
#include <linux/io.h>
#include <linux/iopoll.h>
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

/* Stock DUSLIC XS read-only direct command (0x804134f0: 0xbe = -66). */
#define RTL9603D_DXS_CMD_READ		0xbeU
#define RTL9603D_DXS_PROBE_COUNT	4U
#define RTL9603D_DXS_RX_LEN		4U

/* Forbidden SoC GPIOs (never request or toggle). */
#define RTL9603D_GPIO0_OFF		0x3300U
#define RTL9603D_GPIO1_OFF		0x331cU
#define RTL9603D_GPIO_PON_TXDIS_PIN	2U
#define RTL9603D_GPIO_PWR_LED_PIN	3U
#define RTL9603D_GPIO_BTN_RESET_PIN	5U
#define RTL9603D_GPIO_RESET_HOLD_MS	200U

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

/* Read-only direct-register probe list verified in stock drv_dxs (0x804135d4). */
static const u8 rtl9603d_dxs_probe_regs[RTL9603D_DXS_PROBE_COUNT] = {
	0x06U, 0x18U, 0x24U, 0x48U
};

static_assert(ARRAY_SIZE(rtl9603d_spi_reg_table) == 8U,
	      "VoIP SPI controller must expose 8 registers (0x00..0x1c)");
static_assert(RTL9603D_SPI_TCR_CS0 == 0x80000000U,
	      "HW CS0 must sit at SPITCR bit 31");

struct rtl9603d_dxs_probe_res {
	bool valid;
	bool per_byte_cs;
	u8 rx[RTL9603D_DXS_PROBE_COUNT][RTL9603D_DXS_RX_LEN];
	u16 w0[RTL9603D_DXS_PROBE_COUNT];
	u16 w1[RTL9603D_DXS_PROBE_COUNT];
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
	u32 ip_en_boot;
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

static int rtl9603d_dxs_read_reg(const struct rtl9603d_dxs *d, u8 reg,
				 u8 rx[RTL9603D_DXS_RX_LEN], bool per_byte)
{
	u8 cmd[2] = { RTL9603D_DXS_CMD_READ, reg };
	unsigned int i;
	int ret = 0;

	if (!per_byte)
		rtl9603d_spi_cs_set(d, true);

	for (i = 0; i < 2U; i++) {
		ret = rtl9603d_spi_tx_byte(d, cmd[i], per_byte);
		if (ret)
			goto out;
	}
	for (i = 0; i < RTL9603D_DXS_RX_LEN; i++) {
		ret = rtl9603d_spi_rx_byte(d, &rx[i], per_byte);
		if (ret)
			goto out;
	}

out:
	if (!per_byte)
		rtl9603d_spi_cs_set(d, false);
	return ret;
}

static bool rtl9603d_dxs_all_blank(const struct rtl9603d_dxs_probe_res *res)
{
	unsigned int i;

	for (i = 0; i < RTL9603D_DXS_PROBE_COUNT; i++) {
		if ((res->w0[i] != 0x0000U && res->w0[i] != 0xffffU) ||
		    (res->w1[i] != 0x0000U && res->w1[i] != 0xffffU))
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
		/* Stock 0x80413458 decodes big-endian 16-bit words. */
		res->w0[i] = ((u16)res->rx[i][0] << 8) | res->rx[i][1];
		res->w1[i] = ((u16)res->rx[i][2] << 8) | res->rx[i][3];
	}
	res->valid = true;
	return 0;
}

static int rtl9603d_dxs_run_identify(struct rtl9603d_dxs *d)
{
	u32 ip_val = 0U;
	unsigned int i;
	int ret;

	if (!rtl9603d_dxs_powered(d, &ip_val)) {
		dev_warn(d->dev, "VoIP SPI gated (ip_en_rst=0x%08x); run pcm_on first\n",
			 (u32)ip_val);
		return -ENOLINK;
	}

	rtl9603d_spi_hw_init(d);
	ret = rtl9603d_dxs_probe_mode(d, &d->framed, false);
	if (ret)
		return ret;

	if (rtl9603d_dxs_all_blank(&d->framed)) {
		ret = rtl9603d_dxs_probe_mode(d, &d->per_byte, true);
		if (ret)
			return ret;
	} else {
		memset(&d->per_byte, 0, sizeof(d->per_byte));
	}

	for (i = 0; i < RTL9603D_DXS_PROBE_COUNT; i++) {
		dev_info(d->dev, "DXS rd 0x%02x framed=%4ph w=%04x/%04x\n",
			 (unsigned int)rtl9603d_dxs_probe_regs[i],
			 d->framed.rx[i],
			 (unsigned int)d->framed.w0[i],
			 (unsigned int)d->framed.w1[i]);
	}
	if (d->per_byte.valid) {
		for (i = 0; i < RTL9603D_DXS_PROBE_COUNT; i++) {
			dev_info(d->dev, "DXS rd 0x%02x perbyte=%4ph w=%04x/%04x\n",
				 (unsigned int)rtl9603d_dxs_probe_regs[i],
				 d->per_byte.rx[i],
				 (unsigned int)d->per_byte.w0[i],
				 (unsigned int)d->per_byte.w1[i]);
		}
	}
	return 0;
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
		seq_printf(s, "  %s reg_0x%02x rx=%4ph w0=0x%04x w1=0x%04x\n",
			   label, (unsigned int)rtl9603d_dxs_probe_regs[i],
			   r->rx[i], (unsigned int)r->w0[i],
			   (unsigned int)r->w1[i]);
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
	seq_printf(s, "spi_inited=%u reset_pulsed=%u\n",
		   d->spi_inited, d->reset_pulsed);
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

static int rtl9603d_dxs_identify_show(struct seq_file *s, void *unused)
{
	return rtl9603d_dxs_status_show(s, unused);
}

static int rtl9603d_dxs_identify_open(struct inode *inode, struct file *file)
{
	return single_open(file, rtl9603d_dxs_identify_show, inode->i_private);
}

static ssize_t rtl9603d_dxs_identify_write(struct file *file,
					   const char __user *ubuf,
					   size_t count, loff_t *ppos)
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

	if (!sysfs_streq(buf, "1") && !sysfs_streq(buf, "identify"))
		return -EINVAL;

	mutex_lock(&d->lock);
	ret = rtl9603d_dxs_run_identify(d);
	mutex_unlock(&d->lock);
	return ret ?: (ssize_t)count;
}

static const struct file_operations rtl9603d_dxs_identify_fops = {
	.owner = THIS_MODULE,
	.open = rtl9603d_dxs_identify_open,
	.read = seq_read,
	.write = rtl9603d_dxs_identify_write,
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
	debugfs_create_file("identify", 0600, dir, d,
			    &rtl9603d_dxs_identify_fops);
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

	/* Strictly zero MMIO/regmap/GPIO writes at probe. */
	rtl9603d_dxs_debugfs_init(d);
	platform_set_drvdata(pdev, d);
	dev_info(dev, "read-only probe ok: ip_en_rst=0x%08x (no SPI writes)\n",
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
MODULE_DESCRIPTION("Realtek RTL9603CVD VoIP HW SPI (0x18009000) + read-only DUSLIC XS probe");
MODULE_LICENSE("GPL");
