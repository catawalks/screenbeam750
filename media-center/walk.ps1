# walk.ps1 -Prefix name -Steps "down down down|right|down down" : for each '|'-separated step, inject the keys into the
# running media-center app, then grab the HDMI output to dump\hdmi\<Prefix>-<n>.jpg. No serial logging (fast).
param([string]$Prefix = "walk", [string]$Steps = "", [int]$Gap = 2)
$root = Resolve-Path "$PSScriptRoot\..\.."; $i = 0
foreach ($s in $Steps.Split('|')) {
  $i++
  if ($s.Trim()) { wsl -d x96build -- bash -c "GAP=$Gap bash <repo>/src/mc/tools-keys.sh $($s.Trim())" | Select-Object -Last 1 | Out-Null }
  & "$root\src\tools\hdmi-grab.ps1" -Out "$root\dump\hdmi\$Prefix-$i.jpg" -WarmupMs 3000 | Out-Null
  "$Prefix-$i  <- $s"
}
