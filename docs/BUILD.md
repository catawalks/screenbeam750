# Building the images from source

**You do not need this to install.** The flashable images are published as
[Releases](../../releases); [INSTALL.md](../INSTALL.md) uses those. This page is for transparency and
for anyone reproducing the build.

The scripts in [`scripts/build/`](../scripts/build) are the **exact** ones used to produce the release
images. They assume a specific build environment that is **not bundled** in this repository, because
it is large, third-party and/or GPL-licensed:

- A cross toolchain: the Realtek MSDK gcc-4.3 for MIPS (`mipsel-linux-*`, 2.6.12.6 target) and a
  uClibc-ng toolchain for userland.
- The vendor **GPL kernel tree** (Linux 2.6.12 for the RTD1185). See [NOTICE.md](../NOTICE.md) for
  what the GPL requires and where to get the corresponding source.
- The **initramfs tree** and the **userland source** (dashboard, web UI, helpers). These are built in
  a working tree; this repo ships the build/patch scripts, not that whole tree.

The scripts take the location of that tree from `SB_REPO` (and, for `make_opt.sh`, `SB_IP`/`SB_KEY`
for a reference unit). They were developed under WSL.

## The kernel pipeline
1. **Patches** applied to the vendor 2.6.12 tree (all in `scripts/build/`):
   - `patch_kernel_104.py` — allocator fix.
   - `patch_kernel_106.py` — enlarged DVR (contiguous-memory) zone.
   - `patch_mtdblock_v2.sh` — NAND mtdblock read-path fix.
   - `patch_yaffs_gcc43.py` — build YAFFS2 in; drop JFFS2 for size.
   - `patch_rtk_parts_v5.py` — the custom partition table ([PARTITIONS.md](PARTITIONS.md)).
   - `patch_rcs_yaffs.py` — makes the initramfs boot script mount `/opt` from YAFFS2 (only when the
     layout marker is present) and installs `sbcfg` (settings file helper) and `sbstore-v2` (a
     compatibility stub, installed as `sbstore`) into the initramfs. All three are in `scripts/build/`.
   - plus `kernel-105-auth-remap.patch`, `kernel-106-dvr-zone.patch`, `kernel-renameat2-99.patch`.
2. **`make_initramfs.sh`** — builds the *clean* initramfs: it copies the working initramfs and strips
   everything personal (Wi-Fi config, SSH keys, password hashes, web login), sets root's password to
   locked, and adds the first-boot setup program (`sbsetup`, built as the tiny `kdtext` helper via
   `build_kdtext.sh`). This is what makes the image shareable.
3. **`build_kernel.sh <N>`** — builds kernel number `N` from the patched tree against that clean
   initramfs (`SB_INITRAMFS=…`). The image must stay ≤ 6,815,744 bytes (52 blocks); the script reports
   the spare.
4. **kexec test** — always boot a new kernel from RAM before flashing (the project uses a kexec
   helper; not required for a release build but strongly recommended).
5. **`package_kernel.sh <N>`** (or `package_kernel.py` for the raw table+enc image) — pads and
   AES-128-CBC-encrypts the kernel with the model image key and wraps it in a VERONA table, producing
   `kernel_block.bin` (+ a reference `table_block.bin`). The encrypt is what lets the stock secure
   boot accept it.

## The /opt image
**`make_opt.sh`** builds `opt_image.bin`. It pulls the userland from a **reference unit you control**
(`SB_IP`, `SB_KEY`), runs an on-device scan that refuses to ship if any personal string would leak,
excludes all settings/keys/photos/location, resets defaults, writes an integrity manifest, and packs
the result into the NAND image. You need a running reference unit for this; it is not reproducible
from this repo alone.

## Per-unit set
Once you have `kernel_block.bin` and `opt_image.bin`, `scripts/flash/make_unit_set.py` combines them
with a unit's own firmware (from its backup) into the flashable set — this part is in
[INSTALL.md](../INSTALL.md) and needs no build environment.

## The image key
The kernel/squashfs encryption uses a **model-wide** AES-128 key — the same constant on every unit of
this model, recovered by reverse engineering, not a per-unit secret. It appears in `package_kernel.*`.
It is inherent to accepting a custom image under the stock secure boot.
