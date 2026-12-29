#!/bin/bash
HERE=$(cd "$(dirname "$0")" && pwd)
# package.sh <tag> - pack own-system/mainline/vmlinux-<ver>-<tag>.bin (a compressed "z" image that
# was kexec-tested) as a NAND block set in the #105 layout, with the vendor-kernel packer:
#   bash mainline/bench/package.sh m20z
# Output: own-system/nand-hdmi-ml-<tag>/ {table_block.bin, kernel_block.bin, ...}; flash it from
# kernel #122 with src/restore/flash_kernel.sh nand-hdmi-ml-<tag>, or from a running mainline
# system with /bin/sbflashk.
set -e
V=6.18.71; TAG=${1:?usage: package.sh <tag>}
R=$HERE/../..
N=-ml-$TAG
mkdir -p $R/own-system/nand-hdmi$N
cp $R/own-system/mainline/vmlinux-$V-$TAG.bin $R/own-system/nand-hdmi$N/vmlinux-$N.bin
[ "$(stat -c %s $R/own-system/nand-hdmi$N/vmlinux-$N.bin)" -le 6815744 ] || { echo "image larger than the 52-block slot"; exit 1; }
sed 's/\r$//' $R/src/restore/kernel-scripts/package_kernel.sh > /root/pkgml.sh
bash /root/pkgml.sh "$N"
