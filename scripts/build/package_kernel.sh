#!/bin/bash
# package_kernel.sh <N> - package kernel N as a NAND block set in the PROVEN #105 layout.
# (2026-12-19 housekeeping: replaces the per-kernel package scripts, which are not part of this repository.)
#   table blk 128 (VERONA table of #105 with only the kernel length + checksum changed),
#   kernel blk 129 x52 (AES-128-CBC, gKIMG, IV 0), audio/video firmware blocks = #105's, NOT moved.
# Input: own-system/nand-hdmi$N/vmlinux-$N.bin (kexec-tested). Output: same directory.
set -e
N=${1:?usage: package_kernel.sh <N>}
GK=d23e6278f4ed8d61be4418d34e078309
IV=00000000000000000000000000000000
SB_REPO="${SB_REPO:?set SB_REPO to your full ScreenBeam build tree - see docs/BUILD.md}"
REF=$SB_REPO/own-system/nand-hdmi105
OUT=$SB_REPO/own-system/nand-hdmi$N
VM=$OUT/vmlinux-$N.bin
WORK=/root/pkg$N; rm -rf $WORK; mkdir -p $WORK
[ -f "$VM" ] || { echo "missing $VM"; exit 1; }

python3 - "$VM" "$WORK/kpad.bin" <<'PY'
import sys
k = open(sys.argv[1], 'rb').read()
open(sys.argv[2], 'wb').write(k + b'\0' * ((-len(k)) % 16))
PY
KLEN=$(stat -c %s "$WORK/kpad.bin")
openssl enc -aes-128-cbc -e -K $GK -iv $IV -nopad -in "$WORK/kpad.bin" -out "$WORK/k_enc.bin"

python3 - "$REF/verona_table.bin" "$KLEN" "$OUT/verona_table.bin" "$WORK/k_enc.bin" "$OUT/kernel_block.bin" "$OUT/table_block.bin" <<'PY'
import sys, struct
E = 131072
b = bytearray(open(sys.argv[1], 'rb').read()); klen = int(sys.argv[2])
assert b[80] == 2, "fw[0] is not the kernel entry"
old = struct.unpack(">I", b[94:98])[0]
b[94:98] = struct.pack(">I", klen)
b[8:12] = struct.pack(">I", sum(b[12:]) & 0xffffffff)
open(sys.argv[3], 'wb').write(bytes(b))
ref = open(sys.argv[1], 'rb').read()
diff = [i for i in range(len(ref)) if ref[i] != b[i]]
assert all(8 <= i < 12 or 94 <= i < 98 for i in diff), "table differs outside klen/checksum: %r" % diff
print("table: klen %d -> %d, differs from #105 table only at bytes %s" % (old, klen, diff))
k = open(sys.argv[4], 'rb').read()
assert len(k) <= 52 * E, "encrypted kernel does not fit 52 blocks"
open(sys.argv[5], 'wb').write(k + b'\xff' * (52 * E - len(k)))
open(sys.argv[6], 'wb').write(bytes(b) + b'\xff' * (E - len(b)))
print("kernel: %d bytes -> 52 blocks (%d spare)" % (len(k), 52 * E - len(k)))
PY
cp "$REF/audio_block.bin" "$REF/video_block.bin" "$OUT/"

echo "-- self-check: decrypt the whole kernel block and compare with the plaintext --"
openssl enc -aes-128-cbc -d -K $GK -iv $IV -nopad -in "$OUT/kernel_block.bin" 2>/dev/null | head -c "$(stat -c %s "$VM")" | cmp - "$VM" && echo "DECRYPT-MATCH"
cmp "$OUT/audio_block.bin" "$REF/audio_block.bin" && cmp "$OUT/video_block.bin" "$REF/video_block.bin" && echo "AV-BLOCKS-IDENTICAL-TO-105"
[ "$(stat -c %s "$OUT/kernel_block.bin")" = "$(stat -c %s "$REF/kernel_block.bin")" ] && echo "KERNEL-BLOCK-SAME-SIZE-AS-105"
sha1sum "$OUT/table_block.bin" "$OUT/kernel_block.bin" "$REF/table_block.bin" "$REF/kernel_block.bin"
echo PACKAGE-DONE
