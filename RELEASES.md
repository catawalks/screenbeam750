# Releases

The flashable images are published as GitHub **Releases** (they are binary and too large for the
repo). A release contains the **clean, unit-independent** halves of the system:

| Asset | What it is | Flashed to |
|---|---|---|
| `kernel_block.bin` | the golden kernel `#123`, encrypted for the stock secure boot | NAND block 129 (×52) |
| `opt_image.bin` | the clean `/opt` filesystem image | NAND block 256 (×68) |
| `vmlinux-123.bin` *(optional)* | the decrypted kernel, for serial recovery ([docs/RECOVERY.md](docs/RECOVERY.md)) | RAM load |
| `SHA1SUMS` | checksums of the above | — |

These carry **no personal data**. Your unit's own audio/video firmware is taken from its backup at
install time by `make_unit_set.py`, so the images are the same for every unit.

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
