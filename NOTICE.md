# Notices and licensing

This project modifies and redistributes firmware for the ScreenBeam 750 (Actiontec SBWD100B). It
mixes original work with material derived from third-party sources. Please respect the following.

## Original work — MIT
The installer, the host-side tools (`scripts/serial/`, `scripts/flash/`, `scripts/tools/`), the
documentation, and the userland-build scripts are original work under the [LICENSE](LICENSE) (MIT).

## Linux kernel — GPL-2.0
The custom kernel (`#123`) is derived from Realtek's Linux **2.6.12** sources for the RTD1185, which
are licensed under **GPL-2.0**. Therefore:
- The kernel patches in `scripts/build/` (`*.patch` and the `patch_*` scripts that modify kernel
  sources) are derivative works and are themselves **GPL-2.0**.
- The released `kernel_block.bin` / `vmlinux-123.bin` are GPL-2.0 binaries. Distributing them carries
  the obligation to make the **complete corresponding source** available: the vendor 2.6.12 tree plus
  the patches here. The patches are in this repo; the base vendor GPL source must accompany any binary
  release (link it from the release notes, or include it).

If you publish a Release with the kernel binary, make sure the corresponding kernel source is
reachable from it to stay GPL-compliant.

## Mainline kernel port — GPL-2.0
The files under `mainline/tree/`, the device tree `mainline/rtd1185-sbwd100b.dts` and the changes
`mainline/apply.sh` makes to kernel files are written for or derived from the Linux kernel and are
**GPL-2.0**. No mainline kernel binary is published; anyone who distributes one must make the
corresponding source (kernel 6.18.71 plus this folder) available with it. The firmware files
`mainline/fetch.sh` downloads belong to the linux-firmware collection and keep their own licences.

## Firmware and the image key
- The audio and video **firmware blocks are never redistributed** by this project. Each unit's own
  firmware is read from that unit's flash at install time and never leaves the owner's hands. The
  released images contain none of it.
- The AES image key used to satisfy the stock secure boot is a **model-wide constant** recovered by
  reverse engineering — the same on every unit of this model, not a per-unit secret. It is included
  because it is required to load any custom image on this hardware.

## Trademarks and warranty
"ScreenBeam", "Actiontec" and "Realtek" are trademarks of their respective owners; this is an
independent, unofficial project with no affiliation or endorsement. The ScreenBeam 750 is end-of-life
hardware; flashing custom firmware voids any warranty and is done entirely at your own risk. See the
warranty disclaimer in the MIT [LICENSE](LICENSE).
