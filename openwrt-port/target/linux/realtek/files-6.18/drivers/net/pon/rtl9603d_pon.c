// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9603CVD / RTL9601D-VD (chip id 0x96032000) PON bring-up driver.
 *
 * Phase 2b/2d support for DIGISOL DG-GR6011:
 *   - Keeps the optical transmitter strictly OFF by default (TX_DISABLE_OPTIC
 *     asserted, BURST_OE=0, FORCE_BEN=1/value=0).
 *   - Supports switching PON SerDes mode between EPON (SDS_CFG=0x0c, default)
 *     and GPON (SDS_CFG=0x08).
 *   - Allows setting any unicast EPON LLID[0] MAC address directly (no stock
 *     MAC_KEY lock) via debugfs.
 *   - Exposes live status, EPON register dump, EPON counters, CDR reset,
 *     and opt-in laser/reg_req controls in /sys/kernel/debug/rtl9603d-pon/.
 */

#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/jiffies.h>
#include <linux/mfd/syscon.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/pon.h>
#include <linux/regmap.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>

#include "rtl9603d-pon-regs.h"

static char *pon_mode = "epon";
module_param(pon_mode, charp, 0444);
MODULE_PARM_DESC(pon_mode, "Initial PON mode: epon (default) or gpon");

struct rtl9603d_pon {
	struct device *dev;
	struct mutex lock;
	struct regmap *switch_regmap;
	void __iomem *serdes;
	void __iomem *gpon;
	void __iomem *pbo;
	void __iomem *sysctl;
	phys_addr_t pbo_us_phys;
	phys_addr_t pbo_ds_phys;
	bool epon_mode;
	bool laser_on;
	bool pktbuf_on;
	bool gpon_awake;
	bool pbo_ready;
	u8 epon_mac[ETH_ALEN];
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

static inline void sds_keep_laser_off(struct rtl9603d_pon *p)
{
	u32 v;

	v = readl(p->serdes + RTL9603D_WSDS_ANA_00);
	v |= RTL9603D_WSDS_ANA_00_TX_DIS_OPTIC;
	writel(v, p->serdes + RTL9603D_WSDS_ANA_00);

	v = readl(p->serdes + RTL9603D_WSDS_DIG_18);
	v &= ~(RTL9603D_WSDS_DIG_18_BURST_OE |
	       RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE |
	       BIT(8));
	/* Force TX_DISABLE_OPTIC = 1 (CFG_FRC_TX_DISABLE_OPTIC = 2'b11). */
	v |= BIT(7) | BIT(6);
	writel(v, p->serdes + RTL9603D_WSDS_DIG_18);

	writel(RTL9603D_WSDS_FORCE_BEN_MODE, p->serdes + RTL9603D_WSDS_FORCE_BEN);
	p->laser_on = false;
}

static inline void sds_enable_laser(struct rtl9603d_pon *p)
{
	u32 v;

	writel(0, p->serdes + RTL9603D_WSDS_FORCE_BEN);

	v = readl(p->serdes + RTL9603D_WSDS_DIG_18);
	/* Keep TX_DISABLE_OPTIC_OE=1, BEN_OE=1, EPON LOS sel=1, force TX_DISABLE=0 (2'b10). */
	v &= ~(BIT(8) | BIT(6));
	v |= BIT(15) |
	     RTL9603D_WSDS_DIG_18_BURST_OE |
	     RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE |
	     BIT(7);
	writel(v, p->serdes + RTL9603D_WSDS_DIG_18);

	v = readl(p->serdes + RTL9603D_WSDS_ANA_00);
	v &= ~RTL9603D_WSDS_ANA_00_TX_DIS_OPTIC;
	writel(v, p->serdes + RTL9603D_WSDS_ANA_00);
	p->laser_on = true;
}

static void rtl9603d_epon_llid_mac_get(struct rtl9603d_pon *p, unsigned int idx,
				       u8 mac[ETH_ALEN], u16 *llid, bool *valid)
{
	u32 base = RTL9603D_EPON_LLID_ENTRY(idx);
	u32 w0 = 0, w1 = 0, w2 = 0;

	regmap_read(p->switch_regmap, base, &w0);
	regmap_read(p->switch_regmap, base + 4, &w1);
	regmap_read(p->switch_regmap, base + 8, &w2);

	if (mac) {
		mac[0] = (w0 >> 8) & 0xff;
		mac[1] = w0 & 0xff;
		mac[2] = (w1 >> 24) & 0xff;
		mac[3] = (w1 >> 16) & 0xff;
		mac[4] = (w1 >> 8) & 0xff;
		mac[5] = w1 & 0xff;
	}
	if (llid)
		*llid = w2 & RTL9603D_EPON_LLID_W2_LLID;
	if (valid)
		*valid = !!(w2 & RTL9603D_EPON_LLID_W2_VALID);
}

static int rtl9603d_epon_llid_mac_set(struct rtl9603d_pon *p, unsigned int idx,
				      const u8 mac[ETH_ALEN])
{
	u32 base = RTL9603D_EPON_LLID_ENTRY(idx);
	u32 w0 = 0, w1;

	if (idx >= RTL9603D_EPON_LLIDS || !is_valid_ether_addr(mac))
		return -EINVAL;

	regmap_read(p->switch_regmap, base, &w0);
	w0 = (w0 & ~RTL9603D_EPON_LLID_W0_MAC_HI) |
	     ((u32)mac[0] << 8) | mac[1];
	w1 = ((u32)mac[2] << 24) | ((u32)mac[3] << 16) |
	     ((u32)mac[4] << 8) | mac[5];

	regmap_write(p->switch_regmap, base, w0);
	regmap_write(p->switch_regmap, base + 4, w1);
	ether_addr_copy(p->epon_mac, mac);
	return 0;
}

static void rtl9603d_cdr_reset(struct rtl9603d_pon *p)
{
	u32 v;

	v = readl(p->serdes + RTL9603D_WSDS_DIG_1D);
	writel(v & ~RTL9603D_WSDS_DIG_1D_CDR_HOLD,
	       p->serdes + RTL9603D_WSDS_DIG_1D);
	usleep_range(1000, 1500);

	v = readl(p->serdes + RTL9603D_SDS_REG0);
	writel(v & ~RTL9603D_SDS_REG0_EN_RX, p->serdes + RTL9603D_SDS_REG0);
	usleep_range(10000, 12000);
	writel(v | RTL9603D_SDS_REG0_EN_RX, p->serdes + RTL9603D_SDS_REG0);
	usleep_range(1000, 1500);

	v = readl(p->serdes + RTL9603D_WSDS_DIG_1D);
	writel(v | RTL9603D_WSDS_DIG_1D_CDR_HOLD,
	       p->serdes + RTL9603D_WSDS_DIG_1D);
}

static void rtl9603d_sw_rmw(struct rtl9603d_pon *p, u32 off, u32 mask, u32 val)
{
	regmap_update_bits(p->switch_regmap, off, mask, val);
}

static void rtl9603d_sds_rmw(struct rtl9603d_pon *p, u32 off, u32 mask, u32 val)
{
	u32 v = readl(p->serdes + off);

	writel((v & ~mask) | (val & mask), p->serdes + off);
}

/*
 * Exact RTL9603CVD EPON SerDes bring-up extracted verbatim from the unit's
 * stock Linux-4.4.140 dal_rtl9603cvd_ponmac_mode_set(EPON) (0x801eaf08..
 * 0x801eb380) and cross-checked against rtk_reg_t + reglist-rtl9607c.csv.
 * Keeps TX_DISABLE_OPTIC / BURST_OE / FORCE_BEN strictly OFF.
 */
struct rtl9603d_reg_patch {
	u32 off;
	u32 mask;
	u32 val;
};

static const struct rtl9603d_reg_patch rtl9603d_epon_sds_init[] = {
	{ 0x0a4, 0x00010000, 0x00010000 }, /* WSDS_DIG_1D: CFG_SFT_RSTB_INF_TX=1 */
	{ 0x0a4, 0x00008000, 0x00000000 }, /* WSDS_DIG_1D: CFG_SFT_RSTB_INF_RX=0 */
	{ 0x0a4, 0x00008000, 0x00008000 }, /* WSDS_DIG_1D: CFG_SFT_RSTB_INF_RX=1 */
	{ 0x030, 0x00000010, 0x00000000 }, /* WSDS_DIG_00: CFG_FRC_125M_EN=0 */
};

static const struct rtl9603d_reg_patch rtl9603d_epon_sds_com[] = {
	{ 0x038, 0x00000400, 0x00000000 }, /* WSDS_DIG_02: REG_EN_PDOWN_BEN=0 */
	{ 0xc00, 0x00000800, 0x00000000 }, /* FIB_REG0 */
	{ 0x58c, 0x00002000, 0x00000000 }, /* SDS_ANA_COM_REG03 */
	{ 0x5a4, 0x00000010, 0x00000000 }, /* SDS_ANA_COM_REG09 */
	{ 0x5a4, 0x00000001, 0x00000001 }, /* SDS_ANA_COM_REG09 */
	{ 0x5c4, 0x0000fc00, 0x00003000 }, /* SDS_ANA_COM_REG17 (0x0c << 10) */
	{ 0x5d0, 0x00000f80, 0x00000d80 }, /* SDS_ANA_COM_REG20 (0x1b << 7) */
	{ 0x5d0, 0x0000000c, 0x0000000c }, /* SDS_ANA_COM_REG20 (0x3 << 2) */
	{ 0x5d4, 0x00003800, 0x00001000 }, /* SDS_ANA_COM_REG21 (0x2 << 11) */
	{ 0x5d4, 0x00000078, 0x00000020 }, /* SDS_ANA_COM_REG21 (0x4 << 3) */
	{ 0x5e8, 0x0000000c, 0x0000000c }, /* SDS_ANA_COM_REG26 (0x3 << 2) */
	{ 0x5ec, 0x00000078, 0x00000020 }, /* SDS_ANA_COM_REG27 (0x4 << 3) */
};

static const struct rtl9603d_reg_patch rtl9603d_epon_sds_post[] = {
	{ 0x030, 0x00000100, 0x00000000 }, /* WSDS_DIG_00: CFG_SFT_RSTB=0 */
	{ 0x030, 0x00000100, 0x00000100 }, /* WSDS_DIG_00: CFG_SFT_RSTB=1 */
	{ 0x804, 0x00000f00, 0x00000000 }, /* SDS_REG1 */
	{ 0x808, 0x00003000, 0x00001000 }, /* SDS_REG2: SP_FRC_IPG=1 */
	{ 0xa30, 0x00000007, 0x00000003 }, /* SDS_EXT_REG12: SEP_CFG_IPG_CNT=3 */
	{ 0xa18, 0x0000ffff, 0x00000043 }, /* SDS_EXT_REG6: SEP_CFG_FEC_MK_OPT */
	{ 0xa34, 0xffffffff, 0x00004e6a }, /* SDS_EXT_REG13 */
	{ 0xa3c, 0xffffffff, 0x00001562 }, /* SDS_EXT_REG15 (RTL9603CVD!) */
	{ 0xa40, 0xffffffff, 0x0000bd2a }, /* SDS_EXT_REG16 */
	{ 0x81c, 0xffffffff, 0x00004059 }, /* SDS_REG7 (RTL9603CVD!) */
	{ 0x034, 0xffffffff, 0x0000000c }, /* WSDS_DIG_01 = EPON */
};

static const struct rtl9603d_reg_patch rtl9603d_epon_mac_init[] = {
	{ 0x036000, 0x003f0000, 0x000c0000 }, /* EPON_FEC_CONFIG */
	{ 0x036014, 0x00008000, 0x00008000 }, /* EPON_DEBUG1 */
	{ 0x036028, 0x00000fff, 0x000008a0 }, /* LASER_ON_OFF_TIME (matches odi) */
	{ 0x036008, 0x01ffffff, 0x00e50004 }, /* EPON_ASIC_TIMING_ADJUST2 */
	{ 0x036004, 0x00ff0000, 0x00040000 }, /* EPON_ASIC_TIMING_ADJUST1 */
	{ 0x036000, 0x00008000, 0x00008000 }, /* EPON_FEC_CONFIG enable */
	{ 0x036038, 0x00000024, 0x00000024 }, /* EP_MISC */
	{ 0x036010, 0x000001fe, 0x00000008 }, /* EPON_RGSTR2 pending grants = 4 */
	{ 0x036014, 0x00003800, 0x00002000 }, /* EPON_DEBUG1 */
	{ 0x0360f8, 0x000000ff, 0x00000001 }, /* EPON_REG_ACK */
	{ 0x03609c, 0x00000005, 0x00000000 }, /* EPON_MPCP_CTR */
	{ 0x0360a4, 0x00000003, 0x00000001 }, /* EPON_DECRYP_CFG */
	{ 0x036034, 0x003f0000, 0x00030000 }, /* EPON_TIME_CTRL */
	{ 0x036120, 0xffffffff, 0x00000000 }, /* EPON_SCH_TIMING */
	{ 0x0360f0, 0x00000002, 0x00000000 }, /* EPON_MISC_CFG */
	{ 0x03613c, 0x00000002, 0x00000002 }, /* CLR_INVLD_LID_GN pulse */
	{ 0x03614c, 0xffffffff, 0x00000000 }, /* EPON_REG_BAK0 */
	{ 0x03613c, 0x00000002, 0x00000000 },
	{ 0x036188, 0x00010000, 0x00000000 }, /* EPON_ASIC_OPTI1 */
	{ 0x036014, 0x00010000, 0x00010000 }, /* EPON_DEBUG1 */
};

static void rtl9603d_epon_hw_init(struct rtl9603d_pon *p)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(rtl9603d_epon_sds_init); i++)
		rtl9603d_sds_rmw(p, rtl9603d_epon_sds_init[i].off,
				 rtl9603d_epon_sds_init[i].mask,
				 rtl9603d_epon_sds_init[i].val);

	/* Turn SerDes OFF while programming RTL9603CVD analog COM registers. */
	rtl9603d_sw_rmw(p, RTL9603D_SERDES_PON_CTRL,
			RTL9603D_SERDES_PON_CTRL_MODE,
			RTL9603D_SERDES_PON_CTRL_MODE_OFF);
	usleep_range(100, 200);

	for (i = 0; i < ARRAY_SIZE(rtl9603d_epon_sds_com); i++)
		rtl9603d_sds_rmw(p, rtl9603d_epon_sds_com[i].off,
				 rtl9603d_epon_sds_com[i].mask,
				 rtl9603d_epon_sds_com[i].val);

	/* Switch SDS_CFG to EPON (0x0c) and set SFP_REG_CTRL3 bit 10. */
	rtl9603d_sw_rmw(p, RTL9603D_SERDES_PON_CTRL,
			RTL9603D_SERDES_PON_CTRL_MODE,
			RTL9603D_SERDES_PON_CTRL_MODE_EPON);
	rtl9603d_sw_rmw(p, 0x0000e0, BIT(10), BIT(10));
	usleep_range(100, 200);

	for (i = 0; i < ARRAY_SIZE(rtl9603d_epon_sds_post); i++)
		rtl9603d_sds_rmw(p, rtl9603d_epon_sds_post[i].off,
				 rtl9603d_epon_sds_post[i].mask,
				 rtl9603d_epon_sds_post[i].val);

	/* Pulse WSDS_DIG_00 bit 9 around EPON MAC init (mirrors stock modeset). */
	rtl9603d_sds_rmw(p, RTL9603D_WSDS_DIG_00, RTL9603D_WSDS_DIG_00_RX_RSTB, 0);
	usleep_range(100, 200);
	for (i = 0; i < ARRAY_SIZE(rtl9603d_epon_mac_init); i++)
		rtl9603d_sw_rmw(p, rtl9603d_epon_mac_init[i].off,
				rtl9603d_epon_mac_init[i].mask,
				rtl9603d_epon_mac_init[i].val);
	rtl9603d_sds_rmw(p, RTL9603D_WSDS_DIG_00,
			 RTL9603D_WSDS_DIG_00_RX_RSTB,
			 RTL9603D_WSDS_DIG_00_RX_RSTB);
	/* Keep laser strictly OFF after SerDes/MAC init. */
	sds_keep_laser_off(p);
	dev_info(p->dev, "RTL9603CVD EPON SerDes+MAC init applied (laser OFF)\n");
}

static int rtl9603d_apply_mode(struct rtl9603d_pon *p, bool epon)
{
	u32 v;
	int err;

	/* Always drop the laser before changing SerDes mode. */
	sds_keep_laser_off(p);

	regmap_update_bits(p->switch_regmap, RTL9603D_SERDES_PON_CTRL,
			   RTL9603D_SERDES_PON_CTRL_MODE,
			   epon ? RTL9603D_SERDES_PON_CTRL_MODE_EPON :
				  RTL9603D_SERDES_PON_CTRL_MODE_GPON);
	udelay(100);
	sds_keep_laser_off(p);

	p->epon_mode = epon;
	if (epon) {
		p->gpon_awake = false;
		rtl9603d_epon_hw_init(p);
		return 0;
	}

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
		dev_warn(p->dev, "GPON reset did not complete (ctrl=0x%08x)\n", v);

	p->gpon_rev = readl(p->gpon + RTL9603D_GPON_REVISION);
	p->gpon_selftest = readl(p->gpon + RTL9603D_GPON_MEM_SELFTEST);
	p->post_onu_ctrl = readl(p->gpon + RTL9603D_ONU_CTRL);
	p->post_ds_los = readl(p->gpon + RTL9603D_GTC_DS_LOS);
	p->gpon_awake = (p->post_onu_ctrl != RTL9603D_GPON_NO_RESPONSE);
	return 0;
}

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
	u32 rx_state;

	if (p->epon_mode) {
		rx_state = readl(p->serdes + RTL9603D_SDS_EXT_REG29);
		st->type = PON_TYPE_EPON;
		st->onu_state = PON_ONU_STATE_O1;
		st->onu_id = -1;
		st->have_alarms = true;
		st->alarms = (rx_state & RTL9603D_SDS_EXT_REG29_SIGNAL) ?
			     0 : PON_ALARM_LOS;
		return 0;
	}

	if (!p->gpon_awake)
		return -ENODEV;

	{
		u32 onu_ctrl = readl(p->gpon + RTL9603D_ONU_CTRL);
		u32 ds_los = readl(p->gpon + RTL9603D_GTC_DS_LOS);

		st->type = PON_TYPE_GPON;
		st->onu_state = onu_ctrl & 0xf;
		if (st->onu_state < PON_ONU_STATE_O1 ||
		    st->onu_state > PON_ONU_STATE_O7)
			st->onu_state = PON_ONU_STATE_O1;
		st->onu_id = ((onu_ctrl >> 8) & 0xff) == 0xff ?
			     -1 : (int)((onu_ctrl >> 8) & 0xff);
		st->have_alarms = true;
		st->alarms = (ds_los & BIT(8)) ? PON_ALARM_LOS : 0;
	}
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

static int rtl9603d_epon_status_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pon *p = s->private;
	u32 pon_ctrl = 0, fec = 0, rg1 = 0, rg2 = 0, intr = 0;
	u32 sync_t = 0, laser_t = 0, local_t = 0, drift = 0, err2 = 0;
	u32 disc = 0, fec_c = 0, fec_u = 0, crc8 = 0;
	u32 reg_ack = 0, reg_req = 0, rpt = 0, gate = 0;
	u32 ana00, dig18, fben, rx;
	unsigned int i;

	regmap_read(p->switch_regmap, RTL9603D_SERDES_PON_CTRL, &pon_ctrl);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CTRL, &fec);
	regmap_read(p->switch_regmap, RTL9603D_EPON_RGSTR1, &rg1);
	regmap_read(p->switch_regmap, RTL9603D_EPON_RGSTR2, &rg2);
	regmap_read(p->switch_regmap, RTL9603D_EPON_INTR, &intr);
	regmap_read(p->switch_regmap, RTL9603D_EPON_SYNC_TIME, &sync_t);
	regmap_read(p->switch_regmap, RTL9603D_EPON_LASER_TIME, &laser_t);
	regmap_read(p->switch_regmap, RTL9603D_EPON_LOCAL_TIME, &local_t);
	regmap_read(p->switch_regmap, RTL9603D_EPON_DRIFT_DBG, &drift);
	regmap_read(p->switch_regmap, RTL9603D_EPON_ERR2, &err2);

	regmap_read(p->switch_regmap, RTL9603D_EPON_CNT_MPCP_RX_DISC, &disc);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CNT_FEC_CORR, &fec_c);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CNT_FEC_UNCORR, &fec_u);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CNT_CRC8_ERR, &crc8);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CNT_TX_REG_ACK, &reg_ack);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CNT_TX_REPORT, &rpt);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CNT_RX_GATE, &gate);
	regmap_read(p->switch_regmap, RTL9603D_EPON_CNT_TX_REG_REQ, &reg_req);

	ana00 = readl(p->serdes + RTL9603D_WSDS_ANA_00);
	dig18 = readl(p->serdes + RTL9603D_WSDS_DIG_18);
	fben = readl(p->serdes + RTL9603D_WSDS_FORCE_BEN);
	rx = readl(p->serdes + RTL9603D_SDS_EXT_REG29);

	seq_printf(s, "mode %s\n", p->epon_mode ? "epon" : "gpon");
	seq_printf(s, "sds_cfg 0x%08x (mode=0x%02lx)\n", pon_ctrl,
		   (unsigned long)(pon_ctrl & RTL9603D_SERDES_PON_CTRL_MODE));
	seq_printf(s, "laser %u (tx_dis_optic=%u burst_oe=%u dig18=0x%08x force_ben=0x%08x)\n",
		   p->laser_on,
		   !!(ana00 & RTL9603D_WSDS_ANA_00_TX_DIS_OPTIC),
		   !!(dig18 & RTL9603D_WSDS_DIG_18_BURST_OE), dig18, fben);
	seq_printf(s, "signal_detect %u\n", !!(rx & RTL9603D_SDS_EXT_REG29_SIGNAL));
	seq_printf(s, "rx_sync %u\n", !!(rx & RTL9603D_SDS_EXT_REG29_SYNC_BIT));
	seq_printf(s, "rx_sync_bit9 %u\n", !!(rx & RTL9603D_SDS_EXT_REG29_SYNC));
	seq_printf(s, "rx_state 0x%08x\n", rx);

	for (i = 0; i < RTL9603D_EPON_LLIDS; i++) {
		u8 mac[ETH_ALEN];
		u16 llid;
		bool valid;

		rtl9603d_epon_llid_mac_get(p, i, mac, &llid, &valid);
		seq_printf(s, "llid %u valid %u llid 0x%04x mac %pM\n",
			   i, valid, llid, mac);
	}

	seq_printf(s, "fec_cfg 0x%08x\n", fec);
	seq_printf(s, "rgstr1 0x%08x rgstr2 0x%08x intr 0x%08x\n", rg1, rg2, intr);
	seq_printf(s, "local_time 0x%08x sync_time 0x%08x laser_time 0x%08x\n",
		   local_t, sync_t, laser_t);
	seq_printf(s, "drift_dbg 0x%08x err2 0x%08x\n", drift, err2);
	seq_printf(s, "cnt_032e80 disc=%u fec_corr=%u fec_uncorr=%u crc8=%u\n",
		   disc, fec_c, fec_u, crc8);
	seq_printf(s, "cnt_032ea8 reg_ack=%u rpt0=%u gate0=%u reg_req=%u\n",
		   reg_ack, rpt, gate, reg_req);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_epon_status);

static ssize_t rtl9603d_mode_read(struct file *file, char __user *ubuf,
				  size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;
	const char *s = p->epon_mode ? "epon\n" : "gpon\n";

	return simple_read_from_buffer(ubuf, count, ppos, s, strlen(s));
}

static ssize_t rtl9603d_mode_write(struct file *file, const char __user *ubuf,
				   size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;
	char buf[16];
	int err;

	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	mutex_lock(&p->lock);
	if (sysfs_streq(buf, "epon"))
		err = rtl9603d_apply_mode(p, true);
	else if (sysfs_streq(buf, "gpon"))
		err = rtl9603d_apply_mode(p, false);
	else
		err = -EINVAL;
	mutex_unlock(&p->lock);

	return err ?: count;
}

static const struct file_operations rtl9603d_mode_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = rtl9603d_mode_read,
	.write = rtl9603d_mode_write,
	.llseek = default_llseek,
};

static ssize_t rtl9603d_epon_mac_read(struct file *file, char __user *ubuf,
				      size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;
	u8 mac[ETH_ALEN];
	char buf[24];
	int len;

	rtl9603d_epon_llid_mac_get(p, 0, mac, NULL, NULL);
	len = scnprintf(buf, sizeof(buf), "%pM\n", mac);
	return simple_read_from_buffer(ubuf, count, ppos, buf, len);
}

static ssize_t rtl9603d_epon_mac_write(struct file *file,
				       const char __user *ubuf,
				       size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;
	char buf[32], hex[13];
	u8 mac[ETH_ALEN];
	size_t i, j = 0;
	int err;

	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	for (i = 0; buf[i] && j < 12; i++) {
		if (buf[i] == ':' || buf[i] == '-' || buf[i] == '\n' ||
		    buf[i] == '\r' || buf[i] == ' ')
			continue;
		hex[j++] = buf[i];
	}
	if (j != 12)
		return -EINVAL;
	hex[12] = '\0';
	if (hex2bin(mac, hex, ETH_ALEN))
		return -EINVAL;

	mutex_lock(&p->lock);
	err = rtl9603d_epon_llid_mac_set(p, 0, mac);
	mutex_unlock(&p->lock);
	if (!err)
		dev_info(p->dev, "EPON LLID0 MAC set to %pM (no MAC_KEY lock)\n", mac);
	return err ?: count;
}

static const struct file_operations rtl9603d_epon_mac_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = rtl9603d_epon_mac_read,
	.write = rtl9603d_epon_mac_write,
	.llseek = default_llseek,
};

static ssize_t rtl9603d_laser_read(struct file *file, char __user *ubuf,
				   size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;
	const char *s = p->laser_on ? "1\n" : "0\n";

	return simple_read_from_buffer(ubuf, count, ppos, s, strlen(s));
}

static ssize_t rtl9603d_laser_write(struct file *file, const char __user *ubuf,
				    size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;
	char buf[16];

	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	mutex_lock(&p->lock);
	if (sysfs_streq(buf, "0") || sysfs_streq(buf, "off")) {
		sds_keep_laser_off(p);
		dev_info(p->dev, "optical laser OFF\n");
	} else if (sysfs_streq(buf, "enable")) {
		sds_enable_laser(p);
		dev_warn(p->dev, "optical laser ENABLED explicitly (ensure fiber attached!)\n");
	} else {
		mutex_unlock(&p->lock);
		return -EINVAL;
	}
	mutex_unlock(&p->lock);
	return count;
}

static const struct file_operations rtl9603d_laser_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = rtl9603d_laser_read,
	.write = rtl9603d_laser_write,
	.llseek = default_llseek,
};

static ssize_t rtl9603d_cdr_reset_write(struct file *file,
					const char __user *ubuf,
					size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;

	mutex_lock(&p->lock);
	rtl9603d_cdr_reset(p);
	mutex_unlock(&p->lock);
	return count;
}

static int rtl9603d_serdes_show(struct seq_file *s, void *unused)
{
	struct rtl9603d_pon *p = s->private;
	static const u32 offs[] = {
		0x000, 0x030, 0x034, 0x038, 0x03c, 0x090, 0x0a4, 0x0e4,
		0x4c0, 0x500, 0x508, 0x584, 0x58c, 0x5a4, 0x5ac, 0x5b0,
		0x5c4, 0x5d0, 0x5d4, 0x5d8, 0x5e8, 0x5ec,
		0x780, 0x784, 0x788, 0x78c, 0x790, 0x794, 0x798,
		0x800, 0x804, 0x808, 0x81c,
		0xa18, 0xa1c, 0xa30, 0xa34, 0xa3c, 0xa40, 0xa74, 0xc00,
	};
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(offs); i++)
		seq_printf(s, "0x%03x: 0x%08x\n", offs[i],
			   readl(p->serdes + offs[i]));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rtl9603d_serdes);

static ssize_t rtl9603d_epon_init_write(struct file *file,
					const char __user *ubuf,
					size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;

	mutex_lock(&p->lock);
	rtl9603d_epon_hw_init(p);
	mutex_unlock(&p->lock);
	return count;
}

static ssize_t rtl9603d_txdis_write(struct file *file, const char __user *ubuf,
				    size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;
	char buf[16];
	u32 v;

	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	mutex_lock(&p->lock);
	v = readl(p->serdes + RTL9603D_WSDS_DIG_18);
	if (sysfs_streq(buf, "force0")) {
		v = (v & ~(BIT(8) | BIT(6))) | BIT(7) |
		    RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE;
	} else if (sysfs_streq(buf, "force0_inv")) {
		v = (v & ~BIT(6)) | BIT(8) | BIT(7) |
		    RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE;
	} else if (sysfs_streq(buf, "force1")) {
		v = (v & ~BIT(8)) | BIT(7) | BIT(6) |
		    RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE;
	} else if (sysfs_streq(buf, "auto")) {
		v &= ~(BIT(8) | BIT(7) | BIT(6) |
		       RTL9603D_WSDS_DIG_18_TX_DIS_OPTIC_OE);
	} else {
		mutex_unlock(&p->lock);
		return -EINVAL;
	}
	writel(v, p->serdes + RTL9603D_WSDS_DIG_18);
	mutex_unlock(&p->lock);
	return count;
}

static const struct file_operations rtl9603d_txdis_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.write = rtl9603d_txdis_write,
	.llseek = noop_llseek,
};

static const struct file_operations rtl9603d_epon_init_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.write = rtl9603d_epon_init_write,
	.llseek = noop_llseek,
};

static const struct file_operations rtl9603d_cdr_reset_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.write = rtl9603d_cdr_reset_write,
	.llseek = noop_llseek,
};

static ssize_t rtl9603d_reg_req_write(struct file *file,
				      const char __user *ubuf,
				      size_t count, loff_t *ppos)
{
	struct rtl9603d_pon *p = file->private_data;
	u32 v = 0;

	mutex_lock(&p->lock);
	if (!p->epon_mode || !p->laser_on) {
		mutex_unlock(&p->lock);
		return -ENOLINK;
	}

	regmap_update_bits(p->switch_regmap, RTL9603D_EPON_RGSTR1, 0x7, 0);
	regmap_read(p->switch_regmap, RTL9603D_EPON_RGSTR2, &v);
	regmap_write(p->switch_regmap, RTL9603D_EPON_RGSTR2, v & ~BIT(0));
	regmap_update_bits(p->switch_regmap, RTL9603D_EPON_RDM_SEED,
			   0xffff, (u32)(jiffies & 0xffff));
	regmap_update_bits(p->switch_regmap, RTL9603D_EPON_DEBUG1, BIT(13), 0);
	regmap_update_bits(p->switch_regmap, RTL9603D_EPON_DEBUG1, BIT(13), BIT(13));
	regmap_update_bits(p->switch_regmap, RTL9603D_EPON_REG_BAK0, BIT(1), BIT(1));
	regmap_update_bits(p->switch_regmap, RTL9603D_EPON_REG_BAK0, BIT(1), 0);
	regmap_read(p->switch_regmap, RTL9603D_EPON_RGSTR2, &v);
	regmap_write(p->switch_regmap, RTL9603D_EPON_RGSTR2, v | BIT(0));
	mutex_unlock(&p->lock);
	return count;
}

static const struct file_operations rtl9603d_reg_req_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.write = rtl9603d_reg_req_write,
	.llseek = noop_llseek,
};

static int rtl9603d_omci_tx(struct pon_omci_port *port, struct sk_buff *skb)
{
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

	writel(0x00000003, p->pbo + RTL9603D_PBO_US_CTRL);
	writel((readl(p->pbo + RTL9603D_PBO_DS_CTRL) & ~BIT(2)) | BIT(0),
	       p->pbo + RTL9603D_PBO_DS_CTRL);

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

	seq_printf(s, "mode:              %s\n", p->epon_mode ? "epon" : "gpon");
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
	if (!p->epon_mode) {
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
	}
	seq_printf(s, "epon_ctrl_0x00:    0x%08x\n", epon_ctrl);
	seq_printf(s, "pbo_reserved_mem:  us=0x%pa ds=0x%pa\n",
		   &p->pbo_us_phys, &p->pbo_ds_phys);

	if (p->pktbuf_on && p->pbo) {
		seq_printf(s, "pbo_us_stat:       0x%08x (init_done=%u)\n",
			   readl(p->pbo + RTL9603D_PBO_US_STAT),
			   !!(readl(p->pbo + RTL9603D_PBO_US_STAT) &
			      RTL9603D_PBO_STAT_INIT_DONE));
		seq_printf(s, "pbo_ds_stat:       0x%08x (init_done=%u)\n",
			   readl(p->pbo + RTL9603D_PBO_DS_STAT),
			   !!(readl(p->pbo + RTL9603D_PBO_DS_STAT) &
			      RTL9603D_PBO_STAT_INIT_DONE));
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
	bool want_epon = strcmp(pon_mode, "gpon") != 0;
	u32 block_en;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = dev;
	mutex_init(&p->lock);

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

	/* Guarantee optical transmitter remains strictly disabled at boot. */
	sds_keep_laser_off(p);

	block_en = readl(p->sysctl + RTL9603D_SYSCTL_BLOCK_EN);
	p->pktbuf_on = !!(block_en & RTL9603D_SYSCTL_BLOCK_EN_PKTBUF);
	p->pre_onu_ctrl = readl(p->gpon + RTL9603D_ONU_CTRL);
	p->pre_ds_los = readl(p->gpon + RTL9603D_GTC_DS_LOS);

	rtl9603d_apply_mode(p, want_epon);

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
		 "rtl9603d-pon: mode=%s awake=%u pbo=%u omci=%u pondev=%u (laser OFF)\n",
		 p->epon_mode ? "epon" : "gpon",
		 p->gpon_awake, p->pbo_ready, !!p->omci, !!p->pondev);

	if (IS_ENABLED(CONFIG_DEBUG_FS)) {
		p->dbg_dir = debugfs_create_dir("rtl9603d-pon", NULL);
		if (!IS_ERR_OR_NULL(p->dbg_dir)) {
			debugfs_create_file("status", 0444, p->dbg_dir, p,
					    &rtl9603d_pon_status_fops);
			debugfs_create_file("epon", 0444, p->dbg_dir, p,
					    &rtl9603d_pon_epon_fops);
			debugfs_create_file("epon_status", 0444, p->dbg_dir, p,
					    &rtl9603d_epon_status_fops);
			debugfs_create_file("mode", 0600, p->dbg_dir, p,
					    &rtl9603d_mode_fops);
			debugfs_create_file("epon_mac", 0600, p->dbg_dir, p,
					    &rtl9603d_epon_mac_fops);
			debugfs_create_file("laser", 0600, p->dbg_dir, p,
					    &rtl9603d_laser_fops);
			debugfs_create_file("epon_cdr_reset", 0200, p->dbg_dir, p,
					    &rtl9603d_cdr_reset_fops);
			debugfs_create_file("epon_init", 0200, p->dbg_dir, p,
					    &rtl9603d_epon_init_fops);
			debugfs_create_file("tx_dis", 0200, p->dbg_dir, p,
					    &rtl9603d_txdis_fops);
			debugfs_create_file("serdes", 0444, p->dbg_dir, p,
					    &rtl9603d_serdes_fops);
			debugfs_create_file("epon_reg_req", 0200, p->dbg_dir, p,
					    &rtl9603d_reg_req_fops);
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

MODULE_DESCRIPTION("Realtek RTL9603CVD/RTL9601D-VD PON bring-up driver");
MODULE_LICENSE("GPL");
