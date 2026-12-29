#!/bin/bash
# Build the mainline kernel for the ScreenBeam 750 and append the device tree.
#   bash mainline/build.sh [tag] [full] [z]
# Environment (all optional except where noted):
#   CROSS_COMPILE  little-endian MIPS32 toolchain prefix (default mipsel-linux-); its gcc must
#                  be able to link static programs (the port was built with the Bootlin
#                  mips32el uclibc toolchain, gcc 15)
#   SB_HOME        work folder (default ~/sb750-mainline): kernel source, firmware, build
#   SB_SRC SB_BUILD SB_FW SB_OUT   override single folders (SB_OUT default: mainline/out)
#   SB_BUSYBOX     a static mipsel busybox for the initramfs (default $SB_HOME/busybox)
#   SB_ROOTFS      for "full" only, REQUIRED there: an unpacked root file system of the unit
#   SB_PRIVATE     optional folder with wpa_supplicant, dropbear and YOUR OWN Wi-Fi
#                  configuration and SSH keys to put into a test image (never share that image)
# "z": a compressed, self-extracting image (xz) instead of the raw one, to fit the 52-block
# (6,815,744-byte) kernel slot on NAND. Same file name pattern; it still starts at 0x80100000.
# "full": instead of the small test initramfs, the unit's real root file system
# ($SB_ROOTFS: the root file system inside the golden kernel #123, or your own unit's; an image
# built from a root file system that holds Wi-Fi keys or SSH keys must never be shared) with
# its rcS adapted for mainline.
# Output: $SB_OUT/vmlinux-<ver>-<tag>.bin  (raw image: for /bin/sbkexec, or packed for the NAND kernel slot)
set -e -o pipefail
V=6.18.71
TAG=${1:-m1}
FULL=${2:-}
ZMODE=${3:-}
[ "$FULL" = z ] && { FULL=; ZMODE=z; }
# "ubitest" (any position): a test device tree in which blocks 230-254 are a writeable partition
# of their own ("ubitest") instead of part of the read-only "boot" - for UBI trials there.
UBITEST=; for a in "$@"; do [ "$a" = ubitest ] && UBITEST=1; done
[ "$FULL" = ubitest ] && FULL=; [ "$ZMODE" = ubitest ] && ZMODE=
# "ubidata=<first block>" (any position): a test device tree in which the top of the "data"
# partition, from that block to block 1823, is a partition of its own ("ubitest"). The vendor
# kernel still sees those blocks as part of its YAFFS2 /opt: use only blocks that are blank,
# and erase them again before the vendor kernel writes to /opt for long.
UBIDATA=; for a in "$@"; do case "$a" in ubidata=*) UBIDATA=${a#ubidata=};; esac; done
case "$FULL" in ubidata=*) FULL=;; esac; case "$ZMODE" in ubidata=*) ZMODE=;; esac
HERE=$(cd "$(dirname "$0")" && pwd)
SB_HOME=${SB_HOME:-$HOME/sb750-mainline}
SRC=${SB_SRC:-$SB_HOME/linux-$V}
O=${SB_BUILD:-$SB_HOME/build}
OUT=${SB_OUT:-$HERE/out}
BUSYBOX=${SB_BUSYBOX:-$SB_HOME/busybox}
export ARCH=mips
export CROSS_COMPILE=${CROSS_COMPILE:-mipsel-linux-}
[ -x "$BUSYBOX" ] || { echo "no static mipsel busybox at $BUSYBOX (set SB_BUSYBOX)"; exit 1; }
[ -d "$SRC" ] || { echo "no kernel source at $SRC (run fetch.sh first)"; exit 1; }
mkdir -p $O $OUT
bash $HERE/apply.sh $SRC
# initramfs files are read from /mnt/d: make sure they are LF and the list is current
sed -i 's/\r$//' $HERE/init $HERE/initramfs.list
# the two files that name folders are made here from their templates
sed "s|@HERE@|$HERE|g; s|@O@|$O|g; s|@BUSYBOX@|$BUSYBOX|g" $HERE/initramfs.list > $O/initramfs.list
sed "s|@HERE@|$HERE|g; s|@O@|$O|g" $HERE/sb750.config > $O/sb750.config
# Second initramfs list, made here: firmware (fetched by fetch.sh) and, when it exists, the
# private overlay $SB_PRIVATE (Wi-Fi and SSH userland copied from your unit, with your Wi-Fi
# configuration and SSH keys: keep it out of any repository, and never share an image built
# with it).
X=$O/initramfs-extra.list
: > $X
FWDIR=${SB_FW:-$SB_HOME/firmware}
FW=$FWDIR/rtlwifi/rtl8192dufw.bin
[ -f $FW ] && echo "file /lib/firmware/rtlwifi/rtl8192dufw.bin $FW 644 0 0" >> $X
# firmware for Realtek USB Bluetooth adapters (RTL8761BU: Edimax BT-8500 and others)
BTFW=$FWDIR/rtl_bt
if [ -f $BTFW/rtl8761bu_fw.bin ]; then
  echo "dir /lib/firmware/rtl_bt 755 0 0" >> $X
  for f in rtl8761bu_fw.bin rtl8761bu_config.bin; do echo "file /lib/firmware/rtl_bt/$f $BTFW/$f 644 0 0" >> $X; done
fi
# our own user-space tools, static
UG=${CROSS_COMPILE}gcc
$UG -static -Os -Wall -o $O/sbyaffs $HERE/sbyaffs.c
echo "file /bin/sbyaffs $O/sbyaffs 755 0 0" >> $X
$UG -static -Os -Wall -o $O/sbi2cscan $HERE/sbi2cscan.c
echo "file /bin/sbi2cscan $O/sbi2cscan 755 0 0" >> $X
$UG -static -Os -Wall -o $O/sbusbphy $HERE/sbusbphy.c
echo "file /bin/sbusbphy $O/sbusbphy 755 0 0" >> $X
$UG -static -Os -Wall -o $O/sbnandtest $HERE/sbnandtest.c
echo "file /bin/sbnandtest $O/sbnandtest 755 0 0" >> $X
$UG -static -Os -Wall -o $O/sbkexec $HERE/sbkexec.c
echo "file /bin/sbkexec $O/sbkexec 755 0 0" >> $X
sed 's/\r$//' $HERE/sbflashk > $O/sbflashk
echo "file /bin/sbflashk $O/sbflashk 755 0 0" >> $X
sed 's/\r$//' $HERE/nandsum.sh > $O/nandsum.sh
echo "file /nandsum.sh $O/nandsum.sh 755 0 0" >> $X
sed 's/\r$//' $HERE/blksum.sh > $O/blksum.sh
echo "file /blksum.sh $O/blksum.sh 755 0 0" >> $X
PRIV=${SB_PRIVATE:-$HERE/private}
if [ -f $PRIV/wpa_supplicant ]; then
  cat >> $X <<EOL
file /usr/sbin/wpa_supplicant $PRIV/wpa_supplicant 755 0 0
file /usr/sbin/wpa_cli $PRIV/wpa_cli 755 0 0
file /usr/sbin/dropbearmulti $PRIV/dropbearmulti 755 0 0
file /etc/wpa_supplicant.conf $PRIV/wpa_supplicant.conf 600 0 0
file /usr/share/udhcpc/default.script $PRIV/default.script 755 0 0
dir /etc/dropbear 700 0 0
file /etc/dropbear/hk_ed25519 $PRIV/hk_ed25519 600 0 0
file /root/.ssh/authorized_keys $PRIV/authorized_keys 600 0 0
EOL
  echo "private overlay included: do not share this image"
fi
DTS=$HERE/rtd1185-sbwd100b.dts
if [ -n "$UBITEST" ]; then
  DTS=$O/sb-ubitest.dts
  awk '/reg = <0x00000000 0x02000000>;/ { sub(/0x02000000/, "0x01cc0000"); print; getline; print; getline; print
         print "\t\t\t\tpartition@1cc0000 {\n\t\t\t\t\tlabel = \"ubitest\";\n\t\t\t\t\treg = <0x01cc0000 0x00320000>;\n\t\t\t\t};"
         print "\t\t\t\tpartition@1fe0000 {\n\t\t\t\t\tlabel = \"marker\";\n\t\t\t\t\treg = <0x01fe0000 0x00020000>;\n\t\t\t\t\tread-only;\n\t\t\t\t};"
         next } { print }' $HERE/rtd1185-sbwd100b.dts > $DTS
  grep -q ubitest $DTS || { echo "ubitest device tree not made"; exit 1; }
  echo "TEST device tree: blocks 230-254 are the partition ubitest"
fi
if [ -n "$UBIDATA" ]; then
  [ "$UBIDATA" -gt 448 ] && [ "$UBIDATA" -lt 1823 ] || { echo "ubidata: block out of range"; exit 1; }
  DTS=$O/sb-ubidata.dts
  off=$(printf '%08x' $((UBIDATA * 131072))); dsz=$(printf '%08x' $(((UBIDATA - 448) * 131072)))
  usz=$(printf '%08x' $(((1824 - UBIDATA) * 131072)))
  awk -v off=$off -v dsz=$dsz -v usz=$usz '/reg = <0x03800000 0x0ac00000>;/ { sub(/0x0ac00000/, "0x" dsz); print; getline; print
         print "\t\t\t\tpartition@" off " {\n\t\t\t\t\tlabel = \"ubitest\";\n\t\t\t\t\treg = <0x" off " 0x" usz ">;\n\t\t\t\t};"
         next } { print }' $HERE/rtd1185-sbwd100b.dts > $DTS
  grep -q ubitest $DTS || { echo "ubidata device tree not made"; exit 1; }
  echo "TEST device tree: blocks $UBIDATA-1823 are the partition ubitest"
fi
make -C $SRC O=$O KCONFIG_ALLCONFIG=$O/sb750.config allnoconfig >/dev/null
if [ "$FULL" = full ]; then
  ROOTFS=${SB_ROOTFS:?full needs SB_ROOTFS: an unpacked root file system of the unit}
  # the real rcS, adapted (see mkrcs.py)
  sed 's/\r$//' $HERE/mkrcs.py > $O/mkrcs.py
  python3 $O/mkrcs.py $ROOTFS/etc/init.d/rcS $O/rcS-mainline
  sh -n $O/rcS-mainline
  # inittab: the vendor one starts a shell on the console and one on ttyS0. On mainline both are
  # the serial line, so two shells shared every typed character (a command was split between
  # them, 2026-12-26). Keep only the ttyS0 one: init gives it the line as controlling terminal,
  # so Ctrl-C works there too.
  grep -qx '::respawn:-/bin/sh' $ROOTFS/etc/inittab || { echo "inittab: console shell line not found"; exit 1; }
  grep -vx '::respawn:-/bin/sh' $ROOTFS/etc/inittab > $O/inittab-mainline
  grep -q '^ttyS0::respawn:' $O/inittab-mainline || { echo "inittab: no ttyS0 shell left"; exit 1; }
  F=$O/initramfs-full.list
  {
    echo "file /etc/init.d/rcS $O/rcS-mainline 755 0 0"
    echo "file /etc/inittab $O/inittab-mainline 644 0 0"
    echo "file /bin/sbyaffs $O/sbyaffs 755 0 0"
    echo "file /bin/sbi2cscan $O/sbi2cscan 755 0 0"
    echo "file /bin/sbnandtest $O/sbnandtest 755 0 0"
    echo "file /bin/sbflashk $O/sbflashk 755 0 0"
    echo "file /bin/sbkexec $O/sbkexec 755 0 0"
    echo "file /blksum.sh $O/blksum.sh 755 0 0"
    # the root file system's own busybox (1.24) has no UBI tools: a second, current one for them
    echo "file /bin/busybox-ml $BUSYBOX 755 0 0"
    for t in ubiattach ubidetach ubimkvol ubirmvol ubiupdatevol; do echo "slink /bin/$t busybox-ml 777 0 0"; done
    echo "dir /lib/firmware 755 0 0"
    echo "dir /lib/firmware/rtlwifi 755 0 0"
    echo "file /lib/firmware/rtlwifi/rtl8192dufw.bin $FW 644 0 0"
    if [ -f $BTFW/rtl8761bu_fw.bin ]; then
      echo "dir /lib/firmware/rtl_bt 755 0 0"
      for f in rtl8761bu_fw.bin rtl8761bu_config.bin; do echo "file /lib/firmware/rtl_bt/$f $BTFW/$f 644 0 0"; done
    fi
  } > $F
  $SRC/scripts/config --file $O/.config --set-str INITRAMFS_SOURCE "$ROOTFS $F"
  make -C $SRC O=$O olddefconfig >/dev/null
  echo "full root file system included: do not share this image"
fi
if [ "$ZMODE" = z ]; then
  $SRC/scripts/config --file $O/.config -d KERNEL_GZIP -e KERNEL_XZ \
      -d INITRAMFS_COMPRESSION_GZIP -e INITRAMFS_COMPRESSION_NONE
  make -C $SRC O=$O olddefconfig >/dev/null
fi
# every line of the fragment must have survived
miss=0
while read -r l; do
  case "$l" in ''|'#'*) continue;; esac
  case "$l" in CONFIG_INITRAMFS_SOURCE=*) [ "$FULL" = full ] && continue;; esac
  case "$l" in CONFIG_INITRAMFS_COMPRESSION_GZIP=*) [ "$ZMODE" = z ] && continue;; esac
  grep -qxF "$l" $O/.config || { echo "CONFIG LOST: $l"; miss=1; }
done < $O/sb750.config
[ $miss = 0 ] || exit 1
if [ "$ZMODE" = z ]; then
  make -C $SRC O=$O -j$(nproc) SB_ZLOAD=1 vmlinuz.bin 2>&1 | tail -${BUILD_TAIL:-15}
  $O/scripts/dtc/dtc -q -I dts -O dtb -o $O/sb.dtb $DTS
  cat $O/arch/mips/boot/vmlinuz.bin $O/sb.dtb > $OUT/vmlinux-$V-$TAG.bin
  sz=$(stat -c %s $OUT/vmlinux-$V-$TAG.bin)
  echo "compressed image: $sz bytes; the NAND kernel slot holds 6815744 ($((6815744 - sz)) to spare)"
else
make -C $SRC O=$O -j$(nproc) vmlinux 2>&1 | tail -${BUILD_TAIL:-15}
${CROSS_COMPILE}objcopy -O binary -R .note -R .comment -S $O/vmlinux $O/vmlinux.bin
$O/scripts/dtc/dtc -q -I dts -O dtb -o $O/sb.dtb $DTS
app=$(${CROSS_COMPILE}nm $O/vmlinux | awk '$3=="__appended_dtb"{print $1}')
end=$(printf '%x' $((0x80100000 + $(stat -c %s $O/vmlinux.bin))))
echo "__appended_dtb=$app  image end=$end"
[ "${app#ffffffff}" = "$end" ] || { echo "image does not end at __appended_dtb"; exit 1; }
cat $O/vmlinux.bin $O/sb.dtb > $OUT/vmlinux-$V-$TAG.bin
fi
${CROSS_COMPILE}nm -n $O/vmlinux > $OUT/System.map-$V-$TAG
ls -l $OUT/vmlinux-$V-$TAG.bin; sha1sum $OUT/vmlinux-$V-$TAG.bin
${CROSS_COMPILE}readelf -h $O/vmlinux | grep Entry
echo BUILD-OK
