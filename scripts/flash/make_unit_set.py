#!/usr/bin/env python3
"""make_unit_set.py <dump> <golden image dir> <out dir>  - build the boot block set for ONE unit.

The golden image carries no vendor firmware. Every unit already has its own audio and video
firmware on flash (stock layout: listed in the "VERONA__" table in NAND block 128). Our kernel is
bigger than the stock one and overlaps where stock keeps that firmware, so the firmware has to move:
our table expects audio at block 181 (8 blocks) and video at block 189 (15 blocks). This script takes
a dump of the unit made BEFORE anything was written (the whole NAND, or at least blocks 128-203,
starting at block 128), copies that unit's own firmware bytes unchanged, and writes:

  table_block.bin   block 128      our table, firmware lengths taken from this unit
  kernel_block.bin  block 129 x52  the clean kernel from the golden image
  audio_block.bin   block 181 x8   this unit's audio firmware (bytes as they are on its flash)
  video_block.bin   block 189 x15  this unit's video firmware
  opt_image.bin     block 256 ...  the /opt archive from the golden image (same for every unit)
  WRITE-PLAN.txt, SHA1SUMS

Checked 2026-12-20 against this project's own bench unit: from its pre-install dump
(dump/nand_live_backup_20261211.bin) the script reproduces the table, audio and video blocks that
unit has been booting from, byte for byte. Not yet used on a second unit.
"""
import sys, os, struct, hashlib, shutil
E = 131072
AUDIO_BLK, AUDIO_N, VIDEO_BLK, VIDEO_N, KERNEL_BLK, KERNEL_N = 181, 8, 189, 15, 129, 52
TYPES = {2: 'kernel', 3: 'audio', 4: 'video'}

TARGET = {'kernel': 0x80100000, 'audio': 0x81b00000, 'video': 0x81d80000}

def parse(tbl):
    """Firmware entries of a VERONA__ table. The entry size differs between table versions (and the
    two stock dumps this project has do not even agree with each other), so entries are recognised by
    content instead of by a fixed stride: type byte, the load address that type always has, a
    block-aligned offset and a sane length."""
    if tbl[:8] != b'VERONA__': sys.exit("no VERONA__ table at block 128 of the dump")
    ver = tbl[12]
    part_len, fw_len = struct.unpack(">II", tbl[0x18:0x20])
    base = 0x20 + part_len
    if not (0 < fw_len <= E - base): sys.exit("table header does not make sense")
    out = {}
    for o in range(base, base + fw_len - 22):
        k = TYPES.get(tbl[o])
        if not k or k in out: continue
        target, off, length, pad = struct.unpack(">IIII", tbl[o + 6:o + 22])
        if target == TARGET[k] and off % E == 0 and 0 < off < 0x10000000 and 0 < length < 0x1000000:
            out[k] = dict(target=target, off=off, length=length, pad=pad, at=o)
    return ver, out

def main():
    if len(sys.argv) != 4: sys.exit(__doc__)
    dump, gold, outd = sys.argv[1:]
    size = os.path.getsize(dump)
    f = open(dump, 'rb')
    # a whole-NAND dump starts at block 0; a partial one starts at block 128
    first = 0 if size >= 204 * E else 128
    if first == 128 and size < (204 - 128) * E: sys.exit("dump too small: need blocks 128-203")
    def blocks(blk, n=1):
        f.seek((blk - first) * E); d = f.read(n * E)
        if len(d) != n * E: sys.exit("dump ends before block %d" % (blk + n))
        return d
    ver, st = parse(blocks(128))
    print("unit table: version 0x%02x" % ver)
    for k in ('kernel', 'audio', 'video'):
        if k not in st: sys.exit("the unit's table has no %s entry" % k)
        e = st[k]; print("  %-6s block %d, %d bytes, target %08x" % (k, e['off'] // E, e['length'], e['target']))
    fw = {}
    for k, n, tgt in (('audio', AUDIO_N, 0x81b00000), ('video', VIDEO_N, 0x81d80000)):
        e = st[k]
        if e['off'] % E: sys.exit("%s firmware does not start on a block boundary" % k)
        if e['target'] != tgt: sys.exit("%s firmware loads at %08x, our kernel expects %08x" % (k, e['target'], tgt))
        if e['length'] > n * E: sys.exit("%s firmware is %d bytes: does not fit the %d blocks our layout gives it" % (k, e['length'], n))
        d = blocks(e['off'] // E, n)[:e['length']]
        if d.count(b'\xff') == len(d) or d.count(b'\0') == len(d): sys.exit("%s firmware area in the dump is blank" % k)
        fw[k] = d + b'\xff' * (n * E - len(d))
    # our table (v01) from the golden image, with this unit's firmware lengths
    tpath = os.path.join(gold, 'table_block.bin')      # beside this script when the image folder has none
    if not os.path.exists(tpath): tpath = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'table_block.bin')
    tb = bytearray(open(tpath, 'rb').read())
    tlen = 0x20 + sum(struct.unpack(">II", tb[0x18:0x20]))
    _, ours = parse(bytes(tb))
    for k, blk in (('audio', AUDIO_BLK), ('video', VIDEO_BLK)):
        o = ours[k]['at']
        if ours[k]['off'] != blk * E: sys.exit("golden table does not place %s at block %d" % (k, blk))
        tb[o + 14:o + 18] = struct.pack(">I", st[k]['length'])
    tb[8:12] = struct.pack(">I", sum(tb[12:tlen]) & 0xffffffff)
    os.makedirs(outd, exist_ok=True)
    def put(name, data):
        open(os.path.join(outd, name), 'wb').write(data); return hashlib.sha1(data).hexdigest()
    sums = [(put('table_block.bin', bytes(tb)), 'table_block.bin'),
            (put('audio_block.bin', fw['audio']), 'audio_block.bin'),
            (put('video_block.bin', fw['video']), 'video_block.bin')]
    for n in ('kernel_block.bin', 'opt_image.bin'):
        shutil.copyfile(os.path.join(gold, n), os.path.join(outd, n))
        sums.append((hashlib.sha1(open(os.path.join(outd, n), 'rb').read()).hexdigest(), n))
    if os.path.getsize(os.path.join(outd, 'kernel_block.bin')) != KERNEL_N * E: sys.exit("kernel is not 52 blocks")
    on = os.path.getsize(os.path.join(outd, 'opt_image.bin')) // E
    open(os.path.join(outd, 'SHA1SUMS'), 'w', newline='\n').write(''.join("%s  %s\n" % s for s in sums))
    plan = """Write order for this unit (block = 131072 bytes; write through the whole-chip device):
  1. table_block.bin   -> block 128, 1 block
  2. kernel_block.bin  -> block 129, 52 blocks
  3. audio_block.bin   -> block 181, 8 blocks
  4. video_block.bin   -> block 189, 15 blocks
  5. opt_image.bin     -> block 256, %d blocks
The unit's stock firmware sat in blocks %d-%d and %d-%d, which steps 2-4 overwrite: all five files
must be complete and checked (SHA1SUMS) BEFORE the first block is written, and every write is read
back and compared. Nothing below block 128 and nothing from block 1824 up is touched.
The first start then shows the setup screen on HDMI: type "install" there to build the storage.
""" % (on, st['audio']['off'] // E, st['audio']['off'] // E + AUDIO_N - 1, st['video']['off'] // E, st['video']['off'] // E + VIDEO_N - 1)
    open(os.path.join(outd, 'WRITE-PLAN.txt'), 'w', newline='\n').write(plan)
    print("wrote", outd); print(plan)

main()
