# Copy the first 256 MB of a raw stick partition (the unit's NAND backup) to a file on this PC.
# Read-only on the stick. Used 2026-12-21; needed no administrator rights.
#   read_raw_partition.ps1 -Drive G -Out D:\...\dump\nand_<unit>_stock.bin -Md5 <md5 read on the unit>
param([Parameter(Mandatory)][string]$Drive, [Parameter(Mandatory)][string]$Out, [string]$Md5 = '')
if (Test-Path $Out) { "$Out already exists - stopping"; exit 1 }
$in = New-Object IO.FileStream("\\.\$($Drive.TrimEnd(':')):", [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
$o = [IO.File]::Create($Out); $b = New-Object byte[] 1048576; $left = 268435456
while ($left -gt 0) { $n = $in.Read($b, 0, [Math]::Min($b.Length, $left)); if ($n -le 0) { break }; $o.Write($b, 0, $n); $left -= $n }
$o.Close(); $in.Close()
$h = (Get-FileHash $Out -Algorithm MD5).Hash.ToLower()
"missing bytes: $left   md5: $h"
if ($left -ne 0 -or ($Md5 -and $h -ne $Md5.ToLower())) { 'NOT OK - do not use this file'; exit 1 }
'OK'
