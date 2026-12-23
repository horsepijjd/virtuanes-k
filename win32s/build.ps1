<#
Builds VirtuaNES-K for Win32s 1.25a / Windows NT 3.1 and later with Visual C++ 6.0:
no DirectX (GDI video, waveOut sound, keyboard/joystick through USER/WINMM), no common controls DLL
(statically linked replacement), Winsock 1.1, one thread. Output: build/win32s.
#>
param(
    [string]$VC6 = 'C:\MSVC600\VC98\Bin\VCVARS32.BAT',
    [string]$DirectXInclude = 'C:\Program Files (x86)\Microsoft SDKs\Windows\v7.1A\Include',
    [string]$OutputDirectory = "$PSScriptRoot/../build/win32s",
    # The fixed VC6 runtime for Win32s (the vc6-win32s-runtime repository), checked out next to this one.
    [string]$Runtime = $(if ($env:VC6W32S_RUNTIME) { $env:VC6W32S_RUNTIME } else { "$PSScriptRoot/../../vc6-win32s-runtime" }),
    [switch]$Incremental,
    [switch]$Debug,
    [switch]$CompileOnly
)
$ErrorActionPreference = 'Stop'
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
$includeFlags = ($include | ForEach-Object { '/I"' + $_ + '"' }) -join ' '

$replaced = @()
$sources = ((Get-Content -Raw "$source/VirtuaNES.dsp") -split '# End Source File') | ForEach-Object {
    if ($_ -notmatch 'Exclude_From_Build 1' -and $_ -match '(?m)^SOURCE=(.+\.(?:cpp|c))\r?$') { $Matches[1] }
} | Where-Object { $replaced -notcontains $_ }
$own = @('ddraw.cpp', 'sound.cpp', 'input.cpp', 'comctl.cpp', 'fallbacks.cpp', 'folder.cpp', 'thread.cpp', 'fit.cpp') | ForEach-Object { Join-Path $here $_ }
$own += Join-Path $runtimeRoot 'src/w32srt.cpp'

$optimize = if ($Debug) { '/Od /Zi' } else { '/O2' }
$flags = "/nologo /c $optimize /ML /GX /W3 /DWIN32 /D_WINDOWS /DNDEBUG /D_MBCS /DVNK_W32S /D_WIN32_WINNT=0x0400 /D_WIN32_IE=0x0400 /FI KCompat.h $includeFlags"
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
$libs = "`"$zlibLib`" `"$shims`" kernel32.lib user32.lib gdi32.lib comdlg32.lib advapi32.lib shell32.lib winmm.lib wsock32.lib version.lib dinput.lib"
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
Write-Output $exe

