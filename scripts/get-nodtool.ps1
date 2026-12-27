# Returns the path of nodtool (reads disc images). A release already contains it; otherwise it is downloaded once.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot; $exe = "$root\nodtool.exe"
if (-not (Test-Path $exe)) {
    [Net.ServicePointManager]::SecurityProtocol = 'Tls12'; $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest -UseBasicParsing 'https://github.com/encounter/nod/releases/download/v1.4.4/nodtool-windows-x86_64.exe' -OutFile "$exe.part"
    if ('FB3203A68A59FA19BA9DE0AA2F8C339396B6E4C5F9274D0858D302074CDEDF8B' -ne (Get-FileHash "$exe.part").Hash) { Remove-Item "$exe.part"; throw 'The downloaded nodtool is not the expected file.' }
    Move-Item "$exe.part" $exe
}
$exe
