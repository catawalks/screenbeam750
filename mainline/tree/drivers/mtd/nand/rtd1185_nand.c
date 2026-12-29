// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter" NAND flash controller - MTD driver.
 *
 * The controller reads or programs a whole page by itself ("auto trigger"):
 * it issues the commands, runs its BCH engine over the four 512-byte sectors
 * and moves the data from or to RAM by DMA.
 *
 * READ-ONLY UNLESS TOLD OTHERWISE. Program and erase are refused except
 * inside a block window, which is empty (wr_last = 0) after start unless
 * the kernel command line gives one:
 *     rtd1185_nand.wr_first=<block> rtd1185_nand.wr_last=<block>
 * root can open, move and close the window while the system runs, through
 * /sys/module/rtd1185_nand/parameters/wr_first and wr_last (that is how the
 * start script opens the blocks of the UBI partition and how a kernel is
 * flashed). There is a second window, wr2_first / wr2_last, so that a
 * kernel can be flashed (blocks 128-180, or the spare copy at 204-254)
 * without taking the first window away from a mounted UBI. Blocks 0 and 1,
 * the bad-block table, and the spare blocks at the end of the chip are
 * refused whatever the windows say.
 * rtd1185_nand.verify=0 turns off the read-back comparison after each
 * programmed page.
 *
 * Bad blocks. The vendor table in blocks 0 and 1 is read and followed but
 * never written: when a program or erase fails, the vendor driver moves the
 * block to a spare one and rewrites the table; this driver returns -EIO and
 * leaves the table alone. What it has instead is a bad-block mark of its
 * own, for a user such as UBI that keeps away from bad blocks by itself:
 * mtd_block_markbad() erases the block and programs its first two pages
 * with zero data, block status 0x00 and the tag bytes "SB750 BAD BLOCK!";
 * mtd_block_isbad() looks for those tag bytes (one page read per block, the
 * answer is kept in RAM). The vendor kernel does not know this mark. A
 * marked block is not erased unless rtd1185_nand.erase_bad=1.
 *
 * Fault injection, for testing what the user of the device does:
 * rtd1185_nand.fail_block=<block> with fail_op=1 (program), 2 (erase) or 3
 * makes that operation fail with -EIO without touching the chip. Marking
 * the block bad still works.
 *
 * It follows the vendor 2.6.12 driver (drivers/mtd/nand/rtk_nand.c,
 * nand_base_rtk.c, Jupiter paths) for:
 *  - the page read sequence,
 *  - the vendor bad-block table in block 0 (copy in block 1): up to "RBA"
 *    entries {bad block -> spare block at the end of the chip}. Reads of a
 *    listed block are redirected, so offsets here mean the same as on the
 *    vendor kernel's whole-chip device,
 *  - the spare-area view the vendor YAFFS2 uses: of the bytes the
 *    controller hands back per page, 17 are free ([0] block status / table
 *    tag, [1..16] file system tags).
 *
 * Out-of-band modes: MTD_OPS_AUTO_OOB is the 16 tag bytes,
 * MTD_OPS_PLACE_OOB / RAW the 17 free bytes followed by 0xff. On a write
 * byte [0] is always programmed as 0xff. A page is programmed once, data
 * and tags together; out-of-band-only writes are refused.
 */
#include <linux/bitmap.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/mtd/mtd.h>
#include <linux/mtd/partitions.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#include <asm/addrspace.h>
#include <asm/io.h>

#define NF_PAGE_ADR0		0x000
#define NF_PAGE_ADR1		0x004
#define NF_PAGE_ADR2		0x008
#define NF_CMD1			0x010
#define NF_DATA			0x014
#define NF_CTL			0x018
#define NF_CMD3			0x028
#define NF_PAGE_ADR3		0x02c
#define NF_POLL_STATUS		0x030
#define NF_BLANK_CHECK		0x034
#define NF_ECC_STATE		0x038
#define NF_DATA_CNT1		0x100
#define NF_DATA_CNT2		0x104
#define NF_PP_CTL0		0x110
#define NF_ECC_SEL		0x128
#define NF_PP_CTL1		0x12c
#define NF_AUTO_TRIG		0x200
#define NF_PP_RDY		0x228
#define NF_PAGE_LEN		0x270
#define NF_CMD2			0x274
#define NF_MULTICHNL_MODE	0x27c
#define NF_SRAM_CTL		0x300
#define NF_DMA_CTL1		0x304
#define NF_DMA_CTL2		0x308
#define NF_DMA_CTL3		0x30c
#define NF_SPR_DDR_CTL		0x348

#define NF_ECC_UNCORRECTABLE	BIT(3)
#define NF_ECC_CORRECTED	BIT(2)
#define NF_BLANK_ALL_ONE	BIT(1)

#define RTD_PAGE_SIZE		2048
#define RTD_OOB_SIZE		64
#define RTD_PPB			64
#define RTD_BLOCK_SIZE		(RTD_PAGE_SIZE * RTD_PPB)
#define RTD_SPARE_DMA		64	/* what the controller may write as spare */
#define RTD_OOB_FREE		17
#define RTD_OOB_TAGS		16

#define RTD_BBT_TAG		0xbb
#define RTD_BB_INIT		0xfffe
#define RTD_RBA_PERCENT		5

static unsigned int wr_first;
static unsigned int wr_last;
static bool verify = true;
module_param(wr_first, uint, 0644);
MODULE_PARM_DESC(wr_first, "first block that may be programmed or erased");
module_param(wr_last, uint, 0644);
MODULE_PARM_DESC(wr_last, "last block that may be programmed or erased (0: read-only)");
module_param(verify, bool, 0644);
MODULE_PARM_DESC(verify, "read every programmed page back and compare");
static unsigned int wr2_first;
static unsigned int wr2_last;
module_param(wr2_first, uint, 0644);
MODULE_PARM_DESC(wr2_first, "second window: first block");
module_param(wr2_last, uint, 0644);
MODULE_PARM_DESC(wr2_last, "second window: last block (0: closed)");

static bool erase_bad;
static unsigned int fail_block;
static unsigned int fail_op;
module_param(erase_bad, bool, 0644);
MODULE_PARM_DESC(erase_bad, "allow erasing a block that carries the bad-block mark");
module_param(fail_block, uint, 0644);
MODULE_PARM_DESC(fail_block, "test: block whose program/erase is made to fail (0: none)");
module_param(fail_op, uint, 0644);
MODULE_PARM_DESC(fail_op, "test: 1 fail programs, 2 fail erases, 3 both");

#define RTD_FAIL_PROGRAM	1
#define RTD_FAIL_ERASE		2

static const u8 rtd_bad_tags[] = "SB750 BAD BLOCK!";	/* 16 bytes are used */

struct rtd_bb {
	__le16 bb_die;
	__le16 bad_block;
	__le16 rb_die;
	__le16 remap_block;
} __packed;

struct rtd1185_nand {
	struct device *dev;
	void __iomem *regs;
	struct mtd_info mtd;
	struct mutex lock;
	unsigned long buf_page;		/* one page: DMA target, never used cached */
	u8 *data;			/* uncached views into buf_page */
	u8 *spare;
	u32 data_dma;
	u32 spare_dma;
	unsigned int nblocks;
	unsigned int rba;
	struct rtd_bb *bbt;
	unsigned int bbt_entries;
	unsigned long *bb_known;	/* per block: the mark has been looked for */
	unsigned long *bb_bad;		/* per block: it carries the mark */
};

static int rtd_wait_clear(struct rtd1185_nand *nf, unsigned int reg, u32 mask)
{
	u32 v;

	/*
	 * A page takes a few hundred microseconds. Poll without sleeping:
	 * with a 100 Hz tick and no high-resolution timers a sleep would
	 * cost 10 ms per page.
	 */
	return readl_poll_timeout_atomic(nf->regs + reg, v, !(v & mask), 2,
					 500000);
}

/* Read ID through the controller's byte interface, as the vendor driver does */
static int rtd_read_id(struct rtd1185_nand *nf, u8 id[6])
{
	u32 v;
	int ret;

	writel(0x06, nf->regs + NF_DATA_CNT1);
	writel(0x80, nf->regs + NF_DATA_CNT2);
	writel(0x00, nf->regs + NF_PP_RDY);
	writel(0x01, nf->regs + NF_PP_CTL0);
	writel(0x00, nf->regs + NF_PP_CTL1);

	writel(0x90, nf->regs + NF_CMD1);
	writel(0x80, nf->regs + NF_CTL);
	ret = rtd_wait_clear(nf, NF_CTL, 0x80);
	if (ret)
		return ret;

	writel(0, nf->regs + NF_PAGE_ADR0);
	writel(0x7 << 5, nf->regs + NF_PAGE_ADR2);
	writel(0x81, nf->regs + NF_CTL);
	ret = rtd_wait_clear(nf, NF_CTL, 0x80);
	if (ret)
		return ret;

	writel(0x84, nf->regs + NF_CTL);
	ret = rtd_wait_clear(nf, NF_CTL, 0x80);
	if (ret)
		return ret;

	writel(0x02, nf->regs + NF_PP_CTL0);
	writel(0x30, nf->regs + NF_SRAM_CTL);
	v = readl(nf->regs + NF_PAGE_ADR0);
	id[0] = v; id[1] = v >> 8; id[2] = v >> 16; id[3] = v >> 24;
	v = readl(nf->regs + NF_PAGE_ADR1);
	id[4] = v; id[5] = v >> 8;
	writel(0x00, nf->regs + NF_SRAM_CTL);

	return 0;
}

/*
 * Read one physical page into nf->data / nf->spare.
 * Returns 0, 1 (bit errors were corrected), -EBADMSG or -ETIMEDOUT.
 * *blank is set when the controller saw an erased (all 0xff) page.
 */
static int rtd_read_phys_page(struct rtd1185_nand *nf, unsigned int page,
			      bool *blank)
{
	u32 ecc;
	int ret;

	memset(nf->spare, 0xff, RTD_SPARE_DMA);

	writel(0x01, nf->regs + NF_BLANK_CHECK);
	writel(0x00, nf->regs + NF_DATA_CNT1);
	writel(0x82, nf->regs + NF_DATA_CNT2);
	writel(RTD_PAGE_SIZE >> 9, nf->regs + NF_PAGE_LEN);
	writel(0x80, nf->regs + NF_PP_RDY);
	writel(0x00, nf->regs + NF_PP_CTL1);
	writel(0x00, nf->regs + NF_PP_CTL0);
	writel(0x00, nf->regs + NF_ECC_SEL);

	writel(0x00, nf->regs + NF_CMD1);	/* READ0 */
	writel(0x30, nf->regs + NF_CMD2);	/* READSTART */
	writel(0x70, nf->regs + NF_CMD3);	/* STATUS */

	writel(page & 0xff, nf->regs + NF_PAGE_ADR0);
	writel((page >> 8) & 0xff, nf->regs + NF_PAGE_ADR1);
	writel((1 << 5) | ((page >> 16) & 0x1f), nf->regs + NF_PAGE_ADR2);
	writel(((page >> 21) & 0x7) << 5, nf->regs + NF_PAGE_ADR3);
	writel(0x20, nf->regs + NF_MULTICHNL_MODE);

	writel(RTD_PAGE_SIZE >> 9, nf->regs + NF_DMA_CTL2);
	writel(nf->data_dma, nf->regs + NF_DMA_CTL1);
	writel((0x7 << 26) | (nf->spare_dma & 0x3ffffff),
	       nf->regs + NF_SPR_DDR_CTL);

	writel(0x03, nf->regs + NF_DMA_CTL3);		/* DMA, to RAM */
	writel(0x80 | 0x02, nf->regs + NF_AUTO_TRIG);	/* auto read */

	ret = rtd_wait_clear(nf, NF_DMA_CTL3, 0x01);
	if (!ret)
		ret = rtd_wait_clear(nf, NF_AUTO_TRIG, 0x80);
	if (ret) {
		dev_err(nf->dev, "page %u: controller timeout\n", page);
		return ret;
	}

	*blank = !!(readl(nf->regs + NF_BLANK_CHECK) & NF_BLANK_ALL_ONE);
	ecc = readl(nf->regs + NF_ECC_STATE);
	if (*blank)
		return 0;
	if (ecc & NF_ECC_UNCORRECTABLE)
		return -EBADMSG;

	return (ecc & NF_ECC_CORRECTED) ? 1 : 0;
}

/* NAND status after a program or erase: bit 0 set means it failed */
static int rtd_op_status(struct rtd1185_nand *nf)
{
	int ret;

	writel(0x0d, nf->regs + NF_POLL_STATUS);
	ret = rtd_wait_clear(nf, NF_POLL_STATUS, 0x01);
	if (ret)
		return ret;

	return (readl(nf->regs + NF_DATA) & 0x01) ? -EIO : 0;
}

/* Program one physical page from nf->data / nf->spare */
static int rtd_write_phys_page(struct rtd1185_nand *nf, unsigned int page)
{
	int ret;

	writel(0x00, nf->regs + NF_SRAM_CTL);
	writel(0x00, nf->regs + NF_DATA_CNT1);
	writel(0x02, nf->regs + NF_DATA_CNT2);
	writel(RTD_PAGE_SIZE >> 9, nf->regs + NF_PAGE_LEN);
	writel(0x00, nf->regs + NF_PP_RDY);
	writel(0x00, nf->regs + NF_PP_CTL1);
	writel(0x00, nf->regs + NF_PP_CTL0);
	writel(0x00, nf->regs + NF_ECC_SEL);

	writel(0x80, nf->regs + NF_CMD1);	/* SEQIN */
	writel(0x10, nf->regs + NF_CMD2);	/* PAGEPROG */
	writel(0x70, nf->regs + NF_CMD3);	/* STATUS */

	writel(page & 0xff, nf->regs + NF_PAGE_ADR0);
	writel((page >> 8) & 0xff, nf->regs + NF_PAGE_ADR1);
	writel((1 << 5) | ((page >> 16) & 0x1f), nf->regs + NF_PAGE_ADR2);
	writel(((page >> 21) & 0x7) << 5, nf->regs + NF_PAGE_ADR3);

	writel(RTD_PAGE_SIZE >> 9, nf->regs + NF_DMA_CTL2);
	writel(nf->data_dma, nf->regs + NF_DMA_CTL1);
	writel((0x7 << 26) | (nf->spare_dma & 0x3ffffff),
	       nf->regs + NF_SPR_DDR_CTL);

	writel(0x01, nf->regs + NF_DMA_CTL3);		/* DMA, from RAM */
	writel(0x80 | 0x01, nf->regs + NF_AUTO_TRIG);	/* auto write */

	ret = rtd_wait_clear(nf, NF_DMA_CTL3, 0x01);
	if (!ret)
		ret = rtd_wait_clear(nf, NF_AUTO_TRIG, 0x80);
	if (!ret)
		ret = rtd_op_status(nf);
	if (ret)
		dev_err(nf->dev, "page %u: program failed (%d)\n", page, ret);

	return ret;
}

static int rtd_erase_phys_block(struct rtd1185_nand *nf, unsigned int block)
{
	unsigned int page = block * RTD_PPB;
	int ret;

	writel(0x20, nf->regs + NF_MULTICHNL_MODE);

	writel(0x60, nf->regs + NF_CMD1);	/* ERASE1 */
	writel(0xd0, nf->regs + NF_CMD2);	/* ERASE2 */
	writel(0x70, nf->regs + NF_CMD3);	/* STATUS */

	writel(page & 0xff, nf->regs + NF_PAGE_ADR0);
	writel((page >> 8) & 0xff, nf->regs + NF_PAGE_ADR1);
	writel((0x4 << 5) | ((page >> 16) & 0x1f), nf->regs + NF_PAGE_ADR2);
	writel(((page >> 21) & 0x7) << 5, nf->regs + NF_PAGE_ADR3);

	writel(0x80 | (0x01 << 3) | 0x02, nf->regs + NF_AUTO_TRIG);
	ret = rtd_wait_clear(nf, NF_AUTO_TRIG, 0x80);
	if (!ret)
		ret = rtd_op_status(nf);
	if (ret)
		dev_err(nf->dev, "block %u: erase failed (%d)\n", block, ret);

	return ret;
}

/* May this block (as addressed, before the bad-block remap) be changed? */
static bool rtd_block_writable(struct rtd1185_nand *nf, unsigned int block)
{
	if (block < 2 || block >= nf->nblocks - nf->rba)
		return false;
	if (wr_last && block >= wr_first && block <= wr_last)
		return true;
	if (wr2_last && block >= wr2_first && block <= wr2_last)
		return true;

	return false;
}

/* The 17 free spare bytes, packed the way the vendor driver hands them on */
static void rtd_pack_spare(const u8 *spare, u8 *out)
{
	memcpy(out, spare, 5);
	memcpy(out + 5, spare + 8, 4);
	memcpy(out + 9, spare + 16, 4);
	memcpy(out + 13, spare + 24, 4);
}

static unsigned int rtd_remap_block(struct rtd1185_nand *nf, unsigned int block)
{
	unsigned int i;

	for (i = 0; i < nf->bbt_entries; i++) {
		u16 bad = le16_to_cpu(nf->bbt[i].bad_block);

		if (bad == RTD_BB_INIT)
			break;
		if (bad == block && le16_to_cpu(nf->bbt[i].bb_die) == 0)
			return le16_to_cpu(nf->bbt[i].remap_block);
	}

	return block;
}

static bool rtd_inject(struct rtd1185_nand *nf, unsigned int block,
		       unsigned int op)
{
	if (!fail_block || block != fail_block || !(fail_op & op))
		return false;
	dev_warn(nf->dev, "block %u: injected %s failure\n", block,
		 op == RTD_FAIL_ERASE ? "erase" : "program");

	return true;
}

/* Does this page carry our bad-block mark? Called with the lock held. */
static bool rtd_page_has_mark(struct rtd1185_nand *nf, unsigned int phys)
{
	u8 packed[RTD_OOB_FREE];
	bool blank;

	if (rtd_read_phys_page(nf, phys, &blank) < 0 || blank)
		return false;
	rtd_pack_spare(nf->spare, packed);

	return !memcmp(packed + 1, rtd_bad_tags, RTD_OOB_TAGS);
}

/* Called with the lock held; block is as addressed, before the remap */
static bool rtd_block_marked(struct rtd1185_nand *nf, unsigned int block)
{
	unsigned int phys = rtd_remap_block(nf, block) * RTD_PPB;

	if (!test_bit(block, nf->bb_known)) {
		if (rtd_page_has_mark(nf, phys) ||
		    rtd_page_has_mark(nf, phys + 1))
			set_bit(block, nf->bb_bad);
		else
			clear_bit(block, nf->bb_bad);
		set_bit(block, nf->bb_known);
	}

	return test_bit(block, nf->bb_bad);
}

static int rtd_read_oob(struct mtd_info *mtd, loff_t from,
			struct mtd_oob_ops *ops)
{
	struct rtd1185_nand *nf = mtd->priv;
	unsigned int page = from >> mtd->writesize_shift;
	unsigned int col = from & (mtd->writesize - 1);
	unsigned int max_bitflips = 0;
	bool ecc_fail = false;
	u8 packed[RTD_OOB_FREE];
	int ret = 0;

	ops->retlen = 0;
	ops->oobretlen = 0;

	mutex_lock(&nf->lock);
	while (ops->retlen < ops->len ||
	       (ops->oobbuf && ops->oobretlen < ops->ooblen)) {
		unsigned int block = rtd_remap_block(nf, page / RTD_PPB);
		unsigned int phys = block * RTD_PPB + (page % RTD_PPB);
		bool blank;

		if (page >= nf->nblocks * RTD_PPB) {
			ret = -EINVAL;
			break;
		}

		ret = rtd_read_phys_page(nf, phys, &blank);
		if (ret == -EBADMSG) {
			mtd->ecc_stats.failed++;
			ecc_fail = true;
		} else if (ret < 0) {
			break;
		} else if (ret > 0) {
			mtd->ecc_stats.corrected++;
			max_bitflips = max_t(unsigned int, max_bitflips, ret);
		}
		ret = 0;

		if (ops->datbuf && ops->retlen < ops->len) {
			unsigned int n = min_t(size_t, mtd->writesize - col,
					       ops->len - ops->retlen);

			if (blank)
				memset(ops->datbuf + ops->retlen, 0xff, n);
			else
				memcpy(ops->datbuf + ops->retlen,
				       nf->data + col, n);
			ops->retlen += n;
			col = 0;
		}

		if (ops->oobbuf && ops->oobretlen < ops->ooblen) {
			unsigned int avail, n, ooboffs = ops->ooboffs;
			u8 full[RTD_OOB_SIZE];

			memset(full, 0xff, sizeof(full));
			if (!blank) {
				rtd_pack_spare(nf->spare, packed);
				memcpy(full, packed, RTD_OOB_FREE);
			}
			if (ops->mode == MTD_OPS_AUTO_OOB) {
				avail = RTD_OOB_TAGS;
				ooboffs += 1;	/* skip the block status byte */
			} else {
				avail = RTD_OOB_SIZE;
			}
			if (ops->ooboffs >= avail) {
				ret = -EINVAL;
				break;
			}
			n = min_t(size_t, avail - ops->ooboffs,
				  ops->ooblen - ops->oobretlen);
			memcpy(ops->oobbuf + ops->oobretlen, full + ooboffs, n);
			ops->oobretlen += n;
		}

		page++;
		if (!ops->datbuf && !ops->oobbuf)
			break;
		if (!ops->datbuf && ops->oobretlen >= ops->ooblen)
			break;
	}
	mutex_unlock(&nf->lock);

	if (ret)
		return ret;
	if (ecc_fail)
		return -EBADMSG;

	return max_bitflips;
}

static int rtd_write_oob(struct mtd_info *mtd, loff_t to,
			 struct mtd_oob_ops *ops)
{
	struct rtd1185_nand *nf = mtd->priv;
	unsigned int page = to >> mtd->writesize_shift;
	unsigned int oobper;
	int ret = 0;

	ops->retlen = 0;
	ops->oobretlen = 0;

	if (!ops->datbuf || !ops->len)
		return -EOPNOTSUPP;
	if ((to & (mtd->writesize - 1)) || (ops->len & (mtd->writesize - 1)))
		return -EINVAL;
	oobper = (ops->mode == MTD_OPS_AUTO_OOB) ? RTD_OOB_TAGS : RTD_OOB_FREE;
	if (ops->oobbuf && (ops->ooboffs || ops->ooblen > oobper *
			    (ops->len >> mtd->writesize_shift)))
		return -EINVAL;

	mutex_lock(&nf->lock);
	while (ops->retlen < ops->len) {
		unsigned int lblock = page / RTD_PPB;
		unsigned int phys;
		u8 packed[RTD_OOB_FREE];
		const u8 *src = ops->datbuf + ops->retlen;
		bool blank;

		if (page >= nf->nblocks * RTD_PPB) {
			ret = -EINVAL;
			break;
		}
		if (!rtd_block_writable(nf, lblock)) {
			dev_err(nf->dev, "block %u is outside the writeable window\n",
				lblock);
			ret = -EROFS;
			break;
		}
		if (rtd_inject(nf, lblock, RTD_FAIL_PROGRAM)) {
			ret = -EIO;
			break;
		}
		phys = rtd_remap_block(nf, lblock) * RTD_PPB + (page % RTD_PPB);

		memset(packed, 0xff, sizeof(packed));
		if (ops->oobbuf && ops->oobretlen < ops->ooblen) {
			unsigned int n = min_t(size_t, oobper,
					       ops->ooblen - ops->oobretlen);

			if (ops->mode == MTD_OPS_AUTO_OOB)
				memcpy(packed + 1, ops->oobbuf + ops->oobretlen, n);
			else
				memcpy(packed, ops->oobbuf + ops->oobretlen, n);
			ops->oobretlen += n;
		}
		packed[0] = 0xff;	/* block status: never ours to change */

		memcpy(nf->data, src, RTD_PAGE_SIZE);
		memset(nf->spare, 0xff, RTD_SPARE_DMA);
		memcpy(nf->spare, packed, 5);
		memcpy(nf->spare + 8, packed + 5, 4);
		memcpy(nf->spare + 16, packed + 9, 4);
		memcpy(nf->spare + 24, packed + 13, 4);

		ret = rtd_write_phys_page(nf, phys);
		if (ret)
			break;

		if (verify) {
			u8 back[RTD_OOB_FREE];

			ret = rtd_read_phys_page(nf, phys, &blank);
			if (ret < 0)
				break;
			ret = 0;
			if (blank) {
				/* an all-0xff page reads back as erased */
				memset(nf->data, 0xff, RTD_PAGE_SIZE);
				memset(back, 0xff, sizeof(back));
			} else {
				rtd_pack_spare(nf->spare, back);
			}
			if (memcmp(nf->data, src, RTD_PAGE_SIZE) ||
			    memcmp(back, packed, sizeof(packed))) {
				dev_err(nf->dev, "page %u: read-back differs\n",
					phys);
				ret = -EIO;
				break;
			}
		}

		ops->retlen += RTD_PAGE_SIZE;
		page++;
	}
	mutex_unlock(&nf->lock);

	return ret;
}

static int rtd_erase(struct mtd_info *mtd, struct erase_info *instr)
{
	struct rtd1185_nand *nf = mtd->priv;
	unsigned int block = instr->addr >> mtd->erasesize_shift;
	unsigned int end = (instr->addr + instr->len) >> mtd->erasesize_shift;
	int ret = 0;

	if (end > nf->nblocks)
		return -EINVAL;

	mutex_lock(&nf->lock);
	for (; block < end; block++) {
		if (!rtd_block_writable(nf, block)) {
			dev_err(nf->dev, "block %u is outside the writeable window\n",
				block);
			ret = -EROFS;
		} else if (rtd_inject(nf, block, RTD_FAIL_ERASE)) {
			ret = -EIO;
		} else if (!erase_bad && rtd_block_marked(nf, block)) {
			dev_err(nf->dev, "block %u is marked bad: not erased\n",
				block);
			ret = -EIO;
		} else {
			ret = rtd_erase_phys_block(nf,
						   rtd_remap_block(nf, block));
			if (!ret) {
				clear_bit(block, nf->bb_bad);
				set_bit(block, nf->bb_known);
			} else {
				clear_bit(block, nf->bb_known);
			}
		}
		if (ret) {
			instr->fail_addr = (u64)block << mtd->erasesize_shift;
			break;
		}
	}
	mutex_unlock(&nf->lock);

	return ret;
}

/*
 * The blocks the vendor table lists are hidden by the remap, as on the
 * vendor kernel. What is reported here is this driver's own mark.
 */
static int rtd_block_isbad(struct mtd_info *mtd, loff_t ofs)
{
	struct rtd1185_nand *nf = mtd->priv;
	unsigned int block = ofs >> mtd->erasesize_shift;
	bool bad;

	if (block >= nf->nblocks)
		return -EINVAL;

	mutex_lock(&nf->lock);
	bad = rtd_block_marked(nf, block);
	mutex_unlock(&nf->lock);

	return bad;
}

static int rtd_block_markbad(struct mtd_info *mtd, loff_t ofs)
{
	struct rtd1185_nand *nf = mtd->priv;
	unsigned int block = ofs >> mtd->erasesize_shift;
	unsigned int phys, i, marked = 0;

	if (block >= nf->nblocks)
		return -EINVAL;
	if (!rtd_block_writable(nf, block)) {
		dev_err(nf->dev, "block %u is outside the writeable window\n",
			block);
		return -EROFS;
	}

	mutex_lock(&nf->lock);
	phys = rtd_remap_block(nf, block) * RTD_PPB;
	/* the mark can only be programmed into erased pages; go on if it fails */
	rtd_erase_phys_block(nf, phys / RTD_PPB);
	for (i = 0; i < 2; i++) {
		memset(nf->data, 0x00, RTD_PAGE_SIZE);
		memset(nf->spare, 0xff, RTD_SPARE_DMA);
		nf->spare[0] = 0x00;	/* block status, as the vendor reads it */
		memcpy(nf->spare + 1, rtd_bad_tags, 4);
		memcpy(nf->spare + 8, rtd_bad_tags + 4, 4);
		memcpy(nf->spare + 16, rtd_bad_tags + 8, 4);
		memcpy(nf->spare + 24, rtd_bad_tags + 12, 4);
		rtd_write_phys_page(nf, phys + i);
		if (rtd_page_has_mark(nf, phys + i))
			marked++;
	}
	if (marked) {
		set_bit(block, nf->bb_bad);
		set_bit(block, nf->bb_known);
	} else {
		clear_bit(block, nf->bb_known);
	}
	mutex_unlock(&nf->lock);

	if (!marked) {
		dev_err(nf->dev, "block %u: the bad-block mark could not be written\n",
			block);
		return -EIO;
	}
	dev_warn(nf->dev, "block %u marked bad (%u of 2 marks readable)\n",
		 block, marked);

	return 0;
}

/* How many blocks a user should keep in reserve: 20 per 1024, as for raw NAND */
static int rtd_max_bad_blocks(struct mtd_info *mtd, loff_t ofs, size_t len)
{
	return DIV_ROUND_UP((len >> mtd->erasesize_shift) * 20, 1024);
}

static int rtd_ooblayout_ecc(struct mtd_info *mtd, int section,
			     struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;
	region->offset = RTD_OOB_FREE;
	region->length = RTD_OOB_SIZE - RTD_OOB_FREE;

	return 0;
}

static int rtd_ooblayout_free(struct mtd_info *mtd, int section,
			      struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;
	region->offset = 1;
	region->length = RTD_OOB_TAGS;

	return 0;
}

static const struct mtd_ooblayout_ops rtd_ooblayout_ops = {
	.ecc = rtd_ooblayout_ecc,
	.free = rtd_ooblayout_free,
};

static int rtd_load_bbt(struct rtd1185_nand *nf)
{
	unsigned int copy, used = 0, i;
	bool blank;
	int ret;

	nf->rba = nf->nblocks * RTD_RBA_PERCENT / 100;
	nf->bbt = devm_kcalloc(nf->dev, nf->rba, sizeof(*nf->bbt), GFP_KERNEL);
	if (!nf->bbt)
		return -ENOMEM;
	if (nf->rba * sizeof(*nf->bbt) > RTD_PAGE_SIZE)
		return -EINVAL;

	for (copy = 0; copy < 2; copy++) {
		ret = rtd_read_phys_page(nf, copy * RTD_PPB, &blank);
		if (ret < 0 || blank || nf->spare[0] != RTD_BBT_TAG) {
			dev_warn(nf->dev, "bad-block table copy %u not usable (%d, tag %02x)\n",
				 copy, ret, nf->spare[0]);
			continue;
		}
		memcpy(nf->bbt, nf->data, nf->rba * sizeof(*nf->bbt));
		nf->bbt_entries = nf->rba;
		for (i = 0; i < nf->rba; i++) {
			if (le16_to_cpu(nf->bbt[i].bad_block) == RTD_BB_INIT)
				break;
			dev_info(nf->dev, "bad block %u -> spare block %u\n",
				 le16_to_cpu(nf->bbt[i].bad_block),
				 le16_to_cpu(nf->bbt[i].remap_block));
			used++;
		}
		dev_info(nf->dev, "bad-block table copy %u: %u of %u spare blocks in use\n",
			 copy, used, nf->rba);
		return 0;
	}

	return -ENODEV;
}

static int rtd1185_nand_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rtd1185_nand *nf;
	struct mtd_info *mtd;
	phys_addr_t phys;
	u8 id[6];
	int ret;

	nf = devm_kzalloc(dev, sizeof(*nf), GFP_KERNEL);
	if (!nf)
		return -ENOMEM;
	nf->dev = dev;
	mutex_init(&nf->lock);

	nf->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(nf->regs))
		return PTR_ERR(nf->regs);

	/*
	 * One page as the DMA target. The controller takes the KSEG0 address
	 * in units of 8 bytes. The page is flushed out of the data cache once
	 * and from then on only touched through KSEG1.
	 */
	nf->buf_page = __get_free_pages(GFP_KERNEL | __GFP_ZERO, 1);
	if (!nf->buf_page)
		return -ENOMEM;
	dma_cache_wback_inv(nf->buf_page, 2 * PAGE_SIZE);
	phys = virt_to_phys((void *)nf->buf_page);
	nf->data = (u8 *)CKSEG1ADDR(phys);
	nf->spare = (u8 *)CKSEG1ADDR(phys + PAGE_SIZE);
	nf->data_dma = CKSEG0ADDR(phys) >> 3;
	nf->spare_dma = CKSEG0ADDR(phys + PAGE_SIZE) >> 3;

	ret = rtd_read_id(nf, id);
	if (ret) {
		dev_err(dev, "read ID timed out\n");
		goto err_free;
	}
	dev_info(dev, "NAND ID %6ph\n", id);
	/* Hynix H27U2G8F2C: 256 MB SLC, 2 KB pages, 128 KB blocks */
	if (id[0] != 0xad || id[1] != 0xda || id[2] != 0x90 || id[3] != 0x95) {
		dev_err(dev, "unknown NAND chip, not touching it\n");
		ret = -ENODEV;
		goto err_free;
	}
	nf->nblocks = 2048;

	ret = rtd_load_bbt(nf);
	if (ret) {
		dev_err(dev, "no vendor bad-block table: %d\n", ret);
		goto err_free;
	}
	nf->bb_known = devm_bitmap_zalloc(dev, nf->nblocks, GFP_KERNEL);
	nf->bb_bad = devm_bitmap_zalloc(dev, nf->nblocks, GFP_KERNEL);
	if (!nf->bb_known || !nf->bb_bad) {
		ret = -ENOMEM;
		goto err_free;
	}

	mtd = &nf->mtd;
	mtd->priv = nf;
	mtd->dev.parent = dev;
	mtd_set_of_node(mtd, dev->of_node);
	mtd->name = "rtk_nand";
	mtd->owner = THIS_MODULE;
	mtd->type = MTD_NANDFLASH;
	mtd->flags = MTD_CAP_NANDFLASH;
	mtd->_write_oob = rtd_write_oob;
	mtd->_erase = rtd_erase;
	mtd->_block_markbad = rtd_block_markbad;
	if (wr_last && wr_last >= wr_first)
		dev_warn(dev, "WRITEABLE: blocks %u-%u may be programmed and erased%s\n",
			 wr_first, wr_last, verify ? " (with read-back)" : "");
	else
		dev_info(dev, "write window closed: every program and erase is refused\n");
	mtd->size = (u64)nf->nblocks * RTD_BLOCK_SIZE;
	mtd->erasesize = RTD_BLOCK_SIZE;
	mtd->writesize = RTD_PAGE_SIZE;
	mtd->writebufsize = RTD_PAGE_SIZE;
	mtd->oobsize = RTD_OOB_SIZE;
	mtd->oobavail = RTD_OOB_TAGS;
	/*
	 * The controller only says "corrected" or "uncorrectable" per page,
	 * not how many bits; its real strength is not known. A corrected
	 * page is reported as 1 bit flip, below the threshold.
	 */
	mtd->ecc_strength = 2;
	mtd->ecc_step_size = 512;
	mtd->bitflip_threshold = 2;
	mtd->_read_oob = rtd_read_oob;
	mtd->_block_isbad = rtd_block_isbad;
	mtd->_max_bad_blocks = rtd_max_bad_blocks;
	mtd_set_ooblayout(mtd, &rtd_ooblayout_ops);

	ret = mtd_device_register(mtd, NULL, 0);
	if (ret)
		goto err_free;

	platform_set_drvdata(pdev, nf);
	return 0;

err_free:
	free_pages(nf->buf_page, 1);
	return ret;
}

static void rtd1185_nand_remove(struct platform_device *pdev)
{
	struct rtd1185_nand *nf = platform_get_drvdata(pdev);

	mtd_device_unregister(&nf->mtd);
	free_pages(nf->buf_page, 1);
}

static const struct of_device_id rtd1185_nand_of_match[] = {
	{ .compatible = "realtek,rtd1185-nand" },
	{}
};
MODULE_DEVICE_TABLE(of, rtd1185_nand_of_match);

static struct platform_driver rtd1185_nand_driver = {
	.probe = rtd1185_nand_probe,
	.remove = rtd1185_nand_remove,
	.driver = {
		.name = "rtd1185-nand",
		.of_match_table = rtd1185_nand_of_match,
	},
};
module_platform_driver(rtd1185_nand_driver);

MODULE_DESCRIPTION("Realtek RTD1185 NAND controller");
MODULE_LICENSE("GPL");
