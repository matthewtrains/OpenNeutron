<#
Makes a game from your own disc: recompiles its program with DolRecomp, then compiles everything into
<WorkDir>\<Game>.exe. The launcher runs this; by hand:

  scripts\build.ps1 -Disc "Nickelodeon Jimmy Neutron - Boy Genius (USA).rvz" -WorkDir D:\jimmy

Needs Visual Studio 2022 or 2026 with the C++ workload and "C++ Clang tools". A copy of the repository (not a release)
also needs Git, to fetch DolRecomp. Keep WorkDir outside OneDrive: it holds about 2 GB.
Lines that start with STEP: and ERROR: are read by the launcher.
#>
param(
    [string]$Disc,                       # disc image to extract into <WorkDir>\disc
    [string]$DiscDir,                    # or the files of an already extracted disc
    [Parameter(Mandatory)][string]$WorkDir,
    [string]$Game = 'boygenius',
    [int]$Jobs = 6
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
trap { Write-Output "ERROR: $($_.Exception.Message)"; exit 1 }
New-Item -ItemType Directory -Force $WorkDir | Out-Null
$WorkDir = (Resolve-Path $WorkDir).Path
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = if (Test-Path $vswhere) { & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.Llvm.Clang -property installationPath }
if (-not $vs) { throw 'Visual Studio 2022 or 2026 is needed to build, with "Desktop development with C++" and "C++ Clang tools for Windows". It is free: visualstudio.microsoft.com' }

# Runs a command line inside the Visual Studio x64 environment
function Invoke-Vs([string]$Line) {
    $cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake"
    $bat = "$WorkDir\step.cmd"
    @('@echo off', "call `"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>nul",
      "set `"PATH=$cmake\CMake\bin;$cmake\Ninja;$vs\VC\Tools\Llvm\x64\bin;%PATH%`"", $Line) | Set-Content -Encoding ascii $bat
    cmd /c "`"$bat`""
    if ($LASTEXITCODE) { throw "Failed: $Line" }
}

if ($DiscDir) { $files = (Resolve-Path $DiscDir).Path }
else {
    if (-not $Disc) { throw 'Give -Disc or -DiscDir.' }
    $files = "$WorkDir\disc"
    if (-not (Test-Path "$files\sys\main.dol")) {
        Write-Output 'STEP: Reading the disc'
        & (& "$PSScriptRoot\get-nodtool.ps1") --no-color -L warn extract -q (Resolve-Path $Disc).Path $files
        if ($LASTEXITCODE) { throw 'The disc image could not be read.' }
    }
}
$dr = & "$PSScriptRoot\get-dolrecomp.ps1"
$stamp = "$(Get-Content "$dr\.openneutron")"   # DolRecomp commit and patches: a change means recompiling the program
$recomp = "$WorkDir\dolrecomp\dolrecomp.exe"; $gen = "$WorkDir\generated"; $done = "$gen\.done"
if (-not (Test-Path $done) -or (Get-Content $done) -ne $stamp) {
    Write-Output 'STEP: Building the translator'
    Invoke-Vs "cmake -S `"$dr`" -B `"$WorkDir\dolrecomp`" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl && cmake --build `"$WorkDir\dolrecomp`" -j $Jobs"
    Write-Output "STEP: Translating the game's program"
    & $recomp "-j$Jobs" --cpu gekko --gamecube "$files\sys\main.dol" $gen | Select-Object -Last 3
    if ($LASTEXITCODE) { throw 'The game program could not be translated.' }
    Set-Content $done $stamp
}
Write-Output 'STEP: Compiling'
Invoke-Vs "cmake -S `"$root`" -B `"$WorkDir\build`" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DGAME=$Game `"-DDOLRECOMP_DIR=$dr`" `"-DGENERATED_DIR=$gen\generated`" && cmake --build `"$WorkDir\build`" -j $Jobs"
Copy-Item "$WorkDir\build\$Game.exe" "$WorkDir\$Game.exe" -Force
Write-Output "Done. Play with: `"$WorkDir\$Game.exe`" --disc `"$files`" --save `"$WorkDir\save`""
