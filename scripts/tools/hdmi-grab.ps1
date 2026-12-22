# hdmi-grab.ps1 [-Out file.jpg] [-Name 'USB3.0 UHD'] : grab one frame from the HDMI capture dongle (a UVC camera)
# using the built-in Windows.Media.Capture API (no ffmpeg/opencv needed). Windows PowerShell 5.1.
param([string]$Out = "$PSScriptRoot\..\..\dump\hdmi\grab.jpg", [string]$Name = 'USB3.0 UHD', [int]$WarmupMs = 5000)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Media.Capture.MediaCapture, Windows.Media.Capture, ContentType = WindowsRuntime]
$null = [Windows.Media.Capture.MediaCaptureInitializationSettings, Windows.Media.Capture, ContentType = WindowsRuntime]
$null = [Windows.Devices.Enumeration.DeviceInformation, Windows.Devices.Enumeration, ContentType = WindowsRuntime]
$null = [Windows.Media.MediaProperties.ImageEncodingProperties, Windows.Media.MediaProperties, ContentType = WindowsRuntime]
$null = [Windows.Storage.StorageFolder, Windows.Storage, ContentType = WindowsRuntime]
$null = [Windows.Storage.StorageFile, Windows.Storage, ContentType = WindowsRuntime]
$asTaskGeneric = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' })[0]
function Await($op, [Type]$t) { $task = $asTaskGeneric.MakeGenericMethod($t).Invoke($null, @($op)); $task.Wait(-1) | Out-Null; $task.Result }
$asTaskAction = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncAction' })[0]
function AwaitAction($op) { $task = $asTaskAction.Invoke($null, @($op)); $task.Wait(-1) | Out-Null }

$devs = Await ([Windows.Devices.Enumeration.DeviceInformation]::FindAllAsync([Windows.Devices.Enumeration.DeviceClass]::VideoCapture)) ([Windows.Devices.Enumeration.DeviceInformationCollection])
$dev = $devs | Where-Object { $_.Name -like "*$Name*" } | Select-Object -First 1
if (-not $dev) { "capture devices: " + (($devs | ForEach-Object Name) -join ', '); throw "no capture device matching '$Name'" }
$set = New-Object Windows.Media.Capture.MediaCaptureInitializationSettings
$set.VideoDeviceId = $dev.Id
$set.StreamingCaptureMode = [Windows.Media.Capture.StreamingCaptureMode]::Video
$mc = New-Object Windows.Media.Capture.MediaCapture
AwaitAction ($mc.InitializeAsync($set))
Start-Sleep -Milliseconds $WarmupMs
$Out = [IO.Path]::GetFullPath($Out); $dir = Split-Path $Out; New-Item -ItemType Directory -Force $dir | Out-Null
$folder = Await ([Windows.Storage.StorageFolder]::GetFolderFromPathAsync($dir)) ([Windows.Storage.StorageFolder])
$file = Await ($folder.CreateFileAsync((Split-Path $Out -Leaf), [Windows.Storage.CreationCollisionOption]::ReplaceExisting)) ([Windows.Storage.StorageFile])
AwaitAction ($mc.CapturePhotoToStorageFileAsync([Windows.Media.MediaProperties.ImageEncodingProperties]::CreateJpeg(), $file))
$mc.Dispose()
"{0}  {1} bytes  ({2})" -f $Out, (Get-Item $Out).Length, $dev.Name
