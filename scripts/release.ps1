# Makes <OutDir>\OpenNeutron-<version>-portable.zip: the launcher and everything it needs to build games. Only committed files
# are taken, plus the launcher, nodtool and the patched DolRecomp source. Refuses anything that looks like game data.
param([string]$OutDir = 'dist')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot; $version = (Get-Content "$root\version.txt" -Raw).Trim()
New-Item -ItemType Directory -Force $OutDir | Out-Null; $OutDir = (Resolve-Path $OutDir).Path
$temp = "$OutDir\files"; if (Test-Path $temp) { Remove-Item -Recurse -Force $temp }
foreach ($f in (& git -C $root ls-files)) {
    if ($f -match '^(\.git|installer/|tests/)') { continue }
    $to = Join-Path $temp $f; New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null; Copy-Item (Join-Path $root $f) $to
}
& "$PSScriptRoot\build-launcher.ps1" -OutDir $temp
Copy-Item (& "$PSScriptRoot\get-nodtool.ps1") "$temp\nodtool.exe"
$dr = & "$PSScriptRoot\get-dolrecomp.ps1"
& robocopy $dr "$temp\external\DolRecomp" /E /XD .git tests benchmarks assets /XF .git /NFL /NDL /NJH /NJS | Out-Null
if ($LASTEXITCODE -ge 8) { throw 'DolRecomp could not be copied.' }
$bad = Get-ChildItem -Recurse -File $temp | Where-Object { $_.Extension -match '^\.(iso|gcm|rvz|wia|ciso|gcz|wbfs|dol|rel|dgc|ngc|pak|bnr|raw)$' -or $_.Length -gt 20MB }
if ($bad) { throw "These do not belong in a release: $($bad.FullName -join ', ')" }
$zip = "$OutDir\OpenNeutron-$version-portable.zip"; if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive "$temp\*" $zip
"$zip $((Get-Item $zip).Length) bytes"; $global:LASTEXITCODE = 0
