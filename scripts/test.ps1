# Compiles and runs the tests that need no game: arithmetic against DolRecomp's reference, and controller decoding
param([Parameter(Mandatory)][string]$OutDir)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot; New-Item -ItemType Directory -Force $OutDir | Out-Null; $OutDir = (Resolve-Path $OutDir).Path
$inc = "$(& "$PSScriptRoot\get-dolrecomp.ps1")\src"
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$cl = "clang-cl /nologo /O2 /arch:AVX2 /clang:-ffp-contract=off -w /D_CRT_SECURE_NO_WARNINGS /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I`"$inc`" /I`"$root\src`""
@('@echo off', "call `"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>nul", "set `"PATH=%PATH%;$vs\VC\Tools\Llvm\x64\bin`"", "cd /d `"$OutDir`"",
  "$cl /Fe:fp_test.exe `"$root\tests\fp_test.c`" `"$inc\cpu\cpu.c`" || exit /b 1", "$cl /Fe:pad_test.exe `"$root\tests\pad_test.c`" `"$root\src\hidpad.c`" hid.lib setupapi.lib || exit /b 1",
  '.\fp_test.exe || exit /b 1', '.\pad_test.exe || exit /b 1') | Set-Content -Encoding ascii "$OutDir\test.cmd"
cmd /c "`"$OutDir\test.cmd`""
if ($LASTEXITCODE) { throw 'A test failed.' }
