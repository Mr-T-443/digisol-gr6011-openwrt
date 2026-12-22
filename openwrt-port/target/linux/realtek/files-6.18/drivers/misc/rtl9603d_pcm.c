// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9603CVD / RTL9601D-VD (chip id 0x96032000) PCM controller skeleton.
 *
 * Clean-room Phase 3 prep driver for the DIGISOL DG-GR6011 FXS port
 * (MaxLinear DUSLIC XS / PEF32001 over standard PCM, GISR IRQ 17).
 *
 * Safety contract (Round 2 blockers resolved read-only):
 *   - Strictly READ-ONLY at probe and remove: zero MMIO writes, zero regmap
 *     writes, zero GPIO toggles, zero IRQ registration, zero DMA allocations.
 *   - Blocker A (SDS_CFG 0x1b000200): read-only telemetry only. Never write
 *     CFG_SDS_MODE=0x04 (stock aipc_module_voip_clock(0)) because it clobbers
 *     active EPON (0x0c) / GPON (0x08) optical mode.
 *   - Blocker B (reset GPIO): never touch global GPIO 35 (gpio1-3 = led_power).
 *     Stock active SLIC reset is global GPIO 5 (gpio0-5); keep unrequested
 *     until PCB continuity is verified live.
 *   - Blocker C (IO_MODE_EN 0x1b023014): RTL9603CVD uses bits [14:13] -> BIT(14)
 *     (0x4000), disjoint from BIT(12) (i2c_mst1 / GN25L95). Future active RMW
 *     must strictly use regmap_update_bits() on GENMASK(14, 13) only.
 *   - Never embed vendor blobs. Future active bring-up loads user-extracted
 *     "dxs/fw_dxs-2.1.3.bin" (optional PRAM patch) and "dxs/IBB12_R600.BIN"
 *     (required IBB12 BBD coefficients) via request_firmware().
 */

#include <linux/build_bug.h>
#include <linux/debugfs.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/seq_file.h>

#define RTL9603D_PCM_MMIO_SPAN		0x100U
#define RTL9603D_PCM_MAX_REG_OFFSET	0xe0U

/* Switch syscon registers (base 0x1b000000, read-only in skeleton). */
#define RTL9603D_SW_SDS_CFG		0x00200U
#define RTL9603D_SW_SDS_MODE_MASK	0x1fU
#define RTL9603D_SW_SDS_MODE_FIBER_1G	0x04U
#define RTL9603D_SW_SDS_MODE_GPON	0x08U
#define RTL9603D_SW_SDS_MODE_EPON	0x0cU
#define RTL9603D_SW_SDS_MODE_OFF	0x1fU

#define RTL9603D_SW_IO_MODE_EN		0x23014U
#define RTL9603D_SW_IO_MODE_I2C_MST1	BIT(12)
#define RTL9603D_SW_IO_MODE_SLIC_9603D	BIT(14)
#define RTL9603D_SW_IO_MODE_9603D_MASK	(BIT(14) | BIT(13))
#define RTL9603D_SW_IO_MODE_SLIC_ZSI	BIT(16)
#define RTL9603D_SW_IO_MODE_SLIC_PCM	BIT(17)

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

static_assert(ARRAY_SIZE(rtl9603d_pcm_reg_table) == RTL9603D_PCM_DUMP_COUNT,
	      "PCM register table count mismatch");
static_assert((RTL9603D_SW_IO_MODE_9603D_MASK & RTL9603D_SW_IO_MODE_I2C_MST1) == 0U,
	      "RTL9603CVD SLIC IO_MODE_EN mask must not overlap I2C_MST1 bit 12");

struct rtl9603d_pcm {
	struct device *dev;
	void __iomem *base;
	resource_size_t span;
	struct regmap *switch_regmap;
	struct dentry *dbg_dir;
	int irq;
	bool has_switch_snap;
	u32 io_mode_en_boot;
	u32 sds_cfg_boot;
	u32 boot_regs[RTL9603D_PCM_DUMP_COUNT];
};

static inline u32 rtl9603d_pcm_read(const struct rtl9603d_pcm *pcm, u16 offset)
{
	return readl((const u8 __iomem *)pcm->base + offset);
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
	u32 io_val = 0U;
	u32 sds_val = 0U;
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
	if (ret) {
		pcm->has_switch_snap = false;
		return ret;
	}

	ret = regmap_read(rm, RTL9603D_SW_SDS_CFG, &sds_val);
	if (ret) {
		pcm->has_switch_snap = false;
		return ret;
	}

	pcm->io_mode_en_boot = io_val;
	pcm->sds_cfg_boot = sds_val;
	pcm->has_switch_snap = true;
	return 0;
}

static void rtl9603d_pcm_snapshot_regs(struct rtl9603d_pcm *pcm)
{
	size_t i;

	for (i = 0; i < ARRAY_SIZE(rtl9603d_pcm_reg_table); i++) {
		u16 off = rtl9603d_pcm_reg_table[i].offset;

		if (off + sizeof(u32) > pcm->span)
			continue;
		pcm->boot_regs[i] = rtl9603d_pcm_read(pcm, off);
	}
}

static int rtl9603d_pcm_regs_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pcm *pcm = s->private;
	size_t i;

	seq_puts(s, "offset name          boot       live\n");
	for (i = 0; i < ARRAY_SIZE(rtl9603d_pcm_reg_table); i++) {
		u16 off = rtl9603d_pcm_reg_table[i].offset;
		u32 live = 0U;

		if (off + sizeof(u32) > pcm->span)
			continue;
		live = rtl9603d_pcm_read(pcm, off);
		seq_printf(s, "0x%02x   %-12s  0x%08x 0x%08x\n",
			   off, rtl9603d_pcm_reg_table[i].name,
			   pcm->boot_regs[i], live);
	}

	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_pcm_regs);

static void rtl9603d_pcm_show_switch_status(struct seq_file *s,
					    const struct rtl9603d_pcm *pcm)
{
	u32 io_live = 0U;
	u32 sds_live = 0U;
	int ret;

	if (!pcm->has_switch_snap || !pcm->switch_regmap) {
		seq_puts(s, "switch_syscon=unavailable\n");
		return;
	}

	ret = regmap_read(pcm->switch_regmap, RTL9603D_SW_IO_MODE_EN, &io_live);
	if (ret) {
		seq_printf(s, "io_mode_en=read_err(%d)\n", ret);
		return;
	}

	ret = regmap_read(pcm->switch_regmap, RTL9603D_SW_SDS_CFG, &sds_live);
	if (ret) {
		seq_printf(s, "sds_cfg=read_err(%d)\n", ret);
		return;
	}

	seq_printf(s, "io_mode_en_boot=0x%08x\n", pcm->io_mode_en_boot);
	seq_printf(s, "io_mode_en_live=0x%08x\n", io_live);
	seq_printf(s, "i2c_mst1_bit12=%u\n",
		   !!(io_live & RTL9603D_SW_IO_MODE_I2C_MST1));
	seq_printf(s, "slic_9603d_bit14=%u\n",
		   !!(io_live & RTL9603D_SW_IO_MODE_SLIC_9603D));
	seq_printf(s, "slic_9603d_bit13=%u\n", !!(io_live & BIT(13)));
	seq_printf(s, "slic_zsi_bit16=%u\n",
		   !!(io_live & RTL9603D_SW_IO_MODE_SLIC_ZSI));
	seq_printf(s, "slic_pcm_bit17=%u\n",
		   !!(io_live & RTL9603D_SW_IO_MODE_SLIC_PCM));
	seq_printf(s, "sds_cfg_boot=0x%08x (%s)\n", pcm->sds_cfg_boot,
		   rtl9603d_pcm_sds_mode_name(pcm->sds_cfg_boot));
	seq_printf(s, "sds_cfg_live=0x%08x (%s)\n", sds_live,
		   rtl9603d_pcm_sds_mode_name(sds_live));
}

static int rtl9603d_pcm_status_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pcm *pcm = s->private;

	seq_puts(s, "mode=read-only-skeleton\n");
	seq_printf(s, "mmio_span=0x%zx\n", (size_t)pcm->span);
	seq_printf(s, "irq=%d (unrequested)\n", pcm->irq);
	seq_puts(s, "reset_gpio_expected=gpio0-5 (unrequested; never gpio1-3)\n");
	seq_puts(s, "fw_patch=dxs/fw_dxs-2.1.3.bin (not loaded)\n");
	seq_puts(s, "fw_bbd=dxs/IBB12_R600.BIN (not loaded)\n");
	rtl9603d_pcm_show_switch_status(s, pcm);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_pcm_status);

static void rtl9603d_pcm_debugfs_init(struct rtl9603d_pcm *pcm)
{
	struct dentry *dir;

	dir = debugfs_create_dir("rtl9603d-pcm", NULL);
	if (IS_ERR_OR_NULL(dir))
		return;

	pcm->dbg_dir = dir;
	debugfs_create_file("regs", 0444, dir, pcm, &rtl9603d_pcm_regs_fops);
	debugfs_create_file("status", 0444, dir, pcm,
			    &rtl9603d_pcm_status_fops);
}

static int rtl9603d_pcm_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rtl9603d_pcm *pcm;
	struct resource *res;
	int ret;

	pcm = devm_kzalloc(dev, sizeof(*pcm), GFP_KERNEL);
	if (!pcm)
		return -ENOMEM;

	pcm->dev = dev;
	pcm->base = devm_platform_get_and_ioremap_resource(pdev, 0, &res);
	if (IS_ERR(pcm->base))
		return PTR_ERR(pcm->base);

	pcm->span = resource_size(res);
	if (pcm->span < RTL9603D_PCM_MAX_REG_OFFSET + sizeof(u32)) {
		dev_err(dev, "MMIO window too small: %pa\n", &pcm->span);
		return -EINVAL;
	}

	pcm->irq = platform_get_irq_optional(pdev, 0);
	if (pcm->irq < 0 && pcm->irq != -ENXIO)
		return dev_err_probe(dev, pcm->irq, "failed to get PCM IRQ\n");

	ret = rtl9603d_pcm_read_switch_snap(pcm);
	if (ret)
		dev_warn(dev, "switch syscon read failed: %d\n", ret);

	/* Read-only snapshot only; never write PCMCR/PCMIMR/SDS_CFG/GPIO. */
	rtl9603d_pcm_snapshot_regs(pcm);
	rtl9603d_pcm_debugfs_init(pcm);
	platform_set_drvdata(pdev, pcm);

	dev_info(dev,
		 "read-only probe complete: span=0x%zx irq=%d PCMCR=0x%08x\n",
		 (size_t)pcm->span, pcm->irq, pcm->boot_regs[0]);
	return 0;
}

static void rtl9603d_pcm_remove(struct platform_device *pdev)
{
	struct rtl9603d_pcm *pcm = platform_get_drvdata(pdev);

	debugfs_remove_recursive(pcm->dbg_dir);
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
MODULE_DESCRIPTION("Realtek RTL9603CVD PCM controller read-only skeleton");
MODULE_LICENSE("GPL");
