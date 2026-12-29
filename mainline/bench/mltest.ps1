# mltest.ps1 - one test cycle of a mainline image on the bench unit.
#
#   .\mltest.ps1 -Tag m5 -Cmds "cat /proc/interrupts","dmesg | tail"
#
# 1. waits until the unit answers ssh on its NAND system (after a previous test); that system may
#    be the vendor kernel #122 (the image is started by kexec-run.ps1 / sbkexec.ko) or a mainline
#    kernel with kexec, m22z or later (the image is pushed to /tmp and started by /bin/sbkexec)
# 2. makes sure the serial bridge runs (starts it if not)
# 3. kexecs own-system\mainline\vmlinux-<ver>-<tag>.bin with the MISC watchdog armed at 80 s
# 4. waits for the test init's "SBML-SHELL" line (or reports that it never came)
# 5. types each command into the serial shell and prints what came back
# 6. unless -Stay: "reboot -f", back to the NAND system
# Prints the boot log from the kernel banner on unless -Quiet.
param(
  [Parameter(Mandatory)][string]$Tag,
  [string[]]$Cmds = @(),
  [Parameter(Mandatory)][string]$KeyFile,   # your SSH private key for the unit
  [string]$Ver = "6.18.71",
  [Parameter(Mandatory)][string]$Ip,
  [int]$BootWait = 45,
  [int]$PaceMs = 40,
  [int]$CmdWaitMs = 2500,
  [switch]$Stay,
  [switch]$Quiet,
  [switch]$NoBoot,        # the test kernel is already running (-Stay earlier): only type the commands
  [switch]$Fast,         # the image has a UART interrupt: type without pacing
  [string]$KArgs = ""    # extra kernel arguments, e.g. "rtd1185_nand.wr_first=230 rtd1185_nand.wr_last=254"
)
$root = Split-Path (Split-Path $PSScriptRoot)
$ser  = Join-Path $root "scripts\serial"
$log  = Join-Path $ser "bridge-rx.log"
$tx   = Join-Path $ser "bridge-tx.bin"
$img  = Join-Path $root "mainline\out\vmlinux-$Ver-$Tag.bin"
$key  = $KeyFile
$o    = "-i $key -o UserKnownHostsFile=NUL -o StrictHostKeyChecking=no -o BatchMode=yes -o ConnectTimeout=6 -o LogLevel=ERROR"
if(-not (Test-Path $img)){ throw "no image $img" }

function LogLen { (Get-Item $log).Length }
function LogFrom([long]$pos){
  $fs=[IO.File]::Open($log,'Open','Read','ReadWrite'); [void]$fs.Seek($pos,'Begin')
  $sr=New-Object IO.StreamReader($fs); $t=$sr.ReadToEnd(); $sr.Close(); $t
}
function Send-Keys([string]$s){
  if($Fast){
    $b=[Text.Encoding]::ASCII.GetBytes($s + "`r"); $fs=[IO.File]::Open($tx,'Append','Write'); $fs.Write($b,0,$b.Length); $fs.Close()
  } else {
    foreach($c in ($s + "`r").ToCharArray()){
      $fs=[IO.File]::Open($tx,'Append','Write'); $fs.Write([byte[]][char]$c,0,1); $fs.Close(); Start-Sleep -Milliseconds $PaceMs
    }
  }
}

if(-not $NoBoot){
# 2. bridge
$alive = Join-Path $ser "bridge-alive.txt"
if(-not (Test-Path $alive) -or ((Get-Date) - (Get-Item $alive).LastWriteTime).TotalSeconds -gt 20){
  Start-Process powershell -WindowStyle Hidden -ArgumentList "-NoProfile","-ExecutionPolicy","Bypass","-File",(Join-Path $ser "serial-bridge.ps1"),"-DurationSec","43200"
  Start-Sleep 4
  "bridge started"
}

# 1. NAND system up and settled (uptime > 60 s: the dashboard and autostarts are done)
$up = $false; $ml = $false
foreach($i in 1..60){
  $r = cmd /c "ssh $o root@$Ip `"uname -r; cut -d. -f1 /proc/uptime`"" 2>$null
  if($r -and $r[0] -match '2\.6\.12|^6\.' -and [int]$r[1] -ge 60){ $up = $true; $ml = ($r[0] -match '^6\.'); break }
  Start-Sleep 5
}
if(-not $up){ "MLTEST-FAIL: the unit does not answer on its NAND system"; exit 2 }

# 3. jump
$pos = LogLen
if($ml){
  # the NAND system is a mainline kernel: push the image and start it with /bin/sbkexec, which
  # arms the watchdog itself
  cmd /c "ssh $o root@$Ip `"cat > /tmp/mltest.img`" < `"$img`"" | Out-Null
  $want = (Get-FileHash $img -Algorithm SHA1).Hash.ToLower()
  $got = cmd /c "ssh $o root@$Ip `"sha1sum /tmp/mltest.img`"" 2>$null
  if(-not $got -or -not ("$got".StartsWith($want))){ "MLTEST-FAIL: the image did not arrive intact on the unit"; exit 2 }
  cmd /c "ssh $o root@$Ip `"nohup sbkexec /tmp/mltest.img panic=5 $KArgs >/tmp/sbkexec.log 2>&1 &`"" | Out-Null
} else {
& (Join-Path $root "src\kexec\kexec-run.ps1") -Kernel $img -Cmdline ("panic=5 " + $KArgs).Trim() -Wait 1 `
   -PreJump "devmem 0x1801b534 32 1; devmem 0x1801b530 32 0xE2000000" | Out-Null
}

# 4. wait for the shell
$ok = $false
foreach($i in 1..($BootWait*2)){
  Start-Sleep -Milliseconds 500
  if((LogFrom $pos) -match 'SBML-SHEL|access tty'){ $ok = $true; break }
}
Start-Sleep 1
$boot = LogFrom $pos
$k = $boot.IndexOf('Linux version 6'); if($k -lt 0){ $k = [Math]::Max(0, $boot.Length - 3000) }
if(-not $Quiet -or -not $ok){ ($boot.Substring($k) -replace '<<TX[^>]*>>','') }
if(-not $ok){
  "MLTEST-FAIL: no SBML-SHELL within $BootWait s (the watchdog resets a hung kernel 80 s after the jump)"
  exit 1
}

}

# 5. commands
foreach($c in $Cmds){
  $p = LogLen
  Send-Keys $c
  Start-Sleep -Milliseconds $CmdWaitMs
  "---- $c"
  $t = (LogFrom $p) -replace '<<TX[^>]*>>',''
  if(-not $Fast){ $t = ($t -replace "(\r?\n){2,}","`n") }
  $t.Trim()
}

# 6. back
if(-not $Stay){
  $p = LogLen
  Send-Keys "reboot -f"
  Start-Sleep 6
  if((LogFrom $p) -match 'Restarting system|hello_world|ROM Monitor'){ "MLTEST-OK: restarted" } else { "MLTEST-WARN: no restart seen yet" }
}
