# Builds the host tool w32sres.exe with Visual Studio 2019 (x86).
param(
    [Parameter(Mandatory = $true)][string]$Output,
    [string]$VS2019 = 'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Auxiliary\Build\vcvarsall.bat'
)
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'w32sres.cpp'
if ((Test-Path -LiteralPath $Output) -and (Get-Item -LiteralPath $Output).LastWriteTimeUtc -gt (Get-Item -LiteralPath $source).LastWriteTimeUtc) { return }
$dir = Split-Path -Parent $Output
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$cmd = "call `"$VS2019`" x86 >nul && cl /nologo /EHsc /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Fo`"$dir\\`" /Fe`"$Output`" `"$source`""
$ErrorActionPreference = 'Continue'
& cmd.exe /d /c "$cmd 2>&1" | ForEach-Object { "$_" } | Write-Host
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE) { throw 'w32sres build failed' }
