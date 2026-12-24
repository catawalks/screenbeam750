/* blkmap - /proc/blkmap: what occupies each 16MB physical block (diagnostic for the
 * DVR-zone contiguous allocator: which blocks are blocked, and by what kind of page).
 * columns: block KSEG0 addr, free, reserved, slab, lru (movable candidates), pagecache-not-lru (ramfs etc), other */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/mm.h>
#include <linux/proc_fs.h>
#include <linux/page-flags.h>

static int blkmap_read(char *buf, char **start, off_t off, int count, int *eof, void *data)
{
	unsigned long pfn, b; int len = 0;
	len += sprintf(buf + len, "block      free  resv  slab   lru  pc!lru other\n");
	for (b = 0; b < max_mapnr; b += 4096) {
		unsigned fr = 0, rs = 0, sl = 0, lr = 0, pc = 0, ot = 0;
		for (pfn = b; pfn < b + 4096 && pfn < max_mapnr; pfn++) {
			struct page *p = pfn_to_page(pfn);
			if (PageReserved(p)) rs++;
			else if (page_count(p) == 0) fr++;
			else if (PageSlab(p)) sl++;
			else if (PageLRU(p)) lr++;
			else if (p->mapping) pc++;
			else ot++;
		}
		len += sprintf(buf + len, "0x%08lx %5u %5u %5u %5u %5u %5u\n", 0x80000000UL + (b << PAGE_SHIFT), fr, rs, sl, lr, pc, ot);
	}
	*eof = 1;
	return len;
}
static int __init blkmap_init(void) { create_proc_read_entry("blkmap", 0444, NULL, blkmap_read, NULL); return 0; }
static void __exit blkmap_exit(void) { remove_proc_entry("blkmap", NULL); }
module_init(blkmap_init); module_exit(blkmap_exit);
MODULE_LICENSE("GPL");
