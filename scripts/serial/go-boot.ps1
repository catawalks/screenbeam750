# Boot a kernel already RAM-loaded at 0x80100000 via the monitor (after serial-load-kernel.ps1).
# Opens COM3 directly; STOP serial-bridge.ps1 first. Captures the boot to a log.
param(
  [string]$Out = "$PSScriptRoot\go-boot.log",
  [string]$Addr = "0x80100000",
  [string]$Args = "console=ttyS0,115200n8r",
  [int]   $Seconds = 90,
  [string]$Port = "COM3"
)
$sp = New-Object System.IO.Ports.SerialPort $Port,115200,([System.IO.Ports.Parity]::None),8,([System.IO.Ports.StopBits]::One)
$sp.Handshake=[System.IO.Ports.Handshake]::None; $sp.ReadTimeout=50; $sp.WriteTimeout=1000; $sp.DtrEnable=$false; $sp.RtsEnable=$true
"=== go boot $(Get-Date -Format o) ===" | Set-Content -Encoding utf8 $Out
try { $sp.Open() } catch { "OPEN FAILED (stop the bridge first): $($_.Exception.Message)" | Add-Content $Out; return }
$sp.DtrEnable=$false; $sp.RtsEnable=$true
function Flush($sb){ if($sb.Length-gt0){$sb.ToString()|Add-Content -Encoding utf8 -NoNewline $Out;[void]$sb.Clear()} }
$sp.Write([byte[]]@(3),0,1); Start-Sleep -Milliseconds 300
$n=$sp.BytesToRead; if($n-gt0){$b=New-Object byte[] $n;$sp.Read($b,0,$n)|Out-Null}
"`n>>> go $Addr $Args" | Add-Content $Out
$sp.Write("go $Addr $Args`r")
$sb=New-Object System.Text.StringBuilder; $end=(Get-Date).AddSeconds($Seconds); $lf=Get-Date
while((Get-Date)-lt $end){
  $n=$sp.BytesToRead
  if($n-gt0){$b=New-Object byte[] $n;$r=$sp.Read($b,0,$n);for($i=0;$i-lt$r;$i++){$c=$b[$i]; if($c-eq9-or$c-eq10-or$c-eq13-or($c-ge32-and$c-le126)){[void]$sb.Append([char]$c)}else{[void]$sb.Append(('<{0:X2}>' -f $c))}}}
  else{Start-Sleep -Milliseconds 20}
  if(((Get-Date)-$lf).TotalMilliseconds -ge 500){ Flush $sb; $lf=Get-Date }
}
Flush $sb; "`n=== end ===" | Add-Content -Encoding utf8 $Out
$sp.Close(); $sp.Dispose(); Write-Output "go-boot done -> $Out"
