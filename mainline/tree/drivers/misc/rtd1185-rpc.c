// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter": kernel-side calls to the audio and video
 * firmware ("RPC").
 *
 * The SoC has two more MIPS cores that run Realtek's audio and video
 * firmware. The system CPU talks to them through ring buffers in a piece
 * of RAM both sides know (the top 8 KB below 32 MB) and one interrupt each
 * way. This driver implements the "kernel" channel of the vendor 2.6.12
 * driver (arch/mips/realtek-boards/drivers/RPCkern.c): a command word and
 * two parameters go out, one result word comes back. The framebuffer driver
 * uses it to put a picture on HDMI.
 *
 * Shared memory layout (physical), from include/linux/RPCDriver.h:
 *   0x01fff200 + n * 512   ring n of the kernel channel, n = 0..3
 *   0x01fffa00 + n * 52    record of ring n: five pointers (buffer, start,
 *                          end, in, out), KSEG1 addresses
 * Rings: 0 = to audio, 1 = from audio, 2 = to video, 3 = from video.
 * Words inside a ring are big-endian.
 *
 * The user-space channels of the vendor kernel (/dev/rpc/N, used by the
 * stock media player and sbplay) follow further down.
 */
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/soc/realtek/rtd1185-rpc.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#include <asm/addrspace.h>
#include <asm/barrier.h>

#define RPC_RING_SIZE		512
#define RPC_KERN_RINGS		4
#define RPC_KERN_RING_PHYS	0x01fff200
#define RPC_KERN_REC_PHYS	0x01fffa00
/* sizeof(RPC_KERN_Dev) in the vendor kernel, which indexes an array of them */
#define RPC_REC_SIZE		52
#define RPC_KERNEL_ID		98

/* SB2 block: interrupt flags between the CPUs */
#define SB2_CPU_INT		0x0	/* 0x1801a104 */
#define SB2_CPU_INT_EN		0x4	/* 0x1801a108 */
#define SB2_INT_WRITE_DATA	BIT(0)
#define SB2_INT_TO_AUDIO	BIT(1)
#define SB2_INT_TO_VIDEO	BIT(2)
#define SB2_INT_FROM_AUDIO	BIT(3)
#define SB2_INT_FROM_VIDEO	BIT(6)

struct rpc_record {		/* shared with the firmware */
	u32 buf;
	u32 start;
	u32 end;
	u32 in;
	u32 out;
};

struct rtd1185_rpc {
	struct device *dev;
	void __iomem *sb2;
	struct mutex lock;
	u32 serial;
	bool ready;
};

static struct rtd1185_rpc *the_rpc;

static struct rpc_record *rpc_rec(int ring)
{
	return (struct rpc_record *)CKSEG1ADDR(RPC_KERN_REC_PHYS +
					       ring * RPC_REC_SIZE);
}

static unsigned int ring_used(struct rpc_record *r)
{
	u32 in = READ_ONCE(r->in), out = READ_ONCE(r->out);

	return in >= out ? in - out : RPC_RING_SIZE + in - out;
}

/* copy words out of / into a ring, wrapping; count is a multiple of 4 */
static void ring_get(struct rpc_record *r, u32 *dst, unsigned int count)
{
	u32 *p = (u32 *)r->out;

	while (count) {
		*dst++ = READ_ONCE(*p++);
		if ((u32)p == r->end)
			p = (u32 *)r->start;
		count -= 4;
	}
	WRITE_ONCE(r->out, (u32)p);
}

static void ring_put(struct rpc_record *r, const u32 *src, unsigned int count)
{
	u32 *p = (u32 *)r->in;

	while (count) {
		WRITE_ONCE(*p++, *src++);
		if ((u32)p == r->end)
			p = (u32 *)r->start;
		count -= 4;
	}
	__sync();
	WRITE_ONCE(r->in, (u32)p);
}

/**
 * rtd1185_rpc_call() - one command to the audio or video firmware
 * @target: RTD1185_RPC_AUDIO or RTD1185_RPC_VIDEO
 * @cmd, @p1, @p2: command word and its two parameters
 * @result: the firmware's answer
 *
 * Sleeps. Returns 0, -EPROBE_DEFER before the driver is up, -EIO when the
 * ring is full or -ETIMEDOUT when the firmware does not answer.
 */
int rtd1185_rpc_call(int target, u32 cmd, u32 p1, u32 p2, u32 *result)
{
	struct rtd1185_rpc *rpc = the_rpc;
	struct rpc_record *tx, *rx;
	u32 msg[9], reply[8], tag;
	int ret = -ETIMEDOUT, tries;

	if (!rpc || !rpc->ready)
		return -EPROBE_DEFER;
	if (target != RTD1185_RPC_AUDIO && target != RTD1185_RPC_VIDEO)
		return -EINVAL;

	tx = rpc_rec(target * 2);
	rx = rpc_rec(target * 2 + 1);

	mutex_lock(&rpc->lock);

	/* anything still in the reply ring belongs to nobody */
	while (ring_used(rx) >= sizeof(reply))
		ring_get(rx, reply, sizeof(reply));

	tag = 0x5b000000 | (++rpc->serial & 0xffffff);
	msg[0] = cpu_to_be32(RPC_KERNEL_ID);	/* program */
	msg[1] = cpu_to_be32(RPC_KERNEL_ID);	/* version */
	msg[2] = 0;				/* procedure */
	msg[3] = cpu_to_be32(tag);		/* task: echoed back */
	msg[4] = cpu_to_be32(12);		/* parameter bytes */
	msg[5] = cpu_to_be32(tag);		/* context: echoed back */
	msg[6] = cpu_to_be32(cmd);
	msg[7] = cpu_to_be32(p1);
	msg[8] = cpu_to_be32(p2);

	if (ring_used(tx) + sizeof(msg) > RPC_RING_SIZE - 1) {
		ret = -EIO;
		goto out;
	}
	ring_put(tx, msg, sizeof(msg));
	writel(SB2_INT_WRITE_DATA |
	       (target == RTD1185_RPC_AUDIO ? SB2_INT_TO_AUDIO : SB2_INT_TO_VIDEO),
	       rpc->sb2 + SB2_CPU_INT);

	/*
	 * The answer is announced by an interrupt, but that line is shared
	 * with sources nobody handles yet, so the ring is simply polled.
	 */
	for (tries = 0; tries < 300; tries++) {
		if (ring_used(rx) >= sizeof(reply)) {
			ring_get(rx, reply, sizeof(reply));
			if (be32_to_cpu(reply[6]) != tag) {
				dev_warn(rpc->dev, "stray reply, tag %08x\n",
					 be32_to_cpu(reply[6]));
				continue;
			}
			*result = be32_to_cpu(reply[7]);
			ret = 0;
			break;
		}
		usleep_range(500, 1000);
	}
	if (ret)
		dev_err(rpc->dev, "%s firmware: no answer to command %u\n",
			target == RTD1185_RPC_AUDIO ? "audio" : "video", cmd);
out:
	mutex_unlock(&rpc->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(rtd1185_rpc_call);

/*
 * User-space channels: /dev/rpc/0 .. /dev/rpc/7 and /dev/rpc/100, the files
 * the vendor kernel offers (RPCpoll.c, RPCintr.c). Even minors are "poll"
 * rings (reads never wait, writes do not interrupt the other CPU), odd
 * minors "intr" rings (reads wait for the firmware's interrupt, writes kick
 * it). Ring n/2 of each kind; by convention minor 1 goes to the audio
 * firmware and 3 comes back, 5 goes to the video firmware and 7 comes back.
 * Bytes are passed through unchanged: user space does the byte swapping.
 *
 *   poll ring j: 0x01ffe000 + j * 1024, record 0x01fff000 + j * 52
 *   intr ring j: 0x01ffe200 + j * 1024, record 0x01fff100 + j * 52
 */
#define RPC_USER_MAJOR		240
#define RPC_USER_PAIRS		4
#define RPC_POLL_RING_PHYS	0x01ffe000
#define RPC_INTR_RING_PHYS	0x01ffe200
#define RPC_POLL_REC_PHYS	0x01fff000
#define RPC_INTR_REC_PHYS	0x01fff100
#define RPC_CTRL_MINOR		100

#define RPC_IOC_MAGIC		'k'
#define RPC_IOCTTIMEOUT		_IO(RPC_IOC_MAGIC, 0)
#define RPC_IOCQTIMEOUT		_IO(RPC_IOC_MAGIC, 1)
#define RPC_IOCTRESET		_IO(RPC_IOC_MAGIC, 2)

static DECLARE_WAIT_QUEUE_HEAD(rpc_wq_audio);
static DECLARE_WAIT_QUEUE_HEAD(rpc_wq_video);
static DEFINE_MUTEX(rpc_user_lock);
static int rpc_user_timeout = HZ / 40;

static struct rpc_record *rpc_user_rec(unsigned int minor)
{
	u32 base = (minor & 1) ? RPC_INTR_REC_PHYS : RPC_POLL_REC_PHYS;

	return (struct rpc_record *)CKSEG1ADDR(base + (minor / 2) * RPC_REC_SIZE);
}

static void rpc_init_rings(void)
{
	unsigned int i;

	for (i = 0; i < RPC_KERN_RINGS; i++) {
		struct rpc_record *r = rpc_rec(i);
		u32 buf = CKSEG1ADDR(RPC_KERN_RING_PHYS + i * RPC_RING_SIZE);

		r->buf = buf;
		r->start = buf;
		r->end = buf + RPC_RING_SIZE;
		r->in = buf;
		r->out = buf;
	}
	for (i = 0; i < 2 * RPC_USER_PAIRS; i++) {
		struct rpc_record *r = rpc_user_rec(i);
		u32 buf = CKSEG1ADDR(((i & 1) ? RPC_INTR_RING_PHYS :
					       RPC_POLL_RING_PHYS) +
				     (i / 2) * RPC_RING_SIZE * 2);

		r->buf = buf;
		r->start = buf;
		r->end = buf + RPC_RING_SIZE;
		r->in = buf;
		r->out = buf;
	}
	__sync();
}

static int rpc_user_open(struct inode *inode, struct file *file)
{
	unsigned int minor = iminor(inode);

	if (minor != RPC_CTRL_MINOR && minor >= 2 * RPC_USER_PAIRS)
		return -ENODEV;
	if (!the_rpc)
		return -ENODEV;
	file->private_data = (void *)(unsigned long)minor;

	return nonseekable_open(inode, file);
}

static ssize_t rpc_user_read(struct file *file, char __user *buf,
			     size_t count, loff_t *ppos)
{
	unsigned int minor = (unsigned long)file->private_data;
	struct rpc_record *r;
	u32 tmp[RPC_RING_SIZE / 4];
	unsigned int used;

	if (minor == RPC_CTRL_MINOR)
		return -EINVAL;
	r = rpc_user_rec(minor);

	if ((minor & 1) && !ring_used(r) && !(file->f_flags & O_NONBLOCK)) {
		wait_queue_head_t *wq = (minor / 2 == 1) ? &rpc_wq_audio :
							    &rpc_wq_video;

		/* a timeout or a signal just means "nothing yet": return 0 */
		wait_event_interruptible_timeout(*wq, ring_used(r),
						 rpc_user_timeout);
	}

	mutex_lock(&rpc_user_lock);
	used = ring_used(r);
	if (count > used)
		count = used;
	if (count) {
		/* the ring moves on in whole words, as in the vendor driver */
		ring_get(r, tmp, (count + 3) & ~3);
	}
	mutex_unlock(&rpc_user_lock);

	if (count && copy_to_user(buf, tmp, count))
		return -EFAULT;

	return count;
}

static ssize_t rpc_user_write(struct file *file, const char __user *buf,
			      size_t count, loff_t *ppos)
{
	unsigned int minor = (unsigned long)file->private_data;
	struct rpc_record *r;
	u32 tmp[RPC_RING_SIZE / 4];
	ssize_t ret = 0;

	if (minor == RPC_CTRL_MINOR || !count)
		return -EINVAL;
	if (count > RPC_RING_SIZE - 4)
		return 0;
	memset(tmp, 0, sizeof(tmp));
	if (copy_from_user(tmp, buf, count))
		return -EFAULT;
	r = rpc_user_rec(minor);

	mutex_lock(&rpc_user_lock);
	if (count <= RPC_RING_SIZE - ring_used(r) - 1) {
		ring_put(r, tmp, (count + 3) & ~3);
		ret = count;
		if (minor == 1)
			writel(SB2_INT_WRITE_DATA | SB2_INT_TO_AUDIO,
			       the_rpc->sb2 + SB2_CPU_INT);
		else if (minor == 5)
			writel(SB2_INT_WRITE_DATA | SB2_INT_TO_VIDEO,
			       the_rpc->sb2 + SB2_CPU_INT);
	}
	mutex_unlock(&rpc_user_lock);

	return ret;	/* 0: the ring is full, as the vendor driver returns */
}

static long rpc_user_ioctl(struct file *file, unsigned int cmd,
			   unsigned long arg)
{
	unsigned int minor = (unsigned long)file->private_data;

	if (minor == RPC_CTRL_MINOR) {
		if (cmd != RPC_IOCTRESET)
			return -ENOTTY;
		mutex_lock(&the_rpc->lock);
		mutex_lock(&rpc_user_lock);
		rpc_init_rings();
		writel(0x3e, the_rpc->sb2 + SB2_CPU_INT);
		*(u32 *)CKSEG1ADDR(0xd0) = 0xffffffff;
		*(u32 *)CKSEG1ADDR(0xd4) = 0xffffffff;
		mutex_unlock(&rpc_user_lock);
		mutex_unlock(&the_rpc->lock);
		return 0;
	}
	if (!(minor & 1))
		return -ENOTTY;
	switch (cmd) {
	case RPC_IOCTTIMEOUT:
		rpc_user_timeout = arg;
		return 0;
	case RPC_IOCQTIMEOUT:
		return rpc_user_timeout;
	}

	return -ENOTTY;
}

static const struct file_operations rpc_user_fops = {
	.owner = THIS_MODULE,
	.open = rpc_user_open,
	.read = rpc_user_read,
	.write = rpc_user_write,
	.unlocked_ioctl = rpc_user_ioctl,
};

static char *rpc_devnode(const struct device *dev, umode_t *mode)
{
	return kasprintf(GFP_KERNEL, "rpc/%u", MINOR(dev->devt));
}

static struct class rpc_class = {
	.name = "rtd1185-rpc",
	.devnode = rpc_devnode,
};

/*
 * /proc/vpool: contiguous memory for the video firmware's buffers, 16 MB
 * blocks as "<KSEG0 address> <size>", the file the vendor-kernel helper
 * module vpool.ko provides for the user-space player.
 */
#define VPOOL_BLOCK	(16u << 20)
static phys_addr_t vpool_start;
static resource_size_t vpool_size;

static int vpool_show(struct seq_file *m, void *v)
{
	resource_size_t off;

	for (off = 0; off + VPOOL_BLOCK <= vpool_size; off += VPOOL_BLOCK)
		seq_printf(m, "0x%08lx 0x%08x\n",
			   (unsigned long)CKSEG0ADDR(vpool_start + off),
			   VPOOL_BLOCK);

	return 0;
}

static int rpc_user_setup(struct rtd1185_rpc *rpc)
{
	struct device_node *np;
	struct resource res;
	unsigned int i;
	int ret;

	ret = register_chrdev(RPC_USER_MAJOR, "RPC", &rpc_user_fops);
	if (ret)
		return ret;
	ret = class_register(&rpc_class);
	if (ret) {
		unregister_chrdev(RPC_USER_MAJOR, "RPC");
		return ret;
	}
	for (i = 0; i < 2 * RPC_USER_PAIRS; i++)
		device_create(&rpc_class, rpc->dev, MKDEV(RPC_USER_MAJOR, i),
			      NULL, "rpc%u", i);
	device_create(&rpc_class, rpc->dev,
		      MKDEV(RPC_USER_MAJOR, RPC_CTRL_MINOR), NULL, "rpc%u",
		      RPC_CTRL_MINOR);

	np = of_parse_phandle(rpc->dev->of_node, "memory-region", 0);
	if (np) {
		if (!of_address_to_resource(np, 0, &res)) {
			vpool_start = res.start;
			vpool_size = resource_size(&res);
			proc_create_single("vpool", 0444, NULL, vpool_show);
		}
		of_node_put(np);
	}

	return 0;
}

bool rtd1185_rpc_ready(void)
{
	return the_rpc && the_rpc->ready;
}
EXPORT_SYMBOL_GPL(rtd1185_rpc_ready);

static irqreturn_t rtd1185_rpc_irq(int irq, void *data)
{
	struct rtd1185_rpc *rpc = data;
	u32 st = readl(rpc->sb2 + SB2_CPU_INT);

	if (!(st & (SB2_INT_FROM_AUDIO | SB2_INT_FROM_VIDEO)))
		return IRQ_NONE;

	/* write the bits back with write_data clear: acknowledged */
	writel(st & (SB2_INT_FROM_AUDIO | SB2_INT_FROM_VIDEO),
	       rpc->sb2 + SB2_CPU_INT);
	if (st & SB2_INT_FROM_AUDIO)
		wake_up_interruptible(&rpc_wq_audio);
	if (st & SB2_INT_FROM_VIDEO)
		wake_up_interruptible(&rpc_wq_video);

	return IRQ_HANDLED;
}

static int rtd1185_rpc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rtd1185_rpc *rpc;
	int irq, ret;

	rpc = devm_kzalloc(dev, sizeof(*rpc), GFP_KERNEL);
	if (!rpc)
		return -ENOMEM;
	rpc->dev = dev;
	mutex_init(&rpc->lock);

	rpc->sb2 = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(rpc->sb2))
		return PTR_ERR(rpc->sb2);

	/* set up all rings the way the vendor kernel does at boot */
	rpc_init_rings();

	irq = platform_get_irq(pdev, 0);
	if (irq > 0) {
		ret = devm_request_irq(dev, irq, rtd1185_rpc_irq, IRQF_SHARED,
				       "rtd1185-rpc", rpc);
		if (ret)
			dev_warn(dev, "no interrupt (%d), polling only\n", ret);
	}

	/* let the system CPU interrupt the audio and video CPUs */
	writel(0x7, rpc->sb2 + SB2_CPU_INT_EN);
	/*
	 * The vendor kernel zeroes these six words at boot (printk_setup). The
	 * audio firmware reads the first one when its start-up is done: non-zero
	 * makes it print through a shared ring behind register 0x1801a63c, which
	 * the bus rejects here, and it stops in its trap handler.
	 */
	for (ret = 0; ret < 6; ret++)
		*(u32 *)CKSEG1ADDR(0xe8 + 4 * ret) = 0;
	/* "ring records are valid": the firmware's RPC start waits for these */
	*(u32 *)CKSEG1ADDR(0xd0) = 0xffffffff;
	*(u32 *)CKSEG1ADDR(0xd4) = 0xffffffff;

	rpc->ready = true;
	the_rpc = rpc;
	ret = rpc_user_setup(rpc);
	if (ret)
		dev_warn(dev, "no /dev/rpc devices: %d\n", ret);
	dev_info(dev, "channels to the audio/video firmware ready\n");

	return 0;
}

static const struct of_device_id rtd1185_rpc_of_match[] = {
	{ .compatible = "realtek,rtd1185-rpc" },
	{}
};
MODULE_DEVICE_TABLE(of, rtd1185_rpc_of_match);

static struct platform_driver rtd1185_rpc_driver = {
	.probe = rtd1185_rpc_probe,
	.driver = {
		.name = "rtd1185-rpc",
		.of_match_table = rtd1185_rpc_of_match,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(rtd1185_rpc_driver);
