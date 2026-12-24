#!/usr/bin/env python3
"""dvdcallers.py <hex function VA>... : find callers of a function in the stock DvdPlayer ELF
(direct jal, and PIC calls through the GOT: lw t9,off(gp); jalr t9). Run in WSL."""
import struct, sys
ELF = '/root/liverootfs/usr/local/bin/DvdPlayer'
d = open(ELF, 'rb').read()
phoff = struct.unpack('<I', d[28:32])[0]; phentsize, phnum = struct.unpack('<HH', d[42:46])
segs = []
for i in range(phnum):
    t, off, va, pa, fsz, msz, fl, al = struct.unpack('<8I', d[phoff + i * phentsize: phoff + i * phentsize + 32])
    if t == 1: segs.append((va, off, fsz, fl))
def va2off(va):
    for v, o, f, fl in segs:
        if v <= va < v + f: return o + va - v
def off2va(off):
    for v, o, f, fl in segs:
        if o <= off < o + f: return v + off - o
shoff = struct.unpack('<I', d[32:36])[0]; shentsize, shnum, shstrndx = struct.unpack('<HHH', d[46:52])
sh = [struct.unpack('<10I', d[shoff + i * shentsize: shoff + i * shentsize + 40]) for i in range(shnum)]
stro = sh[shstrndx][4]; got = [x for x in sh if d[stro + x[0]: stro + x[0] + 5] == b'.got\0'][0]
GP = got[3] + 0x7ff0
text = [s for s in segs if s[3] & 1][0]
words = struct.unpack('<%dI' % (text[2] // 4), d[text[1]: text[1] + (text[2] // 4) * 4])
for a in sys.argv[1:]:
    fn = int(a, 16); res = []
    jal = 0x0c000000 | ((fn >> 2) & 0x3ffffff)
    offs = [got[3] + i - GP for i in range(0, got[5], 4) if struct.unpack('<I', d[got[4] + i: got[4] + i + 4])[0] == fn]
    lws = set(0x8f990000 | (o & 0xffff) for o in offs)      # lw t9,off(gp)
    for i, w in enumerate(words):
        if w == jal: res.append(('jal', text[0] + 4 * i))
        elif w in lws: res.append(('got', text[0] + 4 * i))
    # data references (vtables etc.)
    pat = struct.pack('<I', fn); o = -1; dat = []
    while True:
        o = d.find(pat, o + 1)
        if o < 0: break
        v = off2va(o)
        if v and o % 4 == 0 and not (got[3] <= v < got[3] + got[5]) and not (text[0] <= v < text[0] + text[2]): dat.append(v)
    print('%#x: got offsets %s; callers: %s; data refs: %s' % (fn, offs, ' '.join('%s@%#x' % r for r in res[:40]), ' '.join(hex(x) for x in dat[:10])))
