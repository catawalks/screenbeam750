#!/usr/bin/env python3
# patch_yaffs_gcc43.py (#109) - fix yaffs2 build under gcc-4.3 (MSDK).
# yaffs_mtdif.h declares yaffs_oobinfo/yaffs_noeccinfo `extern`, but yaffs_mtdif.c
# defines them `static` -> gcc-4.3 errors ("static declaration follows non-static").
# Make the definitions non-static so they match the extern header declarations.
import sys
P = "/root/sbrootfs/kernelsrc/linux-2.6.12/fs/yaffs2/yaffs_mtdif.c"
s = open(P).read()
n = 0
for sym in ("yaffs_oobinfo", "yaffs_noeccinfo"):
    old = "static struct nand_oobinfo %s = {" % sym
    new = "struct nand_oobinfo %s = {" % sym
    if old in s:
        s = s.replace(old, new, 1); n += 1
open(P, "w").write(s)
print("[yaffs gcc43] de-static'd %d oobinfo defs (0 = already patched)" % n)
