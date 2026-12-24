/* OBSOLETE (2026-12-15) - DEAD END, kept only as the record of why direct mtdblock
 * mounts don't work here. Direct mounting an mtdblock partition EINVALs on this vendor
 * kernel (and add_mtd_partitions auto-creates a bogus "disc" partition). The real fix
 * was kernel #108's read-path patch (see KERNEL_108_NAND_READ_FIX.md), which makes the
 * simple LOOP-mount-from-NAND path read correctly - that is what the media center uses.
 * Do not build/flash this module.
 *
 * mcpart.c - define a read-only MTD partition over the NAND free gap so the media-
 * center squashfs can be mounted DIRECTLY on its own mtdblock (no loop layer).
 *
 * Why: on this 2.6.12 kernel, mounting a filesystem through loop-over-/dev/nand0
 * (mtdblock) with an offset returns CORRUPTED file data (raw dd of the same region
 * verifies fine; metadata reads work; bulk file reads come back wrong + SIGBUS).
 * The stock rootfs avoids this by mounting squashfs directly on an mtdblock PARTITION.
 * This module adds such a partition at block 256 (byte 0x02000000) of mtd0, sized to
 * cover the ~19 MB mc squashfs, read-only (MTD_WRITEABLE masked off).  It creates a
 * new mtd (mtd1) and /dev/mtdblock1; mount with:  mount -t squashfs -o ro /dev/mtdblock1 ...
 *
 * Load order: insmod AFTER the NAND mtd0 driver is up (it is, by the time userland runs).
 * Non-destructive: only changes the kernel's VIEW of NAND; it never writes flash.
 */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/mtd/mtd.h>
#include <linux/mtd/partitions.h>

/* NAND: 128 KiB erase blocks. Free gap is blocks 204..1279; mc image lives at block 256.
 * Keep these in step with SQ_OFF in mcstart.sh and the dd seek= used to flash. */
#define EB            (128u * 1024u)
#define MC_PART_OFF   (256u * EB)      /* 0x02000000 = 33554432 */
#define MC_PART_SIZE  (176u * EB)      /* 22 MiB: covers the ~19 MB squashfs with headroom, below sbstore(1280) */

static struct mtd_partition mc_parts[] = {
	{
		.name       = "mc",
		.offset     = MC_PART_OFF,
		.size       = MC_PART_SIZE,
		.mask_flags = MTD_WRITEABLE,   /* read-only */
	},
};

static struct mtd_info *master;

static int __init mcpart_init(void)
{
	master = get_mtd_device(NULL, 0);          /* mtd0 = whole "rtk_nand"; returns NULL on failure (2.6.12) */
	if (master == NULL) {
		printk(KERN_ERR "mcpart: cannot get mtd0\n");
		return -ENODEV;
	}
	printk(KERN_INFO "mcpart: mtd0 '%s' size=%u erasesize=%u; adding 'mc' off=%u size=%u (ro)\n",
	       master->name, master->size, master->erasesize,
	       (unsigned)MC_PART_OFF, (unsigned)MC_PART_SIZE);

	if (MC_PART_OFF + MC_PART_SIZE > master->size) {
		printk(KERN_ERR "mcpart: partition past end of mtd0\n");
		put_mtd_device(master);
		master = NULL;
		return -EINVAL;
	}
	return add_mtd_partitions(master, mc_parts, 1);
}

static void __exit mcpart_exit(void)
{
	if (master) {
		del_mtd_partitions(master);
		put_mtd_device(master);
		master = NULL;
	}
}

module_init(mcpart_init);
module_exit(mcpart_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("read-only MTD partition for the media-center squashfs (ScreenBeam 750)");
