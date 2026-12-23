#!/usr/bin/env python3
# patch_rtk_parts_v5.py  (#122+) - static NAND partition table v5 (2026-12-19).
#
# v4 (#121, an earlier script not in this repository) kept a 2 MB "spare" (sbcfg settings block +
# layout marker) and a 14 MB "sbstore" (fallback blob of /opt) between "mc" and "data". The owner
# decided to give both to /opt: settings moved into a file on /opt, the blob fallback was dropped.
#   mtd0 rtk_nand whole chip   (absolute-offset users: flash_kernel.sh, mc loop mount, layout marker)
#   mtd1 boot    blk    0-255   32MB  bootcode + VERONA table + kernel + A/V firmware;
#                                     blk 255 = layout marker "SBLAYOUT5"
#   mtd2 mc      blk  256-447   24MB  media-center squashfs image (uses 256-415)
#   mtd3 data    blk  448-1823 172MB  YAFFS2 /opt
#   mtd4 rest    blk 1824-end   28MB  bad blocks + vendor config + factory/MAC/BBT (untouched)
#   mtd5 disc    whole chip again (appended by the vendor add_mtd_partitions)
# rcS finds "data" by name and mounts YAFFS2 on it only when block 255 starts with SBLAYOUT5
# (src/yaffs/patch_rcs_yaffs.py), so a v5 kernel never mounts a "data" range laid out differently.
# Kernels with an older table (<= #121) must NOT be booted on a v5 chip without "noyaffs".
#
# The kernel also IGNORES any mtdparts= from the bootloader (see the comment near the end).
#
#   patch_rtk_parts_v5.py            apply (idempotent: replaces an older table if present)
#   patch_rtk_parts_v5.py --revert   remove
import sys

P = "/root/sbrootfs/kernelsrc/linux-2.6.12/drivers/mtd/nand/rtk_nand.c"
s = open(P).read()
B, E = "/* SB116-BEGIN */", "/* SB116-END */"

def strip(s):
    while B in s:
        i = s.index(B); j = s.index(E, i) + len(E)
        if s[j:j+1] == "\n": j += 1
        s = s[:i] + s[j:]
    return s

if "--revert" in sys.argv:
    open(P, "w").write(strip(s)); print("[rtk_parts v5] reverted"); sys.exit(0)
if B in s:
    if "partition table v5" in s and "ignoring bootloader mtdparts" in s:
        print("[rtk_parts v5] already patched - skipping"); sys.exit(0)
    s = strip(s)          # replace an older table
if "rtk_parts[]" in s:
    print("ERROR: #109 patch_rtk_parts.py is applied; revert that patch first (the revert script is not part of this repository)", file=sys.stderr); sys.exit(1)

TABLE = B + '''
/* static ScreenBeam partition table v5, registered AFTER the whole-chip mtd0 (128KB erase block) */
static struct mtd_partition rtk_parts[] = {
	{ .name = "boot",    .offset = 0x00000000, .size = 0x02000000 }, /* blk 0-255 */
	{ .name = "mc",      .offset = 0x02000000, .size = 0x01800000 }, /* blk 256-447 */
	{ .name = "data",    .offset = 0x03800000, .size = 0x0AC00000 }, /* blk 448-1823 */
	{ .name = "rest",    .offset = 0x0E400000, .size = MTDPART_SIZ_FULL }, /* blk 1824-2047 */
};
''' + E + "\n"

anchor = 'const char *ptypes[] = {"cmdlinepart", NULL};\n'
assert anchor in s, "ptypes anchor not found"
s = s.replace(anchor, anchor + TABLE, 1)

old = '''			printk(KERN_WARNING "RTK: Failed to register new nand device\\n");
			return -EAGAIN;
		}
'''
assert old in s, "whole-chip branch anchor not found"
new = old + "\t\t" + B + '''
		printk(KERN_NOTICE "RTK v5: whole chip is mtd0, adding static SB partitions (v5) after it\\n");
		if (add_mtd_partitions(rtk_mtd, rtk_parts, sizeof(rtk_parts)/sizeof(rtk_parts[0])))
			printk(KERN_WARNING "RTK: static partitions not added (whole-chip mtd0 still usable)\\n");
		''' + E + "\n"
s = s.replace(old, new, 1)
# The bootcode has two boot paths. Via its "linuxstart" variable the kernel gets only
# console=...; via its DEFAULT path (taken when linuxstart is bypassed, e.g. stray bytes on the
# serial line during a cold power-up, seen 2026-12-19) it gets
# "mtdparts=rtk_nand:9600k rootfstype=yaffs2 root=31:01", and the driver then built ONE 9.6 MB
# partition as mtd0 instead of our table: /dev/nand0 was no longer the whole chip, there was no
# "data" partition, and /opt came up empty. Ignore command-line partitions altogether.
import re
m = re.search(r"\n(\t+)if \(pnum <= 0\) \{", s)
assert m, "pnum branch anchor not found"
ins = ("\n" + m.group(1) + B + "\n" + m.group(1) +
       'if (pnum > 0) { printk(KERN_NOTICE "RTK v5: ignoring bootloader mtdparts (%d partitions)\\n", pnum); pnum = 0; }'
       + "\n" + m.group(1) + E)
s = s[:m.start()] + ins + s[m.start():]
open(P, "w").write(s)
print("[rtk_parts v5] patched: whole-chip mtd0 + 4 partitions (mtd1-4) + disc")
