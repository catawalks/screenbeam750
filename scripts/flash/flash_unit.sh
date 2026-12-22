D=/dev/mtdblock/disc; R=/dev/mtd/discro; G=/tmp/g
[ -b $D ] || exit 1
w() {
dd if=$G/$1 of=$D bs=131072 seek=$2 conv=notrunc || { echo FAILW $1; exit 1; }
sync
a=`cat $G/$1 | sha1sum`
b=`dd if=$R bs=131072 skip=$2 count=$3 | sha1sum`
echo "$b"
[ "$a" = "$b" ] || { echo FAILV $1; exit 1; }
echo PASSV $1
}
w table_block.bin 128 1
w kernel_block.bin 129 52
w audio_block.bin 181 8
w video_block.bin 189 15
w opt_image.bin 256 68
echo ALLDONE
