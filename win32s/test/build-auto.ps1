# Builds W32AUTO.EXE (test automation inside Windows 3.1 / Win32s guests) with Visual C++ 6.0.
param([string]$Output = "$PSScriptRoot/../../build/win32s/W32AUTO.EXE", [string]$VC6 = 'C:\MSVC600\VC98\Bin\VCVARS32.BAT')
$ErrorActionPreference = 'Stop'
$here = (Resolve-Path -LiteralPath "$PSScriptRoot/..").Path
$out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
$obj = Join-Path (Split-Path -Parent $out) 'obj/auto'
New-Item -ItemType Directory -Force -Path $obj | Out-Null
& "$here/make-shims.ps1" -Output "$obj/shims.obj" -Only kernel32, user32, gdi32 | Out-Null
$cmd = "call `"$VC6`" >nul && cl /nologo /c /O2 /ML /GX /D_WIN32_WINNT=0x0400 /Fo`"$obj\\`" `"$PSScriptRoot\w32auto.cpp`" `"$here\fallbacks.cpp`" && link /nologo /subsystem:windows /fixed:no /opt:nowin98 /entry:W32sEntry /out:`"$out`" `"$obj\w32auto.obj`" `"$obj\fallbacks.obj`" `"$obj\shims.obj`" kernel32.lib user32.lib gdi32.lib winmm.lib"
$ErrorActionPreference = 'Continue'
& cmd.exe /d /c "$cmd 2>&1" | ForEach-Object { "$_" } | Where-Object { $_ -match 'error|warning C4' } | Write-Host
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE) { throw 'W32AUTO build failed' }
& "$here/set-pe-version.ps1" -Path $out
& "$here/check-imports.ps1" -Path $out
