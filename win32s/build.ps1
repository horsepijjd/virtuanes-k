<#
Builds VirtuaNES-K for Win32s 1.25a / Windows NT 3.1 and later with Visual C++ 6.0:
no DirectX (GDI video, waveOut sound, keyboard/joystick through USER/WINMM), no common controls DLL
(statically linked replacement), Winsock 1.1, one thread. Netplay encryption: wolfSSL (third_party/wolfssl)
built with VC6 (win32s/wolfssl.ps1, needs CMake). Output: build/win32s.
#>
param(
    [string]$VC6 = 'C:\MSVC600\VC98\Bin\VCVARS32.BAT',
    [string]$DirectXInclude = 'C:\Program Files (x86)\Microsoft SDKs\Windows\v7.1A\Include',
    [string]$OutputDirectory = "$PSScriptRoot/../build/win32s",
    # The fixed VC6 runtime for Win32s (the vc6-win32s-runtime repository), checked out next to this one.
    [string]$Runtime = $(if ($env:VC6W32S_RUNTIME) { $env:VC6W32S_RUNTIME } else { "$PSScriptRoot/../../vc6-win32s-runtime" }),
    # CMake builds wolfSSL (the one in PATH, else the copy of Visual Studio 2019).
    [string]$CMake = '',
    [switch]$Incremental,
    [switch]$Debug,
    [switch]$CompileOnly,
    # Without wolfSSL (no netplay encryption): the build that is released, as the other release ZIPs.
    [switch]$NoWolfSSL,
    # The Win32s Kaillera client (kailleraclient-w32s, checked out next to this repository), copied next to VNESK.EXE.
    [string]$Kaillera = "$PSScriptRoot/../../kailleraclient-w32s/out/KAILLERA.DLL"
)
$ErrorActionPreference = 'Stop'
# No Visual C++ 6.0 at -VC6: use the copy in vc6-win32s-runtime (a fork of itsmattkc/MSVC600) when there is one.
if (!(Test-Path -LiteralPath $VC6) -and (Test-Path -LiteralPath "$Runtime/VC98/Bin/VCVARS32.BAT")) { $VC6 = (Resolve-Path -LiteralPath "$Runtime/VC98/Bin/VCVARS32.BAT").Path }
$root = (Resolve-Path -LiteralPath "$PSScriptRoot/..").Path
$source = Join-Path $root 'virtuanessrc097'
$here = (Resolve-Path -LiteralPath $PSScriptRoot).Path
if (!(Test-Path -LiteralPath "$Runtime/src/w32srt.cpp")) { throw "vc6-win32s-runtime not found at ${Runtime}: clone it next to virtuanes-k or set VC6W32S_RUNTIME." }
$runtimeRoot = (Resolve-Path -LiteralPath $Runtime).Path
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
$objects = Join-Path $output 'obj'
New-Item -ItemType Directory -Force -Path $objects | Out-Null
& "$root/rom-database.ps1" -OutputFile "$objects/rom-names.bin"

$zlibSource = (Resolve-Path -LiteralPath "$root/third_party/zlib").Path
# Headers only: the DirectX interface declarations that win32s/ddraw.cpp implements.
$dxHeaders = Join-Path $objects 'directx-include'
New-Item -ItemType Directory -Force -Path $dxHeaders | Out-Null
foreach ($header in 'ddraw.h', 'dinput.h') { Copy-Item -LiteralPath "$DirectXInclude/$header" -Destination $dxHeaders }
$include = @("$here/include", '.', 'NES', 'NES/Mapper', 'NES/ApuEX', 'NES/ApuEX/emu2413', 'NES/PadEX', 'zlib', $zlibSource, $objects, $dxHeaders, $here)
$include += "$here/vc6"   # after the others: VC6 stand-ins for stdint.h, intrin.h and the Winsock 2 types wolfSSL's headers use
$includeFlags = ($include | ForEach-Object { '/I"' + $_ + '"' }) -join ' '

# wolfSSL (TLS 1.3 / DTLS 1.3 netplay encryption), built with VC6 as the ZSNES-N Win32s build does.
$wolfSource = (Resolve-Path -LiteralPath "$root/third_party/wolfssl").Path
if (!$NoWolfSSL -and !(Test-Path -LiteralPath "$wolfSource/CMakeLists.txt")) { throw 'Initialize the wolfSSL submodule: git submodule update --init third_party/wolfssl' }
$wolfBuild = Join-Path $objects 'wolfssl'
$wolfLib = Join-Path $wolfBuild 'wolfssl.lib'
$wolfOverride = Join-Path $wolfBuild 'vc6'
$vcRoot = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $VC6))   # C:\MSVC600
function Invoke-Checked($program, [string[]]$arguments) {
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & $program @arguments 2>&1 | ForEach-Object { "$_" } | Where-Object { $_ -notmatch '^\s*$' -and $_ -notmatch '^[\w\.\\/-]+\.(c|cpp)$' -and $_ -notmatch ': warning ' -and $_ -notmatch ': warning: ' } | Write-Host
    $code = $LASTEXITCODE
    $ErrorActionPreference = $saved
    if ($code -ne 0) { throw "$program failed ($code)" }
}
# The library is rebuilt (about two minutes) only when wolfSSL or its VC6 adaptation changed.
$wolfInputs = 'wolfssl.ps1', 'vc6-wolfssl.h', 'wolf-barrier.h', 'build-wolfssl.cmake', 'vc6/intrin.h', 'vc6/stdint.h', 'vc6/nettypes.h' | ForEach-Object { "$here/$_" }
$wolfInputs += "$root/third_party/wolf-i386.cmake"
$wolfRevision = "$((Get-FileHash -LiteralPath "$wolfSource/wolfssl/version.h" -Algorithm SHA1).Hash) $(& git -C $root ls-tree HEAD third_party/wolfssl 2>$null)"
$wolfStamp = (($wolfInputs | ForEach-Object { (Get-FileHash -LiteralPath $_ -Algorithm SHA1).Hash }) -join '') + "|$wolfRevision"
$wolfStampFile = Join-Path $wolfBuild 'vc6-stamp.txt'
if (!$NoWolfSSL -and (!(Test-Path -LiteralPath $wolfLib) -or !(Test-Path -LiteralPath $wolfStampFile) -or (Get-Content -Raw -LiteralPath $wolfStampFile).Trim() -ne $wolfStamp)) {
    if (!$CMake) {
        $found = Get-Command cmake.exe -ErrorAction SilentlyContinue
        $CMake = if ($found) { $found.Source } else { 'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' }
    }
    if (!(Test-Path -LiteralPath $CMake) -and !(Get-Command $CMake -ErrorAction SilentlyContinue)) { throw "CMake not found ($CMake): install it or pass -CMake." }
    if (Test-Path -LiteralPath $wolfBuild) { Remove-Item -LiteralPath $wolfBuild -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $wolfBuild | Out-Null
    $savedPath = $env:Path; $savedInclude = $env:INCLUDE; $savedLib = $env:LIB
    try {
        # The original VC6 headers (not win32s/include, whose winsock2.h is Winsock 1.1) and the VC6 stand-ins.
        $env:Path = "$vcRoot\VC98\Bin;$vcRoot\Common\MSDev98\Bin;$env:Path"
        $env:INCLUDE = "$here\vc6;$vcRoot\VC98\Include"
        $env:LIB = "$vcRoot\VC98\Lib"
        . "$here/wolfssl.ps1"
        Build-Win32sWolfSSL $wolfSource $wolfBuild $here "$root/third_party"
    } finally { $env:Path = $savedPath; $env:INCLUDE = $savedInclude; $env:LIB = $savedLib }
    Set-Content -Encoding Ascii -LiteralPath $wolfStampFile $wolfStamp
}
$wolfInclude = if ($NoWolfSSL) { @() } else { @($wolfOverride, $wolfBuild, $wolfSource) }

# Built-in CA bundle (third_party/rootca.der, the snapshot the other builds use): objects/rootca.h,
# in the format third_party/mkca.py writes. A CACERT.PEM next to the program replaces it (KCa.c).
$rootDer = Join-Path $root 'third_party/rootca.der'
$rootHeader = Join-Path $objects 'rootca.h'
if (!(Test-Path -LiteralPath $rootHeader) -or (Get-Item -LiteralPath $rootHeader).LastWriteTimeUtc -lt (Get-Item -LiteralPath $rootDer).LastWriteTimeUtc) {
    $der = [IO.File]::ReadAllBytes($rootDer)
    $text = New-Object Text.StringBuilder ($der.Length * 6 + 64)
    [void]$text.Append("static const unsigned char fallback_ca[] = {`n")
    for ($at = 0; $at -lt $der.Length; $at += 16) {
        $end = [Math]::Min($at + 16, $der.Length)
        [void]$text.Append('    ')
        for ($k = $at; $k -lt $end; $k++) { [void]$text.Append(('0x{0:x2}, ' -f $der[$k])) }
        $text.Length -= 1
        [void]$text.Append("`n")
    }
    [void]$text.Append("};`n")
    [IO.File]::WriteAllText($rootHeader, $text.ToString(), [Text.Encoding]::ASCII)
}

$replaced = @()
$sources = ((Get-Content -Raw "$source/VirtuaNES.dsp") -split '# End Source File') | ForEach-Object {
    if ($_ -notmatch 'Exclude_From_Build 1' -and $_ -match '(?m)^SOURCE=(.+\.(?:cpp|c))\r?$') { $Matches[1] }
} | Where-Object { $replaced -notcontains $_ }
$own = @('ddraw.cpp', 'sound.cpp', 'input.cpp', 'comctl.cpp', 'fallbacks.cpp', 'folder.cpp', 'thread.cpp', 'fit.cpp') | ForEach-Object { Join-Path $here $_ }
if (!$NoWolfSSL) { $own += Join-Path $here 'w32swolf.c' }
$own += Join-Path $runtimeRoot 'src/w32srt.cpp'

$wolfIncludeFlags = ($wolfInclude | ForEach-Object { '/I"' + $_ + '"' }) -join ' '
$optimize = if ($Debug) { '/Od /Zi' } else { '/O2' }
$wolfFlags = if ($NoWolfSSL) { '' } else { "/DVNK_WOLFSSL /FI `"$here\vc6-wolfssl.h`"" }
$flags = "/nologo /c $optimize /ML /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /DVNK_W32S $wolfFlags /D_WIN32_WINNT=0x0400 /D_WIN32_IE=0x0400 /FI KCompat.h $includeFlags $wolfIncludeFlags"
$commands = @('@echo off', "call `"$VC6`"", "cd /d `"$source`"")

$zlibFiles = 'adler32', 'compress', 'crc32', 'deflate', 'gzclose', 'gzlib', 'gzread', 'gzwrite', 'infback', 'inffast', 'inflate', 'inftrees', 'trees', 'uncompr', 'zutil'
$zlibBuild = Join-Path $objects 'zlib'
$zlibLib = Join-Path $zlibBuild 'zlib.lib'
if (!$Incremental -or !(Test-Path -LiteralPath $zlibLib)) {
    New-Item -ItemType Directory -Force -Path $zlibBuild | Out-Null
    $zo = @()
    foreach ($name in $zlibFiles) {
        $o = Join-Path $zlibBuild "$name.obj"
        $commands += "cl /nologo /c /O2 /ML /DWIN32 /I `"$zlibSource`" /Fo`"$o`" `"$zlibSource\$name.c`""
        $commands += 'if errorlevel 1 exit /b 1'
        $zo += '"' + $o + '"'
    }
    $commands += "lib /nologo /out:`"$zlibLib`" $($zo -join ' ')"
    $commands += 'if errorlevel 1 exit /b 1'
}

# wolfEntropy (the timing entropy source, KEntropy.c): wolfSSL code, so the same optimization level as the library.
$entropyObject = Join-Path $objects 'wolfentropy.obj'
if (!$NoWolfSSL) {
$commands += "cl /nologo /c /Od /ML /G5 /DHAVE_ENTROPY_MEMUSE /DWIN32 /I `"$here/vc6`" $wolfIncludeFlags /FI`"$here\vc6-wolfssl.h`" /FI`"$wolfBuild/wolfssl/options.h`" /FI`"$root/third_party/win-entropy.h`" /Fo`"$entropyObject`" `"$wolfSource/wolfcrypt/src/wolfentropy.c`""
$commands += 'if errorlevel 1 exit /b 1'
}

$objectPaths = @()
$lastHeader = (Get-ChildItem -LiteralPath $source, $here -Recurse -Filter '*.h' | Measure-Object -Property LastWriteTimeUtc -Maximum).Maximum
foreach ($file in @($sources) + $own) {
    $leaf = if ([IO.Path]::IsPathRooted($file)) { 'w32s_' + (Split-Path -Leaf $file) } else { $file.Substring(2) -replace '[\\/]', '_' }
    $obj = Join-Path $objects ($leaf + '.obj')
    $src = if ([IO.Path]::IsPathRooted($file)) { $file } else { Join-Path $source $file }
    $existing = Get-Item -LiteralPath $obj -ErrorAction SilentlyContinue
    if (!$Incremental -or !$existing -or $existing.LastWriteTimeUtc -lt $lastHeader -or
        $existing.LastWriteTimeUtc -lt (Get-Item -LiteralPath $src).LastWriteTimeUtc) {
        $commands += "cl $flags /Fo`"$obj`" `"$src`""
        $commands += 'if errorlevel 1 set compileFailed=1'
    }
    $objectPaths += '"' + $obj + '"'
}
$commands += 'if defined compileFailed exit /b 1'
if ($CompileOnly) {
    $batch = Join-Path $objects 'compile.cmd'
    $commands | Set-Content -Encoding Ascii -LiteralPath $batch
    & cmd.exe /d /c "`"$batch`" 2>&1"
    return
}

$shims = Join-Path $objects 'shims.obj'
& "$runtimeRoot/tools/make-shims.ps1" -Spec "$here/imports.txt" -Output $shims

# Resources: compile, then convert Windows 95 dialog templates for Windows 3.1 / NT 3.1.
$tool = Join-Path $objects 'w32sres.exe'
& "$here/build-tools.ps1" -Output $tool
$rawRes = Join-Path $objects 'VirtuaNES.raw.res'
$res = Join-Path $objects 'VirtuaNES.res'
$commands += "rc /i . /i `"$objects`" /i `"$here/include`" /d VNK_W32S /fo `"$rawRes`" VirtuaNES.rc"
$commands += 'if errorlevel 1 exit /b 1'
$commands += "`"$tool`" res `"$rawRes`" `"$res`""
$commands += 'if errorlevel 1 exit /b 1'

# 8.3 name: Windows 3.1 and Windows NT 3.1 (FAT) have no long file names.
$exe = Join-Path $output 'VNESK.EXE'
$response = Join-Path $objects 'link.rsp'
$debugLink = if ($Debug) { '/debug /debugtype:coff' } else { '' }
$wolfLibs = if ($NoWolfSSL) { '' } else { "`"$wolfLib`" `"$entropyObject`" " }
$libs = "$wolfLibs`"$zlibLib`" `"$shims`" kernel32.lib user32.lib gdi32.lib comdlg32.lib advapi32.lib shell32.lib winmm.lib wsock32.lib version.lib dinput.lib"
@("/nologo /subsystem:windows /fixed:no /opt:nowin98 /entry:W32sEntry /machine:i386 /map:`"$output/VNESK.MAP`" $debugLink /out:`"$exe`"", $objectPaths, ('"' + $res + '"'), $libs) |
    Set-Content -Encoding Ascii -LiteralPath $response
$commands += "link @`"$response`""
$commands += 'if errorlevel 1 exit /b 1'
$batch = Join-Path $objects 'build.cmd'
$commands | Set-Content -Encoding Ascii -LiteralPath $batch
& cmd.exe /d /c "`"$batch`" 2>&1"
if ($LASTEXITCODE -ne 0) { throw "Win32s build failed ($LASTEXITCODE)." }
# 128 KB of the 1 MB stack committed: WinOS/2 does not grow the stack, and the deepest use measured
# with [Win32s] Trace=1 (every dialog, netplay, Kaillera, fullscreen) is 25 KB.
& "$runtimeRoot/tools/set-pe-version.ps1" -Path $exe -StackCommit 0x20000
& "$runtimeRoot/tools/check-imports.ps1" -Path $exe

# English language plugin: resources of release-assets/English.vlp, converted, in a plain resource DLL.
& "$here/build-vlp.ps1" -Tool $tool -Source "$root/release-assets/English.vlp" -Output "$output/English.vlp" -Objects $objects -VC6 $VC6 -Runtime $runtimeRoot
if (Test-Path -LiteralPath $Kaillera) { Copy-Item -LiteralPath $Kaillera -Destination (Join-Path $output 'KAILLERA.DLL') -Force }
else { Write-Warning "No Win32s Kaillera client at ${Kaillera}: build kailleraclient-w32s for Kaillera support." }
Write-Output $exe

