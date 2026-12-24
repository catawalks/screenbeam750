# mc.ps1 [-Reboot] [-Wait 45] [-Tag run] [-Env "MC_SWAP=1"] [-NoStart] [-Keys "down enter"] [-First 80]
# Media-center bench driver (PC side). Logs the device's serial console (COM3) while it:
#   (-Reboot: reboots the device first) starts the app from the USB stick (/mnt/data/mcstart.sh start),
#   or with -NoStart -Keys "..." injects keys into the running app; then grabs the HDMI output.
# Outputs: dump\mc\logs\serial_<Tag>.log, dump\hdmi\<Tag>.jpg ; prints the filtered console.
param([switch]$Reboot, [int]$Wait = 45, [string]$Tag = "run", [string]$Env = "", [switch]$NoStart, [string]$Keys = "", [int]$First = 80, [string]$From = "script pParam")
$root = Resolve-Path "$PSScriptRoot\..\.."; $log = "$root\dump\mc\logs\serial_$Tag.log"
$ssh = 'timeout {0} ssh -i /root/sb_root -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o ConnectTimeout=10 -o LogLevel=ERROR root@UNIT_IP'
if ($Reboot) { wsl -d x96build -- bash <repo>/src/restore/reboot_check.sh | Select-Object -First 3 }
$secs = if ($NoStart) { 12 + 4 * ($Keys.Split(' ').Count) } else { $Wait + 25 }
$job = Start-Job -ArgumentList "$root\src\tools\serlog.ps1", $log, $secs { param($s, $l, $n) & $s -Seconds $n -Out $l }
Start-Sleep 3
if (-not $NoStart) { wsl -d x96build -- bash -c (($ssh -f ($Wait + 60)) + " '$Env MC_WAIT=$Wait sh /mnt/data/mcstart.sh start'") }
if ($Keys) { wsl -d x96build -- bash <repo>/src/mc/tools-keys.sh $Keys.Split(' ') }
& "$root\src\tools\hdmi-grab.ps1" -Out "$root\dump\hdmi\$Tag.jpg"
Wait-Job $job | Out-Null; Receive-Job $job | Select-Object -Last 1
$t = Get-Content $log -Raw; if (-not $t) { "no serial output"; return }
$l = ($t -split "`n") | Where-Object { $_ -notmatch 'map_done|redo mapping|se\.c,|retry remapping|start remap|ALLOC index|FREE index|unmovable|^0x0|shmpool_ioctl|^\s+\d+:\s+\d+\s*$|Addr: 8|DVR FREE|free pages|Node 0|cached size|BONDING|\[RPC\]|\[AO\]|AUTH_IOCQALLOC|DMR_MicroStack|checkNandTvSystem|VoutUtil|high priority|stop_dhcp|StopDhcp|killNetStart|Could not open file|killProcessFromPid|set_net_mode|StopDevice|NetworkSet|stopSoftAP|KeepaliveThread|aei_wfd_dfb_rtc' -and $_.Trim() -ne '' }
"lines: $($l.Count)"
$m = if ($NoStart) { $null } else { $l | Select-String -SimpleMatch $From | Select-Object -First 1 }
$skip = if ($m) { [Math]::Max(0, $m.LineNumber - 2) } else { [Math]::Max(0, $l.Count - $First) }
($l | Select-Object -Skip $skip -First $First | ForEach-Object { if ($_.Length -gt 170) { $_.Substring(0, 170) } else { $_ } }) -join "`n"
