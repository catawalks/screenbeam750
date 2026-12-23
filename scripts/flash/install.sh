#!/bin/sh
# install.sh - the whole golden install, run on the STOCK unit's root shell (BusyBox 1.1.3 ash).
# Started by sb-install.ps1 from a copy in RAM:   cp /tmp/u/sbinstall/install.sh /tmp/sbi.sh; sh /tmp/sbi.sh GO
#   sh /tmp/sbi.sh check [raw]   every check and the backup, but the flash is NOT written
#   sh /tmp/sbi.sh GO [raw]      the install
#   raw = a partition such as /dev/sda3: the backup goes there raw instead of into a file on the stick
# The stick's FAT partition is mounted read-write on /tmp/u and holds sbinstall/ with kernel_block.bin,
# opt_image.bin, table_block.bin and SHA1SUMS.  Order: cheap checks, firmware copy to RAM, backup
# (verified), and only then the flash, every write read back.  Lines starting SBI- are for the PC script.
MODE=$1; RAW=$2
U=/tmp/u; S=$U/sbinstall; G=/tmp/g; R=/dev/mtd/discro; D=/dev/mtdblock/disc; B=131072
# stock 2.15.46.0: boot table (block 128), and the firmware as make_unit_set.py lays it out
STOCK_TABLE=4d6c69f9903d8f1e63ba843f062f09fc1e94662b
AUDIO_SUM=8af3ca2c9c3696dd60e08daf83e855d41dba112f
VIDEO_SUM=31ac6e328d81ea470d78e2a47a01993459515f72
say() { echo "SBI-$*"; }
fail() { echo "SBI-FAIL $*"; exit 1; }
sum() { sha1sum | cut -c1-40; }
size() { ls -l $1 | awk '{print $5}'; }
case "$MODE" in check|GO) ;; *) fail "usage: sh /tmp/sbi.sh check|GO [raw partition]";; esac
[ "$0" = /tmp/sbi.sh ] || fail "run the copy in RAM: cp $S/install.sh /tmp/sbi.sh; sh /tmp/sbi.sh $MODE"
[ -c $R ] && [ -b $D ] || fail "no whole-chip device: this is not the stock kernel"
DEV=`awk '$2=="/tmp/u"{print $1}' /proc/mounts`
[ -n "$DEV" ] || fail "the stick is not mounted on $U"

# a second run after a failed write (same start, files and backup already done) goes straight to the flash
if [ ! -f $G/.ready ]; then
# --- 1. the install files, copied to RAM and checked
say "STEP 1/6 files"
mkdir -p $G
for f in table_block.bin kernel_block.bin opt_image.bin; do
  [ -f $S/$f ] || fail "$f is missing from sbinstall on the stick"
  cp $S/$f $G/$f || fail "cannot copy $f to RAM"
  want=`grep " $f\$" $S/SHA1SUMS | cut -c1-40`
  [ -n "$want" ] && [ "`sum < $G/$f`" = "$want" ] || fail "$f does not match SHA1SUMS"
done
[ "`size $G/table_block.bin`" = $B ] || fail "table_block.bin is not one block"
[ "`size $G/kernel_block.bin`" = 6815744 ] || fail "kernel_block.bin is not 52 blocks"
OS=`size $G/opt_image.bin`; ON=$(($OS / $B))
[ $(($ON * $B)) = "$OS" ] && [ $ON -ge 1 ] && [ $ON -le 68 ] || fail "opt_image.bin is not 1-68 whole blocks"

# --- 2. bad blocks: none where the boot blocks and the /opt image go
say "STEP 2/6 bad blocks"
K=/tmp/dmesg0.txt; [ -f $K ] || dmesg > $K; grep -q dump_BBT $K || fail "the bad-block list is not in the kernel log (run this right after the start)"
BBL=`grep -A 120 dump_BBT $K | sed -n 's/^\[[0-9]*\] *([0-9]*, *\([0-9]*\),.*/\1/p'`
for b in $BBL; do
  if [ $b -ge 128 ] && [ $b -le 203 ]; then fail "bad block $b is in the boot area 128-203: not supported"; fi
  if [ $b -ge 256 ] && [ $b -le 323 ]; then fail "bad block $b is in the image area 256-323: not supported"; fi
done
say "bad blocks: `echo $BBL`"

# --- 3. this unit must have the stock table; its own firmware is copied to RAM
say "STEP 3/6 unit firmware"
T=`dd if=$R bs=$B skip=128 count=1 2>/dev/null | sum`
[ "$T" = "`sum < $G/table_block.bin`" ] && fail "this unit already has the golden boot table: nothing to install"
[ "$T" = $STOCK_TABLE ] || fail "boot table $T is not the stock 2.15.46.0 one: use the PC method (make_unit_set.py)"
mkfw() {   # name, first block, whole blocks, rest in 8-byte units, padding in 8-byte units, expected sum
  dd if=$R bs=$B skip=$2 count=$3 of=$G/$1 2>/dev/null || fail "cannot read $1"
  dd if=$R bs=$B skip=$(($2 + $3)) count=1 of=$G/t.blk 2>/dev/null || fail "cannot read $1"
  dd if=$G/t.blk bs=8 count=$4 2>/dev/null >> $G/$1
  dd if=/dev/zero bs=8 count=$5 2>/dev/null | tr '\000' '\377' >> $G/$1
  rm -f $G/t.blk
  [ "`sum < $G/$1`" = $6 ] || fail "$1 is not the stock 2.15.46.0 firmware: use the PC method (make_unit_set.py)"
}
mkfw audio_block.bin 165 7 1959 14425 $AUDIO_SUM
mkfw video_block.bin 173 14 6840 9544 $VIDEO_SUM

# --- 4. backup of the whole chip, verified
say "STEP 4/6 backup of the whole flash (256 MB, several minutes)"
if [ -n "$RAW" ]; then
  [ -b "$RAW" ] || fail "$RAW is not a partition"
  [ "$RAW" != "$DEV" ] || fail "$RAW is the partition with the install files"
  dd if=$R of=$RAW bs=$B count=2048 2>/dev/null; M1=`dd if=$R bs=$B count=2048 2>/dev/null | md5sum | cut -c1-32`
  sync
  M2=`dd if=$RAW bs=$B count=2048 2>/dev/null | md5sum | cut -c1-32`
  NAME=$RAW
else
  FREE=`df -k $U | tail -1 | awk '{print $(NF-2)}'`
  [ "$FREE" -ge 270000 ] 2>/dev/null || fail "the stick needs 270 MB free, has $FREE KB"
  BK=$U/nand_backup.tmp; rm -f $BK
  dd if=$R of=$BK bs=$B count=2048 2>/dev/null; M1=`dd if=$R bs=$B count=2048 2>/dev/null | md5sum | cut -c1-32`
  sync
  # mount again so the comparison reads the stick, not the cache
  umount $U || fail "cannot unmount the stick"
  mount -t vfat $DEV $U || fail "cannot mount the stick again"
  [ "`size $BK`" = 268435456 ] || fail "the backup file is not 256 MB"
  M2=`md5sum < $BK | cut -c1-32`
  NAME=nand_stock_backup_$M1.bin
  [ "$M1" = "$M2" ] && { rm -f $U/$NAME; mv $BK $U/$NAME; echo "$M1  $NAME" > $U/nand_stock_backup_$M1.md5; }
fi
[ -n "$M1" ] && [ "$M1" = "$M2" ] || fail "the backup does not read back equal ($M1 / $M2)"
sync
say "backup OK $NAME md5 $M1"
if [ -z "$RAW" ]; then umount $U || fail "cannot unmount the stick"; fi
say "STEP 5/6 stick released"
echo "$NAME md5 $M1" > $G/.ready
else
  say "files and backup already done in this start: `cat $G/.ready`"
fi
BKINFO=`cat $G/.ready`
ON=$((`size $G/opt_image.bin` / $B))
if [ "$MODE" = check ]; then say "CHECK-OK backup made, nothing written to the flash"; exit 0; fi

# --- 6. the flash; every file is read back.  From here on: no power cut.
say "STEP 6/6 writing the flash - DO NOT CUT THE POWER"
w() {   # file, first block, blocks
  dd if=$G/$1 of=$D bs=$B seek=$2 conv=notrunc 2>/dev/null || fail "write of $1 failed - DO NOT power off, run again"
  sync
  a=`sum < $G/$1`
  b=`dd if=$R bs=$B skip=$2 count=$3 2>/dev/null | sum`
  [ "$a" = "$b" ] || fail "$1 does not read back - DO NOT power off, run again"
  say "written $1"
}
w table_block.bin 128 1
w kernel_block.bin 129 52
w audio_block.bin 181 8
w video_block.bin 189 15
w opt_image.bin 256 $ON
sync
say "DONE backup $BKINFO"
