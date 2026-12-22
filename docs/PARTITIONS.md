# NAND layout

The golden kernel carries a custom partition table (internally "v5"). Blocks are 128 KB; the chip has
2048 of them (0–2047).

## Partitions
| Device | Name | Blocks | Holds |
|---|---|---|---|
| `mtd0` / `/dev/nand0` | whole chip | 0–2047 | the entire NAND (used by absolute-offset tools) |
| `mtd1` | boot | 0–255 | boot code, VERONA table (block 128), kernel, firmware; layout marker `SBLAYOUT5` in block 255 |
| `mtd2` | mc | 256–447 | the `/opt` image on a fresh install (blocks 256–323); media-center image if used |
| `mtd3` | data | 448–1823 | **`/opt`** — the persistent YAFFS2 filesystem (~170 MB) |
| `mtd4` | rest | 1824–2047 | factory bad blocks, vendor/factory data — **never written** |

> `mtd0` (the whole chip) and the numbered partitions are two views of the same flash with
> **separate caches**. Never write the same blocks through both views in one session.

## What the install writes (blocks 128–323)
`make_unit_set.py` + `flash_unit.sh` write exactly:

| File | First block | Blocks | Source |
|---|---|---|---|
| `table_block.bin` | 128 | 1 | built per-unit (your firmware lengths) |
| `kernel_block.bin` | 129 | 52 | golden image (same for every unit) |
| `audio_block.bin` | 181 | 8 | **your unit's own** audio firmware, from its backup |
| `video_block.bin` | 189 | 15 | **your unit's own** video firmware, from its backup |
| `opt_image.bin` | 256 | 68 | golden image (same for every unit) |

The kernel is larger than the stock kernel and overlaps the blocks where stock keeps audio/video
firmware, so the table relocates that firmware to blocks 181 and 189. Each unit's firmware bytes are
copied unchanged out of its pre-install backup — that is why the golden image ships no firmware and
why you must back up and build a set per unit.

First boot then populates `/opt` (the YAFFS2 `data` partition, blocks 448–1823) from `opt_image.bin`.

## Secure boot
The stock bootloader checks and AES-decrypts images with a **model-wide** image key (the same on every
unit of this model; it is a known constant, not a per-unit secret). The kernel is AES-128-**CBC**
(IV 0); firmware-package squashfs images are AES-128-**ECB**. The build re-encrypts the custom kernel
with this key so the stock secure boot accepts it — no bootloader modification. Details and the key
are in the build scripts under [`scripts/build/`](../scripts/build) and in [BUILD.md](BUILD.md).
