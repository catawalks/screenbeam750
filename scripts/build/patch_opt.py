#!/usr/bin/env python3
"""patch_opt.py <opt-golden.tgz> <member> <new file> <out dir>
Replace ONE existing file in the golden /opt archive without rebuilding it from a reference unit
(make_opt.sh does the full build). Everything else is copied unchanged; the file's line in
opt/.manifest is updated. Writes opt-golden.tgz (+ .sha1) and opt_image.bin (the format of
make_opt.sh step 6) to <out dir>. Example member: opt/sbdash/bin/sbfb"""
import sys, io, gzip, tarfile, hashlib, os
src, member, newf, out = sys.argv[1:5]
new = open(newf, 'rb').read(); sha = hashlib.sha1(new).hexdigest()
rel = './' + member[len('opt/'):]
ti = tarfile.open(src, 'r:gz'); items = []; hit = man = 0
for m in ti.getmembers():
    d = ti.extractfile(m).read() if m.isreg() else None
    if m.name == member:
        assert m.isreg(); d = new; m.size = len(d); hit += 1
    elif m.name == 'opt/.manifest':
        L = d.decode().split('\n')
        for i, l in enumerate(L):
            if l.split(None, 1)[1:] == [rel]:
                L[i] = l.replace(l.split()[0], sha, 1); man += 1
        d = '\n'.join(L).encode(); m.size = len(d)
    items.append((m, d))
assert hit == 1 and man == 1, (hit, man)
raw = io.BytesIO()
with tarfile.open(fileobj=raw, mode='w', format=tarfile.GNU_FORMAT) as to:
    for m, d in items: to.addfile(m, io.BytesIO(d) if d is not None else None)
tgz = gzip.compress(raw.getvalue(), 9)
os.makedirs(out, exist_ok=True)
h1 = hashlib.sha1(tgz).hexdigest()
open(os.path.join(out, 'opt-golden.tgz'), 'wb').write(tgz)
open(os.path.join(out, 'opt-golden.tgz.sha1'), 'w', newline='\n').write(h1 + '  opt-golden.tgz\n')
h = ("SBGOLDENOPT1\n%d\n%s\n" % (len(tgz), h1)).encode()
img = h + b'\xff' * (2048 - len(h)) + tgz
img += b'\xff' * ((-len(img)) % 131072)
open(os.path.join(out, 'opt_image.bin'), 'wb').write(img)
print("%s -> %s; archive %d bytes, opt_image.bin %d blocks" % (member, sha, len(tgz), len(img) // 131072))
