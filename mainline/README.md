# Mainline Linux on the ScreenBeam 750 (RTD1185 "Jupiter")

Source for running a current mainline kernel, **Linux 6.18.71**, on the ScreenBeam 750 (Actiontec
SBWD100B) in place of the vendor's 2.6.12. It is the kernel the author's own unit starts from NAND
every day.

> **Source only. There is no installer and no ready-made image here.**
> It builds, and it runs on one unit. Getting it onto another unit means building it yourself,
> starting it from RAM first, and writing NAND by hand with the tools described below. If you want
> something you can install by following steps, use the golden system in the top-level
> [README](../README.md) (vendor-based kernel #123). Read "Before you flash anything" first.

## What works
Checked on the author's unit, started from NAND:

| Area | State |
|---|---|
| Serial console, timer, interrupts | work (MISC timer 2 as tick, MISC interrupt status as an interrupt controller) |
| Built-in Wi-Fi (RTL8192DU, USB) | works with the mainline `rtl8192du` driver and firmware from linux-firmware |
| USB host, storage, HID, USB-serial | work (PHY set-up in `phy-rtd1185-usb2.c`) |
| NAND | read, program, erase; the vendor bad-block table is honoured, UBI gets its own bad-block mark |
| `/opt` on UBIFS | works (one UBI partition on blocks 256-1823) |
| HDMI framebuffer and console | work (an OSD window of the vendor video firmware) |
| 2D engine (`/dev/se0`) | works |
| Channels to the audio/video firmware (`/dev/rpc/*`) | work; hardware H.264 / MPEG-2 decode and HDMI audio run on top of them from user space |
| Watchdog and restart, GPIO, I2C | work |
| Bluetooth over a USB adapter | works (kernel stack + `btusb`); Realtek adapters need their firmware built in (RTL8761BU is; untested) |
| kexec | works (`sbkexec`), and is how every new image is tested |

**Does not work:** HDMI-CEC. **Not ported at all:** the vendor's Wi-Fi Display receiver and media
player (they are stock user-space programs for the vendor kernel).

The audio and video coprocessors keep running the **vendor's firmware**, loaded by the bootcode from
NAND blocks 181-203. This port does not replace it and never writes those blocks; the framebuffer,
video decode and audio all go through it.

## What is in this folder

| Path | What |
|---|---|
| `tree/` | our additions to the kernel tree: board file, timer, MISC interrupt controller, NAND driver, USB PHY, firmware channel (`rtd1185-rpc`), 2D engine, framebuffer, watchdog. GPL-2.0. |
| `additions.txt`, `apply.sh` | the Kconfig / Makefile lines that hook `tree/` in, and the script that applies everything to a pristine kernel source (idempotent). It also makes the compressed image unpack at `0x82000000` and adds a cache flush to the unpacker (see "Starting from RAM"). |
| `sb750.config` | the kernel configuration, as a fragment on top of `allnoconfig` |
| `rtd1185-sbwd100b.dts` | the device tree, appended to the image |
| `fetch.sh` | downloads the kernel source (checksum verified) and the firmware files from linux-firmware |
| `build.sh` | builds an image; see below |
| `init`, `initramfs.list`, `passwd` | the small test initramfs (busybox shell on the serial console) |
| `mkrcs.py` | adapts the unit's own start-up script for mainline when the image carries the real root file system (`full`) |
| `sbkexec.c` | starts a kernel image from RAM on a running mainline system |
| `sbflashk` | writes a kernel block set to NAND from a running mainline system, with read-back of every page |
| `sbyaffs.c` | reads a YAFFS2 partition from user space (mainline has no YAFFS2); how `/opt` was carried over |
| `sbnandtest.c`, `sbusbphy.c`, `sbi2cscan.c`, `blksum.sh`, `nandsum.sh` | test and inspection helpers |
| `bench/` | the author's bench scripts (`mltest.ps1`: one RAM test cycle over serial and SSH; `package.sh`, `flash.sh`: pack and flash a tested image). **Published for reference: they were not run from this layout** and expect the author's folder structure in places. |

## Building

You need a little-endian MIPS32 cross toolchain whose gcc can link static programs (the port was
built with the Bootlin `mips32el` uclibc toolchain, gcc 15), a **static mipsel busybox** binary for
the initramfs, and python3. The build was only ever run under Linux (WSL).

```sh
export CROSS_COMPILE=/path/to/toolchain/bin/mipsel-linux-
export SB_BUSYBOX=/path/to/static/mipsel/busybox
bash mainline/fetch.sh            # kernel 6.18.71 + firmware into ~/sb750-mainline
bash mainline/apply.sh ~/sb750-mainline/linux-6.18.71    # build.sh does this too
bash mainline/build.sh t1         # raw image with the test initramfs
bash mainline/build.sh t1z z      # the same, compressed: the form that fits the NAND kernel slot
```

The result is `mainline/out/vmlinux-6.18.71-<tag>.bin`: a raw image linked to start at `0x80100000`
with the device tree appended. The build stops if any line of `sb750.config` did not survive.

`build.sh <tag> full z` puts a whole root file system into the image instead of the test shell. It
needs `SB_ROOTFS` pointing at an unpacked root file system of the unit (for example the one the
golden kernel #123 carries; see [docs/BUILD.md](../docs/BUILD.md)). `mkrcs.py` rewrites its `rcS`
for mainline: devtmpfs, the watchdog, and mounting `/opt` from UBIFS only when the layout marker
says so (next section). **An image built from a root file system that holds your Wi-Fi keys or SSH
keys is private to you.**

Environment variables are listed at the top of `build.sh`.

## NAND layout the port expects

128 KB blocks. Everything outside the ranges marked "ours" is left exactly as the vendor system has it.

| Blocks | Content |
|---|---|
| 0-127 | bootcode area (hardware settings, bootcode, the vendor rescue Linux, environment, factory data). Never written. |
| 128 | firmware table (which block holds what, with sizes and hashes): rewritten together with the kernel |
| 129-180 | kernel slot, 52 blocks = 6,815,744 bytes. Ours. |
| 181-203 | audio and video firmware. **Never written.** |
| 204-254 | spare copy of table + kernel (`sbflashk --spare`), usable from the vendor rescue Linux. Ours. |
| 255 | layout marker, a text such as `SBLAYOUT7`. Ours. |
| 256-1823 | one UBI partition `data` with the volume `opt` (UBIFS). Ours. |
| 1824-2047 | bad-block spares and vendor data. **Never touch.** |

Two safety habits are built in:

- **The NAND driver is read-only until told otherwise.** Program and erase work only inside a block
  window given on the command line or in `/sys/module/rtd1185_nand/parameters` (`wr_first`,
  `wr_last`, and a second window `wr2_first`, `wr2_last`). The start-up script opens the first
  window for 256-1823 when it mounts `/opt`; `sbflashk` opens the second one for the kernel blocks
  while it writes and closes it again.
- **`/opt` is mounted only when block 255 carries the marker the image expects** (`SBLAYOUT7`). On
  a unit with any other layout, such as a golden install with its YAFFS2 `/opt` (marker `SBLAYOUT5`),
  the mainline system starts bare and leaves the data blocks alone.

The golden system keeps `/opt` on YAFFS2 on blocks 448-1823 and a media-center partition on
256-447. Moving a unit to this layout therefore means: back `/opt` up, erase 256-1823, create the
UBI volume, restore `/opt`, write the marker. **There is no script for that here**; it was done by
hand, once, on one unit.

## Starting from RAM (do this before any flashing)

A running mainline system starts another image with `sbkexec <image> [kernel arguments]`. From the
vendor-based system you need another way in (the author started the first mainline images from the
vendor kernel with a small kexec module that is not part of this release).

Things that cost time and are worth knowing:

- **The image must flush the caches after unpacking itself.** The stock unpacker does not ("FIXME:
  should we flush cache here?"). Started by kexec, a kernel then runs whatever lines of the
  *previous* kernel are still in the instruction cache at the same addresses; the symptom was a
  crash in `build_sched_domains` with an empty online-CPU mask. `apply.sh` adds the flush.
- **Unpack high.** The compressed image sits at `0x80100000` and unpacks to `0x82000000`. Unpacking
  into the memory below the audio firmware (`0x81b00000`) failed once the kernel grew.
- **The bootcode leaves the CP0 counter stopped** and its interrupt is not routed; the tick comes
  from MISC timer 2 (`timer-rtd1185.c`), and the board file starts the counter.
- **Arm the watchdog before the jump.** A test kernel that hangs then resets the unit by itself.
- **Never read SoC register ranges blindly** (through `/dev/mem` or a debugger): an unmapped
  register trips the bus watchdog and the unit restarts.
- The audio firmware prints through a ring whose pointers live in low memory; a kernel that leaves
  junk there stops the audio firmware for good until the next power cycle. `rtd1185-rpc.c` clears
  those words when it starts.

## Before you flash anything

- **Make the full raw backup of your unit first** ([INSTALL.md](../INSTALL.md) part B) and keep it.
- Have the serial console working and know the recovery path ([docs/RECOVERY.md](../docs/RECOVERY.md)).
  A kernel that does not start from NAND is recoverable over serial; a damaged bootcode area is not.
- Test the exact image from RAM first. kexec proves the kernel, not the NAND block set, so read the
  blocks back after writing (`sbflashk` does).
- The kernel block set must be packed the way the bootcode expects (encrypted with the model's image
  key, hashes in the table block). The packer is the one the golden system uses,
  `scripts/build/package_kernel.sh`; `bench/package.sh` shows how the author calls it.
- Keep the image at or below 6,815,744 bytes. A layout with a larger kernel slot and relocated
  firmware blocks did not start from NAND on the vendor system.

## State and limits

- This folder as published was built from scratch on 2026-12-29 (`build.sh <tag> z`, test initramfs,
  3.58 MB) and that image was started from RAM on the unit: shell on serial, NAND partitions, the
  framebuffer, the 2D engine and the firmware channels present. The `full` build and the `bench/`
  scripts were **not** run from this layout.
- One unit. No second unit has run this kernel, and nothing here has been tried on the other
  SBWD100 variants.
- A cold power-up has been done with earlier images of this port, not with every later one.
- The Wi-Fi driver has once been seen deaf on 5 GHz after several resets in a row, until the
  interface was taken down and up.
- The device tree and drivers describe this board only; nothing was written with upstream
  submission in mind, and none of it has been reviewed by anyone else.

## Licence

Everything under `tree/`, the device tree and the changes `apply.sh` makes to kernel files are
derived from or written for the Linux kernel and are **GPL-2.0**. The build scripts and the
user-space tools in this folder are original work under the repository's [LICENSE](../LICENSE).
The firmware files `fetch.sh` downloads come from the linux-firmware collection under their own
licences; they are not stored in this repository.
