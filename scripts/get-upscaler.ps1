# Puts Real-ESRGAN (enlarges the textures; BSD licence, by Xintao Wang and others) in <Dir>, downloading it once.
param([Parameter(Mandatory)][string]$Dir)
$ErrorActionPreference = 'Stop'; trap { Write-Output "ERROR: $($_.Exception.Message)"; exit 1 }
$files = [ordered]@{
    'realesrgan-ncnn-vulkan.exe' = '07e49f7cbb4ede01ae4dd4c399d3a7e5846e3d2085c3128eff881e55cb7b1a0c'
    'vcomp140.dll' = '8f72ef2e483465444b2059fc6744d6cb22cd8d8a27f6fa56befd2a42dcd0f78b'
    'models/realesr-animevideov3-x4.bin' = '548a36f9c3f4ab8da56cd3b13badf23968bee207b396dad14d04b830e5f2ab2d'
    'models/realesr-animevideov3-x4.param' = '850a248e7c14c27e5bd8cf7265113a9441036a7db63963bb8aa5169d788a435e'
    'models/realesrgan-x4plus.bin' = '713ee713b0353afaa27976f0563a64a5043bd70b9bd8936c2e26e25ebcdbcddf'
    'models/realesrgan-x4plus.param' = '35330ececcea33b6c397a72548e788d5d53becee4734c50b7fada36e89f10a86'
}
function Test-Tool([string]$At) { foreach ($f in $files.Keys) { if (-not (Test-Path "$At\$f") -or (Get-FileHash "$At\$f").Hash -ne $files[$f]) { return $false } }; $true }
if (Test-Tool $Dir) { exit 0 }
[Net.ServicePointManager]::SecurityProtocol = 'Tls12'; $ProgressPreference = 'SilentlyContinue'
$part = "$Dir.part"; if (Test-Path $part) { Remove-Item -Recurse -Force $part }; New-Item -ItemType Directory -Force $part | Out-Null
try { Invoke-WebRequest -UseBasicParsing 'https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip' -OutFile "$part\tool.zip" } catch { throw 'The upscaler could not be downloaded. Check the internet connection.' }
Expand-Archive "$part\tool.zip" "$part\all"
if (-not (Test-Tool "$part\all")) { Remove-Item -Recurse -Force $part; throw 'The downloaded upscaler is not the expected version.' }
foreach ($f in $files.Keys) { $to = "$Dir\$f"; New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null; Copy-Item "$part\all\$f" $to -Force }
Remove-Item -Recurse -Force $part
