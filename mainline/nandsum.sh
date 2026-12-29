#!/bin/sh
# SHA-1 of a few NAND block ranges, to compare a kernel's NAND reads with another's.
#   nandsum.sh <device>      vendor kernel: /dev/nand0     mainline: /dev/mtd0ro
D=$1
for r in "0 1" "128 1" "129 52" "181 8" "189 15" "255 1" "256 4" "448 4" "1000 2" "1820 4" "1946 2" "2040 8"; do
  set -- $r
  echo "blk $1 x$2: $(dd if=$D bs=131072 skip=$1 count=$2 2>/dev/null | sha1sum | cut -c1-40)"
done
