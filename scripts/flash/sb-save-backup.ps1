# sb-save-backup.ps1 - copy the unit's stock backup from the install stick to this PC and check it (step 3).
#   sb-save-backup.ps1 -Drive E -To D:\backups
# The install wrote nand_stock_backup_<md5>.bin to the stick. Keep the copy: it is the only way back to
# the stock firmware for that unit (RESTORE_STOCK.md).
param([Parameter(Mandatory)][string]$Drive, [string]$To = '.')
$d = $Drive.TrimEnd(':', '\') + ':'
$found = @(Get-ChildItem "$d\nand_stock_backup_*.bin" -ErrorAction SilentlyContinue)
if ($found.Count -eq 0) { "No nand_stock_backup_*.bin on $d"; exit 1 }
$bad = 0
foreach ($f in $found) {
  $want = ($f.BaseName -replace '^nand_stock_backup_', '').ToLower()
  $out = Join-Path $To $f.Name
  if (-not (Test-Path $out)) { Copy-Item $f.FullName $out }
  $got = (Get-FileHash $out -Algorithm MD5).Hash.ToLower()
  if ($f.Length -eq 268435456 -and $got -eq $want) { "OK      $out" } else { "NOT OK  $out  (size $($f.Length), md5 $got)"; $bad++ }
}
if ($bad) { 'Do not rely on a file marked NOT OK: copy it again.'; exit 1 }
'Keep this file safe. The copy on the stick can be deleted.'
