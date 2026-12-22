# Event-triggered monitor catcher. Watches the bridge RX log; the instant the ROM banner's
# "First free SDRAM" / "Press 'ESC'" line appears, fires a ~1.2s ESC burst into the bridge TX
# queue to hit the short "Press 'ESC' to Monitor mode" window. Re-arms after each burst, so you
# can power-cycle several times within one run until it catches. Needs serial-bridge.ps1 running.
# WHY this works where blind streaming fails: ESC only enters the monitor if it lands inside the
# ~500ms window; triggering on the banner line nails the timing. (Ctrl-C only bypasses linuxstart
# and falls through to the default auto-boot; 0x81 is ROM-level and easy to miss. Use ESC-on-banner.)
param(
    [string]$Log = "$PSScriptRoot\bridge-rx.log",
    [string]$Tx  = "$PSScriptRoot\bridge-tx.bin",
    [int]   $Seconds = 95
)
if (-not (Test-Path $Log)) { "bridge RX log not found - is serial-bridge.ps1 running?"; return }
$pos = (Get-Item $Log).Length
$end = (Get-Date).AddSeconds($Seconds)
$cooldownUntil = Get-Date
function AppendEsc { $fs=[IO.File]::Open($Tx,'Append','Write'); $b=[byte[]](0x1b); $fs.Write($b,0,1); $fs.Close() }
$fires = 0
while ((Get-Date) -lt $end) {
    $len = (Get-Item $Log).Length
    if ($len -gt $pos) {
        $fs=[IO.File]::Open($Log,'Open','Read','ReadWrite'); [void]$fs.Seek($pos,'Begin')
        $sr=New-Object IO.StreamReader($fs); $chunk=$sr.ReadToEnd(); $sr.Close(); $pos=$len
        if ((Get-Date) -ge $cooldownUntil -and ($chunk -match 'First free SDRAM' -or $chunk -match "Press 'ESC'")) {
            $fires++; "banner seen -> ESC burst #$fires"
            $t2=(Get-Date).AddMilliseconds(1200)
            while ((Get-Date) -lt $t2) { AppendEsc; Start-Sleep -Milliseconds 25 }
            $cooldownUntil = (Get-Date).AddSeconds(4)
        }
        if ($chunk -match 'Realtek>') { "=== MONITOR PROMPT (Realtek>) SEEN ==="; break }
    }
    Start-Sleep -Milliseconds 30
}
"done; ESC bursts fired: $fires  (check bridge-rx.log tail for the Realtek> prompt)"
