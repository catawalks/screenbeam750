// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter" media SoC (MIPS 24Kc), e.g. Actiontec ScreenBeam 750.
 */
#include <linux/init.h>
#include <linux/libfdt.h>
#include <linux/of.h>
#include <linux/printk.h>

#include <linux/string.h>

#include <asm/addrspace.h>
#include <asm/bootinfo.h>
#include <asm/machine.h>
#include <asm/mipsregs.h>
#include <asm/setup.h>

/*
 * Kernel arguments from whoever started us, as argc/argv in a0/a1.
 *
 * The bootcode passes either "console=ttyS0,115200n8r" (the trailing "r"
 * would mean RTS/CTS flow control here) or "mtdparts=... rootfstype=yaffs2
 * root=31:01", both written for the vendor kernel. Those words are blanked;
 * the console comes from the device tree. Anything else (the kexec test
 * launcher's words) is kept. Arguments that do not look like text in RAM
 * are dropped as a whole: the compressed image unpacks over memory the
 * bootcode may have used for them.
 *
 * A third starter is this kernel's own kexec, through /bin/sbkexec: a raw
 * image keeps its appended device tree, so the launcher's words come in a
 * second, tiny device tree (a0 = -2, a1 = its address) whose only content
 * is /chosen/bootargs. They are added to the command line like argv words.
 */
static bool __init rtd1185_ram_ptr(unsigned long p)
{
	return p >= CKSEG0 && p < CKSEG0 + 0x10000000 - 256 && !(p & 3);
}

static void __init rtd1185_filter_args(void)
{
	static const char * const drop[] __initconst = {
		"console=", "mtdparts=", "rootfstype=", "root=",
	};
	unsigned int argc = fw_arg0, i, j, n;
	int *argv = (int *)fw_arg1;

	if (!argc)
		return;
	if (fw_arg0 == (unsigned long)-2) {
		const void *fdt = (const void *)fw_arg1;
		const char *s;
		int node, len;

		if (!rtd1185_ram_ptr(fw_arg1) || fdt_check_header(fdt))
			goto bad;
		node = fdt_path_offset(fdt, "/chosen");
		s = node < 0 ? NULL : fdt_getprop(fdt, node, "bootargs", &len);
		if (s && len > 1 && len < COMMAND_LINE_SIZE && !s[len - 1]) {
			pr_info("rtd1185: kexec arguments \"%s\"\n", s);
			strscpy(arcs_cmdline, s, COMMAND_LINE_SIZE);
		}
		fw_arg0 = 0;
		return;
	}
	if (argc > 32 || !rtd1185_ram_ptr(fw_arg1))
		goto bad;
	for (i = 1; i < argc; i++) {
		char *s = (char *)(long)argv[i];

		if ((unsigned long)s < CKSEG0 ||
		    (unsigned long)s >= CKSEG0 + 0x10000000 - 256)
			goto bad;
		for (n = 0; n < 200 && s[n]; n++)
			if (s[n] < 0x20 || s[n] > 0x7e)
				goto bad;
		if (n == 200)
			goto bad;
	}
	for (i = 1; i < argc; i++) {
		char *s = (char *)(long)argv[i];

		for (j = 0; j < ARRAY_SIZE(drop); j++) {
			if (!strncmp(s, drop[j], strlen(drop[j]))) {
				pr_info("rtd1185: dropping boot argument \"%s\"\n", s);
				s[0] = 0;
				break;
			}
		}
	}
	return;
bad:
	pr_info("rtd1185: boot arguments %08lx %08lx not usable, ignored\n",
		fw_arg0, fw_arg1);
	fw_arg0 = 0;
}

static __init const void *rtd1185_fixup_fdt(const void *fdt,
					    const void *match_data)
{
	/*
	 * The bootcode leaves the CP0 Count register stopped (Cause.DC set);
	 * the vendor kernel ticks from a 27 MHz timer in the MISC block and
	 * never starts it. The generic kernel wants Count/Compare.
	 */
	pr_info("rtd1185: cause %08x status %08x intctl %08x\n",
		read_c0_cause(), read_c0_status(), read_c0_intctl());
	clear_c0_cause(CAUSEF_DC);
	rtd1185_filter_args();

	return fdt;
}

static const struct of_device_id rtd1185_of_match[] __initconst = {
	{ .compatible = "realtek,rtd1185" },
	{}
};

MIPS_MACHINE(rtd1185) = {
	.matches = rtd1185_of_match,
	.fixup_fdt = rtd1185_fixup_fdt,
};
