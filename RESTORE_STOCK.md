# Going back to stock

This writes a unit's **own** stock backup (the `nand_myunit_stock.bin` from part B of
[INSTALL.md](INSTALL.md)) back to its flash, undoing the golden install. It erases the golden system
along with its settings and photos.

You need: the golden system running and on Wi-Fi, the serial bridge running (part A of INSTALL), and
that unit's own backup file. No USB stick is needed — the backup is sent over Wi-Fi.

> It must be **that unit's own** backup. The restore only writes blocks 128–1823; blocks 0–127 (boot
> code) and 1824–2047 (the stock settings partitions and factory data) are compared, not written,
> because a raw backup has no spare-area (OOB) data and those YAFFS2 areas can't be rebuilt from it.
> Those regions are untouched by the golden install, so they already match.

1. **Dry run** — sends every part to the unit's RAM, verifies it, and compares the never-written
   regions. Writes nothing. It must end with `RS-DRY-OK nothing written`:
   ```powershell
   & .\scripts\flash\restore_stock.ps1 -Backup .\nand_myunit_stock.bin -Ip THE_ADDRESS
   ```
2. **The restore** — the same command with `-Mode GO`. About 3 minutes. It must end with
   `RS-DONE whole chip equals the backup`. The kernel is written last. **If it stops, do not cut the
   power** — run it again and it continues where it left off.
   ```powershell
   & .\scripts\flash\restore_stock.ps1 -Backup .\nand_myunit_stock.bin -Ip THE_ADDRESS -Mode GO
   ```
3. On the serial console, `reboot -f`. The stock system starts.

**Note on the Wi-Fi link.** Large, full-speed transfers can stall this unit's Wi-Fi driver. The
script sends small (4 MB) paced parts and reloads the driver automatically if a part stalls, so a run
normally completes with no retries. If a transfer wedges anyway, the unit is unharmed (the kernel is
written last and only after everything else verifies); re-run the command.

If anything goes wrong at a lower level, you always have the boot monitor and the serial recovery
path in [docs/RECOVERY.md](docs/RECOVERY.md).
