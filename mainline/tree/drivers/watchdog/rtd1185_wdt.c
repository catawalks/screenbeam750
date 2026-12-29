// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter" MISC block watchdog.
 *
 * TCWCR (+0): bits 7:0 "wden": 0xa5 switches the watchdog off, any other
 *             value on; bits 31:29 "ovsel" select the overflow time.
 * TCWTR (+4): bit 0 clears the counter.
 *
 * Only ovsel = 7 has been measured (80.4 s on the ScreenBeam 750), so that
 * is the one timeout this driver offers. Its expiry resets the whole chip,
 * the audio and video CPUs included, which is also how a restart is done:
 * with ovsel = 0 the reset comes within a fraction of a second.
 *
 * A watchdog that is already counting when the driver loads (the kexec
 * test path arms it before jumping) is taken over and kept fed by the
 * kernel until user space opens /dev/watchdog.
 */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/kexec.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/watchdog.h>

#define TCWCR			0x0
#define TCWTR			0x4
#define TCWCR_WDEN_MASK		0xff
#define TCWCR_WDEN_OFF		0xa5
/* ovsel 7 and the "wdc" field as it was when the 80 s were measured */
#define TCWCR_80S		0xe2000000
#define TCWTR_WDCLR		BIT(0)

#define RTD1185_WDT_TIMEOUT	80

struct rtd1185_wdt {
	struct watchdog_device wdd;
	void __iomem *base;
};

static int rtd1185_wdt_ping(struct watchdog_device *wdd)
{
	struct rtd1185_wdt *w = watchdog_get_drvdata(wdd);

	writel(TCWTR_WDCLR, w->base + TCWTR);

	return 0;
}

static int rtd1185_wdt_start(struct watchdog_device *wdd)
{
	struct rtd1185_wdt *w = watchdog_get_drvdata(wdd);

	writel(TCWTR_WDCLR, w->base + TCWTR);
	writel(TCWCR_80S, w->base + TCWCR);

	return 0;
}

static int rtd1185_wdt_stop(struct watchdog_device *wdd)
{
	struct rtd1185_wdt *w = watchdog_get_drvdata(wdd);

	/*
	 * Going into another kernel by kexec with the watchdog armed (that
	 * is what /bin/sbkexec does for a test image): leave it counting,
	 * with a full 80 s, so that a kernel that hangs is reset.
	 */
	if (kexec_in_progress) {
		writel(TCWTR_WDCLR, w->base + TCWTR);
		return 0;
	}

	writel(TCWCR_80S | TCWCR_WDEN_OFF, w->base + TCWCR);

	return 0;
}

static int rtd1185_wdt_restart(struct watchdog_device *wdd,
			       unsigned long action, void *data)
{
	struct rtd1185_wdt *w = watchdog_get_drvdata(wdd);

	writel(TCWTR_WDCLR, w->base + TCWTR);
	writel(0, w->base + TCWCR);
	mdelay(3000);

	return 0;
}

static const struct watchdog_info rtd1185_wdt_info = {
	.options = WDIOF_KEEPALIVEPING | WDIOF_MAGICCLOSE,
	.identity = "RTD1185 watchdog",
};

static const struct watchdog_ops rtd1185_wdt_ops = {
	.owner = THIS_MODULE,
	.start = rtd1185_wdt_start,
	.stop = rtd1185_wdt_stop,
	.ping = rtd1185_wdt_ping,
	.restart = rtd1185_wdt_restart,
};

static int rtd1185_wdt_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rtd1185_wdt *w;
	bool running;

	w = devm_kzalloc(dev, sizeof(*w), GFP_KERNEL);
	if (!w)
		return -ENOMEM;

	w->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(w->base))
		return PTR_ERR(w->base);

	w->wdd.info = &rtd1185_wdt_info;
	w->wdd.ops = &rtd1185_wdt_ops;
	w->wdd.parent = dev;
	w->wdd.timeout = RTD1185_WDT_TIMEOUT;
	w->wdd.min_timeout = RTD1185_WDT_TIMEOUT;
	w->wdd.max_timeout = RTD1185_WDT_TIMEOUT;
	watchdog_set_drvdata(&w->wdd, w);
	watchdog_set_restart_priority(&w->wdd, 128);
	watchdog_stop_on_reboot(&w->wdd);

	running = (readl(w->base + TCWCR) & TCWCR_WDEN_MASK) != TCWCR_WDEN_OFF;
	if (running) {
		/* whatever overflow time it had, it is 80 s from now on */
		rtd1185_wdt_start(&w->wdd);
		set_bit(WDOG_HW_RUNNING, &w->wdd.status);
	}
	dev_info(dev, "timeout %d s, %s\n", RTD1185_WDT_TIMEOUT,
		 running ? "was counting: taken over" : "off");

	return devm_watchdog_register_device(dev, &w->wdd);
}

static const struct of_device_id rtd1185_wdt_of_match[] = {
	{ .compatible = "realtek,rtd1185-wdt" },
	{}
};
MODULE_DEVICE_TABLE(of, rtd1185_wdt_of_match);

static struct platform_driver rtd1185_wdt_driver = {
	.probe = rtd1185_wdt_probe,
	.driver = {
		.name = "rtd1185-wdt",
		.of_match_table = rtd1185_wdt_of_match,
	},
};
module_platform_driver(rtd1185_wdt_driver);

MODULE_DESCRIPTION("Realtek RTD1185 watchdog");
MODULE_LICENSE("GPL");
