# Builds W32AUTO.EXE (test automation inside Windows 3.1 / Win32s guests) with Visual C++ 6.0 and
# vc6-win32s-runtime (checked out next to virtuanes-k, or VC6W32S_RUNTIME).
param([string]$Output = "$PSScriptRoot/../../build/win32s/W32AUTO.EXE", [string]$VC6 = 'C:\MSVC600\VC98\Bin\VCVARS32.BAT',
      [string]$Runtime = $(if ($env:VC6W32S_RUNTIME) { $env:VC6W32S_RUNTIME } else { "$PSScriptRoot/../../../vc6-win32s-runtime" }))
$ErrorActionPreference = 'Stop'
if (!(Test-Path -LiteralPath "$Runtime/src/w32srt.cpp")) { throw "vc6-win32s-runtime not found at $Runtime" }
$rt = (Resolve-Path -LiteralPath $Runtime).Path
$out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
$obj = Join-Path (Split-Path -Parent $out) 'obj/auto'
New-Item -ItemType Directory -Force -Path $obj | Out-Null
& "$rt/tools/make-shims.ps1" -Spec "$rt/imports.sample.txt" -Output "$obj/shims.obj" -Only kernel32, user32, gdi32 | Out-Null
$cmd = "call `"$VC6`" >nul && cl /nologo /c /O2 /ML /GX /D_WIN32_WINNT=0x0400 /Fo`"$obj\\`" `"$PSScriptRoot\w32auto.cpp`" `"$rt\src\w32srt.cpp`" && link /nologo /subsystem:windows /fixed:no /opt:nowin98 /entry:W32sEntry /out:`"$out`" `"$obj\w32auto.obj`" `"$obj\w32srt.obj`" `"$obj\shims.obj`" kernel32.lib user32.lib gdi32.lib winmm.lib"
$ErrorActionPreference = 'Continue'
& cmd.exe /d /c "$cmd 2>&1" | ForEach-Object { "$_" } | Where-Object { $_ -match 'error|warning C4' } | Write-Host
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE) { throw 'W32AUTO build failed' }
& "$rt/tools/set-pe-version.ps1" -Path $out -StackCommit 0x10000
& "$rt/tools/check-imports.ps1" -Path $out
