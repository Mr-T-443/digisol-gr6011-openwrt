// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9603D / RTL9601D-VD 64-source GISR/GIMR interrupt controller.
 *
 * Unlike RTL9607C, RTL9603D (chip id 0x96032000) has no MIPS CM or GIC. It uses
 * two per-VPE register banks at 0x18003000 (VPE0) and 0x18003040 (VPE1):
 *   +0x00 GIMR0 (sources 0..31 mask)
 *   +0x04 GIMR1 (sources 32..63 mask)
 *   +0x08 GISR0 (sources 0..31 status)
 *   +0x0c GISR1 (sources 32..63 status)
 *   +0x10..+0x28 IRR0..IRR6 (4-bit CPU IP routing nibbles)
 *
 * Sources 12 (PERIPHERAL) and 31 (TMO) in bank 0 act as cascade summary bits
 * for bank 1 (sources 32..63) and must remain unmasked. All sources are routed
 * to the parent CPU line (IP2) so GIMR0/GIMR1 alone control masking.
 */

#include <linux/bitops.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqchip.h>
#include <linux/irqchip/chained_irq.h>
#include <linux/irqdomain.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/spinlock.h>

#ifdef CONFIG_MIPS
#include <asm/mipsregs.h>
#endif

#define RTL9603D_NUM_IRQS		64
#define RTL9603D_SRC_PERIPHERAL		12
#define RTL9603D_SRC_TMO		31
#define RTL9603D_CASCADE_MASK		(BIT(RTL9603D_SRC_PERIPHERAL) | \
					 BIT(RTL9603D_SRC_TMO))

#define RTL9603D_VPE1_OFFSET		0x40

#define RTL9603D_GIMR0			0x00
#define RTL9603D_GIMR1			0x04
#define RTL9603D_GISR0			0x08
#define RTL9603D_GISR1			0x0c
#define RTL9603D_IRR0			0x10
#define RTL9603D_IRR_COUNT		7
/*
 * Empirically verified on live RTL9603D / RTL9601D-VD (0x96032000):
 * IRR routing nibbles are 1-indexed relative to HW0 (CP0 IP2):
 *   RS=1 -> CP0 Cause bit 10 (IP2 / cpuintc <2>)
 *   RS=2 -> CP0 Cause bit 11 (IP3 / cpuintc <3>)
 *   ...
 *   RS=6 -> CP0 Cause bit 15 (IP7 / cpuintc <7>)
 * RS=7 must NEVER be used (causes reset/fault).
 */
#define RTL9603D_IRR_ROUTE_IP2		0x11111111u

static void __iomem *gisr_base;
static struct irq_domain *gisr_domain;
static DEFINE_RAW_SPINLOCK(gisr_lock);

static unsigned int dbg_unmask_cnt;
static unsigned int dbg_dispatch_cnt;

static inline u32 gisr_reg_mask(irq_hw_number_t hw)
{
	return (hw < 32) ? RTL9603D_GIMR0 : RTL9603D_GIMR1;
}

static void rtl9603d_gisr_mask(struct irq_data *d)
{
	irq_hw_number_t hw = irqd_to_hwirq(d);
	void __iomem *reg = gisr_base + gisr_reg_mask(hw);
	u32 bit = BIT(hw & 31);
	unsigned long flags;
	u32 val;

	if (hw == RTL9603D_SRC_PERIPHERAL || hw == RTL9603D_SRC_TMO)
		return;

	raw_spin_lock_irqsave(&gisr_lock, flags);
	val = __raw_readl(reg) & ~bit;
	if (hw < 32)
		val |= RTL9603D_CASCADE_MASK;
	__raw_writel(val, reg);
	raw_spin_unlock_irqrestore(&gisr_lock, flags);
}

static void rtl9603d_gisr_unmask(struct irq_data *d)
{
	irq_hw_number_t hw = irqd_to_hwirq(d);
	void __iomem *reg = gisr_base + gisr_reg_mask(hw);
	u32 bit = BIT(hw & 31);
	unsigned long flags;
	u32 val;

	raw_spin_lock_irqsave(&gisr_lock, flags);
	val = __raw_readl(reg) | bit;
	if (hw < 32)
		val |= RTL9603D_CASCADE_MASK;
	__raw_writel(val, reg);
	raw_spin_unlock_irqrestore(&gisr_lock, flags);

	if (dbg_unmask_cnt < 10) {
		dbg_unmask_cnt++;
		pr_info("rtl9603d-gisr: unmask hw=%lu GIMR=%08x/%08x GISR=%08x/%08x\n",
			hw,
			__raw_readl(gisr_base + RTL9603D_GIMR0),
			__raw_readl(gisr_base + RTL9603D_GIMR1),
			__raw_readl(gisr_base + RTL9603D_GISR0),
			__raw_readl(gisr_base + RTL9603D_GISR1));
	}
}

static struct irq_chip rtl9603d_gisr_chip = {
	.name		= "rtl9603d-gisr",
	.irq_mask	= rtl9603d_gisr_mask,
	.irq_unmask	= rtl9603d_gisr_unmask,
};

static int rtl9603d_gisr_map(struct irq_domain *d, unsigned int virq,
			     irq_hw_number_t hw)
{
	irq_set_chip_and_handler(virq, &rtl9603d_gisr_chip, handle_level_irq);
	return 0;
}

static const struct irq_domain_ops rtl9603d_gisr_domain_ops = {
	.map	= rtl9603d_gisr_map,
	.xlate	= irq_domain_xlate_onecell,
};

static void rtl9603d_gisr_handler(struct irq_desc *desc)
{
	struct irq_chip *chip = irq_desc_get_chip(desc);
	u32 pend0, pend1;

	chained_irq_enter(chip, desc);

	pend0 = __raw_readl(gisr_base + RTL9603D_GISR0) &
		__raw_readl(gisr_base + RTL9603D_GIMR0) &
		~RTL9603D_CASCADE_MASK;
	pend1 = __raw_readl(gisr_base + RTL9603D_GISR1) &
		__raw_readl(gisr_base + RTL9603D_GIMR1);

	if (dbg_dispatch_cnt < 6) {
		dbg_dispatch_cnt++;
		pr_info("rtl9603d-gisr: irq #%u pend=%08x/%08x GISR=%08x/%08x\n",
			dbg_dispatch_cnt, pend0, pend1,
			__raw_readl(gisr_base + RTL9603D_GISR0),
			__raw_readl(gisr_base + RTL9603D_GISR1));
	}

	while (pend0) {
		unsigned int hw = __ffs(pend0);

		pend0 &= ~BIT(hw);
		generic_handle_domain_irq(gisr_domain, hw);
	}

	while (pend1) {
		unsigned int hw = __ffs(pend1);

		pend1 &= ~BIT(hw);
		generic_handle_domain_irq(gisr_domain, 32 + hw);
	}

	chained_irq_exit(chip, desc);
}

static int __init rtl9603d_gisr_of_init(struct device_node *node,
					struct device_node *parent)
{
	int parent_irq;
	unsigned int i;

	gisr_base = of_iomap(node, 0);
	if (!gisr_base) {
		pr_err("rtl9603d-gisr: failed to map registers\n");
		return -ENOMEM;
	}

	parent_irq = irq_of_parse_and_map(node, 0);
	if (parent_irq <= 0) {
		pr_err("rtl9603d-gisr: failed to map parent IRQ\n");
		iounmap(gisr_base);
		return -EINVAL;
	}

	/* Keep all sources masked except bank-1 cascade bits; silence VPE1. */
	__raw_writel(RTL9603D_CASCADE_MASK, gisr_base + RTL9603D_GIMR0);
	__raw_writel(0, gisr_base + RTL9603D_GIMR1);
	__raw_writel(0, gisr_base + RTL9603D_VPE1_OFFSET + RTL9603D_GIMR0);
	__raw_writel(0, gisr_base + RTL9603D_VPE1_OFFSET + RTL9603D_GIMR1);

	for (i = 0; i < RTL9603D_IRR_COUNT; i++)
		__raw_writel(RTL9603D_IRR_ROUTE_IP2,
			     gisr_base + RTL9603D_IRR0 + i * 4);

	gisr_domain = irq_domain_create_linear(of_fwnode_handle(node),
					       RTL9603D_NUM_IRQS,
					       &rtl9603d_gisr_domain_ops, NULL);
	if (!gisr_domain) {
		pr_err("rtl9603d-gisr: failed to create IRQ domain\n");
		iounmap(gisr_base);
		return -ENOMEM;
	}

	irq_set_chained_handler(parent_irq, rtl9603d_gisr_handler);

#ifdef CONFIG_MIPS
	pr_info("rtl9603d-gisr: 64 IRQs on parent %d GIMR=%08x/%08x IRR4=%08x ST=%08x CA=%08x\n",
		parent_irq,
		__raw_readl(gisr_base + RTL9603D_GIMR0),
		__raw_readl(gisr_base + RTL9603D_GIMR1),
		__raw_readl(gisr_base + RTL9603D_IRR0 + 4 * 4),
		read_c0_status(), read_c0_cause());
#else
	pr_info("rtl9603d-gisr: initialized 64 IRQs on parent IRQ %d\n",
		parent_irq);
#endif

	return 0;
}
IRQCHIP_DECLARE(rtl9603d_gisr, "realtek,rtl9603d-gisr", rtl9603d_gisr_of_init);
