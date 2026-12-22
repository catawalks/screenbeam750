# Recovery — rescue a unit that won't boot

A bad kernel on NAND cannot brick this unit for good: the mask-ROM boot monitor always runs first, and
you can load a known-good kernel into RAM over serial, boot it, and reflash. There is **no** network
boot (no Ethernet), so recovery is serial-only and a full kernel load takes ~20–30 minutes at 115200.

Everything here uses the serial setup from [HARDWARE.md](HARDWARE.md).

## 1. Catch the monitor
1. Close any other program on the COM port. Start the bridge and confirm it opened the port:
   ```powershell
   & .\scripts\serial\serial-bridge.ps1 -DurationSec 1800
   ```
2. In a second window run the catcher, then **power-cycle the unit**:
   ```powershell
   & .\scripts\serial\catch-monitor.ps1 -Seconds 95
   ```
   It watches the boot banner and fires the escape to hit the ~500 ms "Press ESC for monitor" window.
   `scripts\serial\bridge-rx.log` shows `Realtek>` when caught. Power-cycle again if the first try
   misses.

> **Do not** send Ctrl-C to "get to the monitor" — Ctrl-C only skips one boot variable and falls
> through to the normal boot. Firing ESC on the banner line is the reliable catch.

## 2. Make an S-record of a known-good kernel
You need a **decrypted** `vmlinux.bin`. The golden kernel inside `kernel_block.bin` is AES-128-CBC
encrypted with the model image key; decrypt it (in WSL/Linux, `openssl`):
```sh
openssl enc -aes-128-cbc -d -K <image-key> -iv 0 -nopad -in kernel_block.bin -out vmlinux.bin
```
Then convert to an S-record loadable at the kernel's RAM address:
```sh
mipsel-linux-objcopy -I binary -O srec --change-addresses=0x80100000 vmlinux.bin vmlinux.srec
```
(The image key is a model-wide constant documented in the build scripts under
[`scripts/build/`](../scripts/build).)

## 3. Load it and boot
Stop the bridge first so the port is free (create `scripts\serial\bridge-stop.flag`), then:
```powershell
& .\scripts\serial\serial-load-kernel.ps1 -Srec .\vmlinux.srec
& .\scripts\serial\go-boot.ps1
```
`serial-load-kernel.ps1` streams the S-record (it logs a percentage per megabyte and self-aborts at a
hard 45-minute cap — never a blind wait). `go-boot.ps1` runs `go 0x80100000 …` to start it. The
kernel comes up in RAM; if Wi-Fi was configured it rejoins and you get SSH back.

## 4. Reflash
Once a good kernel is running, rewrite the NAND kernel block so it's permanent — repeat the flash
step of [INSTALL.md](../INSTALL.md) part C for the affected block(s).

## Notes
- Hold **one** steady serial connection; opening/closing the port at power-up triggers a ROM reset
  loop (the bridge holds it steady for you).
- The monitor has no `usb` command and the unit has no NIC — loading is over serial only.
- DRAM is scrubbed on every reset, so a RAM-loaded kernel is gone after a power cycle; that's why you
  reflash in step 4.
