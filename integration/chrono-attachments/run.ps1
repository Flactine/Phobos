param(
    [Parameter(Mandatory=$true)][string]$Python,
    [Parameter(Mandatory=$true)][string]$Game,
    [Parameter(Mandatory=$true)][string]$Ares,
    [Parameter(Mandatory=$true)][string]$Ares30,
    [Parameter(Mandatory=$true)][string]$OutDir
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
& $Python -B (Join-Path $PSScriptRoot 'prepare.py') --root $root --out $OutDir --game $Game --ares $Ares --ares30 $Ares30
if ($LASTEXITCODE) { throw 'Production extraction / binary verification failed.' }
$out = (Resolve-Path -LiteralPath $OutDir).Path
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'runtime-test.cpp') -Destination $out
Push-Location -LiteralPath $out
try {
    foreach ($mode in @('Od', 'O2')) {
        & cl /nologo /std:c++20 /EHsc /W4 /Gz "/$mode" runtime-test.cpp "/Fe:runtime-test-$mode.exe" "/Fo:runtime-test-$mode.obj" /link /DEBUG:NONE > "build-$mode.log" 2>&1
        if ($LASTEXITCODE) { throw "Regression compile failed; see build-$mode.log." }
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'integration/check-binary-privacy.ps1') -Binary (Join-Path $out "runtime-test-$mode.exe")
        if ($LASTEXITCODE) { throw 'Binary privacy check failed.' }
        & (Join-Path $out "runtime-test-$mode.exe")
        if ($LASTEXITCODE) { throw 'Regression failed.' }
    }
} finally { Pop-Location }
