#!/usr/bin/env python3
"""mkimages.py <DvdPlayer> <original Resource dir> <staged Resource dir>
The vendor stripped almost all Realtek UI artwork from the firmware (42 images left, the binary references 453).
A missing image makes widgets draw a NULL bitmap and crash (e.g. File Browser, epc 0x720a80). This generates OUR OWN
placeholder images for every referenced name that does not exist, into the staged tree only. Stdlib only (zlib PNG, raw BMP).
Style by name: *DUMMY* transparent; *_BG*/BACKGROUND dark panel; focus/highlight = cyan frame; unfocus = grey frame;
everything else a small neutral tile. Override any of them by dropping a real file into src/mc/images/ (copied last).
Prints a summary; writes the list to <staged>/image/PLACEHOLDERS.txt."""
import os, re, struct, sys, zlib, shutil

def png(path, w, h, px):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w): raw += bytes(px(x, y))
    def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) +
                           chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b''))

def bmp(path, w, h, px):
    row = (w * 3 + 3) & ~3; data = bytearray()
    for y in range(h - 1, -1, -1):
        line = bytearray()
        for x in range(w): r, g, b, a = px(x, y); line += bytes((b, g, r))
        data += line + b'\0' * (row - len(line))
    open(path, 'wb').write(b'BM' + struct.pack('<IHHI', 54 + len(data), 0, 0, 54) +
                           struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(data), 2835, 2835, 0, 0) + data)

def style(name):
    n = os.path.splitext(name)[0].upper()      # (bug until 2026-12-14: the extension made every *_BG test fail)
    if 'DUMMY' in n: return 8, 8, lambda x, y: (0, 0, 0, 0)
    def frame(w, h, edge, fill, t=4):
        return w, h, (lambda x, y: edge if (x < t or y < t or x >= w - t or y >= h - t) else fill)
    unfocus = any(k in n for k in ('UNFOCUS', 'UFOC', 'UNSEL', 'NORMAL', '_OFF', 'DISABLE', 'GRAY', 'GREY'))
    focus = (not unfocus) and any(k in n for k in ('FOCUS', '_FOC', 'HALFFOC', 'SELECT', '_HL', 'HIGHLIGHT', '_ON', 'ACTIVE', 'CURSOR'))
    if 'BG' in n.split('_') or 'BACKGROUND' in n or n.endswith('_BG') or '_BG_' in n or 'BAR' in n.split('_') or 'TRACK' in n:
        if any(k in n for k in ('BTN', 'BUTTON', 'ITEM', 'ICON', 'THUMB', 'KEY', 'LIST', 'TEXT', 'FOCUS', 'CAPTION', 'CURSOR', 'TIME', 'PROGRESS', 'SCROLL', 'HINT', 'TITLE', 'TRACK', 'BAR')):
            return frame(200, 60, (70, 90, 110, 255), (24, 32, 44, 235), 2)
        if n in ('IMAGE_COMMON_BG', 'IMAGE_COMMON_PURE_BG', 'IMAGE_COMMON_EDIT_BG', 'IMAGE_MINIB_BG', 'IMAGE_BW_L3BG'):
            return 1280, 720, (lambda x, y: (10, 16, 26, 255))          # full-screen opaque backdrop
        return frame(640, 360, (60, 80, 100, 255), (14, 20, 30, 235), 2)
    if 'FRAME' in n or 'BORDER' in n:
        return frame(200, 150, (0, 200, 255, 255) if focus else (110, 120, 130, 255), (0, 0, 0, 0), 5)
    if focus: return frame(200, 60, (0, 200, 255, 255), (0, 70, 100, 220), 3)
    if unfocus: return frame(200, 60, (90, 100, 110, 255), (30, 38, 48, 200), 2)
    if any(k in n for k in ('ARROW', 'ICON', 'THUMB', 'LOGO', 'KEY', 'TICK', 'CHECK', 'DOT', 'STAR')):
        return frame(64, 64, (150, 170, 190, 255), (50, 64, 80, 230), 3)
    return frame(96, 64, (120, 135, 150, 255), (40, 50, 62, 220), 2)

def main(elf, orig, staged):
    d = open(elf, 'rb').read()
    names = set()
    for m in re.finditer(rb'(?:\./Resource/)?((?:image/)?[A-Za-z0-9_]+\.(?:png|bmp))\0', d):
        s = m.group(1).decode()
        if 'IMAGE_' in s or 'AEI_' in s: names.add(s)
    made = []
    for s in sorted(names):
        base = os.path.basename(s)
        # the app looks under Resource/image for "image/..." names and under Resource/ for bare names; cover both dirs
        for sub in ('image', ''):
            if os.path.exists(os.path.join(orig, sub, base)): continue
            out = os.path.join(staged, sub, base)
            if os.path.exists(out): continue
            os.makedirs(os.path.dirname(out), exist_ok=True)
            w, h, px = style(base)
            (bmp if base.endswith('.bmp') else png)(out, w, h, px)
            made.append(os.path.join(sub, base))
    over = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'images')
    n_over = 0
    if os.path.isdir(over):
        for f in os.listdir(over):
            shutil.copy(os.path.join(over, f), os.path.join(staged, 'image', f)); n_over += 1
    open(os.path.join(staged, 'image', 'PLACEHOLDERS.txt'), 'w').write('\n'.join(made) + '\n')
    print('mkimages: %d names referenced, %d placeholder files written, %d overrides' % (len(names), len(made), n_over))

if __name__ == '__main__': main(*sys.argv[1:4])
