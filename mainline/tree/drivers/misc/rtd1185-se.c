// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter" 2D engine ("SE", streaming engine): /dev/se0.
 *
 * The engine executes drawing commands (fill, copy, blend, scale) from a
 * ring buffer in RAM. User space write()s 32-bit command words to /dev/se0
 * and this driver appends them to the ring and tells the engine to go.
 * This is the interface of the vendor 2.6.12 driver
 * (arch/mips/realtek-boards/drivers/se.c), reduced to what the ScreenBeam's
 * own library (src/se/sbse.c) uses: write(), the "wait for complete" and
 * "read instruction count" ioctls.
 *
 * The engine works on physical addresses, so its surfaces must be
 * contiguous. A reserved-memory region (memory-region property) is offered
 * for that, cut into 16 MB blocks and listed in /proc/sbmem as
 * "<phys> <size>" in hex, the file the vendor-kernel helper module
 * sbmem.ko provides. User space maps the blocks through /dev/mem.
 */
#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include <asm/addrspace.h>
#include <asm/barrier.h>
#include <asm/io.h>

/* queue 0 registers */
#define SE_CMDBASE	0x000
#define SE_CMDLMT	0x00c
#define SE_CMDRPTR	0x018
#define SE_CMDWPTR	0x024
#define SE_CTRL		0x458
#define SE_IDLE		0x464
#define SE_INTS		0x474
#define SE_INTE		0x480
#define SE_INSTCNT	0x48c

#define SE_CTRL_WRITE_DATA	BIT(0)	/* 1: set the other 1 bits, 0: clear them */
#define SE_CTRL_GO		BIT(1)
#define SE_CTRL_ENDIAN_SWAP	BIT(2)

#define SE_RING_BYTES	(4096 * 4)
#define SE_BLOCK_SIZE	(16u << 20)
#define SE_MAX_WRITE	(64 * 1024)

#define SE_IOC_MAGIC			'k'
#define SE_IOC_NR_READ_INST_COUNT	22
#define SE_IOC_NR_WAIT_FOR_COMPLETE	26

struct rtd1185_se {
	struct device *dev;
	void __iomem *regs;
	struct mutex lock;
	unsigned long ring_page;
	u32 *ring;		/* KSEG1 view */
	u32 ring_phys;
	u32 wr;			/* byte offset of the next free word */
	u64 inst_count;
	phys_addr_t mem_start;
	resource_size_t mem_size;
	int major;
	struct class *class;
};

static struct rtd1185_se *the_se;

static void se_hw_init(struct rtd1185_se *se)
{
	/* stop, then select command byte swapping, as the vendor driver does */
	writel(SE_CTRL_GO | SE_CTRL_ENDIAN_SWAP, se->regs + SE_CTRL);
	writel(SE_CTRL_ENDIAN_SWAP | SE_CTRL_WRITE_DATA, se->regs + SE_CTRL);
	writel(se->ring_phys, se->regs + SE_CMDBASE);
	writel(se->ring_phys + SE_RING_BYTES, se->regs + SE_CMDLMT);
	writel(se->ring_phys, se->regs + SE_CMDRPTR);
	writel(se->ring_phys, se->regs + SE_CMDWPTR);
	writel(0, se->regs + SE_INSTCNT);
	se->wr = 0;
	se->inst_count = 0;
}

/* append words to the ring; waits for the engine to make room */
static int se_queue(struct rtd1185_se *se, const u32 *words, size_t bytes)
{
	unsigned long timeout = jiffies + 2 * HZ;
	u32 wr = se->wr;
	size_t i;

	for (;;) {
		u32 rd = readl(se->regs + SE_CMDRPTR) - se->ring_phys;

		if (rd <= wr)
			rd += SE_RING_BYTES;
		if (wr + bytes < rd)
			break;
		if (time_after(jiffies, timeout)) {
			dev_err(se->dev, "command ring stuck\n");
			return -EIO;
		}
		cond_resched();
	}

	for (i = 0; i < bytes; i += 4) {
		WRITE_ONCE(se->ring[wr / 4], words[i / 4]);
		wr += 4;
		if (wr >= SE_RING_BYTES)
			wr = 0;
	}
	__sync();
	se->wr = wr;
	writel(se->ring_phys + wr, se->regs + SE_CMDWPTR);
	writel(SE_CTRL_GO | SE_CTRL_ENDIAN_SWAP | SE_CTRL_WRITE_DATA,
	       se->regs + SE_CTRL);

	return 0;
}

static ssize_t se_write(struct file *file, const char __user *buf,
			size_t count, loff_t *ppos)
{
	struct rtd1185_se *se = the_se;
	size_t done = 0;
	u32 *tmp;
	int ret = 0;

	if (!count || (count & 3) || count > SE_MAX_WRITE)
		return -EINVAL;

	tmp = memdup_user(buf, count);
	if (IS_ERR(tmp))
		return PTR_ERR(tmp);

	mutex_lock(&se->lock);
	/* feed the ring in pieces smaller than itself */
	while (done < count) {
		size_t n = min_t(size_t, count - done, SE_RING_BYTES / 2);

		ret = se_queue(se, tmp + done / 4, n);
		if (ret)
			break;
		done += n;
	}
	mutex_unlock(&se->lock);
	kfree(tmp);

	return ret ? ret : count;
}

static long se_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct rtd1185_se *se = the_se;
	u32 v;

	if (_IOC_TYPE(cmd) != SE_IOC_MAGIC)
		return -ENOTTY;

	switch (_IOC_NR(cmd)) {
	case SE_IOC_NR_WAIT_FOR_COMPLETE:
		/* up to 100 ms for the queue to drain */
		readl_poll_timeout(se->regs + SE_IDLE, v, v & 1, 1000, 100000);
		return 0;
	case SE_IOC_NR_READ_INST_COUNT: {
		u16 hw, low;
		u64 cnt;

		mutex_lock(&se->lock);
		hw = readl(se->regs + SE_INSTCNT) & 0xffff;
		low = se->inst_count & 0xffff;
		se->inst_count = (se->inst_count & ~0xffffULL) + hw +
				 (low > hw ? 0x10000 : 0);
		cnt = se->inst_count;
		mutex_unlock(&se->lock);
		/* the vendor driver copies all 64 bits whatever the ioctl size says */
		if (copy_to_user((void __user *)arg, &cnt, sizeof(cnt)))
			return -EFAULT;
		return 0;
	}
	}

	return -ENOTTY;
}

static const struct file_operations se_fops = {
	.owner = THIS_MODULE,
	.write = se_write,
	.unlocked_ioctl = se_ioctl,
	.llseek = noop_llseek,
};

static int sbmem_show(struct seq_file *m, void *v)
{
	struct rtd1185_se *se = the_se;
	resource_size_t off;

	for (off = 0; off + SE_BLOCK_SIZE <= se->mem_size; off += SE_BLOCK_SIZE)
		seq_printf(m, "0x%08llx 0x%08x\n",
			   (unsigned long long)(se->mem_start + off),
			   SE_BLOCK_SIZE);

	return 0;
}

static int rtd1185_se_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np;
	struct rtd1185_se *se;
	struct resource res;
	struct device *cdev;
	int ret;

	se = devm_kzalloc(dev, sizeof(*se), GFP_KERNEL);
	if (!se)
		return -ENOMEM;
	se->dev = dev;
	mutex_init(&se->lock);

	se->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(se->regs))
		return PTR_ERR(se->regs);

	np = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (np) {
		if (!of_address_to_resource(np, 0, &res)) {
			se->mem_start = res.start;
			se->mem_size = resource_size(&res);
		}
		of_node_put(np);
	}

	/* hand the surfaces out black, as sbmem.ko does */
	if (se->mem_size)
		memset((void *)CKSEG1ADDR(se->mem_start), 0, se->mem_size);

	/* command ring: 16 KB, contiguous, only ever touched uncached */
	se->ring_page = __get_free_pages(GFP_KERNEL | __GFP_ZERO,
					 get_order(SE_RING_BYTES));
	if (!se->ring_page)
		return -ENOMEM;
	dma_cache_wback_inv(se->ring_page, SE_RING_BYTES);
	se->ring_phys = virt_to_phys((void *)se->ring_page);
	se->ring = (u32 *)CKSEG1ADDR(se->ring_phys);

	se_hw_init(se);
	the_se = se;

	se->major = register_chrdev(0, "se", &se_fops);
	if (se->major < 0) {
		ret = se->major;
		goto err_free;
	}
	se->class = class_create("se");
	if (IS_ERR(se->class)) {
		ret = PTR_ERR(se->class);
		goto err_chrdev;
	}
	cdev = device_create(se->class, dev, MKDEV(se->major, 0), NULL, "se0");
	if (IS_ERR(cdev)) {
		ret = PTR_ERR(cdev);
		goto err_class;
	}

	if (se->mem_size >= SE_BLOCK_SIZE)
		proc_create_single("sbmem", 0444, NULL, sbmem_show);

	dev_info(dev, "2D engine ready, command ring at %08x, %u MB of surface memory at %08llx\n",
		 se->ring_phys, (unsigned int)(se->mem_size >> 20),
		 (unsigned long long)se->mem_start);

	return 0;

err_class:
	class_destroy(se->class);
err_chrdev:
	unregister_chrdev(se->major, "se");
err_free:
	the_se = NULL;
	free_pages(se->ring_page, get_order(SE_RING_BYTES));
	return ret;
}

static const struct of_device_id rtd1185_se_of_match[] = {
	{ .compatible = "realtek,rtd1185-se" },
	{}
};
MODULE_DEVICE_TABLE(of, rtd1185_se_of_match);

static struct platform_driver rtd1185_se_driver = {
	.probe = rtd1185_se_probe,
	.driver = {
		.name = "rtd1185-se",
		.of_match_table = rtd1185_se_of_match,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(rtd1185_se_driver);
