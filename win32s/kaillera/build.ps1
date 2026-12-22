<#
Builds kailleraclient.dll (Kaillera client API 0.84 for Win32s 1.25a / Windows NT 3.1 / Windows 95 and later)
with Visual C++ 6.0, the CRT import shims of ..\make-shims.ps1, relocations (/FIXED:NO), the 3.10 PE version
patch and the import check. Output: out\kailleraclient.dll (and out\kaillera-test.exe with -Tests).

  powershell -ExecutionPolicy Bypass -File build.ps1 [-Debug] [-Tests]
#>
param(
    [string]$VC6 = 'C:\MSVC600\VC98\Bin\VCVARS32.BAT',
    [string]$OutputDirectory = "$PSScriptRoot\out",
    [switch]$Debug,
    [switch]$Tests
)
$ErrorActionPreference = 'Stop'
$here = (Resolve-Path -LiteralPath $PSScriptRoot).Path
$w32s = (Resolve-Path -LiteralPath "$here\..").Path
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$output = (Resolve-Path -LiteralPath $OutputDirectory).Path
$obj = Join-Path $output 'obj'
New-Item -ItemType Directory -Force -Path $obj | Out-Null

# CRT imports that NT 3.1 / Win32s lack (lstrcpynA, GetVersionExA, LCMapStringA, ...)
$shims = Join-Path $obj 'shims.obj'
& "$w32s\make-shims.ps1" -Output $shims -Only kernel32,user32 | Out-Null

$optimize = if ($Debug) { '/Od /Zi' } else { '/O2' }
$flags = "/nologo /c $optimize /MT /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS"
$sources = 'ksock', 'kserver', 'kpeer', 'kdir', 'kapi', 'kui'
$cmd = @('@echo off', "call `"$VC6`" >nul", "cd /d `"$here`"")
foreach ($s in $sources) {
    $cmd += "cl $flags /Fo`"$obj\$s.obj`" `"$here\$s.cpp`""
    $cmd += 'if errorlevel 1 exit /b 1'
}
$cmd += "cl $flags /Fo`"$obj\fallbacks.obj`" `"$w32s\fallbacks.cpp`""
$cmd += 'if errorlevel 1 exit /b 1'
$cmd += "rc /fo `"$obj\kaillera.res`" `"$here\kaillera.rc`""
$cmd += 'if errorlevel 1 exit /b 1'
$objs = ($sources | ForEach-Object { "`"$obj\$_.obj`"" }) -join ' '
$dll = Join-Path $output 'kailleraclient.dll'
$debugLink = if ($Debug) { '/debug /debugtype:coff' } else { '' }
$cmd += "link /nologo /DLL /FIXED:NO /MACHINE:I386 /SUBSYSTEM:WINDOWS /DEF:`"$here\kailleraclient.def`" $debugLink /MAP:`"$output\kailleraclient.map`" /OUT:`"$dll`" $objs `"$obj\fallbacks.obj`" `"$shims`" `"$obj\kaillera.res`" kernel32.lib user32.lib gdi32.lib winmm.lib wsock32.lib"
$cmd += 'if errorlevel 1 exit /b 1'
if ($Tests) {
    # Test harness (runs on this host only): a fake emulator that drives the DLL.
    $cmd += "cl /nologo /O2 /MT /GX /W3 /DWIN32 /Fo`"$obj\harness.obj`" /Fe`"$output\kaillera-test.exe`" `"$here\tests\harness.cpp`" user32.lib kernel32.lib gdi32.lib"
    $cmd += 'if errorlevel 1 exit /b 1'
    $cmd += "cl /nologo /O2 /MT /GX /W3 /DWIN32 /Fo`"$obj\ktestserver.obj`" /Fe`"$output\ktestserver.exe`" `"$here\tests\ktestserver.cpp`" wsock32.lib kernel32.lib"
    $cmd += 'if errorlevel 1 exit /b 1'
}
$batch = Join-Path $obj 'build.cmd'
$cmd | Set-Content -Encoding Ascii -LiteralPath $batch
& cmd.exe /d /c "`"$batch`" 2>&1"
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)." }
& "$w32s\set-pe-version.ps1" -Path $dll
& "$w32s\check-imports.ps1" -Path $dll
Write-Output $dll
