#!/usr/bin/env python3
"""dvdxref.py <string-fragment> [n-instructions-after] : find a string in the stock DvdPlayer ELF, the code
that references it, and disassemble what follows with string operands resolved. Run in WSL."""
import struct, sys, subprocess, re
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
def cstr(va):
    o = va2off(va)
    if o is None: return None
    b = d[o:o + 120].split(b'\0')[0]
    return b.decode('latin-1') if len(b) >= 3 and all(32 <= c < 127 or c in (9, 10) for c in b) else None
ATADDR = int(sys.argv[1][1:], 16) if sys.argv[1].startswith('@') else None   # '@5b5dc8': just disassemble around an address
frag = sys.argv[1].encode(); n = int(sys.argv[2]) if len(sys.argv) > 2 else 120; before = int(sys.argv[3]) if len(sys.argv) > 3 else 4
import os
OCC = os.environ.get('OCC')            # OCC=k: use the k-th exact (NUL-delimited) occurrence instead of the first match
ALLREFS = os.environ.get('ALLREFS')    # ALLREFS=1: disassemble around every reference, not only the first
if ATADDR is not None:
    o = d.find(b'DvdPlayer')
elif OCC is not None:
    occ = [m.start() + 1 for m in re.finditer(re.escape(b'\0' + frag + b'\0'), d)]
    print('exact occurrences:', [hex(off2va(x) or 0) for x in occ])
    o = occ[int(OCC)]
else:
    o = d.find(frag)
if o < 0: sys.exit('string not found')
# GOT base: gp = .got + 0x7ff0 (section headers), used to resolve "lw t9,N(gp)" call targets
shoff = struct.unpack('<I', d[32:36])[0]; shentsize, shnum, shstrndx = struct.unpack('<HHH', d[46:52])
GP = None
if shoff:
    sh = [struct.unpack('<10I', d[shoff + i * shentsize: shoff + i * shentsize + 40]) for i in range(shnum)]
    stro = sh[shstrndx][4]
    for x in sh:
        if d[stro + x[0]: stro + x[0] + 5] == b'.got\0': GP = x[3] + 0x7ff0
print('gp = %s' % (hex(GP) if GP else 'unknown'))
def gotword(n):
    if GP is None: return None
    oo = va2off((GP + n) & 0xffffffff)
    return struct.unpack('<I', d[oo:oo + 4])[0] if oo is not None else None
while o > 0 and d[o - 1] != 0: o -= 1
sva = off2va(o); print('string at 0x%x: %r' % (sva, cstr(sva)))
lo = sva & 0xffff; hi = ((sva >> 16) + (1 if lo & 0x8000 else 0)) & 0xffff
text = [s for s in segs if s[3] & 1][0]
refs = []
for off in range(text[1], text[1] + text[2] - 8, 4):
    w = struct.unpack('<I', d[off:off + 4])[0]
    if (w >> 26) == 0x0f and (w & 0xffff) == hi:
        rt = (w >> 16) & 31
        for k in range(1, 10):
            w2 = struct.unpack('<I', d[off + 4 * k: off + 4 * k + 4])[0]
            if (w2 >> 26) == 0x09 and ((w2 >> 21) & 31) == rt and (w2 & 0xffff) == lo: refs.append(off2va(off + 4 * k)); break
if ATADDR is not None: refs = [ATADDR]
print('refs:', [hex(r) for r in refs])
for r in (refs if ALLREFS else refs[:1]):
    print('--- ref 0x%x' % r)
    out = subprocess.run(['/root/msdk-4.3.6-mips-EL-2.6.12.6-0.9.30.3/bin/mipsel-linux-objdump', '-d', '--start-address=0x%x' % (r - 4 * before), '--stop-address=0x%x' % (r + 4 * n), ELF], capture_output=True, text=True).stdout
    reg = {}
    for l in out.splitlines():
        m = re.match(r'\s+([0-9a-f]+):\s+[0-9a-f]+\s+(\S+)\s*(.*)', l)
        if not m: continue
        a, op, args = m.groups(); note = ''
        mm = re.match(r'(\w+),0x([0-9a-f]+)$', args)
        if op == 'lui' and mm: reg[mm.group(1)] = int(mm.group(2), 16) << 16
        mm = re.match(r'(\w+),(\w+),(-?\d+)$', args)
        if op == 'addiu' and mm and mm.group(2) in reg:
            v = (reg[mm.group(2)] + int(mm.group(3))) & 0xffffffff; s = cstr(v)
            if s: note = '   ; "%s"' % s.replace('\n', '\\n')[:90]
        mm = re.match(r'(\w+),(-?\d+)\(gp\)$', args)
        if op == 'lw' and mm:
            g = gotword(int(mm.group(2)))
            if g is not None:
                note = '   ; got -> 0x%x' % g; gs = cstr(g)
                if gs: note += ' "%s"' % gs[:60]
        if op in ('jalr', 'jal', 'lw', 'beqz', 'bnez', 'b', 'beq', 'bne') or note:
            print('%8s: %-6s %-28s%s' % (a, op, args, note))
