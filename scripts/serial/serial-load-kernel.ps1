# RAM-load a kernel S-record into the Realtek monitor over serial, then it's ready to `go`.
# Opens COM3 DIRECTLY with CTS flow control (the console is ...n8r = hw flow control), so it
# paces the ~20MB S-record without overrunning the device. STOP serial-bridge.ps1 first
# (create bridge-stop.flag) so the port is free. You must already be at the Realtek> monitor
# prompt (use serial-bridge.ps1 + catch-monitor.ps1 to get there). After this, run go-boot.ps1.
#   Generate the srec with:  mipsel-linux-objcopy -I binary -O srec --change-addresses=0x80100000 vmlinux.bin vmlinux.srec
param(
  [Parameter(Mandatory)][string]$Srec,
  [string]$Out  = "$PSScriptRoot\serial-load.log",
  [string]$Port = "COM3"
)
[IO.File]::Exists($Srec) -or $(throw "srec not found: $Srec") | Out-Null
$sp = New-Object System.IO.Ports.SerialPort $Port,115200,([System.IO.Ports.Parity]::None),8,([System.IO.Ports.StopBits]::One)
# NOTE: do NOT use Handshake=RequestToSend + infinite WriteTimeout — if the device's CTS is flaky/
# unwired the Write blocks forever (seen 2026-12-16: a load hung >1h). Use None + a finite timeout;
# the driver's output buffer backpressures to ~line rate, and we drain RX + scan for errors per chunk.
$sp.Handshake = [System.IO.Ports.Handshake]::None
$sp.ReadTimeout = 50; $sp.WriteTimeout = 15000
"=== serial load $(Get-Date -Format o) : $Srec ===" | Set-Content -Encoding utf8 $Out
try { $sp.Open() } catch { "OPEN FAILED (stop the bridge first so COM3 is free): $($_.Exception.Message)" | Add-Content $Out; return }
function Pump($sec){ $sb=New-Object System.Text.StringBuilder; $end=(Get-Date).AddSeconds($sec)
  while((Get-Date)-lt $end){ $n=$sp.BytesToRead; if($n-gt0){$b=New-Object byte[] $n;$r=$sp.Read($b,0,$n);for($i=0;$i-lt$r;$i++){$c=$b[$i]; if($c-eq9-or$c-eq10-or$c-eq13-or($c-ge32-and$c-le126)){[void]$sb.Append([char]$c)}else{[void]$sb.Append(('<{0:X2}>' -f $c))}}}else{Start-Sleep -Milliseconds 15} }
  $t=$sb.ToString(); if($t.Length-gt0){$t|Add-Content -Encoding utf8 -NoNewline $Out}; return $t }
# sync a clean prompt after the fresh open (the RTS transition can inject a spurious byte that
# corrupts the first command): settle, Ctrl-C to break any in-progress dump, flush, CR, flush.
Start-Sleep -Milliseconds 800
$sp.Write([byte[]]@(3),0,1); Start-Sleep -Milliseconds 400
try { $sp.DiscardInBuffer() } catch {}
$sp.Write("`r"); Pump 1 | Out-Null
try { $sp.DiscardInBuffer() } catch {}
"`n>>> load asc://tty0" | Add-Content $Out
$sp.Write("load asc://tty0`r"); $r = Pump 8
if ($r -notmatch 'Start dump|dump from terminal') { "`n!!! no 'Start dump' prompt (got: $r) - aborting" | Add-Content $Out; $sp.Close(); return }
$txt = [IO.File]::ReadAllText($Srec) -replace "`r`n","`n" -replace "`n","`r`n"
$bytes = [Text.Encoding]::ASCII.GetBytes($txt)
"`n>>> sending SREC: $($bytes.Length) bytes, 4KB chunks, no hw flow ctrl" | Add-Content $Out
$chunk=4096; $off=0; $err=$false; $t0=Get-Date; $hardEnd=(Get-Date).AddMinutes(45)
while($off -lt $bytes.Length){
  if((Get-Date) -ge $hardEnd){ "`n!!! HARD TIMEOUT (45min) at off=$off"|Add-Content $Out; $err=$true; break }
  $len=[Math]::Min($chunk,$bytes.Length-$off)
  try { $sp.Write($bytes,$off,$len) } catch { "`n!!! write failed at off=$off : $($_.Exception.Message)"|Add-Content $Out; $err=$true; break }
  $off+=$len
  $n=$sp.BytesToRead
  if($n-gt0){$b=New-Object byte[] $n;$rr=$sp.Read($b,0,$n);$acc=-join($b[0..($rr-1)]|%{if($_-eq9-or$_-eq10-or$_-eq13-or($_-ge32-and$_-le126)){[char]$_}else{'.'}}); if($acc.Trim().Length-gt0){"<<$acc"|Add-Content -Encoding utf8 $Out}; if($acc -match 'rror|checksum|bad|invalid'){$err=$true;"`n!!! error mid-stream"|Add-Content $Out;break}}
  if(($off % 1048576) -lt $chunk){ "[$([int](100*$off/$bytes.Length))% $off/$($bytes.Length) @ $([int]((Get-Date)-$t0).TotalSeconds)s]"|Add-Content -Encoding utf8 $Out }
}
"`n>>> SREC sent ($([int]((Get-Date)-$t0).TotalSeconds)s); load result:" | Add-Content $Out
Pump 20 | Out-Null
"`n=== serial load end err=$err ===" | Add-Content -Encoding utf8 $Out
$sp.Close(); $sp.Dispose(); Write-Output "serial load done (err=$err) -> $Out ; now run go-boot.ps1"
