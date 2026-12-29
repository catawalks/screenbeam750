/*
 * sbkexec - start a kernel image from RAM on the mainline system (kexec_load + reboot).
 *
 *   sbkexec [-n] <image> [kernel arguments...]
 *
 * <image> is a raw image as it goes to NAND or to kexec-run.ps1: linked to start at 0x80100000,
 * device tree appended (own-system/mainline/vmlinux-<ver>-<tag>.bin, plain or compressed).
 * The arguments (default "panic=5") travel in a second segment, a minimal device tree with only
 * /chosen/bootargs, which the board code of the started kernel adds to its command line.
 *
 * Before the jump the MISC watchdog is armed (80 s) through /dev/watchdog; the running kernel
 * leaves it counting across kexec and the started kernel's driver takes it over, so an image
 * that hangs early is reset into the NAND kernel. -n: do not arm it.
 * /opt is synced; it is not unmounted (UBIFS replays its journal at the next mount).
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <linux/kexec.h>
#include <linux/reboot.h>

#define LOAD_PHYS	0x00100000UL	/* 0x80100000 */
#define ARGS_PHYS	0x01800000UL	/* clear of the image, its unpacker's heap and the unpacked kernel */
#define PAGE		4096UL

static uint32_t be(uint32_t v)
{
	return (v >> 24) | ((v >> 8) & 0xff00) | ((v << 8) & 0xff0000) | (v << 24);
}

/* a device tree with nothing but /chosen/bootargs */
static size_t make_fdt(uint8_t *out, size_t max, const char *args)
{
	static const char strs[] = "bootargs";
	size_t alen = strlen(args) + 1, apad = (alen + 3) & ~3UL;
	uint32_t *h = (uint32_t *)out, *p;
	size_t off_rsv = 40, off_struct = off_rsv + 16, size_struct, off_strs, total;

	size_struct = 8 + 12 + 12 + apad + 4 + 4 + 4;
	off_strs = off_struct + size_struct;
	total = off_strs + sizeof(strs);
	if (total > max)
		return 0;
	memset(out, 0, total);
	h[0] = be(0xd00dfeed); h[1] = be(total); h[2] = be(off_struct); h[3] = be(off_strs);
	h[4] = be(off_rsv); h[5] = be(17); h[6] = be(16); h[7] = 0;
	h[8] = be(sizeof(strs)); h[9] = be(size_struct);
	p = (uint32_t *)(out + off_struct);
	*p++ = be(1); *p++ = 0;				/* root node, empty name */
	*p++ = be(1); memcpy(p, "chosen", 7); p += 2;	/* "chosen\0" padded to 8 */
	*p++ = be(3); *p++ = be(alen); *p++ = 0;	/* property, name offset 0 */
	memcpy(p, args, alen); p += apad / 4;
	*p++ = be(2); *p++ = be(2); *p++ = be(9);
	memcpy(out + off_strs, strs, sizeof(strs));
	return total;
}

int main(int argc, char **argv)
{
	static uint8_t fdt[PAGE];
	struct kexec_segment seg[2];
	char args[1024] = "";
	int arm = 1, i = 1, fd;
	long size;
	uint8_t *img;
	FILE *f;

	if (i < argc && !strcmp(argv[i], "-n")) {
		arm = 0;
		i++;
	}
	if (i >= argc) {
		fprintf(stderr, "usage: sbkexec [-n] <image> [kernel arguments...]\n");
		return 2;
	}
	f = fopen(argv[i++], "rb");
	if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) < 65536) {
		fprintf(stderr, "sbkexec: cannot read the image\n");
		return 1;
	}
	if (size > 0x01000000) {
		fprintf(stderr, "sbkexec: image larger than 16 MB\n");
		return 1;
	}
	img = malloc(size);
	rewind(f);
	if (!img || fread(img, 1, size, f) != (size_t)size) {
		fprintf(stderr, "sbkexec: read failed\n");
		return 1;
	}
	fclose(f);
	for (; i < argc; i++) {
		if (strlen(args) + strlen(argv[i]) + 2 > sizeof(args))
			break;
		if (args[0])
			strcat(args, " ");
		strcat(args, argv[i]);
	}
	if (!args[0])
		strcpy(args, "panic=5");

	seg[0].buf = img;
	seg[0].bufsz = size;
	seg[0].mem = (void *)LOAD_PHYS;
	seg[0].memsz = (size + PAGE - 1) & ~(PAGE - 1);
	seg[1].buf = fdt;
	seg[1].bufsz = make_fdt(fdt, sizeof(fdt), args);
	seg[1].mem = (void *)ARGS_PHYS;
	seg[1].memsz = PAGE;
	if (!seg[1].bufsz) {
		fprintf(stderr, "sbkexec: arguments too long\n");
		return 1;
	}
	if (syscall(SYS_kexec_load, LOAD_PHYS, 2UL, seg, (unsigned long)KEXEC_ARCH_DEFAULT)) {
		fprintf(stderr, "sbkexec: kexec_load: %s\n", strerror(errno));
		return 1;
	}
	printf("sbkexec: %ld bytes loaded, arguments \"%s\"%s\n", size, args,
	       arm ? ", watchdog armed" : "");
	fflush(stdout);
	sync();
	if (arm) {
		fd = open("/dev/watchdog", O_WRONLY);
		if (fd < 0 || write(fd, "k", 1) != 1)
			fprintf(stderr, "sbkexec: watchdog not armed: %s\n", strerror(errno));
	}
	sync();
	usleep(300000);
	syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_KEXEC, 0);
	fprintf(stderr, "sbkexec: reboot: %s\n", strerror(errno));
	return 1;
}
