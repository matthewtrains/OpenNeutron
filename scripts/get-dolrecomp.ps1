# Returns the folder of DolRecomp with the changes in patches\ applied. A release already contains it; otherwise it is
# fetched at the version below. .openneutron in that folder records what it was made from.
$ErrorActionPreference = 'Stop'
$commit = '02e27aca1c408cfcb2a4079a3a5b5ab3ae39d340'
$root = Split-Path $PSScriptRoot; $dir = "$root\external\DolRecomp"; $mark = "$dir\.openneutron"
$patches = @(Get-ChildItem "$root\patches\*.patch" | Sort-Object Name)
# Line endings are ignored, since Git may change them
$text = ($patches | ForEach-Object { [IO.File]::ReadAllText($_.FullName) -replace "`r", '' }) -join ''
$hash = [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($text))).Replace('-', '').Substring(0, 12)
$want = "$commit $hash"
if ((Test-Path $mark) -and (Get-Content $mark) -eq $want) { return $dir }
if (-not (Get-Command git -ErrorAction SilentlyContinue)) { throw 'Git is needed to fetch DolRecomp.' }
function Invoke-Git { $ErrorActionPreference = 'Continue'; & git -c core.autocrlf=false @args 2>&1 | Out-Null; if ($LASTEXITCODE) { throw "git $args failed." } }
if (-not (Test-Path "$dir\.git")) { Invoke-Git clone https://github.com/ExpansionPak/DolRecomp $dir }
elseif ((& git -C $dir rev-parse HEAD) -ne $commit) { Invoke-Git -C $dir fetch origin }
# Only the files the patches touch are put back, so other local work in the folder is kept
$ErrorActionPreference = 'Continue'
foreach ($p in $patches) { & git -C $dir apply --reverse --check $p.FullName 2>$null; if ($LASTEXITCODE -eq 0) { Invoke-Git -C $dir apply --reverse $p.FullName } }
if ((& git -C $dir rev-parse HEAD) -ne $commit) { Invoke-Git -C $dir checkout $commit }
Invoke-Git -C $dir submodule update --init
foreach ($p in $patches) { Invoke-Git -C $dir apply $p.FullName }
Set-Content $mark $want
$dir
