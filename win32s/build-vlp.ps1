# Rebuilds a language plug-in as a resource DLL for Win32s / Windows NT 3.1.
param(
    [Parameter(Mandatory = $true)][string]$Tool,
    [Parameter(Mandatory = $true)][string]$Source,
    [Parameter(Mandatory = $true)][string]$Output,
    [Parameter(Mandatory = $true)][string]$Objects,
    [string]$VC6 = 'C:\MSVC600\VC98\Bin\VCVARS32.BAT',
    [Parameter(Mandatory = $true)][string]$Runtime
)
$ErrorActionPreference = 'Stop'
$res = Join-Path $Objects 'English.res'
& $Tool pe $Source $res | Out-Null
if ($LASTEXITCODE) { throw 'w32sres failed' }
$obj = Join-Path $Objects 'vlp.obj'
$src = Join-Path $PSScriptRoot 'vlp.c'
$cmd = "call `"$VC6`" >nul && cl /nologo /c /O1 /Fo`"$obj`" `"$src`" && link /nologo /dll /noentry /fixed:no /opt:nowin98 /machine:i386 /nodefaultlib /out:`"$Output`" `"$obj`" `"$res`" kernel32.lib"
$ErrorActionPreference = 'Continue'
& cmd.exe /d /c "$cmd 2>&1" | ForEach-Object { "$_" } | Write-Host
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE) { throw 'vlp link failed' }
& "$Runtime/tools/set-pe-version.ps1" -Path $Output
& "$Runtime/tools/check-imports.ps1" -Path $Output

