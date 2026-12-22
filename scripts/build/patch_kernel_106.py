#!/usr/bin/env python3
"""Kernel #106 (2026-12-13): widen the DVR zone on Jupiter from 16..208MB to 16..240MB.
Why: the contiguous allocator (/dev/auth -> start_remap) only hands out 16MB blocks from the DVR zone.
On our initramfs OS only 6 of its 12 blocks are ever clean, while blocks 0x8e000000/0x8f000000 (Normal
zone) sit completely free and unusable. The stock media-center app needs >= 7 blocks on its home-menu
path. With the limit at 240MB the Normal zone shrinks to 16MB (0x8f000000; kernel slab uses ~6MB) and
0x8d000000/0x8e000000 become clean DVR blocks. Idempotent; keeps init.c.orig-106."""
import os, shutil
p = '/root/sbrootfs/kernelsrc/linux-2.6.12/arch/mips/mm/init.c'
s = open(p).read()
old = '#elif CONFIG_REALTEK_CPU_JUPITER\n#define DMA_ZONE_SIZE_C\t\t16\n\n#define MARS_ZONE_LIMIT\t\t208\n'
new = '#elif CONFIG_REALTEK_CPU_JUPITER\n#define DMA_ZONE_SIZE_C\t\t16\n\n#define MARS_ZONE_LIMIT\t\t240\t/* SB106: was 208 */\n'
if new in s: print('SB106 already applied')
else:
    assert old in s, 'init.c does not look as expected'
    if not os.path.exists(p + '.orig-106'): shutil.copy(p, p + '.orig-106')
    open(p, 'w').write(s.replace(old, new)); print('SB106 applied')
