param(
    [ValidateSet('vc6', 'x86', 'x64')][string]$Toolchain = 'vc6',
    [string]$VC6 = 'C:\MSVC600\VC98\Bin\VCVARS32.BAT',
    [string]$VS2019 = 'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Auxiliary\Build\vcvarsall.bat',
    [string]$DirectXInclude = 'C:\Program Files (x86)\Microsoft SDKs\Windows\v7.1A\Include',
    [string]$Zlib,
    [string]$EnglishPlugin = "$PSScriptRoot/English.vlp",
    [string]$KailleraClient,
    [switch]$WolfSSL,
    [switch]$Incremental,
    [string]$OutputDirectory = "$PSScriptRoot/build/$Toolchain"
)

$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath "$PSScriptRoot/virtuanessrc097").Path
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
if ($WolfSSL -and $Toolchain -eq 'vc6') { throw 'wolfSSL builds require the x86 or x64 toolchain.' }
$objects = Join-Path $output $(if ($WolfSSL) { 'obj-wolfssl' } else { 'obj' })
New-Item -ItemType Directory -Force -Path $objects | Out-Null
& "$PSScriptRoot/rom-database.ps1" -InputFile "$PSScriptRoot/cheats.bml" -OutputFile "$objects/rom-names.bin"

$compiler = if ($Toolchain -eq 'vc6') { $VC6 } else { $VS2019 }
$compiler = (Resolve-Path -LiteralPath $compiler).Path
$arch = if ($Toolchain -eq 'x64') { 'x64' } else { 'x86' }
$compilerArg = if ($Toolchain -eq 'vc6') { '' } else { $arch }
$include = @('.', 'NES', 'NES/Mapper', 'NES/ApuEX', 'NES/ApuEX/emu2413', 'NES/PadEX', 'zlib', $objects)
if ($Toolchain -eq 'vc6') {
    $dxHeaders = Join-Path $objects 'directx-include'
    New-Item -ItemType Directory -Force -Path $dxHeaders | Out-Null
    foreach ($header in @('ddraw.h', 'dinput.h')) {
        Copy-Item -LiteralPath "$DirectXInclude/$header" -Destination $dxHeaders
    }
    $include += $dxHeaders
}
$includeFlags = ($include | ForEach-Object { '/I"' + $_ + '"' }) -join ' '
$sources = ((Get-Content -Raw "$source/VirtuaNES.dsp") -split '# End Source File') | ForEach-Object {
    if ($_ -notmatch 'Exclude_From_Build 1' -and $_ -match '(?m)^SOURCE=(.+\.(?:cpp|c))\r?$') { $Matches[1] }
}
$compileFlags = if ($Toolchain -eq 'vc6') { '/GX' } else { '/EHsc /D_CRT_SECURE_NO_WARNINGS /Zc:forScope- /wd4577' }
$inputLib = if ($Toolchain -eq 'vc6') { 'dinput.lib' } else { 'dinput8.lib legacy_stdio_definitions.lib' }
if (!$Zlib -and $arch -eq 'x86') { $Zlib = "$source/zlib/zlib.lib" }
if (!$Zlib -and $arch -eq 'x64') {
    $candidate = Join-Path (Split-Path $compiler -Parent) '../../../Common7/IDE/Extensions/Microsoft/Python/Miniconda/Miniconda3-x64/Library/lib/zlibstatic.lib'
    if (Test-Path -LiteralPath $candidate) { $Zlib = $candidate }
    else { throw 'Pass the path to an x64 static zlib library with -Zlib.' }
}
$zip = '"' + (Resolve-Path -LiteralPath $Zlib).Path + '"'
$commands = @('@echo off', "call `"$compiler`" $compilerArg", "cd /d `"$source`"", 'if errorlevel 1 exit /b 1')
$wolfLib = ''
$wolfInclude = ''
$windowsVersion = '0x0400'
if ($WolfSSL) {
    $wolfSource = Join-Path $PSScriptRoot 'third_party/wolfssl'
    if (!(Test-Path -LiteralPath "$wolfSource/CMakeLists.txt")) {
        throw 'Initialize the pinned wolfSSL submodule with git submodule update --init third_party/wolfssl.'
    }
    $cmake = Get-Command cmake.exe -ErrorAction SilentlyContinue
    $cmakePath = if ($cmake) { $cmake.Source } else {
        Join-Path (Split-Path $compiler -Parent) '../../../Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
    }
    $cmakePath = (Resolve-Path -LiteralPath $cmakePath).Path
    $wolfBuild = Join-Path $objects 'wolfssl-build'
    $wolfLib = "`"$wolfBuild/wolfssl.lib`" crypt32.lib"
    $wolfProcessor = if ($arch -eq 'x64') { 'AMD64' } else { 'x86' }
    $compileFlags += " /DVNK_WOLFSSL"
    $wolfInclude = " /I`"$wolfSource`" /I`"$wolfBuild`""
    $windowsVersion = '0x0601'
    $wolfOptions = @(
        '-DCMAKE_SYSTEM_NAME=Windows', "-DCMAKE_SYSTEM_PROCESSOR=$wolfProcessor",
        '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_POLICY_DEFAULT_CMP0091=NEW', '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded',
        '-DBUILD_SHARED_LIBS=OFF', '-DWOLFSSL_EXAMPLES=no', '-DWOLFSSL_CRYPT_TESTS=no', '-DWOLFSSL_X86_64_BUILD_ASM=no',
        '-DWOLFSSL_TLS13=yes', '-DWOLFSSL_DTLS=yes', '-DWOLFSSL_DTLS13=yes', '-DWOLFSSL_DTLS_MTU=yes',
        '-DWOLFSSL_TLSV12=no', '-DWOLFSSL_OLD_TLS=no', '-DWOLFSSL_SSLV3=no', '-DWOLFSSL_TLSV10=no',
        '-DWOLFSSL_CURVE25519=yes', '-DWOLFSSL_MLKEM=yes', '-DWOLFSSL_PQC_HYBRIDS=yes',
        '-DWOLFSSL_AESCBC=no', '-DWOLFSSL_ARC4=no', '-DWOLFSSL_DES3=no', '-DWOLFSSL_DSA=no',
        '-DWOLFSSL_AESGCM=yes', '-DWOLFSSL_SHA384=yes', '-DWOLFSSL_CHACHA=yes', '-DWOLFSSL_POLY1305=yes',
        '-DWOLFSSL_KEYGEN=yes', '-DWOLFSSL_CERTGEN=yes', '-DWOLFSSL_OPENSSLEXTRA=yes',
        '-DWOLFSSL_SNI=yes', '-DWOLFSSL_IP_ALT_NAME=yes', '-DWOLFSSL_SYS_CA_CERTS=yes'
    ) -join ' '
    $commands += "`"$cmakePath`" -S `"$wolfSource`" -B `"$wolfBuild`" -G `"NMake Makefiles`" $wolfOptions"
    $commands += 'if errorlevel 1 exit /b 1'
    $commands += "`"$cmakePath`" --build `"$wolfBuild`" --target wolfssl"
    $commands += 'if errorlevel 1 exit /b 1'
}
$objectPaths = @()
$lastHeader = (Get-ChildItem -LiteralPath $source -Recurse -Filter '*.h' | Measure-Object -Property LastWriteTimeUtc -Maximum).Maximum
foreach ($file in $sources) {
    $obj = Join-Path $objects (($file.Substring(2) -replace '[\\/]', '_') + '.obj')
    $existing = Get-Item -LiteralPath $obj -ErrorAction SilentlyContinue
    if (!$Incremental -or !$existing -or $existing.LastWriteTimeUtc -lt $lastHeader -or
        ($WolfSSL -and $file -eq '.\KNet.cpp') -or
        $existing.LastWriteTimeUtc -lt (Get-Item -LiteralPath "$source/$file").LastWriteTimeUtc -or
        $file -match '\\(Mapper|APU|PAD|ROM|DirectDraw)\.cpp$') {
        $commands += "cl /nologo /c /O2 /MT $compileFlags /DWIN32 /D_WINDOWS /D_WIN32_WINNT=$windowsVersion /DNDEBUG /D_MBCS /FI KCompat.h $includeFlags$wolfInclude /Fo`"$obj`" `"$file`""
        $commands += 'if errorlevel 1 set compileFailed=1'
    }
    $objectPaths += '"' + $obj + '"'
}
$resource = Join-Path $objects 'VirtuaNES.res'
$commands += 'if defined compileFailed exit /b 1'
$commands += "rc /i . /i `"$objects`" /fo `"$resource`" VirtuaNES.rc"
$commands += 'if errorlevel 1 exit /b 1'
$exe = Join-Path $output 'VirtuaNES-K.exe'
$response = Join-Path $objects 'link.rsp'
$linkFlags = "/nologo /subsystem:windows /machine:$arch /out:`"$exe`""
$libs = "$zip $wolfLib kernel32.lib user32.lib gdi32.lib comdlg32.lib advapi32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib winmm.lib comctl32.lib imm32.lib $inputLib ddraw.lib dxguid.lib dsound.lib shlwapi.lib ws2_32.lib msimg32.lib"
@($linkFlags, $objectPaths, ('"' + $resource + '"'), $libs) | Set-Content -Encoding Ascii -LiteralPath $response
$commands += "link @`"$response`""
$commands += 'if errorlevel 1 exit /b 1'
$batch = Join-Path $objects 'build.cmd'
$commands | Set-Content -Encoding Ascii -LiteralPath $batch
& cmd.exe /d /c "`"$batch`" 2>&1"
if ($LASTEXITCODE -ne 0) { throw "$Toolchain build failed ($LASTEXITCODE)." }

if (!$KailleraClient) {
    $client = if ($arch -eq 'x64') { 'kailleraclient.dll' } else { 'kailleraclient32.dll' }
    $KailleraClient = "$PSScriptRoot/$client"
    if (!(Test-Path -LiteralPath $KailleraClient)) {
        $KailleraClient = "$PSScriptRoot/release-assets/$arch/kailleraclient.dll"
    }
}
if ($EnglishPlugin -eq "$PSScriptRoot/English.vlp" -and !(Test-Path -LiteralPath $EnglishPlugin)) {
    $EnglishPlugin = "$PSScriptRoot/release-assets/English.vlp"
}
if (Test-Path -LiteralPath $KailleraClient) { Copy-Item -LiteralPath $KailleraClient -Destination "$output/kailleraclient.dll" }
if (Test-Path -LiteralPath $EnglishPlugin) { Copy-Item -LiteralPath $EnglishPlugin -Destination "$output/English.vlp" }
Write-Output $exe
