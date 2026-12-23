# sb-install.ps1 - the whole install of the golden system on a stock unit, one command (step 2).
# Before: sb-prepare-stick.ps1 put the files on the stick; the stick is in the unit; the unit is OFF;
# the serial adapter is connected.  Start this, then switch the unit on when it says so.
#   sb-install.ps1                 the install (backup first, then the flash)
#   sb-install.ps1 -Mode check     everything except writing the flash (a backup is still made)
#   -Port COM4                     another serial port
#   -RawBackup /dev/sda3           back up to a raw partition instead of a file on the stick
#   -NoCatch                       the stock root shell is already open on the serial bridge
# It does on the unit what INSTALL.md parts A-C do by hand: stops the boot, opens a root shell, turns
# USB on, and runs sbinstall/install.sh from the stick (checks, backup of the whole flash to the stick,
# the unit's own firmware moved, the flash written and read back).
param([ValidateSet('check', 'GO')][string]$Mode = 'GO', [string]$Port = 'COM3', [string]$RawBackup = '', [switch]$NoCatch, [switch]$KeepBridge)
$ser = (Resolve-Path (Join-Path $PSScriptRoot '..\serial')).Path
$log = "$ser\bridge-rx.log"; $tx = "$ser\bridge-tx.bin"; $sh = "$ser\sh.ps1"
function Get-Log([long]$p) { $f = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite'); [void]$f.Seek($p, 'Begin'); $r = New-Object IO.StreamReader($f); $t = $r.ReadToEnd(); $r.Close(); $t -replace '<<TX[^>]*>>\r?\n?', '' }
# type one command; wait until a line "<tag> rc=<n>" comes back; returns the text, or $null on timeout
function Invoke-Unit([string]$Cmd, [string]$Tag, [int]$MaxSec = 30) {
  $p = (Get-Item $log).Length
  [void](& $sh -PaceMs 55 -WaitMs 300 -Log $log -Tx $tx -Cmd "$Cmd; echo $Tag rc=`$?")
  $end = (Get-Date).AddSeconds($MaxSec)
  while ((Get-Date) -lt $end) { $t = Get-Log $p; if ($t -match "(?m)^\r?$Tag rc=\d+") { return $t }; Start-Sleep -Milliseconds 500 }
  return $null
}
function Stop-Here([string]$m) { ''; "STOPPED: $m"; "Nothing has been written to the unit's flash. Switch it off and on to get the stock system back."; exit 1 }

# --- the serial bridge (the one holder of the port)
# a running bridge rewrites bridge-alive.txt about twice a second
$alive = Get-Item "$ser\bridge-alive.txt" -ErrorAction SilentlyContinue
if (-not $alive -or ((Get-Date) - $alive.LastWriteTime).TotalSeconds -gt 5) {
  Start-Process powershell -WindowStyle Minimized -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$ser\serial-bridge.ps1`"", '-Port', $Port, '-DurationSec', '10800'
  Start-Sleep 4
}
$head = Get-Content $log -TotalCount 3 -ErrorAction SilentlyContinue
if (-not ($head -match 'bridge open') -or ($head -match 'OPEN FAILED')) { "Cannot open $Port. Close any other serial program, or give the right port with -Port."; exit 1 }

# --- root shell on the stock unit
if (-not $NoCatch) {
  ''; '>>> Switch the unit ON now (stick inserted).  Waiting up to 10 minutes...'
  $o = & "$ser\track-b-dropshell.ps1" -Log $log -Tx $tx -CatchSeconds 600
  if (-not ($o -match 'SUCCESS')) { $o | Select-Object -Last 6; Stop-Here 'no root shell. Switch the unit off and start this script again.' }
}
'Root shell open. Turning USB on...'
if (-not (Invoke-Unit 'test -f /proc/mounts || mount -t proc proc /proc; grep -q " /tmp tmpfs" /proc/mounts || mount -t tmpfs none /tmp; echo /bin/true > /proc/sys/kernel/hotplug; mkdir -p /var/lock/hotplug/mount_tmp /tmp/u; test -f /tmp/dmesg0.txt || dmesg > /tmp/dmesg0.txt' 'S1')) { Stop-Here 'the unit does not answer on the serial line.' }
[void](Invoke-Unit 'grep -q ehci /proc/modules || insmod /lib/modules/2.6.12.6-VENUS/kernel/drivers/usb/host/ehci-hcd.ko' 'S2' 30)
$ok = $false
for ($i = 0; $i -lt 8 -and -not $ok; $i++) {
  Start-Sleep 5
  $t = Invoke-Unit 'grep -q " /tmp/u " /proc/mounts || mount -t vfat /dev/sda1 /tmp/u 2>/dev/null || mount -t vfat /dev/sda /tmp/u 2>/dev/null; test -f /tmp/u/sbinstall/install.sh' 'S3' 30
  $ok = $t -match '(?m)^\r?S3 rc=0'
}
if (-not $ok) { Stop-Here 'the stick, or the sbinstall folder on it, was not found. Run sb-prepare-stick.ps1 first.' }

# --- the install script, followed line by line
'Stick found. Running the install on the unit:'
$p0 = (Get-Item $log).Length; $t0 = Get-Date
[void](& $sh -PaceMs 55 -WaitMs 300 -Log $log -Tx $tx -Cmd "cp /tmp/u/sbinstall/install.sh /tmp/sbi.sh; sh /tmp/sbi.sh $Mode $RawBackup")
$shown = 0; $last = ''; $result = ''
while (((Get-Date) - $t0).TotalSeconds -lt 3600 -and -not $result) {
  $l = [regex]::Matches((Get-Log $p0), '(?m)^\r?SBI-([^\r\n]*)\r?\n')
  while ($shown -lt $l.Count) {
    $last = $l[$shown].Groups[1].Value; $shown++
    '{0,5:n0}s  {1}' -f ((Get-Date) - $t0).TotalSeconds, $last
    if ($last -match '^(DONE|CHECK-OK|FAIL)') { $result = $Matches[1] }
  }
  Start-Sleep -Milliseconds 500
}
''
if ($result -eq 'DONE') {
  'INSTALLED. The flash is written and read back.'
  '  1. Switch the unit off.'
  '  2. Take the stick out and plug in a USB keyboard. HDMI screen on.'
  '  3. Switch the unit on, type  install  at the setup screen, then follow it.'
  '  4. Put the stick in the PC and run sb-save-backup.ps1: the backup on it is the only way back to stock.'
} elseif ($result -eq 'CHECK-OK') {
  'CHECK PASSED. The backup is on the stick; the flash was not written. Switch the unit off.'
} elseif ($last -match 'DO NOT power off') {
  "FAILED WHILE WRITING: $last"
  'DO NOT SWITCH THE UNIT OFF. Its root shell still runs from RAM. Run:  sb-install.ps1 -NoCatch'
  exit 1
} elseif ($result -eq 'FAIL') {
  Stop-Here $last
} else {
  'TIMEOUT: no result from the unit. Do not switch it off before reading the serial log:'; "  $log"; exit 1
}
if (-not $KeepBridge) { New-Item -ItemType File "$ser\bridge-stop.flag" -Force | Out-Null }
