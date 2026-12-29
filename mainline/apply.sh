#!/bin/bash
# Put our RTD1185 additions into a pristine mainline tree (idempotent).
#   apply.sh <kernel source folder>
# tree/ is copied over the source; additions.txt lists the Kconfig symbols and
# Makefile lines that hook the new files in.
set -e
SRC=$1
HERE=$(cd "$(dirname "$0")" && pwd)
# the NAND driver was rtd1185_nand_ro.c (symbol MTD_NAND_RTD1185_RO, now unused) until 2026-12-24
rm -f $SRC/drivers/mtd/nand/rtd1185_nand_ro.c
cp -r $HERE/tree/. $SRC/
(cd $HERE/tree && find . -type f) | while read -r f; do sed -i 's/\r$//' "$SRC/$f"; done
python3 - "$SRC" "$HERE/additions.txt" <<'PY'
import sys, re
src, lst = sys.argv[1], sys.argv[2]
blocks = re.split(r'^=== ', open(lst).read().replace('\r', ''), flags=re.M)[1:]
for b in blocks:
    head, body = b.split('\n', 1)
    kind, path, key = head.split()[:3]
    p = src + '/' + path
    s = open(p).read()
    if key in s:
        continue
    body = body.strip('\n') + '\n'
    if kind == 'makefile':
        s = s.rstrip('\n') + '\n' + body
    else:                      # kconfig: before the given marker text (rest of the head line)
        marker = head.split(None, 3)[3]
        i = s.rindex(marker)
        s = s[:i] + body + '\n' + s[i:]
    open(p, 'w').write(s)
    print('hooked', key, 'into', path)
PY
# Compressed image ("build.sh <tag> ... z"): the self-extracting vmlinuz sits where the bootcode
# and sbkexec put a kernel (0x80100000) and unpacks the real kernel into the large RAM area at
# 0x82000000. (Until 2026-12-24 it was 0x80a00000, in the 27 MB below the audio firmware: an
# image whose end crossed 0x81800000 did not start.)
P=$SRC/arch/mips/generic/Platform
if ! grep -q SB_ZLOAD $P; then
  python3 - $P <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
a = "load-$(CONFIG_MIPS_GENERIC)\t+= 0xffffffff80100000\n"
assert a in s
s = s.replace(a, "load-$(CONFIG_MIPS_GENERIC)\t+= $(if $(SB_ZLOAD),0xffffffff82000000,0xffffffff80100000)\n"
                 "zload-$(CONFIG_MIPS_GENERIC)\t+= 0xffffffff80100000\n", 1)
open(p, "w").write(s)
print("hooked SB_ZLOAD into arch/mips/generic/Platform")
PY
fi
sed -i 's/\$(if \$(SB_ZLOAD),0xffffffff80a00000,/$(if $(SB_ZLOAD),0xffffffff82000000,/' $P
grep -q 'SB_ZLOAD),0xffffffff82000000' $P || { echo "SB_ZLOAD address not set in $P"; exit 1; }
# The unpacker never flushed the caches ("FIXME: should we flush cache here?"). When the image is
# started by kexec, the previous kernel sat at the same addresses, and the processor still held
# lines of ITS code in the instruction cache: the new kernel then ran old instructions wherever
# those lines survived. Found 2026-12-28 with m28z: set_cpu_online() of the old kernel ran, wrote
# the old kernel's address, and the scheduler set-up crashed on an empty online mask. Kernels up
# to m27z only started because their code before the first change was the same as the launcher's.
# 24Kc caches: 32 KB each, 4 ways, 32-byte lines; index operations over 64 KB of KSEG0 reach every
# line of both (written back and invalidated for data, invalidated for instructions).
P=$SRC/arch/mips/boot/compressed/decompress.c
if ! grep -q sb_flush_caches $P; then
  python3 - $P <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
a = "\t/* FIXME: should we flush cache here? */\n"
assert s.count(a) == 1
s = s.replace(a, "\tsb_flush_caches();\n")
b = "void decompress_kernel(unsigned long boot_heap_start)\n"
assert s.count(b) == 1
s = s.replace(b, """static void sb_flush_caches(void)
{
	unsigned long a;

	for (a = 0x80000000UL; a < 0x80010000UL; a += 32)
		__asm__ __volatile__(
			".set push\\n.set mips32\\n"
			"cache 0x01, 0(%0)\\n"	/* Index_Writeback_Inv_D */
			"cache 0x00, 0(%0)\\n"	/* Index_Invalidate_I */
			".set pop\\n" : : "r" (a));
}

""" + b)
open(p, "w").write(s)
print("hooked the cache flush into the unpacker")
PY
fi
grep -q 'sb_flush_caches();' $P || { echo "cache flush not in $P"; exit 1; }
echo APPLY-OK
