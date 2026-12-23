#!/bin/bash
# build_kernel.sh <N> [--kexec-test]  - build kernel number N from the current tree state.
#
# This is THE kernel build script (2026-12-19 housekeeping: it replaces the numbered build105..119
# scripts, which are not part of this repository). What it builds, in order:
#   #104 allocator fix + #106 DVR zone 240 MB   (patch_kernel_104.py, patch_kernel_106.py)
#   #108 NAND mtdblock read fix                 (patch_mtdblock_v2.sh)
#   YAFFS2 built in, JFFS2 off                  (patch_yaffs_gcc43.py; JFFS2 removed for size)
#   partition table v5                          (patch_rtk_parts_v5.py)
#   rcS: /opt from YAFFS2, sbstore blob fallback (src/yaffs/patch_rcs_yaffs.py in the working tree)
# The patch scripts listed above sit beside this script in this repository; in the original working
# tree they are under $SB_REPO/src and $SB_REPO/dump/fw, and both places are tried. patch_rcs_yaffs.py
# is not in this repository: it installs userland files from the working tree into the initramfs.
# SB_INITRAMFS=<dir> builds with another initramfs tree (the golden image's clean one).
# Output: own-system/nand-hdmi<N>/vmlinux-<N>.bin, or with --kexec-test
#         own-system/kexec-test/vmlinux-<N>.bin (never packaged).
# The image MUST stay <= 6815744 bytes (52 NAND blocks); the script says how much is spare.
# Next: kexec-test it (src\kexec\kexec-run.ps1), then package_kernel.sh <N>, then ../flash_kernel.sh.
set -e
MSDK=/root/msdk-4.3.6-mips-EL-2.6.12.6-0.9.30.3/bin
KT=/root/sbrootfs/kernelsrc/linux-2.6.12
D="${SB_REPO:?set SB_REPO to your full ScreenBeam build tree - see docs/BUILD.md}"
N=${1:?usage: build_kernel.sh <N> [--kexec-test]}
KTEST=0; [ "$2" = "--kexec-test" ] && KTEST=1
export PATH=$MSDK:$PATH
HERE="$(cd "$(dirname "$0")" && pwd)"
# find_patch <file name> <path in the working tree>: beside this script first, then the working tree.
find_patch() {
  if [ -f "$HERE/$1" ]; then echo "$HERE/$1"
  elif [ -f "$D/$2" ]; then echo "$D/$2"
  else echo "$1 not found beside this script or at $D/$2" >&2; return 1; fi
}

grep -q -i sbdbg "$KT/init/main.c" "$KT/drivers/video/venusfb.c" && { echo "kexec debug instrumentation still in the tree: run src/kexec/unbuild_dbg.sh"; exit 1; }

if grep -q "rtk_parts\[\]" "$KT/drivers/mtd/nand/rtk_nand.c" && ! grep -q SB116-BEGIN "$KT/drivers/mtd/nand/rtk_nand.c"; then
  echo "the tree holds the old #109 (v1) partition table: revert that patch first (the revert script is not part of this repository)"; exit 1
fi
P=$(find_patch patch_rtk_parts_v5.py src/patch_rtk_parts_v5.py); python3 "$P"
grep -q 'partition table v5' "$KT/drivers/mtd/nand/rtk_nand.c" || { echo "v5 table missing"; exit 1; }
[ -f "$D/src/yaffs/patch_rcs_yaffs.py" ] || { echo "src/yaffs/patch_rcs_yaffs.py is missing from $D (it is part of the working tree, not of this repository)"; exit 1; }
python3 "$D/src/yaffs/patch_rcs_yaffs.py"
grep -q YAFFS-OPT /root/sbrootfs/initramfs/etc/init.d/rcS || { echo "rcS not patched"; exit 1; }
grep -q SBLAYOUT5 /root/sbrootfs/initramfs/etc/init.d/rcS || { echo "rcS layout guard missing"; exit 1; }
grep -q "compatibility stub" /root/sbrootfs/initramfs/usr/sbin/sbstore || { echo "initramfs sbstore is not the stub"; exit 1; }
grep -q "/opt/wifi/sbcfg.conf" /root/sbrootfs/initramfs/usr/sbin/sbcfg || { echo "initramfs sbcfg is not the file-backed one"; exit 1; }
grep -q 'SB116-BEGIN' "$KT/drivers/mtd/nand/rtk_nand.c" || { echo "partition patch markers missing"; exit 1; }

P=$(find_patch patch_kernel_104.py src/patch_kernel_104.py); python3 "$P"
P=$(find_patch patch_kernel_106.py src/patch_kernel_106.py); python3 "$P"
P=$(find_patch patch_mtdblock_v2.sh dump/fw/patch_mtdblock_v2.sh); bash "$P" >/dev/null
grep -q 'PATCH #108' "$KT/drivers/mtd/mtdblock.c" || { echo "mtdblock patch missing"; exit 1; }
P=$(find_patch patch_yaffs_gcc43.py src/patch_yaffs_gcc43.py); python3 "$P"
cd "$KT"
if grep -q '^CONFIG_JFFS2_FS=y' .config; then
  cp .config .config.pre117
  sed -i '/^CONFIG_JFFS2_/d' .config
  echo '# CONFIG_JFFS2_FS is not set' >> .config
  yes '' | make ARCH=mips oldconfig >/dev/null 2>&1 || true
fi
grep -q '^CONFIG_JFFS2_FS=y' .config && { echo "JFFS2 still enabled"; exit 1; }
grep -E '^CONFIG_ZLIB|^# CONFIG_JFFS2_FS' .config
grep -q '^CONFIG_YAFFS_YAFFS2=y' .config || { echo "YAFFS2 not selected"; exit 1; }

# Which initramfs tree goes into the kernel: the working one, or (SB_INITRAMFS=...) another, e.g. the
# clean tree for the golden image made by src/golden/make_initramfs.sh. .config is put back afterwards.
INITRD=${SB_INITRAMFS:-/root/sbrootfs/initramfs}
[ -x "$INITRD/etc/init.d/rcS" ] || { echo "no initramfs tree at $INITRD"; exit 1; }
sed -i "s#^CONFIG_INITRAMFS_SOURCE=.*#CONFIG_INITRAMFS_SOURCE=\"$INITRD\"#" .config
trap 'sed -i "s#^CONFIG_INITRAMFS_SOURCE=.*#CONFIG_INITRAMFS_SOURCE=\"/root/sbrootfs/initramfs\"#" "$KT/.config"' EXIT
rm -f usr/initramfs_data.cpio usr/initramfs_data.cpio.gz usr/initramfs_data.o usr/built-in.o usr/initramfs_list
echo "initramfs: $INITRD"

echo $((N-1)) > .version
rm -f vmlinux vmlinux.bin
if ! make -j"$(nproc)" ARCH=mips CROSS_COMPILE=mipsel-linux- vmlinux > /tmp/build$N.log 2>&1; then
  echo "=== MAKE FAILED ==="; grep -E 'error|Error|\*\*\*' /tmp/build$N.log | tail -30; exit 1
fi
grep -q "#$N " include/linux/compile.h || { echo "ERROR: UTS_VERSION is not #$N"; grep UTS_VERSION include/linux/compile.h; exit 1; }
OUT="$D/own-system/nand-hdmi$N"; [ $KTEST = 1 ] && OUT="$D/own-system/kexec-test"; mkdir -p "$OUT"
mipsel-linux-objcopy -O binary vmlinux "$OUT/vmlinux-$N.bin"
echo "UTS: $(grep UTS_VERSION include/linux/compile.h)"
ls -la "$OUT/"
echo "52 blocks hold 6815744 bytes; this kernel: $(stat -c %s "$OUT/vmlinux-$N.bin")"
SZ=$(stat -c %s "$OUT/vmlinux-$N.bin")
[ "$SZ" -le 6815744 ] && echo "FITS 52 blocks: $((6815744-SZ)) bytes spare" || echo "TOO BIG by $((SZ-6815744)) bytes"
echo "built with initramfs $INITRD"
echo BUILD$N-DONE
