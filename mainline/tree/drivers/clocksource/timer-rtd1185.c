// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter" MISC block timer as the system tick.
 *
 * The MISC block has three 27 MHz up-counters (TC0-TC2). The CP0
 * Count/Compare interrupt is not wired to a CPU interrupt line on this SoC
 * (IntCtl.IPTI reads 0 and Cause.IP7 never rises), so the tick comes from
 * TC2, as in the vendor kernel. TC0/TC1 are left alone: the audio/video
 * firmware may use them.
 *
 * reg[0]: timer registers, reg[1]: MISC interrupt status register (MIS_ISR).
 */
#include <linux/bits.h>
#include <linux/clk.h>
#include <linux/clockchips.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>

#define TC		2
#define TC_TVR(n)	(0x00 + 4 * (n))	/* target value */
#define TC_CVR(n)	(0x0c + 4 * (n))	/* current value */
#define TC_CR(n)	(0x18 + 4 * (n))
#define TC_ICR(n)	(0x24 + 4 * (n))

#define TC_CR_EN	BIT(31)
#define TC_CR_TIMER	BIT(30)			/* reload at target (periodic) */
#define TC_ICR_IE	BIT(31)

/* MIS_ISR: write 1 bits with bit 0 clear to acknowledge */
#define MIS_ISR_TC(n)	BIT(6 + (n))

static void __iomem *tc_base;
static void __iomem *mis_isr;
static unsigned long tc_rate;

static irqreturn_t rtd1185_timer_interrupt(int irq, void *dev_id)
{
	struct clock_event_device *ce = dev_id;

	writel(MIS_ISR_TC(TC), mis_isr);
	ce->event_handler(ce);

	return IRQ_HANDLED;
}

static int rtd1185_timer_shutdown(struct clock_event_device *ce)
{
	writel(0, tc_base + TC_CR(TC));
	writel(0, tc_base + TC_ICR(TC));
	writel(MIS_ISR_TC(TC), mis_isr);

	return 0;
}

static int rtd1185_timer_set_periodic(struct clock_event_device *ce)
{
	writel(0, tc_base + TC_CR(TC));		/* also zeroes the count */
	writel(DIV_ROUND_CLOSEST(tc_rate, HZ), tc_base + TC_TVR(TC));
	writel(MIS_ISR_TC(TC), mis_isr);
	writel(TC_ICR_IE, tc_base + TC_ICR(TC));
	writel(TC_CR_EN | TC_CR_TIMER, tc_base + TC_CR(TC));

	return 0;
}

static struct clock_event_device rtd1185_clockevent = {
	.name			= "rtd1185-tc2",
	.features		= CLOCK_EVT_FEAT_PERIODIC,
	.rating			= 300,
	.set_state_shutdown	= rtd1185_timer_shutdown,
	.set_state_periodic	= rtd1185_timer_set_periodic,
	.tick_resume		= rtd1185_timer_shutdown,
};

static int __init rtd1185_timer_init(struct device_node *np)
{
	struct clk *clk;
	int irq, ret;

	tc_base = of_iomap(np, 0);
	mis_isr = of_iomap(np, 1);
	if (!tc_base || !mis_isr)
		return -ENXIO;

	clk = of_clk_get(np, 0);
	if (IS_ERR(clk))
		return PTR_ERR(clk);
	tc_rate = clk_get_rate(clk);
	if (!tc_rate)
		return -EINVAL;

	irq = irq_of_parse_and_map(np, 0);
	if (!irq)
		return -EINVAL;

	rtd1185_timer_shutdown(&rtd1185_clockevent);

	ret = request_irq(irq, rtd1185_timer_interrupt,
			  IRQF_TIMER | IRQF_NOBALANCING, "rtd1185-tc2",
			  &rtd1185_clockevent);
	if (ret)
		return ret;

	rtd1185_clockevent.irq = irq;
	rtd1185_clockevent.cpumask = cpumask_of(0);
	clockevents_config_and_register(&rtd1185_clockevent, tc_rate, 1, 0);

	pr_info("rtd1185-timer: TC%d tick, %lu Hz, irq %d\n", TC, tc_rate, irq);

	return 0;
}
TIMER_OF_DECLARE(rtd1185_timer, "realtek,rtd1185-timer", rtd1185_timer_init);
