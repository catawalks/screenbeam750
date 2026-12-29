// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter" MISC block interrupt status register.
 *
 * The UARTs, I2C, GPIO, RTC, IR and CEC interrupts of the MISC block are
 * OR-ed onto one CPU interrupt line. MIS_ISR latches which source fired;
 * a bit is cleared by writing it as 1 with bit 0 (write_data) clear. There
 * is no enable register here: each source is enabled in its own block, so
 * masking at this level is not possible.
 *
 * reg: MIS_UMSK_ISR (+0), MIS_ISR (+4)
 */
#include <linux/bits.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqchip.h>
#include <linux/irqchip/chained_irq.h>
#include <linux/irqdomain.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/printk.h>

#define MIS_ISR		0x4
/* bit 0 is write_data; the timer bits are acknowledged by the timer driver */
#define MIS_ISR_IGNORE	(BIT(0) | BIT(6) | BIT(7) | BIT(8))

static void __iomem *mis_base;
static struct irq_domain *mis_domain;

static void rtd1185_misc_eoi(struct irq_data *d)
{
	writel(BIT(d->hwirq), mis_base + MIS_ISR);
}

static void rtd1185_misc_nop(struct irq_data *d)
{
}

static struct irq_chip rtd1185_misc_chip = {
	.name		= "MISC",
	.irq_eoi	= rtd1185_misc_eoi,
	.irq_mask	= rtd1185_misc_nop,
	.irq_unmask	= rtd1185_misc_nop,
};

static void rtd1185_misc_handle(struct irq_desc *desc)
{
	struct irq_chip *chip = irq_desc_get_chip(desc);
	unsigned long pending;
	unsigned int bit;

	chained_irq_enter(chip, desc);

	pending = readl(mis_base + MIS_ISR) & ~MIS_ISR_IGNORE;
	for_each_set_bit(bit, &pending, 32) {
		if (generic_handle_domain_irq(mis_domain, bit)) {
			/* nobody asked for this source: drop the latch */
			writel(BIT(bit), mis_base + MIS_ISR);
			pr_warn_ratelimited("rtd1185-misc: unclaimed source %u\n",
					    bit);
		}
	}

	chained_irq_exit(chip, desc);
}

static int rtd1185_misc_map(struct irq_domain *d, unsigned int virq,
			    irq_hw_number_t hw)
{
	irq_set_chip_and_handler(virq, &rtd1185_misc_chip, handle_fasteoi_irq);

	return 0;
}

static const struct irq_domain_ops rtd1185_misc_domain_ops = {
	.map	= rtd1185_misc_map,
	.xlate	= irq_domain_xlate_onecell,
};

static int __init rtd1185_misc_init(struct device_node *np,
				    struct device_node *parent)
{
	int irq;

	mis_base = of_iomap(np, 0);
	if (!mis_base)
		return -ENXIO;

	irq = irq_of_parse_and_map(np, 0);
	if (!irq)
		return -EINVAL;

	mis_domain = irq_domain_create_linear(of_fwnode_handle(np), 32,
					      &rtd1185_misc_domain_ops, NULL);
	if (!mis_domain)
		return -ENOMEM;

	irq_set_chained_handler(irq, rtd1185_misc_handle);

	return 0;
}
IRQCHIP_DECLARE(rtd1185_misc, "realtek,rtd1185-misc-intc", rtd1185_misc_init);
