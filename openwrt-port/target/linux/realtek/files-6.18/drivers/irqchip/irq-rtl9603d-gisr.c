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
#include <linux/cpuhotplug.h>
#include <linux/cpumask.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqchip.h>
#include <linux/irqchip/chained_irq.h>
#include <linux/irqdomain.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/smp.h>
#include <linux/spinlock.h>
#include <asm/mipsregs.h>

#define RTL9603D_NUM_IRQS		64
#define RTL9603D_NUM_VPES		2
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
static u32 gisr_enabled[2];
static u8 gisr_target_cpu[RTL9603D_NUM_IRQS];

static void gisr_update_hw_locked(irq_hw_number_t hw)
{
	unsigned int bank = hw >> 5;
	u32 reg_off = bank ? RTL9603D_GIMR1 : RTL9603D_GIMR0;
	u32 cascade = bank ? 0 : RTL9603D_CASCADE_MASK;
	u32 bit = BIT(hw & 31);
	bool en = !!(gisr_enabled[bank] & bit);
	u32 target = gisr_target_cpu[hw];
	u32 v0, v1;

	v0 = __raw_readl(gisr_base + reg_off) & ~bit;
	v1 = __raw_readl(gisr_base + RTL9603D_VPE1_OFFSET + reg_off) & ~bit;
	if (en) {
		if (target)
			v1 |= bit;
		else
			v0 |= bit;
	}
	__raw_writel(v0 | cascade, gisr_base + reg_off);
	__raw_writel(v1 | cascade, gisr_base + RTL9603D_VPE1_OFFSET + reg_off);
}

static void rtl9603d_gisr_mask(struct irq_data *d)
{
	irq_hw_number_t hw = irqd_to_hwirq(d);
	unsigned int bank = hw >> 5;
	u32 bit = BIT(hw & 31);
	unsigned long flags;

	if (hw == RTL9603D_SRC_PERIPHERAL || hw == RTL9603D_SRC_TMO)
		return;

	raw_spin_lock_irqsave(&gisr_lock, flags);
	gisr_enabled[bank] &= ~bit;
	gisr_update_hw_locked(hw);
	raw_spin_unlock_irqrestore(&gisr_lock, flags);
}

static void rtl9603d_gisr_unmask(struct irq_data *d)
{
	irq_hw_number_t hw = irqd_to_hwirq(d);
	unsigned int bank = hw >> 5;
	u32 bit = BIT(hw & 31);
	unsigned long flags;

	raw_spin_lock_irqsave(&gisr_lock, flags);
	gisr_enabled[bank] |= bit;
	gisr_update_hw_locked(hw);
	raw_spin_unlock_irqrestore(&gisr_lock, flags);
}

#ifdef CONFIG_SMP
static int rtl9603d_gisr_set_affinity(struct irq_data *d,
				      const struct cpumask *mask_val,
				      bool force)
{
	irq_hw_number_t hw = irqd_to_hwirq(d);
	unsigned long flags;
	unsigned int cpu;

	if (hw == RTL9603D_SRC_PERIPHERAL || hw == RTL9603D_SRC_TMO)
		return -EINVAL;

	cpu = cpumask_first_and(mask_val, cpu_online_mask);
	if (cpu >= nr_cpu_ids) {
		if (!force)
			return -EINVAL;
		cpu = cpumask_first(mask_val);
	}
	if (cpu >= RTL9603D_NUM_VPES)
		return -EINVAL;

	raw_spin_lock_irqsave(&gisr_lock, flags);
	gisr_target_cpu[hw] = cpu;
	gisr_update_hw_locked(hw);
	raw_spin_unlock_irqrestore(&gisr_lock, flags);

	irq_data_update_effective_affinity(d, cpumask_of(cpu));
	return IRQ_SET_MASK_OK_DONE;
}
#endif

static struct irq_chip rtl9603d_gisr_chip = {
	.name			= "rtl9603d-gisr",
	.irq_mask		= rtl9603d_gisr_mask,
	.irq_unmask		= rtl9603d_gisr_unmask,
#ifdef CONFIG_SMP
	.irq_set_affinity	= rtl9603d_gisr_set_affinity,
#endif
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
	void __iomem *base = gisr_base +
		(smp_processor_id() ? RTL9603D_VPE1_OFFSET : 0);
	u32 pend0, pend1;

	chained_irq_enter(chip, desc);

	pend0 = __raw_readl(base + RTL9603D_GISR0) &
		__raw_readl(base + RTL9603D_GIMR0) &
		~RTL9603D_CASCADE_MASK;
	pend1 = __raw_readl(base + RTL9603D_GISR1) &
		__raw_readl(base + RTL9603D_GIMR1);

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

static int rtl9603d_gisr_starting_cpu(unsigned int cpu)
{
	set_c0_status(STATUSF_IP2);
	return 0;
}

static int __init rtl9603d_gisr_of_init(struct device_node *node,
					struct device_node *parent)
{
	int parent_irq, err;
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

	/* Keep all sources masked except bank-1 cascade bits on both VPEs. */
	__raw_writel(RTL9603D_CASCADE_MASK, gisr_base + RTL9603D_GIMR0);
	__raw_writel(0, gisr_base + RTL9603D_GIMR1);
	__raw_writel(RTL9603D_CASCADE_MASK,
		     gisr_base + RTL9603D_VPE1_OFFSET + RTL9603D_GIMR0);
	__raw_writel(0, gisr_base + RTL9603D_VPE1_OFFSET + RTL9603D_GIMR1);

	for (i = 0; i < RTL9603D_IRR_COUNT; i++) {
		__raw_writel(RTL9603D_IRR_ROUTE_IP2,
			     gisr_base + RTL9603D_IRR0 + i * 4);
		__raw_writel(RTL9603D_IRR_ROUTE_IP2,
			     gisr_base + RTL9603D_VPE1_OFFSET +
			     RTL9603D_IRR0 + i * 4);
	}

	gisr_domain = irq_domain_create_linear(of_fwnode_handle(node),
					       RTL9603D_NUM_IRQS,
					       &rtl9603d_gisr_domain_ops, NULL);
	if (!gisr_domain) {
		pr_err("rtl9603d-gisr: failed to create IRQ domain\n");
		iounmap(gisr_base);
		return -ENOMEM;
	}

	irq_set_chained_handler(parent_irq, rtl9603d_gisr_handler);

	err = cpuhp_setup_state_nocalls(CPUHP_AP_IRQ_MIPS_GIC_STARTING,
					"irqchip/rtl9603d-gisr:starting",
					rtl9603d_gisr_starting_cpu, NULL);
	if (err)
		pr_warn("rtl9603d-gisr: cpuhp setup failed: %d\n", err);

	pr_info("rtl9603d-gisr: initialized 64 IRQs (2 VPEs) on parent IRQ %d\n",
		parent_irq);

	return 0;
}
IRQCHIP_DECLARE(rtl9603d_gisr, "realtek,rtl9603d-gisr", rtl9603d_gisr_of_init);
