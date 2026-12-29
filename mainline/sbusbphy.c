/*
 * sbusbphy - read the USB 2.0 PHY registers of the RTD1185 through /dev/mem.
 *   sbusbphy dump
 * The PHY has no bus of its own: the EHCI controller's vendor control
 * register (INSNREG05) carries a 4-bit address nibble and an 8-bit status
 * back (the data byte for a write goes out through the USB wrapper block).
 * This is USBPHY_GetReg() of the vendor kernel (drivers/usb/core/rl5829.c,
 * the USB_PHY_SETTING_NORMAL variant) done from user space; it reads only.
 * Readable PHY addresses are 0xc0..0xc7 and 0xd0..0xd6; what is written to
 * 0xe0..0xe7 / 0xf0..0xf6 reads back there.
 * Runs on the vendor 2.6.12 kernel and on mainline, to compare the two.
 */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define USB_PHYS	0x18013000
#define INSNREG(n)	(0x90 + 4 * (n))	/* EHCI vendor registers 0..5 */
#define INSNREG05	INSNREG(5)
#define  VBUSY		0x00020000
#define  VPORT(p)	(((p) << 13) & 0x0001e000)
#define  VPORT_MASK	0x0001e000
#define  VLOADM		0x00001000
#define  VCTRL(n)	(((n) << 8) & 0x00000f00)
#define  VCTRL_MASK	0x00000f00
#define WRAP		0x800

static volatile unsigned int *r;

static unsigned int rd(unsigned int o) { return r[o / 4]; }
static void wr(unsigned int o, unsigned int v) { r[o / 4] = v; }

static int idle(void)
{
	int i;

	for (i = 0; i < 100000; i++)
		if (!(rd(INSNREG05) & VBUSY))
			return 0;
	return -1;
}

static int phy_get(int port, int addr)
{
	if (idle())
		return -1;
	wr(INSNREG05, (rd(INSNREG05) & ~(VLOADM | VPORT_MASK | VCTRL_MASK)) |
	   VPORT(port) | VLOADM | VCTRL(addr >> 4));
	if (idle())
		return -1;
	wr(INSNREG05, rd(INSNREG05) & ~VLOADM);
	if (idle())
		return -1;
	wr(INSNREG05, (rd(INSNREG05) & ~(VLOADM | VCTRL_MASK)) |
	   VLOADM | VCTRL(addr & 0xf));
	if (idle())
		return -1;
	wr(INSNREG05, rd(INSNREG05) & ~VLOADM);
	if (idle())
		return -1;

	return rd(INSNREG05) & 0xff;
}

int main(int argc, char **argv)
{
	static const unsigned char addrs[] = {
		0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7,
		0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6
	};
	unsigned int i;
	int fd, port;

	if (argc != 2 || strcmp(argv[1], "dump")) {
		fprintf(stderr, "usage: sbusbphy dump\n");
		return 2;
	}
	fd = open("/dev/mem", O_RDWR | O_SYNC);
	if (fd < 0) {
		perror("/dev/mem");
		return 1;
	}
	r = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, USB_PHYS);
	if (r == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	printf("insnreg");
	for (i = 0; i < 6; i++)
		printf(" %08x", rd(INSNREG(i)));
	printf("\nwrapper");
	for (i = 0; i < 0x40; i += 4)	/* 0x18 and 0x1c have no name in the vendor headers */
		if (i != 0x18 && i != 0x1c)
			printf(" %02x=%08x", i, rd(WRAP + i));
	printf("\n");
	for (port = 1; port <= 2; port++) {
		printf("port %d:", port);
		for (i = 0; i < sizeof(addrs); i++)
			printf(" %02x=%02x", addrs[i], phy_get(port, addrs[i]) & 0xff);
		printf("\n");
	}
	return 0;
}
