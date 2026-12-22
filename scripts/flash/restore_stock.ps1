# restore_stock.ps1 - put a unit's stock NAND backup back, over Wi-Fi, from this PC.
# The unit runs the golden system, serial console connected, serial-bridge.ps1 running.
#   restore_stock.ps1 -Backup D:\...\dump\nand_<unit>_stock.bin -Ip <unit>        dry run, writes nothing
#   ... -Mode GO                                                                  the real restore
# Use ONLY the unit's own backup: the script refuses if boot code or factory data differ from it.
param([Parameter(Mandatory)][string]$Backup, [Parameter(Mandatory)][string]$Ip, [ValidateSet('dry','GO')][string]$Mode = 'dry', [int]$Cap = 1200)
$B = 131072; $log = "$PSScriptRoot\..\serial\bridge-rx.log"; $sh = "$PSScriptRoot\..\serial\sh.ps1"
if ((Get-Item $Backup).Length -ne 268435456) { throw 'the backup is not 256 MB' }
$fs = [IO.File]::OpenRead($Backup); $md = [Security.Cryptography.MD5]::Create()
function Get-Part([int]$s, [int]$c) { $a = New-Object byte[] ($c * $B); [void]$fs.Seek([long]$s * $B, 'Begin'); $o = 0; while ($o -lt $a.Length) { $n = $fs.Read($a, $o, $a.Length - $o); if ($n -le 0) { throw 'short read' }; $o += $n }; return ,$a }
function Get-Md5([byte[]]$a) { ([BitConverter]::ToString($md.ComputeHash($a)) -replace '-').ToLower() }
function Send-Bytes([byte[]]$a) {   # one delivery; if it stalls the unit asks for the part again
  for ($t = 0; $t -lt 40; $t++) {
    $k = New-Object Net.Sockets.TcpClient; $k.SendTimeout = 30000
    try { $k.Connect($Ip, 9999) } catch { $k.Close(); Start-Sleep -Milliseconds 250; continue }
    try { $st = $k.GetStream(); for ($o = 0; $o -lt $a.Length; $o += 65536) { $st.Write($a, $o, [Math]::Min(65536, $a.Length - $o)); Start-Sleep -Milliseconds 15 }; $k.Client.Shutdown('Send'); Start-Sleep -Milliseconds 300 } catch { '      (transfer interrupted)' }
    $k.Close(); return
  }
  '      (cannot connect)'
}
function Get-Log([long]$p) { $f = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite'); [void]$f.Seek($p, 'Begin'); $r = New-Object IO.StreamReader($f); $t = $r.ReadToEnd(); $r.Close(); $t -replace '<<TX[^>]*>>', '' }
# the blank stretch 902-1462 of a stock chip is erased, not written; refuse a backup where it is not blank
$blank = Get-Part 902 561; if ((Get-Md5 $blank) -ne (Get-Md5 ([byte[]](,[byte]255 * $blank.Length)))) { throw 'blocks 902-1462 are not blank in this backup' }
$parts = [ordered]@{ keepA = 0,128; keepB = 1824,216 }      # compared only
for ($i = 0; $i -lt 4; $i++) { $parts["b$i"] = (128 + 32 * $i),32 }
$i = 0; foreach ($r in @(256,902), @(1463,1824)) { for ($q = $r[0]; $q -lt $r[1]; $q += 32) { $parts["p$i"] = $q,([Math]::Min(32, $r[1] - $q)); $i++ } }
$plan = ''; foreach ($n in $parts.Keys) { $s, $c = $parts[$n]; $plan += "$n $s $c $(Get-Md5 (Get-Part $s $c))`n" }
$plan += "blank 902 561 $(Get-Md5 $blank)`n"; $fs.Position = 0; $plan += "all 0 2048 $(([BitConverter]::ToString($md.ComputeHash($fs)) -replace '-').ToLower())`n"
$plan
$enc = [Text.Encoding]::ASCII; $files = @{ plan = $enc.GetBytes($plan); 'rs.sh' = $enc.GetBytes(([IO.File]::ReadAllText("$PSScriptRoot\restore_stock.sh") -replace "`r", '')) }
foreach ($n in 'plan', 'rs.sh') {
  [void](& $sh -PaceMs 55 -WaitMs 500 -Cmd "mkdir -p /tmp/r; nc -l -p 9999 > /tmp/r/$n")
  Send-Bytes $files[$n]; Start-Sleep 1
  if ((& $sh -PaceMs 55 -WaitMs 1000 -Cmd "md5sum /tmp/r/$n") -notmatch (Get-Md5 $files[$n])) { throw "$n did not arrive intact" }
}
$p0 = (Get-Item $log).Length; $sent = @{}; $t0 = Get-Date
[void](& $sh -PaceMs 55 -WaitMs 100 -Cmd "sh /tmp/r/rs.sh $Mode")
$shown = 0
while (((Get-Date) - $t0).TotalSeconds -lt $Cap) {
  $l = [regex]::Matches((Get-Log $p0), '(?m)^RS-[^\r\n]*(?=\r?\n)'); while ($shown -lt $l.Count) {
    $x = $l[$shown].Value; $shown++; '{0,4:n0}s {1}' -f ((Get-Date) - $t0).TotalSeconds, $x
    if ($x -match '^RS-WANT (\w+)') { $s, $c = $parts[$Matches[1]]; Send-Bytes (Get-Part $s $c) }
    if ($x -match '^RS-(DONE|DRY-OK)') { exit 0 }
    if ($x -match '^RS-FAIL') { 'STOPPED. Do not power off or reboot the unit: find the cause and run again.'; exit 1 }
  }
  Start-Sleep -Milliseconds 300
}
'TIMEOUT. Do not power off or reboot the unit; look at the serial log.'; exit 1
