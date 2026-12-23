# Installing the golden system on a ScreenBeam 750

From an untouched unit to the running custom system. There are two ways:

- **[The short way](#the-short-way)** — three commands on the PC; the unit backs itself up and flashes
  itself. For units with stock firmware **2.15.46.0** (shown on the stock home screen).
- **[The manual way](#the-manual-way)** — the same steps typed by hand. Use it when the short way
  refuses your unit, or to see exactly what happens.

> **The unit's own firmware is overwritten by the install.** A full backup is made first, and
> [RESTORE_STOCK.md](RESTORE_STOCK.md) puts it back, so this is reversible — but only if you keep that
> backup.

This guide assumes Windows + PowerShell on the PC. Building from source (not needed for an install) is
in [docs/BUILD.md](docs/BUILD.md).

## The short way
You need:
- **The flash images**: `kernel_block.bin`, `opt_image.bin` and `SHA1SUMS` from this project's GitHub
  **Releases**, in one folder, e.g. `images\`.
- **This repository** on the PC.
- **A 3.3 V USB-serial adapter** on the unit's UART pads (TX, RX, GND; [docs/HARDWARE.md](docs/HARDWARE.md)).
  **3.3 V only.** The scripts use COM3; add `-Port COMx` for another port.
- **A USB stick** with a FAT32 partition and **300 MB free**. Nothing on it is deleted.
- **A USB keyboard and an HDMI screen** for the first start.

All commands are run from the repository folder.

1. **Prepare the stick** (here drive `E`). It copies the images and the install script into a folder
   `sbinstall` and checks them:
   ```powershell
   & .\scripts\flash\sb-prepare-stick.ps1 -Drive E -Images .\images
   ```
   Eject the stick. With the unit **switched off**, plug the stick into it and connect the serial adapter.
2. **Install.** Start this, then switch the unit on when it tells you to:
   ```powershell
   & .\scripts\flash\sb-install.ps1
   ```
   It takes about 15 minutes, most of it the backup. **Leave the power on until it ends.** It stops the
   boot, opens a root shell, and has the unit:
   - check the files, its bad-block list, and that its boot table and firmware are the stock 2.15.46.0 ones;
   - copy its **whole flash to a file on the stick** and compare the two;
   - move its own audio/video firmware and write the five images, reading each one back.

   It must end with `INSTALLED`.
   - If it says `STOPPED`, nothing was written: switch the unit off and on, and the stock system is back.
   - **If it says `FAILED WHILE WRITING`, do not switch the unit off.** Run `sb-install.ps1 -NoCatch`.
3. **First start.** Switch the unit off, take the stick out, plug in the keyboard, switch on. Continue
   with [part D](#d-first-start) and [part E](#e-check-it) below.
4. **Save the backup.** Put the stick in the PC:
   ```powershell
   & .\scripts\flash\sb-save-backup.ps1 -Drive E -To .
   ```
   It copies `nand_stock_backup_<md5>.bin` and checks it. **Keep that file: it is the only copy of your
   unit's stock system.**

`sb-install.ps1 -Mode check` does everything except writing the flash (it still makes the backup), if
you want to see whether your unit is accepted first.

---

## The manual way
Read all of part A–C once before you start. **The unit's own firmware is overwritten in part C. Until
then nothing on the unit changes and a power-cycle brings the stock system back.**

### You need
- **The flash images.** Download `kernel_block.bin` and `opt_image.bin` (and `SHA1SUMS`) from this
  project's GitHub **Releases** into a folder on the PC, e.g. `images\`. (The third file of a set,
  `table_block.bin`, is in `scripts\flash\`; `make_unit_set.py` finds it there.) These two are the clean,
  unit-independent halves of the system. (Or build them yourself — [docs/BUILD.md](docs/BUILD.md).)
- **This repository** checked out on the PC, with **Python 3** installed.
- **A 3.3 V USB-serial adapter** wired to the unit's UART pads: TX, RX, GND. It enumerates as a COM
  port; the scripts default to **COM3** — pass `-Port COMx` if yours differs. See
  [docs/HARDWARE.md](docs/HARDWARE.md) for the pads and adapter notes. **3.3 V logic only — 5 V will
  damage the SoC.**
- **A USB stick** with two partitions: partition 1 = **FAT32** (holds the install files) and a second
  partition of **at least 256 MB whose contents you don't mind losing** (holds the raw NAND backup).
- **A USB keyboard and an HDMI screen** for first-boot setup (a USB HDMI capture dongle works too).

### Rules (read these)
- At the boot monitor, **never send Ctrl-C** — it starts the stock system instead of dropping to the
  prompt.
- **Do not plug or unplug the stick while the stock kernel is running.** It hangs the shell. To move
  the stick, cut the power first.
- Only **one** program may hold the COM port at a time. The serial bridge is that one holder; stop it
  (create `scripts\serial\bridge-stop.flag`) before any script that opens the port directly.
- If Windows offers to format the stick's other partitions, always **Cancel**.
- **Do not cut the power during part C**, or while the first-boot setup screen is building storage.

All PowerShell commands below are run **from the repository folder**. All blocks marked `sh` are
commands **for the unit**, sent over serial one at a time with the helper shown in step A3.

---

## A. Get a root shell on the stock unit
1. Power the unit off. Insert the stick, connect the serial adapter. In one PowerShell window, start
   the serial bridge and leave it running (it holds the port and logs everything):
   ```powershell
   & .\scripts\serial\serial-bridge.ps1 -DurationSec 14400
   ```
   Confirm `scripts\serial\bridge-rx.log` begins with `=== bridge open COM… ===` (not `OPEN FAILED`).
2. In a **second** window, start the catcher, then power the unit on:
   ```powershell
   & .\scripts\serial\track-b-dropshell.ps1 -CatchSeconds 600
   ```
   It stops the boot at the monitor, types the boot line, checks the echo, and lands a root shell.
   Wait for `SUCCESS`. If it fails, power-cycle the unit and run it again — nothing is written to the
   unit by this step.

   One failure does not need a power-cycle: if it stops with *"did not see the full command echoed
   back"*, a character was lost while typing and the unit is still waiting at the `Realtek>` prompt.
   Send the `setenv linuxstart "…"` line the catcher printed at its start (`cmdline: …`) again with the
   step-A3 helper at `-PaceMs 70`, check that the echo is complete, then send `continue`:
   ```powershell
   & .\scripts\serial\sh.ps1 -PaceMs 70 -WaitMs 2500 -Cmd 'setenv linuxstart "go 0x80100000 mtdparts=rtk_nand:187264k,29056k rootfstype=squashfs root=31:01 init=/bin/sh"'
   & .\scripts\serial\sh.ps1 -PaceMs 70 -WaitMs 45000 -Cmd 'continue'
   ```
   Nothing is saved: the line only lasts until the next power-cycle.
3. Send commands to the unit one at a time with the helper (it types slowly on purpose — fast input
   loses characters). Raise `-WaitMs` for slow commands:
   ```powershell
   & .\scripts\serial\sh.ps1 -PaceMs 55 -WaitMs 2000 -Cmd 'mount -t proc proc /proc; mount -t tmpfs none /tmp; echo rc=$?'
   ```
4. Turn USB on (the first line must come before the second):
   ```sh
   echo /bin/true > /proc/sys/kernel/hotplug
   insmod /lib/modules/2.6.12.6-VENUS/kernel/drivers/usb/host/ehci-hcd.ko
   cat /proc/partitions
   ```
   After about 10 seconds `sda`, `sda1`, … appear.

## B. Back up the unit, then build its install set
1. Check the unit's bad-block list. **No bad block may be in 128–203 or 256–323** (where the kernel,
   firmware and /opt image go); elsewhere they are fine, the driver redirects them:
   ```sh
   dmesg | grep -A 12 dump_BBT
   ```
   The second number on each line is a bad block. If one falls in those ranges, stop — that case is
   untested.
2. Copy the **whole NAND** to the spare partition (`sda3` here — **check the name and size first; this
   destroys what is on it**):
   ```sh
   dd if=/dev/mtd/discro of=/dev/sda3 bs=131072 count=2048; sync
   md5sum /dev/mtd/discro
   dd if=/dev/sda3 bs=131072 count=2048 | md5sum
   ```
   The two sums must match. Write the sum down.
3. Cut the power, move the stick to the PC, and copy the backup off it (`G` = the spare partition's
   drive letter; `THE_SUM` = the md5 from step B2):
   ```powershell
   & .\scripts\flash\read_raw_partition.ps1 -Drive G -Out .\nand_myunit_stock.bin -Md5 THE_SUM
   ```
   It must end with `OK`. **Keep this file. It is the only copy of your unit's stock system and the
   only way back to stock.**
4. Build this unit's boot block set from its own backup plus the golden images:
   ```powershell
   python .\scripts\flash\make_unit_set.py .\nand_myunit_stock.bin .\images .\set_myunit
   ```
   It copies **your unit's own** audio and video firmware out of the backup (the golden images carry
   none), pairs them with the clean kernel and /opt image, and writes `table_block.bin`,
   `kernel_block.bin`, `audio_block.bin`, `video_block.bin`, `opt_image.bin`, `WRITE-PLAN.txt` and
   `SHA1SUMS` into `set_myunit\`. Read the printed plan; it must match the table in part C.
5. Copy the set and the flash script to a new folder `golden` on the FAT partition (`E` = its drive
   letter), then eject the stick. If a `golden` folder is there from an earlier install, rename it
   first — part C copies everything in the folder:
   ```powershell
   New-Item -ItemType Directory E:\golden
   Copy-Item .\set_myunit\* E:\golden
   Copy-Item .\scripts\flash\flash_unit.sh E:\golden
   ```

## C. Flash (point of no return)
1. With the power off, put the stick back in the unit. **Repeat all of part A** to get the root shell
   again.
2. Copy everything into the unit's RAM and take the stick out of the picture:
   ```sh
   mkdir /tmp/u /tmp/g; mount -t vfat -o ro /dev/sda1 /tmp/u; echo rc=$?
   cp /tmp/u/golden/* /tmp/g/; echo rc=$?
   umount /tmp/u
   cd /tmp/g; sha1sum *.bin *.sh; cd /
   ```
3. **Compare every sum** with `SHA1SUMS` in `set_myunit\`. `flash_unit.sh` must be
   `661087a359615a1e79a82a3a1e82d00ed55ed576`. If any differs, stop — nothing has been written yet.
4. Flash:
   ```sh
   sh /tmp/g/flash_unit.sh
   ```

   | File | First block | Blocks |
   |---|---|---|
   | `table_block.bin` | 128 | 1 |
   | `kernel_block.bin` | 129 | 52 |
   | `audio_block.bin` | 181 | 8 |
   | `video_block.bin` | 189 | 15 |
   | `opt_image.bin` | 256 | 68 |

   Each file is written, read back and compared. You must see five `PASSV` lines and `ALLDONE`.
   **If you see `FAILW` or `FAILV`, do not reboot or cut the power** — the root shell is still running
   from RAM. Find the cause and write that file again. (The block counts above are fixed in the
   script; if a future `opt_image.bin` is not 68 blocks, update `flash_unit.sh` to match.)

## D. First start
1. Cut the power. Swap the stick for the USB keyboard, connect HDMI, power on.
2. The setup screen appears. Type `install` and Enter. This erases the remaining stock partitions and
   builds the storage — allow up to five minutes (it is usually under one). The unit restarts itself.
3. Choose the Wi-Fi network, type its password, then set the unit's own password (web user `admin`,
   SSH user `root`). Both are shown on screen while you type.
4. The last screen shows the unit's address. Enter starts the dashboard.

## E. Check it
On the unit (over serial, or by SSH now that it is on Wi-Fi):
```sh
grep ' /opt yaffs2 ' /proc/mounts
/opt/bin/optcheck
```
`optcheck` must report OK (73 files with the `kernel-123` release images). Then open `http://<address>/` in a browser (it asks for the login you set),
restart the unit once, and confirm Wi-Fi and the dashboard come back on their own. Finally stop the
serial bridge by creating `scripts\serial\bridge-stop.flag`.

## If it does not start
- **Nothing on HDMI after two minutes:** read the serial log (`scripts\serial\bridge-rx.log`); the
  kernel prints there.
- **Dead kernel:** see [docs/RECOVERY.md](docs/RECOVERY.md) — load a known-good kernel over serial
  (about 30 minutes), then flash again. You never lose the unit this way.
- **`install` reports an error:** leave the unit powered; its log is `/tmp/sbsetup-install.log`.
- **Going back to stock:** [RESTORE_STOCK.md](RESTORE_STOCK.md).
