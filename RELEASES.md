# Releases

The flashable images are published as GitHub **Releases** (they are binary and too large for the
repo). A release contains the **clean, unit-independent** halves of the system:

| Asset | What it is | Flashed to |
|---|---|---|
| `kernel_block.bin` | the golden kernel `#123`, encrypted for the stock secure boot | NAND block 129 (×52) |
| `opt_image.bin` | the clean `/opt` filesystem image | NAND block 256 (×68) |
| `vmlinux-123.bin` *(optional)* | the decrypted kernel, for serial recovery ([docs/RECOVERY.md](docs/RECOVERY.md)) | RAM load |
| `table_block.bin` | this system's boot table (also in `scripts/flash/`) | NAND block 128 |
| `SHA1SUMS` | checksums of the above | — |

These carry **no personal data**. Your unit's own audio/video firmware is taken from the unit at
install time (by `install.sh` on the unit, or by `make_unit_set.py` from its backup), so the images are
the same for every unit.

**`kernel-123`, updated 2026-12-23 (twice the same day):** `opt_image.bin` was replaced. One file
changed, the dashboard `sbfb`: when the HDMI console is hung up at boot it no longer loses the keyboard
(Enter gives a shell again) or uses a full CPU. The first update fixed the classic dashboard, the
second the photo-frame mode too. `table_block.bin` was added. Current `opt_image.bin` SHA-1:
`2c3fb10a2d7771ec43ea4fb4a0d3f3295eb30eed`. If you installed an earlier image, reinstall or replace
`/opt/sbdash/bin/sbfb` and run `optcheck update`.

## Verify before you flash
After downloading, check the sums against `SHA1SUMS`:
```powershell
Get-FileHash .\kernel_block.bin -Algorithm SHA1
Get-FileHash .\opt_image.bin    -Algorithm SHA1
```
`make_unit_set.py` also writes a `SHA1SUMS` for the complete per-unit set, and `flash_unit.sh` reads
every block back and compares it after writing — so a bad download or a bad write is caught before it
can matter.

## Versioning
Releases are tagged by kernel build number (e.g. `kernel-123`) plus the `/opt` image date. If you
rebuild with a different `opt_image.bin` size, note that `flash_unit.sh` has the block count (68)
hard-coded and must be updated to match.
