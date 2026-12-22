#!/bin/bash
# CORRECT NAND mtdblock read fix (regex-based, whitespace-tolerant).
# Always page-aligned NAND reads; serve any 512B sector from a 1-page bounce cache.
set -e
K=/root/sbrootfs/kernelsrc/linux-2.6.12/drivers/mtd
MB=$K/mtdblock.c
BD=$K/mtd_blkdevs.c
[ -f $MB.bak ] && [ -f $BD.bak ] || { echo "missing .bak baselines"; exit 1; }
cp $MB.bak $MB
cp $BD.bak $BD

python3 - "$MB" <<'PY'
import sys,re
f=sys.argv[1]; s=open(f).read()

# 1) bounce buffer + cache decls before readsect
decls=('/* PATCH #108: NAND needs page-aligned reads; serve any 512B sector from a\n'
       '   1-page bounce cache (blktrans request thread is single-threaded). */\n'
       'static char nand_rd_page[4096];\n'
       'static unsigned long nand_rd_pbase = ~0UL;\n'
       'static struct mtd_info *nand_rd_mtd;\n\n')
assert s.count('static int mtdblock_readsect')==1
s=s.replace('static int mtdblock_readsect', decls+'static int mtdblock_readsect', 1)

# 2) replace NAND branch of readsect (whitespace-tolerant)
pat=re.compile(r'if \( mtd->type == MTD_NANDFLASH \|\| strstr\(mtd->name, "nand"\) \)\s*\{\s*'
               r'return do_cached_read\(mtdblk, block<<9, mtd->oobblock, buf\);\s*\}\s*'
               r'else\s*return do_cached_read\(mtdblk, block<<9, 512, buf\);')
new=('if ( mtd->type == MTD_NANDFLASH || strstr(mtd->name, "nand") )\n'
     '\t{\n'
     '\t\tunsigned long byte = block << 9;\n'
     '\t\tunsigned int ps = mtd->oobblock;\n'
     '\t\tunsigned long pbase = byte - (byte % ps);\n'
     '\t\tunsigned int poff = byte - pbase;\n'
     '\t\tif (nand_rd_mtd != mtd || nand_rd_pbase != pbase) {\n'
     '\t\t\tint ret = do_cached_read(mtdblk, pbase, ps, nand_rd_page);\n'
     '\t\t\tif (ret) { nand_rd_pbase = ~0UL; return ret; }\n'
     '\t\t\tnand_rd_pbase = pbase; nand_rd_mtd = mtd;\n'
     '\t\t}\n'
     '\t\tmemcpy(buf, nand_rd_page + poff, 512);\n'
     '\t\treturn 0;\n'
     '\t}\n'
     '\telse\n'
     '\t\treturn do_cached_read(mtdblk, block<<9, 512, buf);')
s,n=pat.subn(new,s,count=1); assert n==1, "readsect NAND regex n=%d"%n

# 3) invalidate read cache in writesect, AFTER its declarations (before first stmt),
#    to stay C89-clean. Insert right before the first `if(!mtd->oobblock)`.
pat_w=re.compile(r'(static int mtdblock_writesect\(.*?\{.*?)(\n\tif\(!mtd->oobblock\))', re.DOTALL)
s,n=pat_w.subn(r'\1\n\tnand_rd_pbase = ~0UL;   /* PATCH #108: drop stale read cache */\2',s,count=1)
assert n==1, "writesect regex n=%d"%n

open(f,'w').write(s)
print("mtdblock.c patched OK")
PY

python3 - "$BD" <<'PY'
import sys,re
f=sys.argv[1]; s=open(f).read()
pat=re.compile(r'case READ:\s*if \( mtd->type == MTD_NANDFLASH \|\| strstr\(mtd->name, "nand"\) \)\{.*?return 1;', re.DOTALL)
new=('case READ:\n'
     '\t\t/* PATCH #108: read every 512B sector; readsect serves it from a\n'
     '\t\t   page-aligned NAND read (vendor page-skip returned garbage). */\n'
     '\t\tfor (; nsect > 0; nsect--, block++, buf += 512)\n'
     '\t\t\tif (tr->readsect(dev, block, buf))\n'
     '\t\t\t\treturn 0;\n'
     '\t\treturn 1;')
s,n=pat.subn(new,s,count=1); assert n==1, "READ case regex n=%d"%n
open(f,'w').write(s); print("mtd_blkdevs.c READ case patched OK")
PY

echo "=== verify ==="
grep -n 'nand_rd_page\|nand_rd_pbase\|PATCH #108' $MB
grep -n 'PATCH #108\|case READ' $BD | head
echo PATCHV2-DONE
