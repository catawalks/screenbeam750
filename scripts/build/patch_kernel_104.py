#!/usr/bin/env python3
"""Kernel #104: make the stock DVR/auth allocator usable on our RAM-rooted OS.

Problem (see MEDIA_CENTER.md): /dev/auth/0 allocations of a whole block call start_remap(order),
which picks a block from the DVR block pool and loops forever until every in-use page inside it
has been migrated. On the stock system those pages are droppable page cache or swappable; on our
OS they can be ramfs/tmpfs or kernel pages that never move -> endless "retry remapping", or a
BUG() in get_swap_page() when no remap swap area exists.

Changes:
 1. mm/pageremap.c start_remap(order): after a few failed passes over a block, set that block
    aside and try the next one from the pool; when the pool is exhausted return NULL (the caller
    already handles that as "allocation failed"). Blocks set aside are returned to the pool.
 2. mm/swapfile.c get_swap_page(urgent): no dedicated remap swap area -> fail the request instead
    of BUG().

Run in WSL:  python3 patch_kernel_104.py (from your kernel build tree)   (idempotent, keeps .orig-104 copies)
"""
import os, shutil, sys
KT = '/root/sbrootfs/kernelsrc/linux-2.6.12'

def patch(path, pairs):
    full = os.path.join(KT, path); s = open(full, encoding='latin-1').read()
    if 'SB104' in s:
        print(path, 'already patched'); return
    if not os.path.exists(full + '.orig-104'): shutil.copy(full, full + '.orig-104')
    for old, new in pairs:
        if s.count(old) != 1: sys.exit('%s: expected exactly one match for:\n%s' % (path, old))
        s = s.replace(old, new)
    open(full, 'w', encoding='latin-1').write(s); print(path, 'patched')

patch('mm/pageremap.c', [(
'''		page = alloc_dvrbp_memory(order);
		if (page == NULL)
			return NULL;
		dvr_reserved_start = page;
		dvr_reserved_count = 1 << order;
retry:
		while (remap_DVR_region(page, 1 << order)) {
			printk("\\tretry remapping...\\n");
			msleep(10);
		}
		if (order > page->private) {
''',
'''		/* SB104: a block that contains pages which cannot be migrated (ramfs/tmpfs/kernel
		 * pages on our RAM-rooted system) used to be retried forever. Set such a block aside
		 * and take the next one from the pool; give the set-aside blocks back afterwards. */
		struct page *sb_skip[16];
		int sb_nskip = 0, sb_tries, sb_k;
sb_again:
		page = alloc_dvrbp_memory(order);
		if (page == NULL) {
			for (sb_k = 0; sb_k < sb_nskip; sb_k++)
				free_dvrbp_memory(sb_skip[sb_k], order);
			if (sb_nskip)
				printk("remap: no usable block of order %d (%d blocks hold unmovable pages)\\n", order, sb_nskip);
			return NULL;
		}
		dvr_reserved_start = page;
		dvr_reserved_count = 1 << order;
		sb_tries = 0;
retry:
		while (remap_DVR_region(page, 1 << order)) {
			if (++sb_tries >= 4)
				goto sb_giveup;
			printk("\\tretry remapping...\\n");
			msleep(10);
		}
		if (order > page->private && ++sb_tries >= 12) {
sb_giveup:
			dvr_reserved_start = 0;
			dvr_reserved_count = 0;
			printk("remap: block %p has unmovable pages, trying another\\n", page_address(page));
			if (sb_nskip < 16) {
				sb_skip[sb_nskip++] = page;
				goto sb_again;
			}
			free_dvrbp_memory(page, order);
			for (sb_k = 0; sb_k < sb_nskip; sb_k++)
				free_dvrbp_memory(sb_skip[sb_k], order);
			return NULL;
		}
		for (sb_k = 0; sb_k < sb_nskip; sb_k++)
			free_dvrbp_memory(sb_skip[sb_k], order);
		sb_nskip = 0;
		if (order > page->private) {
''')])

patch('mm/swapfile.c', [(
'''	if ((remap_swap_area == NULL) || (remap_swap_type == -1)) {
		printk("No swap area dedicated for remap...\\n");
		BUG();
	}

	if ((remap_swap_area->flags & SWP_ACTIVE) != SWP_ACTIVE) {
		printk("Swap area dedicated for remap is inactive...\\n");
		BUG();
	}
''',
'''	/* SB104: no remap swap area on our system -> fail this request instead of BUG() */
	if ((remap_swap_area == NULL) || (remap_swap_type == -1))
		goto out;

	if ((remap_swap_area->flags & SWP_ACTIVE) != SWP_ACTIVE)
		goto out;
''')])

# 3. (added after the first #104 test hung in this loop) remap_onepage(): an anonymous page needs the
#    dedicated remap swap file; without one the stock code swapoff/swapon-retries forever. Fail the page.
patch_extra = ('mm/pageremap.c', [(
'''		while (!add_to_swap(page, 1)) {
			printk("remap: reinitialize swap area...\\n");
			sys_swapoff((char *)dvr_swap_file);
			sys_swapon((char *)dvr_swap_file, 0);
		}
''',
'''		/* SB104b: no remap swap file on our system -> this page cannot be moved; fail it so
		 * the caller sets the block aside (was: swapoff/swapon and retry forever) */
		if (!add_to_swap(page, 1))
			goto radixfail;
''')])
def patch2(path, pairs):
    full = os.path.join(KT, path); s = open(full, encoding='latin-1').read()
    if 'SB104b' in s:
        print(path, 'already patched (b)'); return
    for old, new in pairs:
        if s.count(old) != 1: sys.exit('%s: expected exactly one match for:\n%s' % (path, old))
        s = s.replace(old, new)
    open(full, 'w', encoding='latin-1').write(s); print(path, 'patched (b)')
patch2(*patch_extra)
