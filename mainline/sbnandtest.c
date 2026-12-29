/*
 * sbnandtest - program/erase test for the mainline RTD1185 NAND driver.
 *
 *   sbnandtest <mtd> blank  <first> <last>         count bytes that are not 0xff (data + 17 spare)
 *   sbnandtest <mtd> erase  <first> <last>
 *   sbnandtest <mtd> write  <first> <last> <seed>  pseudo-random data + 16 tag bytes per page
 *   sbnandtest <mtd> verify <first> <last> <seed>
 *   sbnandtest <mtd> edge   <block>                three special pages in an erased block
 *   sbnandtest <mtd> bad    <first> <last>         list the blocks the driver reports as bad
 *   sbnandtest <mtd> markbad <block>               ask the driver to mark one block bad
 *   sbnandtest <mtd> put    <first> <last> <file>  erase the blocks, program the file from <first>
 *                                                  on (pages that are all 0xff stay erased), read
 *                                                  it back and compare
 *
 * <mtd> is the whole-chip character device (/dev/mtd0); blocks are 128 KB.
 * It touches nothing outside <first>..<last>, and the driver refuses anything
 * outside its write window anyway.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <mtd/mtd-user.h>

#define PAGE	2048
#define PPB	64
#define BLOCK	(PAGE * PPB)
#define TAGS	16
#define FREE	17

static int fd;

static uint32_t rnd(uint32_t *s)
{
	*s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5;
	return *s;
}

static void pattern(unsigned page, unsigned seed, uint8_t *data, uint8_t *tags)
{
	uint32_t s = (page + 1) * 2654435761u ^ seed;
	int i;

	if (!s)
		s = 1;
	for (i = 0; i < PAGE; i++)
		data[i] = rnd(&s) >> 11;
	for (i = 0; i < TAGS; i++)
		tags[i] = rnd(&s) >> 11;
}

static int wr_page(unsigned page, const uint8_t *data, const uint8_t *tags)
{
	struct mtd_write_req req;

	memset(&req, 0, sizeof(req));
	req.start = (uint64_t)page * PAGE;
	req.len = PAGE;
	req.ooblen = tags ? TAGS : 0;
	req.usr_data = (uintptr_t)data;
	req.usr_oob = (uintptr_t)tags;
	req.mode = MTD_OPS_AUTO_OOB;
	return ioctl(fd, MEMWRITE, &req) ? -errno : 0;
}

/* data and the 17 free spare bytes ([0] block status, [1..16] tags) */
static int rd_page(unsigned page, uint8_t *data, uint8_t *spare)
{
	struct mtd_oob_buf ob;

	if (pread(fd, data, PAGE, (off_t)page * PAGE) != PAGE)
		return -errno;
	ob.start = page * PAGE;
	ob.length = FREE;
	ob.ptr = spare;
	return ioctl(fd, MEMREADOOB, &ob) ? -errno : 0;
}

static int notff(const uint8_t *p, int n)
{
	int c = 0;

	while (n--)
		c += *p++ != 0xff;
	return c;
}

static void show(const char *what, const uint8_t *p, int n)
{
	printf("  %s:", what);
	while (n--)
		printf(" %02x", *p++);
	printf("\n");
}

int main(int argc, char **argv)
{
	static uint8_t data[PAGE], want[PAGE];
	uint8_t spare[FREE], tags[TAGS];
	unsigned first, last, seed = 0, b, p;
	const char *cmd;
	int r, bad = 0;

	if (argc < 4)
		return 2;
	cmd = argv[2];
	first = last = strtoul(argv[3], 0, 0);
	if (argc > 4)
		last = strtoul(argv[4], 0, 0);
	if (argc > 5 && strcmp(cmd, "put"))
		seed = strtoul(argv[5], 0, 0);
	fd = open(argv[1], strcmp(cmd, "blank") && strcmp(cmd, "verify") && strcmp(cmd, "bad") ?
		  O_RDWR : O_RDONLY);
	if (fd < 0) {
		printf("open %s: %s\n", argv[1], strerror(errno));
		return 1;
	}

	if (!strcmp(cmd, "erase")) {
		for (b = first; b <= last; b++) {
			struct erase_info_user e = { b * BLOCK, BLOCK };

			if (ioctl(fd, MEMERASE, &e)) {
				printf("erase block %u: %s\n", b, strerror(errno));
				bad++;
			}
		}
		printf("ERASE %u-%u: %d failed\n", first, last, bad);
	} else if (!strcmp(cmd, "put")) {
		FILE *f = argc > 5 ? fopen(argv[5], "rb") : 0;
		long size, done = 0, wrote = 0;
		size_t n;

		if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) <= 0) {
			printf("put: cannot read the file\n");
			return 1;
		}
		if (size > (long)(last - first + 1) * BLOCK) {
			printf("put: %ld bytes do not fit blocks %u-%u\n", size, first, last);
			return 1;
		}
		for (b = first; b <= last; b++) {
			struct erase_info_user e = { b * BLOCK, BLOCK };

			if (ioctl(fd, MEMERASE, &e)) {
				printf("erase block %u: %s\n", b, strerror(errno));
				return 1;
			}
		}
		rewind(f);
		for (p = first * PPB; done < size; p++, done += PAGE) {
			memset(data, 0xff, PAGE);
			n = fread(data, 1, PAGE, f);
			if (!n)
				break;
			if (!notff(data, PAGE))
				continue;
			r = wr_page(p, data, 0);
			if (r) {
				printf("write page %u (block %u): %s\n", p, p / PPB, strerror(-r));
				return 1;
			}
			wrote++;
		}
		rewind(f);
		for (p = first * PPB, done = 0; done < size; p++, done += PAGE) {
			memset(want, 0xff, PAGE);
			if (!fread(want, 1, PAGE, f))
				break;
			r = rd_page(p, data, spare);
			if (r || memcmp(data, want, PAGE))
				bad++;
		}
		printf("PUT %u-%u: %ld bytes, %ld pages programmed, %d pages differ on read-back\n",
		       first, last, size, wrote, bad);
	} else if (!strcmp(cmd, "bad")) {
		int n = 0;

		for (b = first; b <= last; b++) {
			loff_t o = (loff_t)b * BLOCK;

			r = ioctl(fd, MEMGETBADBLOCK, &o);
			if (r < 0) {
				printf("isbad block %u: %s\n", b, strerror(errno));
				bad++;
			} else if (r) {
				printf("block %u is marked bad\n", b);
				n++;
			}
		}
		printf("BAD %u-%u: %d marked bad, %d errors\n", first, last, n, bad);
	} else if (!strcmp(cmd, "markbad")) {
		loff_t o = (loff_t)first * BLOCK;

		if (ioctl(fd, MEMSETBADBLOCK, &o)) {
			printf("markbad block %u: %s\n", first, strerror(errno));
			bad++;
		} else {
			printf("MARKBAD %u: ok\n", first);
		}
	} else if (!strcmp(cmd, "blank")) {
		long nd = 0, ns = 0;

		for (p = first * PPB; p < (last + 1) * PPB; p++) {
			r = rd_page(p, data, spare);
			if (r) {
				printf("read page %u: %s\n", p, strerror(-r));
				bad++;
				continue;
			}
			nd += notff(data, PAGE);
			ns += notff(spare, FREE);
		}
		printf("BLANK %u-%u: %ld data bytes and %ld spare bytes not 0xff, %d read errors\n",
		       first, last, nd, ns, bad);
		bad += nd || ns;
	} else if (!strcmp(cmd, "write")) {
		for (p = first * PPB; p < (last + 1) * PPB; p++) {
			pattern(p, seed, data, tags);
			r = wr_page(p, data, tags);
			if (r) {
				printf("write page %u (block %u): %s\n", p, p / PPB, strerror(-r));
				if (++bad > 4)
					break;
			}
		}
		printf("WRITE %u-%u seed %u: %d failed\n", first, last, seed, bad);
	} else if (!strcmp(cmd, "verify")) {
		for (p = first * PPB; p < (last + 1) * PPB; p++) {
			pattern(p, seed, want, tags);
			r = rd_page(p, data, spare);
			if (r || memcmp(data, want, PAGE) || spare[0] != 0xff ||
			    memcmp(spare + 1, tags, TAGS)) {
				if (bad < 4) {
					printf("page %u (block %u): %s\n", p, p / PPB,
					       r ? strerror(-r) : "differs");
					show("spare", spare, FREE);
					show("tags ", tags, TAGS);
				}
				bad++;
			}
		}
		printf("VERIFY %u-%u seed %u: %d of %u pages wrong\n", first, last, seed, bad,
		       (last - first + 1) * PPB);
	} else if (!strcmp(cmd, "edge")) {
		static const struct { uint8_t d, t; int oob; const char *what; } e[] = {
			{ 0x00, 0x00, 1, "data 00, tags 00" },
			{ 0xff, 0xa5, 1, "data ff, tags a5" },
			{ 0xff, 0xff, 1, "data ff, tags ff" },
			{ 0x5a, 0xff, 0, "data 5a, no tags given" },
		};
		unsigned i;

		for (i = 0; i < sizeof(e) / sizeof(e[0]); i++) {
			p = first * PPB + i;
			memset(want, e[i].d, PAGE);
			memset(tags, e[i].t, TAGS);
			r = wr_page(p, want, e[i].oob ? tags : 0);
			printf("EDGE page %u (%s): write %s", p, e[i].what, r ? strerror(-r) : "ok");
			r = rd_page(p, data, spare);
			if (r)
				printf(", read %s\n", strerror(-r));
			else
				printf(", read back: data %s, tags %s, status %02x\n",
				       memcmp(data, want, PAGE) ? "DIFFERS" : "same",
				       memcmp(spare + 1, tags, TAGS) ? "DIFFER" : "same", spare[0]);
			if (r || memcmp(data, want, PAGE) || memcmp(spare + 1, tags, TAGS))
				bad++;
		}
		/* a second program of an already programmed page must not be attempted by us:
		 * not tested here */
	} else {
		return 2;
	}
	return bad ? 1 : 0;
}
