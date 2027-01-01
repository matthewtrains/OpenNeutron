# Compiles OpenNeutron.exe next to the source it builds games from (or into -OutDir)
param([string]$OutDir = (Split-Path $PSScriptRoot))
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$fw = "$env:windir\Microsoft.NET\Framework64\v4.0.30319"
New-Item -ItemType Directory -Force $OutDir | Out-Null
$icon = if (Test-Path "$root\launcher\OpenNeutron.ico") { "/win32icon:$root\launcher\OpenNeutron.ico" }
& "$vs\MSBuild\Current\Bin\Roslyn\csc.exe" /nologo /target:winexe /platform:x64 /optimize /warn:3 "/out:$OutDir\OpenNeutron.exe" "/win32manifest:$root\launcher\app.manifest" $icon "/r:$fw\WPF\PresentationFramework.dll" "/r:$fw\WPF\PresentationCore.dll" "/r:$fw\WPF\WindowsBase.dll" "/r:$fw\System.Xaml.dll" "/r:$fw\System.Drawing.dll" "$root\launcher\Launcher.cs" "$root\launcher\Textures.cs" "$root\launcher\Movies.cs"
if ($LASTEXITCODE) { throw 'The launcher did not compile.' }
