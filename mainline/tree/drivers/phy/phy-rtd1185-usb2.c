// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter" USB 2.0 PHY setup (two ports).
 *
 * The PHY registers are reached through the EHCI controller's vendor
 * register INSNREG05 (port, a 4-bit address nibble, a load strobe, a busy
 * flag and the byte read back) and the USB wrapper block (the byte going
 * out, one register per port). An address byte is sent as two nibbles.
 * Writes go to 0xe0..0xe7 / 0xf0..0xf6 and read back at 0xc0..0xc7 /
 * 0xd0..0xd6.
 *
 * What is written here is what the vendor 2.6.12 kernel of the ScreenBeam
 * 750 (USBPHY_Register_Setting(), drivers/usb/core/rl5829.c, Jupiter
 * revision D) leaves in the PHY, in the same order. The values were taken
 * two ways that agree: worked out from that code with the parameters its
 * boot log prints, and read back from the running unit (2026-12-24):
 *
 *   port 1: 99 af 98 c1 01 19 98 06 | fc 8c 00 11 03 .. 00
 *   port 2: 99 af 98 c1 01 19 f8 06 | fc 8c 00 11 e3 .. 00
 *
 * Port 2 is the one the built-in Wi-Fi adapter hangs on (higher receiver
 * sensitivity, register 0xe6), port 1 the external socket.
 *
 * NOT PROVEN: that this is enough after a cold start. Every test so far
 * began from the vendor kernel, which had already programmed the PHY.
 */
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>

/* EHCI vendor registers, relative to INSNREG00 */
#define INSNREG01		0x04
#define INSNREG03		0x0c
#define INSNREG05		0x14
#define  VBUSY			BIT(17)
#define  VPORT_MASK		GENMASK(16, 13)
#define  VPORT(p)		(((p) << 13) & VPORT_MASK)
#define  VLOADM			BIT(12)
#define  VCTRL_MASK		GENMASK(11, 8)
#define  VCTRL(n)		(((n) << 8) & VCTRL_MASK)
#define  VSTATUS_MASK		GENMASK(7, 0)

/* USB wrapper block */
#define WRAP_VSTATUS_OUT1	0x04
#define WRAP_VERSION		0x14
#define  WRAP_NOUSE_DONE	BIT(1)
#define WRAP_VSTATUS_OUT2	0x24
#define WRAP_OTG		0x40

/*
 * phy_rtd1185_usb2.selftest=1: after the setup, change one value on port 1
 * (swing, 0xe2: 0x98 -> 0x99), read it back and put it right again. Shows
 * that writes reach the PHY when it already holds the right values.
 */
static bool selftest;
module_param(selftest, bool, 0444);

struct rtd_usb2phy {
	struct device *dev;
	void __iomem *insn;
	void __iomem *wrap;
};

struct rtd_phy_val {
	u8 addr;
	u8 port1;
	u8 port2;
};

/* in the order the vendor kernel writes them */
static const struct rtd_phy_val rtd_phy_table[] = {
	{ 0xe0, 0x99, 0x99 },	/* auto-K, PLL C = 3, charge pump = 1 */
	{ 0xe1, 0xaf, 0xaf },	/* PLL R = 7 */
	{ 0xe2, 0x98, 0x98 },	/* sensitivity 9, swing 8 */
	{ 0xe3, 0xc1, 0xc1 },	/* driving = 1 */
	{ 0xe4, 0x01, 0x01 },
	{ 0xe5, 0x19, 0x19 },	/* slew rate = 6 */
	{ 0xe6, 0x98, 0xf8 },	/* host sensitivity 9 / 15 */
	{ 0xe7, 0x06, 0x06 },
	{ 0xf0, 0xfc, 0xfc },
	{ 0xf1, 0x8c, 0x8c },	/* tx delay = 2 */
	{ 0xf2, 0x00, 0x00 },
	{ 0xf3, 0x11, 0x11 },
};

static int rtd_phy_idle(struct rtd_usb2phy *p)
{
	u32 v;

	return readl_poll_timeout_atomic(p->insn + INSNREG05, v, !(v & VBUSY),
					 1, 20000);
}

static int rtd_phy_write(struct rtd_usb2phy *p, int port, u8 addr, u8 data)
{
	u32 reg;
	int ret;

	writel(data, p->wrap + (port == 1 ? WRAP_VSTATUS_OUT1 : WRAP_VSTATUS_OUT2));
	ret = rtd_phy_idle(p);
	if (ret)
		return ret;

	reg = readl(p->insn + INSNREG05) & ~(VLOADM | VPORT_MASK | VCTRL_MASK);
	reg |= VPORT(port) | VLOADM | VCTRL(addr & 0xf);
	writel(reg, p->insn + INSNREG05);
	ret = rtd_phy_idle(p);
	if (ret)
		return ret;
	reg &= ~VLOADM;
	writel(reg, p->insn + INSNREG05);
	ret = rtd_phy_idle(p);
	if (ret)
		return ret;

	reg = (reg & ~VCTRL_MASK) | VLOADM | VCTRL(addr >> 4);
	writel(reg, p->insn + INSNREG05);
	ret = rtd_phy_idle(p);
	if (ret)
		return ret;
	reg &= ~VLOADM;
	writel(reg, p->insn + INSNREG05);

	return rtd_phy_idle(p);
}

static int rtd_phy_read(struct rtd_usb2phy *p, int port, u8 addr)
{
	u32 reg;
	int ret;

	ret = rtd_phy_idle(p);
	if (ret)
		return ret;
	reg = readl(p->insn + INSNREG05) & ~(VLOADM | VPORT_MASK | VCTRL_MASK);
	writel(reg | VPORT(port) | VLOADM | VCTRL(addr >> 4), p->insn + INSNREG05);
	ret = rtd_phy_idle(p);
	if (ret)
		return ret;
	writel(readl(p->insn + INSNREG05) & ~VLOADM, p->insn + INSNREG05);
	ret = rtd_phy_idle(p);
	if (ret)
		return ret;
	reg = readl(p->insn + INSNREG05) & ~(VLOADM | VCTRL_MASK);
	writel(reg | VLOADM | VCTRL(addr & 0xf), p->insn + INSNREG05);
	ret = rtd_phy_idle(p);
	if (ret)
		return ret;
	writel(readl(p->insn + INSNREG05) & ~VLOADM, p->insn + INSNREG05);
	ret = rtd_phy_idle(p);
	if (ret)
		return ret;

	return readl(p->insn + INSNREG05) & VSTATUS_MASK;
}

static void rtd_phy_report(struct rtd_usb2phy *p, const char *when)
{
	u8 v[2][ARRAY_SIZE(rtd_phy_table) + 1];
	unsigned int i;
	int port;

	for (port = 1; port <= 2; port++) {
		for (i = 0; i < ARRAY_SIZE(rtd_phy_table); i++)
			v[port - 1][i] = rtd_phy_read(p, port,
						      rtd_phy_table[i].addr - 0x20);
		v[port - 1][i] = rtd_phy_read(p, port, 0xd4);
	}
	dev_info(p->dev, "%s: port 1 %*ph, port 2 %*ph\n", when,
		 (int)sizeof(v[0]), v[0], (int)sizeof(v[1]), v[1]);
}

/* UTMI_VendorIF_Init() of the vendor kernel */
static int rtd_phy_vendor_if_init(struct rtd_usb2phy *p)
{
	int port, ret;
	u32 reg;

	for (port = 1; port <= 2; port++) {
		ret = rtd_phy_idle(p);
		if (ret)
			return ret;
		reg = readl(p->insn + INSNREG05) & ~VPORT_MASK;
		writel(reg | VPORT(port), p->insn + INSNREG05);
		ret = rtd_phy_idle(p);
		if (ret)
			return ret;
		reg = readl(p->insn + INSNREG05) & ~(VLOADM | VCTRL_MASK);
		writel(reg | VLOADM, p->insn + INSNREG05);
		ret = rtd_phy_idle(p);
		if (ret)
			return ret;
		writel(0, p->wrap + (port == 1 ? WRAP_VSTATUS_OUT1 : WRAP_VSTATUS_OUT2));
		ret = rtd_phy_idle(p);
		if (ret)
			return ret;
	}

	return 0;
}

static int rtd_usb2phy_init(struct phy *phy)
{
	struct rtd_usb2phy *p = phy_get_drvdata(phy);
	unsigned int i;
	int port, ret;

	rtd_phy_report(p, "before");

	/* what the vendor EHCI glue sets before the PHY */
	writel(0x00000001, p->insn + INSNREG03);
	writel(0x01000040, p->insn + INSNREG01);	/* in/out packet size */

	/* interrupts not gated by "usb done"; port 2 is a host, not OTG */
	writel(readl(p->wrap + WRAP_VERSION) | WRAP_NOUSE_DONE,
	       p->wrap + WRAP_VERSION);
	writel(0, p->wrap + WRAP_OTG);
	for (port = 1; port <= 2; port++) {
		ret = rtd_phy_write(p, port, 0xf6, 0x00);	/* OTG off */
		if (!ret)	/* chirp enable off (as the vendor macro computes it) */
			ret = rtd_phy_write(p, port, 0xf4, 0x03);
		if (ret)
			goto err;
	}

	ret = rtd_phy_vendor_if_init(p);
	if (ret)
		goto err;

	for (i = 0; i < ARRAY_SIZE(rtd_phy_table); i++) {
		const struct rtd_phy_val *t = &rtd_phy_table[i];

		ret = rtd_phy_write(p, 1, t->addr, t->port1);
		if (!ret)
			ret = rtd_phy_write(p, 2, t->addr, t->port2);
		if (ret)
			goto err;
	}

	/*
	 * Register 0xf4 last. The vendor code ends with a raw sequence that
	 * puts 0xe3 there (chirp enable off) without a load strobe; on the
	 * unit under its own kernel that takes effect on port 2 only, and
	 * port 1 keeps the 0x03 from above. Written here as plain register
	 * writes with those two results.
	 */
	ret = rtd_phy_write(p, 1, 0xf4, 0x03);
	if (!ret)
		ret = rtd_phy_write(p, 2, 0xf4, 0xe3);
	if (ret)
		goto err;

	rtd_phy_report(p, "after");

	if (selftest) {
		int a, b;

		rtd_phy_write(p, 1, 0xe2, 0x99);
		a = rtd_phy_read(p, 1, 0xc2);
		rtd_phy_write(p, 1, 0xe2, 0x98);
		b = rtd_phy_read(p, 1, 0xc2);
		dev_info(p->dev, "selftest: wrote 99, read %02x; wrote 98, read %02x: %s\n",
			 a, b, (a == 0x99 && b == 0x98) ? "writes work" : "FAILED");
	}

	return 0;

err:
	dev_err(p->dev, "PHY register access timed out\n");
	return ret;
}

static const struct phy_ops rtd_usb2phy_ops = {
	.init = rtd_usb2phy_init,
	.owner = THIS_MODULE,
};

static int rtd_usb2phy_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct phy_provider *provider;
	struct rtd_usb2phy *p;
	struct resource *res;
	struct phy *phy;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = dev;

	p->wrap = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(p->wrap))
		return PTR_ERR(p->wrap);
	/* inside the EHCI controller's own range: map without claiming it */
	res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if (!res)
		return -EINVAL;
	p->insn = devm_ioremap(dev, res->start, resource_size(res));
	if (!p->insn)
		return -ENOMEM;

	phy = devm_phy_create(dev, NULL, &rtd_usb2phy_ops);
	if (IS_ERR(phy))
		return PTR_ERR(phy);
	phy_set_drvdata(phy, p);

	provider = devm_of_phy_provider_register(dev, of_phy_simple_xlate);

	return PTR_ERR_OR_ZERO(provider);
}

static const struct of_device_id rtd_usb2phy_of_match[] = {
	{ .compatible = "realtek,rtd1185-usb2phy" },
	{}
};
MODULE_DEVICE_TABLE(of, rtd_usb2phy_of_match);

static struct platform_driver rtd_usb2phy_driver = {
	.probe = rtd_usb2phy_probe,
	.driver = {
		.name = "rtd1185-usb2phy",
		.of_match_table = rtd_usb2phy_of_match,
	},
};
module_platform_driver(rtd_usb2phy_driver);

MODULE_DESCRIPTION("Realtek RTD1185 USB 2.0 PHY setup");
MODULE_LICENSE("GPL");
