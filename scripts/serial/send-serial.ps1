# Queue bytes for the persistent serial-bridge.ps1 to send. Does NOT open COM3 itself
# (only the bridge touches the port), so it never fights for it.
#   -Text "help"   append ASCII      -Cr   append CR (0x0D)      -Lf  append LF (0x0A)
#   -Esc           prepend ESC (0x1B) -Hex "1b 0d"  append raw hex bytes
# e.g.  send-serial.ps1 -Text "go 0x80100000 console=ttyS0,115200n8r" -Cr
param(
    [string]$Tx   = "$PSScriptRoot\bridge-tx.bin",
    [string]$Text,
    [string]$Hex,
    [switch]$Cr,
    [switch]$Lf,
    [switch]$Esc
)
$bytes = New-Object System.Collections.Generic.List[byte]
if ($Esc) { $bytes.Add([byte]0x1b) }
if ($PSBoundParameters.ContainsKey('Text') -and $Text.Length -gt 0) { foreach ($c in [System.Text.Encoding]::ASCII.GetBytes($Text)) { $bytes.Add([byte]$c) } }
if ($Hex) { foreach ($h in ($Hex -split '\s+' | Where-Object { $_ -ne '' })) { $bytes.Add([Convert]::ToByte($h,16)) } }
if ($Cr) { $bytes.Add([byte]0x0d) }
if ($Lf) { $bytes.Add([byte]0x0a) }
if ($bytes.Count -eq 0) { "nothing to send"; return }
$fs = [IO.File]::Open($Tx, 'Append', 'Write'); $fs.Write($bytes.ToArray(), 0, $bytes.Count); $fs.Close()
"queued $($bytes.Count) byte(s)"
