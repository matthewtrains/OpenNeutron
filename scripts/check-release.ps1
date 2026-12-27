# Checks that a release can build games: builds the translator from its files, and configures and compiles the engine's
# files against an empty game program (no disc needed; the last step, linking, needs a real game).
param([Parameter(Mandatory)][string]$Files, [Parameter(Mandatory)][string]$WorkDir)
$ErrorActionPreference = 'Stop'
$Files = (Resolve-Path $Files).Path; New-Item -ItemType Directory -Force "$WorkDir\generated\chunks" | Out-Null; $WorkDir = (Resolve-Path $WorkDir).Path
Set-Content -Encoding ascii "$WorkDir\generated\generated.h" '#include "cpu/cpu.h"'
Set-Content -Encoding ascii "$WorkDir\generated\chunks\chunk_0000.c" 'int openneutron_empty;'
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$cm = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake"; $o = '-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl'
@('@echo off', "call `"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>nul", "set `"PATH=$cm\CMake\bin;$cm\Ninja;$vs\VC\Tools\Llvm\x64\bin;%PATH%`"",
  "cmake -S `"$Files\external\DolRecomp`" -B `"$WorkDir\dolrecomp`" $o || exit /b 1", "cmake --build `"$WorkDir\dolrecomp`" --target dolrecomp || exit /b 1",
  "cmake -S `"$Files`" -B `"$WorkDir\build`" $o `"-DDOLRECOMP_DIR=$Files\external\DolRecomp`" `"-DGENERATED_DIR=$WorkDir\generated`" || exit /b 1",
  "cmake --build `"$WorkDir\build`" --target recompiled || exit /b 1") | Set-Content -Encoding ascii "$WorkDir\check.cmd"
cmd /c "`"$WorkDir\check.cmd`""
if ($LASTEXITCODE) { throw 'The release cannot build games.' }
