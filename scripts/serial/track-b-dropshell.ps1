# Track B: catch the ROM monitor and drop to a passwordless root shell, RAM-only / reversible.
# Needs serial-bridge.ps1 already running (holds COM3, logs RX to bridge-rx.log, sends bytes
# appended to bridge-tx.bin). This script does the WHOLE post-catch sequence with no multi-second
# human gaps, which is what let the device wander back into auto-boot in earlier manual attempts.
#
# Flow:
#   1. Watch bridge-rx.log for the ROM banner, fire a ~1.2s ESC burst (same as catch-monitor.ps1).
#   2. On "Realtek>", settle, then type the setenv linuxstart line PACED (default 55ms/char) so the
#      monitor's small input FIFO (hw flow control is enabled device-side but RTS/CTS is not wired)
#      does not overrun.
#   3. Verify by reading back the echoed command line (must contain the init=/bin/sh tail).
#   4. Only if verified, send `continue` so the bootcode resumes, loads the NAND kernel to
#      0x80100000, and boots it with our cmdline -> /bin/sh as PID 1 (a `# ` / `/ #` prompt).
#
# Nothing here is written to NAND and linuxstart is NOT saved (no saveenv): a power cycle reverts it.
param(
    [string]$Log = "$PSScriptRoot\bridge-rx.log",
    [string]$Tx  = "$PSScriptRoot\bridge-tx.bin",
    [int]   $CatchSeconds = 110,
    [int]   $PaceMs = 55
)

# The proven minimal Track-B cmdline (hwmap.md): two mtdparts sizes, no partition_hash, <=112 chars.
$VALUE   = 'go 0x80100000 mtdparts=rtk_nand:187264k,29056k rootfstype=squashfs root=31:01 init=/bin/sh'
$CMDLINE = 'setenv linuxstart "' + $VALUE + '"'

function Append-Bytes([byte[]]$b) {
    $fs = [IO.File]::Open($Tx,'Append','Write'); $fs.Write($b,0,$b.Length); $fs.Close()
}
function Append-Esc { Append-Bytes ([byte[]](0x1b)) }
function Read-Tail([int]$n=40) { Get-Content $Log -Tail $n -ErrorAction SilentlyContinue }

if (-not (Test-Path $Log)) { "ERROR: bridge RX log not found - is serial-bridge.ps1 running?"; return }
"=== track-b-dropshell start $(Get-Date -Format HH:mm:ss) ==="
"cmdline: $CMDLINE  (len $($CMDLINE.Length))"

# ---- Phase 1: catch the monitor ----
$pos = (Get-Item $Log).Length
$end = (Get-Date).AddSeconds($CatchSeconds)
$cooldownUntil = Get-Date
$fires = 0
$caught = $false
"Phase 1: waiting for ROM banner (power-cycle the unit now)..."
while ((Get-Date) -lt $end) {
    $len = (Get-Item $Log).Length
    if ($len -gt $pos) {
        $fs = [IO.File]::Open($Log,'Open','Read','ReadWrite'); [void]$fs.Seek($pos,'Begin')
        $sr = New-Object IO.StreamReader($fs); $chunk = $sr.ReadToEnd(); $sr.Close(); $pos = $len
        if ((Get-Date) -ge $cooldownUntil -and ($chunk -match 'First free SDRAM' -or $chunk -match "Press 'ESC'")) {
            $fires++; "  banner seen -> ESC burst #$fires"
            $t2 = (Get-Date).AddMilliseconds(1200)
            while ((Get-Date) -lt $t2) { Append-Esc; Start-Sleep -Milliseconds 25 }
            $cooldownUntil = (Get-Date).AddSeconds(4)
        }
        if ($chunk -match 'Realtek>') { $caught = $true; break }
    }
    Start-Sleep -Milliseconds 30
}
if (-not $caught) { "FAIL: never saw Realtek> prompt (ESC bursts: $fires). Device not at monitor."; return }
"=== Realtek> caught (ESC bursts: $fires) ==="

# Let the ESC burst drain and the prompt settle. DO NOT send Ctrl-C anywhere (it triggers auto-boot).
Start-Sleep -Milliseconds 1200

# ---- Phase 2: type the setenv line, paced ----
$posBefore = (Get-Item $Log).Length
"Phase 2: typing linuxstart paced at ${PaceMs}ms/char..."
foreach ($ch in $CMDLINE.ToCharArray()) {
    Append-Bytes ([byte[]][char]$ch)
    Start-Sleep -Milliseconds $PaceMs
}
Append-Bytes ([byte[]](0x0d))   # CR
Start-Sleep -Milliseconds 1500

# ---- Phase 3: verify the echoed line ----
$fs = [IO.File]::Open($Log,'Open','Read','ReadWrite'); [void]$fs.Seek($posBefore,'Begin')
$sr = New-Object IO.StreamReader($fs); $echo = $sr.ReadToEnd(); $sr.Close()
"--- echo after setenv ---"
($echo -split "`n" | Where-Object { $_ -notmatch '^<<TX' -and $_.Trim() -ne '' } | Select-Object -Last 8) -join "`n"
# The bridge's <<TX>> markers and line breaks split the echo: strip them, then require the WHOLE command.
$flat = ($echo -replace '<<TX[^>]*>>','') -replace '\s+',''
if (-not $flat.Contains(($CMDLINE -replace '\s+',''))) {
    "FAIL: did not see the full command echoed back (marker-stripped comparison). linuxstart may be wrong."
    "Aborting BEFORE continue. Re-read env with 'setenv' to inspect; nothing was booted."
    return
}
"=== linuxstart echo verified (whole command) ==="

# ---- Phase 4: continue -> boot to /bin/sh ----
$posBoot = (Get-Item $Log).Length
"Phase 4: sending 'continue' to boot the kernel with init=/bin/sh..."
foreach ($ch in 'continue'.ToCharArray()) { Append-Bytes ([byte[]][char]$ch); Start-Sleep -Milliseconds $PaceMs }
Append-Bytes ([byte[]](0x0d))   # CR

# Watch up to 60s for the shell prompt, or a stock-boot signature (= failure).
$bootEnd = (Get-Date).AddSeconds(60)
$shell = $false; $stock = $false
while ((Get-Date) -lt $bootEnd) {
    $tail = Read-Tail 15
    if ($tail -match 'WINDOW_READY|ALLOC index|remap DVR zone|hello_world') { $stock = $true; break }
    if ($tail -match 'BusyBox|/ #|~ #|# $|Please press Enter') { $shell = $true; break }
    Start-Sleep -Milliseconds 1000
}
"--- boot tail ---"
(Read-Tail 20) -join "`n"
if ($shell) { "=== SUCCESS: appears to be at a shell prompt. Send 'send-serial.ps1 -Cr' then commands. ===" }
elseif ($stock) { "FAIL: stock firmware booted (linuxstart not taken). Recoverable; retry." }
else { "UNKNOWN: no clear shell/stock signature in 60s. Inspect bridge-rx.log tail." }
"=== track-b-dropshell end $(Get-Date -Format HH:mm:ss) ==="
