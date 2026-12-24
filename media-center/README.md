# Media center (the vendor's hidden `DvdPlayer` application)

The ScreenBeam 750 ships with Realtek's standard RTD1x85 media-player application, `DvdPlayer`, as
its one and only program: the "ready to connect" screen is this program with everything except the
wireless-display receiver hidden. This folder is the tooling that brought the rest of it back to
life on a unit running the custom vendor-kernel system: home menu, file browser, and playback of
H.264 / MPEG-2 video and AAC / MP3 audio from a USB stick, driven by a keyboard or by injected
keys. The full story, with what works, what does not and every hazard found, is in
[`docs/MEDIA_CENTER.md`](../docs/MEDIA_CENTER.md).

**Status: parked.** It ran on the custom system built on the vendor 2.6.12 kernel (kernels #119
and #120, December 2026). It has not been tried on the mainline kernel the project moved to, and
the author's own unit no longer carries the image. It is published so that someone else can pick
it up.

## What is here

| Files | Purpose |
|---|---|
| `stage_mc.sh`, `mcusb_push.sh`, `mc.ps1` | stage the application tree from a decrypted stock root file system, push it to a USB stick, launch it |
| `mc_sqsh_build.sh`, `mc_sqsh_flash.sh`, `reboot_launch_nand.sh`, `mcstart.sh` | build the encrypted squashfs image, flash it to NAND, launch from NAND |
| `mcsh.c`, `mcrun.c`, `mcsync.c`, `mcmsg.c`, `mcpart.c`, `vtkey.c`, `segvwatch.c`, `rcscan.c`, `blkmap.c` and their `build_*.sh` | small helpers: launcher shim, A/V sync helper, message and key injection, crash watcher, remote-control scan, block map |
| `tools-*.sh`, `keytrace.ps1`, `walk.ps1`, `devlog.ps1` | key injection (`tools-keys.sh`), stick plug simulation, tracing and menu walking |
| `patch_dvdplayer.py`, `patch_rss.py`, `mkimages.py`, `mkmedia*.sh` | byte patches and menu-script edits that are applied to *your* copy at staging time, and test-media generators |
| `dvdxref.py`, `dvdcallers.py`, `ghidra/` | static-analysis helpers and the hand-found function names (`SeedLabels.java`) for a Ghidra project of the binary |
| `sample-console-run*.txt` | console output of two runs |

## What is not here

`DvdPlayer` itself, its menu scripts and images, and the audio/video firmware are the vendor's and
are **not** in this repository. They come out of your own unit's firmware: decrypt the stock root
file system as described in `docs/BUILD.md` and point `stage_mc.sh` at it. Paths in the scripts
are the author's (`<repo>` stands for the checkout, WSL paths such as `/root/liverootfs` for the
decrypted root file system, `UNIT_IP` for the unit's address); adjust them.

Kernel modules that the scripts mention (`blkmap.ko`, `fusion.ko`) are built from the sources and
build scripts here against the vendor kernel tree.
