# Send ONE shell command to the Track-B root shell over the serial bridge and print its output.
# Paced per char (the tty has hw flow control enabled device-side but RTS/CTS is not wired, so a
# long unpaced burst overruns the input). Read-only helper; whatever command you pass is up to you.
param(
    [Parameter(Mandatory)][string]$Cmd,
    [int]$PaceMs = 40,
    [int]$WaitMs = 1500,
    [string]$Log = "$PSScriptRoot\bridge-rx.log",
    [string]$Tx  = "$PSScriptRoot\bridge-tx.bin"
)
function AB([byte[]]$b){ $fs=[IO.File]::Open($Tx,'Append','Write'); $fs.Write($b,0,$b.Length); $fs.Close() }
$p0 = (Get-Item $Log).Length
foreach($c in $Cmd.ToCharArray()){ AB([byte[]][char]$c); Start-Sleep -Milliseconds $PaceMs }
AB([byte[]](0x0d))
Start-Sleep -Milliseconds $WaitMs
$fs=[IO.File]::Open($Log,'Open','Read','ReadWrite'); [void]$fs.Seek($p0,'Begin')
$sr=New-Object IO.StreamReader($fs); $t=$sr.ReadToEnd(); $sr.Close()
($t -replace '<<TX[^>]*>>','')
