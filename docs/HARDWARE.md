# Hardware

## The unit
- **Product:** ScreenBeam 750 wireless display receiver / Actiontec **SBWD100B**. The whole
  **SBWD100** line is the same RTD1185 board, differing mainly by case and trim (the 750 is the
  white-cased unit), so this should apply across the SBWD100 family — but it was tested only on the
  750 (SBWD100B).
- **SoC:** Realtek **RTD1185 "Jupiter"**, MIPS32 little-endian 24K core, ~499 MHz.
- **RAM:** ~244 MB usable.
- **Kernel:** vendor Linux **2.6.12.6-VENUS**.
- **Networking:** Wi-Fi only (Realtek `8192du` USB Wi-Fi internally). **No Ethernet.**
- **Video out:** HDMI.

## NAND flash
- **Part:** Hynix **H27U2G8F2C**, SLC, **256 MB**.
- **Geometry:** 128 KB erase blocks, 2 KB pages, 64 B spare (OOB) per page. ~100k P/E cycles/block.
  On the chip itself (seen in a chip-off read) each page is stored as four runs of 512 data bytes +
  16 spare bytes, not 2048 data bytes followed by 64 spare bytes; to get the data out of such a raw
  read, keep 512 of every 528 bytes.
- **Factory bad blocks:** a handful, in the high blocks (above 1824 on the reference units). The
  driver keeps a bad-block table and redirects around them; see the bad-block check in
  [INSTALL.md](../INSTALL.md) part B.
- The install uses blocks 128–1823 only. See [PARTITIONS.md](PARTITIONS.md).

> A raw whole-chip image (what the backup captures with `dd`) contains the page data but **not** the
> spare/OOB bytes. That's why the YAFFS2 partitions can't be rebuilt from a raw backup, and why the
> restore only rewrites the plain-data region (128–1823) and leaves the YAFFS2/factory region alone.

## UART / serial console
- **Signals:** a 3.3 V TTL UART — TX, RX, GND — on the board. **3.3 V logic only; 5 V will damage the
  SoC.** You will need to open the case and attach to the pads (soldering recommended for a reliable
  console during long transfers).
- **Console:** `console=ttyS0,115200n8r` — **115200 baud, 8N1**. The `n8r` means the firmware enables
  hardware RTS/CTS flow control, but RTS/CTS is typically **not wired** on a 3-wire hookup. The host
  scripts account for this: the interactive helper paces characters so the device input isn't
  overrun, and the kernel loader opens the port with flow control off and lets the OS output buffer
  backpressure to line rate.
- **Adapter:** any 3.3 V USB-serial adapter works. The scripts were written with a **CH341** on
  **COM3**; pass `-Port COMx` to the PowerShell scripts if your adapter enumerates elsewhere.

## Boot ROM / monitor
The RTD1185 mask ROM runs a Realtek "ProBSec" monitor. At power-on it prints a banner and offers a
very short window to drop to the monitor prompt (`Realtek>`). The bundled
`scripts/serial/catch-monitor.ps1` fires the escape at exactly the right moment; `track-b-dropshell.ps1`
does the whole sequence and lands a root shell. See [RECOVERY.md](RECOVERY.md).

> **Important:** churning the serial control lines (DTR/RTS) or opening/closing the port repeatedly at
> power-up makes the ROM reset in a loop. Hold **one** steady connection — the bundled
> `serial-bridge.ps1` opens the port once and keeps the lines steady.

## Host PC
- Windows with PowerShell (the serial and flash helpers are PowerShell scripts) and Python 3.
- A USB-serial adapter (above).
- A USB stick: FAT32 partition for install files + a ≥256 MB spare partition for the raw backup.
- A USB keyboard and HDMI display for first-boot setup (a USB HDMI capture dongle also works;
  `scripts/tools/hdmi-grab.ps1` grabs a frame from one).
