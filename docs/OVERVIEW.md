# Overview — what the golden system is, and how far it's been tested

## What it is
The "golden" system is a self-contained custom OS for the ScreenBeam 750, booted from the unit's own
NAND with no USB stick or network dependency. It is built to be **shareable**: the kernel and `/opt`
image carry no personal data — no Wi-Fi credentials, SSH keys, password hashes, tokens or location.
You supply all of those at first boot.

Core pieces:
- **Kernel `#123`** — a 2.6.12 kernel for the RTD1185, re-encrypted with the model-wide image key so
  the stock secure bootloader accepts it. It adds a corrected contiguous-memory (DVR) zone, a NAND
  mtdblock read-path fix, a built-in YAFFS2, and a custom partition table (see
  [PARTITIONS.md](PARTITIONS.md)). Its initramfs is clean: no logins, no keys; it runs a first-boot
  setup program on HDMI.
- **`/opt` on YAFFS2** — a persistent, uncompressed ~170 MB filesystem on NAND holding all the apps.
  An integrity manifest (`optcheck`) verifies it at every boot.
- **First-boot setup** — on HDMI with a USB keyboard: choose a Wi-Fi network, set the web and SSH
  passwords, and the installer builds `/opt` from the packaged image and starts the dashboard.
- **Userland** — a web UI (Wi-Fi/PMK manager, photo upload, a browser terminal backed by tmux), an
  HDMI dashboard / photo frame, a CLI Wi-Fi joiner, and a small package tool.

## What it is not
- **Not a tap-to-flash mod.** It requires a serial console on the unit's UART pads and, for the
  backup, a USB stick. Expect to solder.
- **Not based on a modern kernel.** It is the vendor's 2.6.12 tree with patches. There is no mainline
  support for this SoC; the vendor drivers are the system.
- **Not a polished product.** It is reverse-engineering of obsolete hardware, documented so you can
  repeat it. Some advertised extras (Home Assistant/UniFi widgets, Bluetooth via a USB adapter, the
  stock media player) are documented elsewhere and are **not** part of a default install.

## Hardware quirks worth knowing (they shape everything)
- **No FPU** — floating-point traps into a kernel emulator; the software keeps hot paths integer.
- **Small Normal memory zone** — large kernel allocations come from a dedicated contiguous zone, not
  `kmalloc`.
- **Wrapping wall clock, no battery RTC** — time is tracked with a monotonic clock; the wall clock
  jumps at boot.
- **Wi-Fi only** — there is no Ethernet port. Recovery is over serial, never TFTP.
- **The boot ROM resets on serial line churn** — one steady serial connection must be held; the
  bundled bridge does this.

## Test status (be honest with yourself before relying on a step)
- The golden kernel `#123` has been **kexec-tested** (booted from RAM) and **flashed to a unit's
  NAND and booted** from it.
- A full install has been carried out on a stock unit: backup, per-unit set, flash, first-boot setup,
  storage build, Wi-Fi, dashboard — and then a **restore to stock**, which read back byte-for-byte
  equal to the backup and booted the factory firmware.
- **The install was then repeated on that unit from stock, following [INSTALL.md](../INSTALL.md) in
  order from start to finish** with the released images: a new backup, the set built from the unit's
  own backup, `flash_unit.sh` run from the stick copy, a first start from cold power-off, `optcheck`
  OK with 73 files, and Wi-Fi, web login and dashboard back after a restart. One unit, one run.
- **The one-command install** ([INSTALL.md](../INSTALL.md), "The short way") has been run once, on that
  same unit after another restore to stock: backup to a file on the stick, firmware move, flash, cold
  first start, setup, `optcheck` OK. Its `-Mode check`, `-RawBackup` and `-NoCatch` options and the
  catcher's retry of a lost character have not been exercised on a full run.
- The `/opt` image was rebuilt after that run with one changed file: the dashboard (`sbfb`) now recovers
  when the HDMI console is hung up at boot. With the earlier image no key reached the dashboard and it
  used a full CPU. The classic-dashboard fix was installed on the test unit by hand and checked across a
  restart (idle, Enter gives a shell). The photo-frame mode needed the same fix; that one was tested on
  another unit by hanging its console up on purpose (the dashboard recovered and kept running), not
  with a key press. A complete install from the rebuilt image has not been run.
- Known **not yet** exercised as written here: the serial kernel-loader recovery path on a truly dead flash;
  and the automatic Wi-Fi-driver reload inside the restore script (no stall has triggered it since
  the transfer sizes were reduced). Treat these as plausible-but-unproven and keep your backup.
