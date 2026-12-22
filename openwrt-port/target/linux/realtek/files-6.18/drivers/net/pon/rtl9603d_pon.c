// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9603CVD / RTL9601D-VD (chip id 0x96032000) PON bring-up probe.
 *
 * Step 2a of the DIGISOL DG-GR6011 Phase 2 port:
 *   - Keeps the optical transmitter strictly OFF (TX_DISABLE_OPTIC asserted,
 *     BURST_OE=0, BEN_OE=0, FORCE_BEN=1/value=0).
 *   - Verifies SYSCTL_BLOCK_EN_PKTBUF before touching 0x1bf0xxxx.
 *   - Switches the PON SerDes mode to GPON (SDS_CFG 0x000200 = 0x08), triggers
 *     GPON_RESET_CTRL (0x70000c), and verifies GTC registers exit the
 *     0xca0eca0f no-response sentinel cleanly.
 *   - Reads PBO US/DS, SerDes, GPON, and EPON state into read-only debugfs.
 */

#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mfd/syscon.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/pon.h>
#include <linux/regmap.h>
#include <linux/seq_file.h>

#include "rtl9603d-pon-regs.h"

struct rtl9603d_pon {
	struct device *dev;
	struct regmap *switch_regmap;
	void __iomem *serdes;
	void __iomem *gpon;
	void __iomem *pbo;
	void __iomem *sysctl;
	phys_addr_t pbo_us_phys;
	phys_addr_t pbo_ds_phys;
	bool pktbuf_on;
	bool gpon_awake;
	bool pbo_ready;
	u32 pre_onu_ctrl;
	u32 pre_ds_los;
	u32 post_onu_ctrl;
	u32 post_ds_los;
	u32 gpon_rev;
	u32 gpon_selftest;
	struct pon_omci_port *omci;
	struct pon_device *pondev;
	struct dentry *dbg_dir;
};

static bool rtl9603d_owns_netdev(struct pon_device *pon,
				 const struct net_device *dev)
{
	return false;
}

static int rtl9603d_gem_add(struct pon_device *pon,
			    const struct pon_gem_config *cfg,
			    unsigned int *flow,
			    struct netlink_ext_ack *extack)
{
	return -EOPNOTSUPP;
}

static void rtl9603d_gem_del(struct pon_device *pon, unsigned int flow)
{
}

static int rtl9603d_gem_xmit(struct pon_device *pon, struct sk_buff *skb)
{
	kfree_skb(skb);
	return NET_XMIT_DROP;
}

static int rtl9603d_dev_status(struct pon_device *pon,
			       struct pon_dev_status *st)
{
	struct rtl9603d_pon *p = pon_device_get_drvdata(pon);
	u32 onu_ctrl, ds_los;

	if (!p->gpon_awake)
		return -ENODEV;

	onu_ctrl = readl(p->gpon + RTL9603D_ONU_CTRL);
	ds_los = readl(p->gpon + RTL9603D_GTC_DS_LOS);

	st->type = PON_TYPE_GPON;
	st->onu_state = onu_ctrl & 0xf;
	if (st->onu_state < PON_ONU_STATE_O1 ||
	    st->onu_state > PON_ONU_STATE_O7)
		st->onu_state = PON_ONU_STATE_O1;
	st->onu_id = ((onu_ctrl >> 8) & 0xff) == 0xff ?
		     -1 : (int)((onu_ctrl >> 8) & 0xff);
	st->have_alarms = true;
	st->alarms = (ds_los & BIT(8)) ? PON_ALARM_LOS : 0;
	return 0;
}

static const struct pon_device_ops rtl9603d_pon_ops = {
	.owns_netdev	= rtl9603d_owns_netdev,
	.gem_add	= rtl9603d_gem_add,
	.gem_del	= rtl9603d_gem_del,
	.gem_xmit	= rtl9603d_gem_xmit,
	.dev_status	= rtl9603d_dev_status,
};

static int rtl9603d_pon_epon_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pon *p = s->private;
	unsigned int off;
	u32 v;

	for (off = 0; off <= 0x1b4; off += 4) {
		if (!regmap_read(p->switch_regmap,
				 RTL9603D_EPON_CTRL + off, &v))
			seq_printf(s, "0x%06x: 0x%08x\n",
				   RTL9603D_EPON_CTRL + off, v);
	}
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_pon_epon);

static int rtl9603d_omci_tx(struct pon_omci_port *port, struct sk_buff *skb)
{
	/* Laser stays strictly OFF until fiber/OLT bring-up is wired (Phase 2c). */
	kfree_skb(skb);
	return -ENOLINK;
}

static const struct pon_omci_port_ops rtl9603d_omci_ops = {
	.tx = rtl9603d_omci_tx,
};

static int rtl9603d_pbo_init(struct rtl9603d_pon *p)
{
	u32 us_stat, ds_stat;
	int err_us, err_ds;

	if (!p->pktbuf_on || !p->pbo || !p->pbo_us_phys || !p->pbo_ds_phys)
		return -ENODEV;

	writel((u32)p->pbo_us_phys, p->pbo + RTL9603D_PBO_US_DRAM_BASE);
	writel((u32)p->pbo_ds_phys, p->pbo + RTL9603D_PBO_DS_DRAM_BASE);

	/* Enable GPON framing + RX_STOP_EN on US, EN on both halves. */
	writel(0x00000003, p->pbo + RTL9603D_PBO_US_CTRL);
	writel((readl(p->pbo + RTL9603D_PBO_DS_CTRL) & ~BIT(2)) | BIT(0),
	       p->pbo + RTL9603D_PBO_DS_CTRL);

	/* Start US/DS PBO DMA engines (burst sel0, early TX, GMII RX/TX en). */
	writel(0x90101070, p->pbo + RTL9603D_PBO_US_DMA_CTRL);
	writel(0x90081070, p->pbo + RTL9603D_PBO_DS_DMA_CTRL);

	err_us = readl_poll_timeout(p->pbo + RTL9603D_PBO_US_STAT, us_stat,
				    us_stat & RTL9603D_PBO_STAT_INIT_DONE,
				    50, 50000);
	err_ds = readl_poll_timeout(p->pbo + RTL9603D_PBO_DS_STAT, ds_stat,
				    ds_stat & RTL9603D_PBO_STAT_INIT_DONE,
				    50, 50000);

	if (err_us || err_ds) {
		dev_warn(p->dev, "PBO init timeout: us=0x%08x ds=0x%08x\n",
			 us_stat, ds_stat);
		return err_us ?: err_ds;
	}

	p->pbo_ready = true;
	return 0;
}

static inline void sds_keep_laser_off(struct rtl9603d_pon *p)
{
	u32 v;

	v = readl(p->serdes + RTL9603D_WSDS_ANA_00);
	v |= RTL9603D_WSDS_ANA_00_TX_DIS_OPTIC;
	writel(v, p->serdes + RTL9603D_WSDS_ANA_00);

	v = readl(p->serdes + RTL9603D_WSDS_DIG_18);
	v &= ~(RTL9603D_WSDS_DIG_18_BURST_OE |
	       RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE);
	writel(v, p->serdes + RTL9603D_WSDS_DIG_18);

	writel(RTL9603D_WSDS_FORCE_BEN_MODE, p->serdes + RTL9603D_WSDS_FORCE_BEN);
}

static int rtl9603d_pon_status_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pon *p = s->private;
	u32 soc_state = 0, block_en = 0, pon_ctrl = 0, epon_ctrl = 0;

	if (p->sysctl) {
		soc_state = readl(p->sysctl + RTL9603D_SYSCTL_SOC_STATE);
		block_en = readl(p->sysctl + RTL9603D_SYSCTL_BLOCK_EN);
	}
	regmap_read(p->switch_regmap, RTL9603D_SERDES_PON_CTRL, &pon_ctrl);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CTRL, &epon_ctrl);

	seq_printf(s, "sysctl_soc_state:  0x%08x (ready=%u)\n",
		   soc_state, !!(soc_state & RTL9603D_SYSCTL_SOC_STATE_READY));
	seq_printf(s, "sysctl_block_en:   0x%08x (pktbuf=%u)\n",
		   block_en, !!(block_en & RTL9603D_SYSCTL_BLOCK_EN_PKTBUF));
	seq_printf(s, "serdes_pon_ctrl:   0x%08x (mode=0x%02lx)\n",
		   pon_ctrl, (unsigned long)(pon_ctrl & RTL9603D_SERDES_PON_CTRL_MODE));

	seq_printf(s, "wsds_ana_00:       0x%08x (tx_dis_optic=%u)\n",
		   readl(p->serdes + RTL9603D_WSDS_ANA_00),
		   !!(readl(p->serdes + RTL9603D_WSDS_ANA_00) &
		      RTL9603D_WSDS_ANA_00_TX_DIS_OPTIC));
	seq_printf(s, "wsds_dig_00:       0x%08x\n",
		   readl(p->serdes + RTL9603D_WSDS_DIG_00));
	seq_printf(s, "wsds_dig_02:       0x%08x\n",
		   readl(p->serdes + RTL9603D_WSDS_DIG_02));
	seq_printf(s, "wsds_dig_18:       0x%08x (burst_oe=%u tx_dis_oe=%u)\n",
		   readl(p->serdes + RTL9603D_WSDS_DIG_18),
		   !!(readl(p->serdes + RTL9603D_WSDS_DIG_18) &
		      RTL9603D_WSDS_DIG_18_BURST_OE),
		   !!(readl(p->serdes + RTL9603D_WSDS_DIG_18) &
		      RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE));
	seq_printf(s, "wsds_force_ben:    0x%08x\n",
		   readl(p->serdes + RTL9603D_WSDS_FORCE_BEN));
	seq_printf(s, "sds_wdig_reg16:    0x%08x\n",
		   readl(p->serdes + RTL9603D_SDS_WDIG_REG16));
	seq_printf(s, "sds_ext_reg29:     0x%08x (sync=%u signal=%u)\n",
		   readl(p->serdes + RTL9603D_SDS_EXT_REG29),
		   !!(readl(p->serdes + RTL9603D_SDS_EXT_REG29) &
		      RTL9603D_SDS_EXT_REG29_SYNC),
		   !!(readl(p->serdes + RTL9603D_SDS_EXT_REG29) &
		      RTL9603D_SDS_EXT_REG29_SIGNAL));

	seq_printf(s, "gpon_awake:        %u\n", p->gpon_awake);
	seq_printf(s, "gpon_pre:          onu_ctrl=0x%08x ds_los=0x%08x\n",
		   p->pre_onu_ctrl, p->pre_ds_los);
	seq_printf(s, "gpon_reset_ctrl:   0x%08x\n",
		   readl(p->gpon + RTL9603D_GPON_RESET_CTRL));
	seq_printf(s, "gpon_revision:     0x%08x\n",
		   readl(p->gpon + RTL9603D_GPON_REVISION));
	seq_printf(s, "gpon_selftest:     0x%08x\n",
		   readl(p->gpon + RTL9603D_GPON_MEM_SELFTEST));
	seq_printf(s, "gpon_onu_ctrl:     0x%08x\n",
		   readl(p->gpon + RTL9603D_ONU_CTRL));
	seq_printf(s, "gpon_ds_los:       0x%08x\n",
		   readl(p->gpon + RTL9603D_GTC_DS_LOS));
	seq_printf(s, "gpon_superframe:   0x%08x\n",
		   readl(p->gpon + RTL9603D_GTC_DS_SUPERFRAME));
	seq_printf(s, "gpon_us_ctrl:      0x%08x\n",
		   readl(p->gpon + RTL9603D_GTC_US_CTRL));
	seq_printf(s, "epon_ctrl_0x00:    0x%08x\n", epon_ctrl);
	seq_printf(s, "pbo_reserved_mem:  us=0x%pa ds=0x%pa\n",
		   &p->pbo_us_phys, &p->pbo_ds_phys);

	if (p->pktbuf_on && p->pbo) {
		seq_printf(s, "pbo_us_ctrl:       0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_US_CTRL));
		seq_printf(s, "pbo_us_stat:       0x%08x (init_done=%u)\n",
			   readl(p->pbo + RTL9603D_PBO_US_STAT),
			   !!(readl(p->pbo + RTL9603D_PBO_US_STAT) &
			      RTL9603D_PBO_STAT_INIT_DONE));
		seq_printf(s, "pbo_us_dram_base:  0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_US_DRAM_BASE));
		seq_printf(s, "pbo_us_pool_cfg:   0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_US_POOL_CFG));
		seq_printf(s, "pbo_us_pool_used:  0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_US_POOL_USED));
		seq_printf(s, "pbo_us_dma_ctrl:   0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_US_DMA_CTRL));
		seq_printf(s, "pbo_ds_ctrl:       0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_DS_CTRL));
		seq_printf(s, "pbo_ds_stat:       0x%08x (init_done=%u)\n",
			   readl(p->pbo + RTL9603D_PBO_DS_STAT),
			   !!(readl(p->pbo + RTL9603D_PBO_DS_STAT) &
			      RTL9603D_PBO_STAT_INIT_DONE));
		seq_printf(s, "pbo_ds_dram_base:  0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_DS_DRAM_BASE));
		seq_printf(s, "pbo_ds_pool_cfg:   0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_DS_POOL_CFG));
		seq_printf(s, "pbo_ds_pool_used:  0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_DS_POOL_USED));
		seq_printf(s, "pbo_ds_dma_ctrl:   0x%08x\n",
			   readl(p->pbo + RTL9603D_PBO_DS_DMA_CTRL));
	} else {
		seq_puts(s, "pbo:               gated off (skipped safely)\n");
	}

	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_pon_status);

static int rtl9603d_pon_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct rtl9603d_pon *p;
	struct resource res;
	u32 block_en, v;
	int err;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = dev;

	p->switch_regmap = syscon_regmap_lookup_by_phandle(np, "realtek,switch");
	if (IS_ERR(p->switch_regmap))
		return dev_err_probe(dev, PTR_ERR(p->switch_regmap),
				     "failed to get switch syscon\n");

	p->serdes = devm_platform_ioremap_resource_byname(pdev, "serdes");
	if (IS_ERR(p->serdes))
		return PTR_ERR(p->serdes);

	p->gpon = devm_platform_ioremap_resource_byname(pdev, "gpon");
	if (IS_ERR(p->gpon))
		return PTR_ERR(p->gpon);

	p->pbo = devm_platform_ioremap_resource_byname(pdev, "pbo");
	if (IS_ERR(p->pbo))
		return PTR_ERR(p->pbo);

	p->sysctl = devm_ioremap(dev, 0x18000000, 0x700);
	if (!p->sysctl)
		return -ENOMEM;

	if (!of_reserved_mem_region_to_resource_byname(np, "pbo-us", &res))
		p->pbo_us_phys = res.start;
	if (!of_reserved_mem_region_to_resource_byname(np, "pbo-ds", &res))
		p->pbo_ds_phys = res.start;

	/* Guarantee optical transmitter remains strictly disabled. */
	sds_keep_laser_off(p);

	block_en = readl(p->sysctl + RTL9603D_SYSCTL_BLOCK_EN);
	p->pktbuf_on = !!(block_en & RTL9603D_SYSCTL_BLOCK_EN_PKTBUF);

	p->pre_onu_ctrl = readl(p->gpon + RTL9603D_ONU_CTRL);
	p->pre_ds_los = readl(p->gpon + RTL9603D_GTC_DS_LOS);

	/* Switch PON SerDes to GPON mode and release GPON MAC reset. */
	regmap_update_bits(p->switch_regmap, RTL9603D_SERDES_PON_CTRL,
			   RTL9603D_SERDES_PON_CTRL_MODE,
			   RTL9603D_SERDES_PON_CTRL_MODE_GPON);
	udelay(100);
	sds_keep_laser_off(p);

	writel(readl(p->gpon + RTL9603D_GPON_RESET_CTRL) |
	       RTL9603D_GPON_RESET_CTRL_TRIGGER,
	       p->gpon + RTL9603D_GPON_RESET_CTRL);
	writel(readl(p->gpon + RTL9603D_GPON_RESET_CTRL) &
	       ~RTL9603D_GPON_RESET_CTRL_TRIGGER,
	       p->gpon + RTL9603D_GPON_RESET_CTRL);

	err = readl_poll_timeout(p->gpon + RTL9603D_GPON_RESET_CTRL, v,
				 v & RTL9603D_GPON_RESET_CTRL_DONE,
				 100, 20000);
	if (err)
		dev_warn(dev, "GPON reset did not complete (ctrl=0x%08x)\n", v);

	p->gpon_rev = readl(p->gpon + RTL9603D_GPON_REVISION);
	p->gpon_selftest = readl(p->gpon + RTL9603D_GPON_MEM_SELFTEST);
	p->post_onu_ctrl = readl(p->gpon + RTL9603D_ONU_CTRL);
	p->post_ds_los = readl(p->gpon + RTL9603D_GTC_DS_LOS);
	p->gpon_awake = (p->post_onu_ctrl != RTL9603D_GPON_NO_RESPONSE);

	if (p->pktbuf_on)
		rtl9603d_pbo_init(p);

	p->omci = pon_omci_port_create(dev, &rtl9603d_omci_ops, p);
	if (IS_ERR(p->omci)) {
		dev_warn(dev, "pon_omci_port_create failed: %pe\n", p->omci);
		p->omci = NULL;
	}

	p->pondev = pon_device_register(dev, &rtl9603d_pon_ops, 64, 8, 8, p);
	if (IS_ERR(p->pondev)) {
		dev_warn(dev, "pon_device_register failed: %pe\n", p->pondev);
		p->pondev = NULL;
	}

	dev_info(dev,
		 "rtl9603d-pon: awake=%u pbo=%u omci=%u pondev=%u rev=0x%08x selftest=0x%08x onu=0x%08x->0x%08x los=0x%08x (laser OFF)\n",
		 p->gpon_awake, p->pbo_ready, !!p->omci, !!p->pondev,
		 p->gpon_rev, p->gpon_selftest, p->pre_onu_ctrl,
		 p->post_onu_ctrl, p->post_ds_los);

	if (IS_ENABLED(CONFIG_DEBUG_FS)) {
		p->dbg_dir = debugfs_create_dir("rtl9603d-pon", NULL);
		if (!IS_ERR_OR_NULL(p->dbg_dir)) {
			debugfs_create_file("status", 0444, p->dbg_dir, p,
					    &rtl9603d_pon_status_fops);
			debugfs_create_file("epon", 0444, p->dbg_dir, p,
					    &rtl9603d_pon_epon_fops);
		}
	}

	platform_set_drvdata(pdev, p);
	return 0;
}

static void rtl9603d_pon_remove(struct platform_device *pdev)
{
	struct rtl9603d_pon *p = platform_get_drvdata(pdev);

	debugfs_remove_recursive(p->dbg_dir);
	if (p->pondev)
		pon_device_unregister(p->pondev);
	if (p->omci)
		pon_omci_port_remove(p->omci);
	sds_keep_laser_off(p);
}

static const struct of_device_id rtl9603d_pon_of_match[] = {
	{ .compatible = "realtek,rtl9603d-pon" },
	{}
};
MODULE_DEVICE_TABLE(of, rtl9603d_pon_of_match);

static struct platform_driver rtl9603d_pon_driver = {
	.probe	= rtl9603d_pon_probe,
	.remove	= rtl9603d_pon_remove,
	.driver	= {
		.name		= "rtl9603d-pon",
		.of_match_table	= rtl9603d_pon_of_match,
	},
};
module_platform_driver(rtl9603d_pon_driver);

MODULE_DESCRIPTION("Realtek RTL9603CVD/RTL9601D-VD PON bring-up probe");
MODULE_LICENSE("GPL");
