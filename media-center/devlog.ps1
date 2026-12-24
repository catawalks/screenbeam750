# devlog.ps1 -Script <wsl path to a bash script> [-Seconds 20] [-Tag d] [-First 60] : run a WSL script (which typically
# ssh'es into the device) while logging the serial console, then print the filtered console and grab the HDMI output.
param([string]$Script, [int]$Seconds = 20, [string]$Tag = "d", [int]$First = 60)
$root = Resolve-Path "$PSScriptRoot\..\.."; $log = "$root\dump\mc\logs\serial_$Tag.log"
$job = Start-Job -ArgumentList "$root\src\tools\serlog.ps1", $log, $Seconds { param($s, $l, $n) & $s -Seconds $n -Out $l }
Start-Sleep 3
wsl -d x96build -- bash $Script
Wait-Job $job | Out-Null; Receive-Job $job | Out-Null
& "$root\src\tools\hdmi-grab.ps1" -Out "$root\dump\hdmi\$Tag.jpg" -WarmupMs 3000 | Out-Null
$t = Get-Content $log -Raw; if (-not $t) { "no serial output"; return }
($t -split "`n") | ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch 'DMR_MicroStack|map_done|ALLOC index|FREE index|shmpool|redo mapping|retry remapping|start remap|se\.c,' } |
  ForEach-Object { if ($_.Length -gt 160) { $_.Substring(0, 160) } else { $_ } } | Select-Object -First $First
