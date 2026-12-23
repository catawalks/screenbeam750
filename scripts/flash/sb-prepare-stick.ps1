# sb-prepare-stick.ps1 - put the install files on a USB stick (step 1 of the one-stick install).
#   sb-prepare-stick.ps1 -Drive E -Images <folder with kernel_block.bin and opt_image.bin>
# The stick needs one FAT32 partition with 300 MB free; nothing on it is deleted except an older
# "sbinstall" folder. The unit's backup (256 MB) is written to the same partition during the install.
param([Parameter(Mandatory)][string]$Drive, [Parameter(Mandatory)][string]$Images)
$ErrorActionPreference = 'Stop'
$d = $Drive.TrimEnd(':', '\') + ':'
$vol = Get-Volume -DriveLetter $d[0]
if ($vol.FileSystem -ne 'FAT32') { throw "$d is $($vol.FileSystem), it must be FAT32" }
if ($vol.SizeRemaining -lt 300MB) { throw "$d has $([int]($vol.SizeRemaining / 1MB)) MB free, 300 MB are needed" }
$sha = [Security.Cryptography.SHA1]::Create()
function Get-Sha1([string]$p) { $f = [IO.File]::OpenRead($p); try { ([BitConverter]::ToString($sha.ComputeHash($f)) -replace '-').ToLower() } finally { $f.Close() } }
$src = @{ 'kernel_block.bin' = Join-Path $Images 'kernel_block.bin'; 'opt_image.bin' = Join-Path $Images 'opt_image.bin' }
# our boot table is the same for every unit with stock 2.15.46.0 firmware; it ships beside this script
$t = Join-Path $Images 'table_block.bin'; if (-not (Test-Path $t)) { $t = Join-Path $PSScriptRoot 'table_block.bin' }
$src['table_block.bin'] = $t
foreach ($n in $src.Keys) { if (-not (Test-Path $src[$n])) { throw "$n not found ($($src[$n]))" } }
# the release's SHA1SUMS, when it is in the images folder, must agree with the files
$rel = Join-Path $Images 'SHA1SUMS'
if (Test-Path $rel) {
  foreach ($l in Get-Content $rel) { $h, $n = $l -split '\s+', 2; $n = $n.Trim('*', ' ')
    if ($src.ContainsKey($n) -and (Get-Sha1 $src[$n]) -ne $h) { throw "$n does not match $rel - download it again" } }
}
$dst = "$d\sbinstall"
if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
New-Item -ItemType Directory $dst | Out-Null
$sums = ''
foreach ($n in 'table_block.bin', 'kernel_block.bin', 'opt_image.bin') {
  Copy-Item $src[$n] "$dst\$n"
  $h = Get-Sha1 "$dst\$n"; if ($h -ne (Get-Sha1 $src[$n])) { throw "$n was not copied intact" }
  $sums += "$h  $n`n"; "  $h  $n"
}
$enc = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText("$dst\SHA1SUMS", $sums, $enc)
[IO.File]::WriteAllText("$dst\install.sh", ([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'install.sh')) -replace "`r", ''), $enc)
Write-VolumeCache -DriveLetter $d[0]
"Stick ready. Eject it in Windows, put it in the unit (power off), then run sb-install.ps1."
