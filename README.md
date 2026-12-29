# ScreenBeam 750 — golden custom OS

A clean, custom Linux system for the **ScreenBeam 750 wireless display receiver** (Actiontec
**SBWD100B**) — an end-of-life HDMI dongle built on the Realtek **RTD1185 "Jupiter"** SoC (MIPS32,
kernel 2.6.12.6-VENUS). It replaces the stock firmware with a system you fully control: root SSH, a
web UI with a live terminal, an HDMI dashboard / photo frame, a Wi-Fi manager, a small package tool,
and access to the hardware video and 2-D engines.

> **Works across the SBWD100 line.** The ScreenBeam 750 is an Actiontec **SBWD100B** — the same
> RTD1185 board as the rest of the **SBWD100** family; the model numbers differ mainly by case and
> trim (the 750 is the white-cased one). Everything here should apply to any SBWD100-series unit. It
> has been tested on the 750 (SBWD100B); on the other variants make a full backup first (you should
> anyway — see [INSTALL.md](INSTALL.md) part B) and treat each step as unproven until you confirm it.

This repository holds the **installer, the host-side tools, and the documentation**. The flashable
images are published as **[Releases](../../releases)** (or you can [build them yourself](docs/BUILD.md)).

> ### ⚠️ Read before you start
> - **This is for your own hardware.** The ScreenBeam 750 is discontinued. Flashing custom firmware
>   **voids any warranty** and is entirely at your own risk. Neither the authors nor anyone else is
>   responsible for a bricked unit.
> - **It is reversible — if you keep the backup.** The install makes a full raw backup of your unit's
>   flash first ([INSTALL.md](INSTALL.md) part B), and [RESTORE_STOCK.md](RESTORE_STOCK.md) writes it
>   back. Keep that backup safe; it is the only way home.
> - **You need a 3.3 V serial adapter and a way to open/attach to the unit's UART pads.** This is a
>   solder-and-serial-console project, not a tap-to-flash one. 5 V logic will destroy the SoC.
> - **A dead flash is recoverable over serial** ([docs/RECOVERY.md](docs/RECOVERY.md)) as long as the
>   boot ROM responds, which it does by default.

## What you get
- Custom 2.6.12 kernel (`#123`) booted from NAND, with a secure-boot bypass using the model-wide image
  key, an enlarged contiguous-memory zone, a NAND read-path fix, and a built-in YAFFS2.
- `/opt` as a persistent 170 MB+ YAFFS2 filesystem on NAND — your apps and data survive reboots.
- First-boot setup over HDMI + USB keyboard: pick Wi-Fi, set your own passwords, done.
- Web UI (Wi-Fi/PMK manager, photo upload, a real terminal in the browser) and an HDMI
  dashboard / photo frame.
- Optional extras documented but **not** part of a default install: Home Assistant / UniFi widgets,
  a Bluetooth stack via a USB adapter, the stock media player, direct H.264/MPEG-2 decode.
  The media-player work is parked and published for anyone who wants to pick it up:
  [`media-center/`](media-center/README.md) and [`docs/MEDIA_CENTER.md`](docs/MEDIA_CENTER.md).

## Start here
1. **[INSTALL.md](INSTALL.md)** — the full walkthrough, from an untouched unit to the running system.
2. [docs/HARDWARE.md](docs/HARDWARE.md) — the board, the UART, the NAND, the serial adapter.
3. [docs/OVERVIEW.md](docs/OVERVIEW.md) — what the system is and isn't, and how much of this has
   actually been tested.
4. [RESTORE_STOCK.md](RESTORE_STOCK.md) — going back to the factory firmware.

## Repository layout
```
INSTALL.md            the installation walkthrough (start here)
RESTORE_STOCK.md      undo the install, back to factory firmware
README.md  LICENSE  NOTICE.md  RELEASES.md
docs/
  OVERVIEW.md         what the golden system is / isn't; test status
  HARDWARE.md         board, SoC, NAND, UART, serial adapter
  PARTITIONS.md       the NAND layout the system uses
  RECOVERY.md         rescue a unit that won't boot (serial)
  BUILD.md            build the images from source (optional)
scripts/
  serial/             serial bridge, monitor catcher, root-shell drop, kernel loader
  flash/              backup, build per-unit set, flash, restore-to-stock
  build/              kernel/initramfs/opt build scripts (reference; see BUILD.md)
  tools/              HDMI frame grab and other host helpers
media-center/         the parked work on the vendor's media player
mainline/             a mainline Linux 6.18 port for this board: source only, no installer (see its README)
```

## Mainline kernel (experimental, source only)
[`mainline/`](mainline/README.md) holds a port of **Linux 6.18** to this board: our drivers, the device
tree, the kernel configuration and the build scripts. It runs on the author's unit from NAND with
`/opt` on UBIFS. It is **not** part of the golden install and has no installer: it is there for people
who can build a kernel and test it from RAM.

## Status
This is research on obsolete hardware, shared so others can do the same to their own unit. The golden
system has been installed on a unit, run from its NAND, and restored to stock. The step-by-step
reliability of each part is noted in [docs/OVERVIEW.md](docs/OVERVIEW.md) — read it before you rely on
any step.

## Licensing
Original code and docs here are under the [LICENSE](LICENSE); the kernel is derived from Realtek's
GPL-2.0 sources — see **[NOTICE.md](NOTICE.md)** for what that means and where the corresponding
source is.
