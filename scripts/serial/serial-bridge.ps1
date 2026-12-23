# Persistent serial bridge for the ScreenBeam (RTD1185) console on COM3.
# Opens the port ONCE and holds it steady for the whole session — no open/close churn,
# no BREAK, DTR/RTS set once and held low (churn at power-up is what triggers the false
# "hello_world!" ROM reset loop; see docs/RECOVERY.md).
#   RX  -> appended (decoded; printable + <HH> for control bytes) to $Rx
#   TX  -> any bytes appended to $Tx (binary) are sent verbatim, in order
#   Stop by creating $Stop. This is the ONE process that touches COM3; catch-monitor.ps1
#   and send-serial.ps1 only read/append the $Rx/$Tx files, so they never fight for the port.
# Run it in the BACKGROUND, then use catch-monitor.ps1 (fires ESC on the banner) + send-serial.ps1.
param(
    [string]$Port        = "COM3",
    [int]   $Baud        = 115200,
    [string]$Rx          = "$PSScriptRoot\bridge-rx.log",
    [string]$Tx          = "$PSScriptRoot\bridge-tx.bin",
    [string]$Stop        = "$PSScriptRoot\bridge-stop.flag",
    [int]   $DurationSec = 1800
)
"=== bridge open $Port @ $Baud  $(Get-Date -Format o) ===" | Set-Content -Encoding utf8 $Rx
[IO.File]::WriteAllBytes($Tx, @())
if (Test-Path $Stop) { Remove-Item $Stop -Force }
$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$sp.Handshake    = [System.IO.Ports.Handshake]::None
$sp.DtrEnable    = $false
$sp.RtsEnable    = $false
$sp.ReadTimeout  = 50
$sp.WriteTimeout = 1000
try { $sp.Open() } catch { "OPEN FAILED (is COM3 free? close any other terminal): $($_.Exception.Message)" | Add-Content -Encoding utf8 $Rx; return }
$sp.BreakState = $false; $sp.DtrEnable = $false; $sp.RtsEnable = $false
$txOffset = 0; $rxSb = New-Object System.Text.StringBuilder; $lastFlush = Get-Date
$end = (Get-Date).AddSeconds($DurationSec)
try {
    while ((Get-Date) -lt $end) {
        if (Test-Path $Stop) { break }
        $n = $sp.BytesToRead
        if ($n -gt 0) {
            $b = New-Object byte[] $n; $r = $sp.Read($b, 0, $n)
            for ($i = 0; $i -lt $r; $i++) { $c = $b[$i]
                if ($c -eq 9 -or $c -eq 10 -or $c -eq 13 -or ($c -ge 32 -and $c -le 126)) { [void]$rxSb.Append([char]$c) }
                else { [void]$rxSb.Append(('<{0:X2}>' -f $c)) } }
        }
        try {
            $fi = Get-Item $Tx -ErrorAction Stop
            if ($fi.Length -gt $txOffset) {
                $fs = [IO.File]::Open($Tx, 'Open', 'Read', 'ReadWrite'); [void]$fs.Seek($txOffset, 'Begin')
                $len = [int]($fs.Length - $txOffset); $buf = New-Object byte[] $len; $read = $fs.Read($buf, 0, $len); $fs.Close()
                if ($read -gt 0) { $sp.Write($buf, 0, $read); $txOffset += $read; ("<<TX {0}b>>" -f $read) | Add-Content -Encoding utf8 $Rx }
            }
        } catch {}
        if (((Get-Date) - $lastFlush).TotalMilliseconds -ge 400) {
            if ($rxSb.Length -gt 0) { $rxSb.ToString() | Add-Content -Encoding utf8 -NoNewline $Rx; [void]$rxSb.Clear() }
            $lastFlush = Get-Date
            # heartbeat: sb-install.ps1 takes a bridge as running while this file is fresh
            try { [IO.File]::WriteAllText("$PSScriptRoot\bridge-alive.txt", "$PID $Port") } catch {}
        }
        Start-Sleep -Milliseconds 15
    }
} finally {
    if ($rxSb.Length -gt 0) { $rxSb.ToString() | Add-Content -Encoding utf8 -NoNewline $Rx }
    "`n=== bridge close $(Get-Date -Format o) ===" | Add-Content -Encoding utf8 $Rx
    if ($sp.IsOpen) { $sp.Close() }; $sp.Dispose()
}
