# keytrace.ps1 -Keys "right tab esc" [-Tag kt] : inject keys with serial logging and print a COMPACT view of the console:
# key-trace markers (needs a build staged with MC_KEYTRACE=1) minus the periodic timer commands (-20, -61),
# plus received/dispatch/script/AP lines. Use instead of mc.ps1 -NoStart when the trace hook is active (it is very chatty).
param([string]$Keys = "", [string]$Tag = "kt", [int]$Gap = 3)
$root = Resolve-Path "$PSScriptRoot\..\.."; $log = "$root\dump\mc\logs\serial_$Tag.log"
$secs = 10 + ($Gap + 1) * ($Keys.Split(' ').Count)
$job = Start-Job -ArgumentList "$root\src\tools\serlog.ps1", $log, $secs { param($s, $l, $n) & $s -Seconds $n -Out $l }
Start-Sleep 3
wsl -d x96build -- bash -c "GAP=$Gap bash <repo>/src/mc/tools-keys.sh $Keys" | Select-Object -Last 1
Wait-Job $job | Out-Null; Receive-Job $job | Out-Null
$t = Get-Content $log -Raw; if (-not $t) { "no serial output"; return }
($t -split "`n") | ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch 'MenuBarAP.cpp -(20|61)\]|DMR_MicroStack|thread_usbkbd|map_done|ALLOC index|FREE index|shmpool|AUTH_IOC' } |
  ForEach-Object { $_ -replace '\[MenuBarAP.cpp (-?\d+)\]MenuBarAp Deactivate', 'PK cmd=$1' } | ForEach-Object { if ($_.Length -gt 150) { $_.Substring(0, 150) } else { $_ } } | Select-Object -First 70
