#!/bin/sh
# SHA-1 of every NAND block in a range, one line per block.
#   blksum.sh <device> [first] [last]     vendor kernel: /dev/nand0     mainline: /dev/mtd0ro
D=$1; b=${2:-0}; L=${3:-2047}
while [ $b -le $L ]; do
  echo "$b $(dd if=$D bs=131072 skip=$b count=1 2>/dev/null | sha1sum | cut -c1-40)"
  b=$((b+1))
done
