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
    [string]$OutputDirectory = "$PSScriptRoot/build/$Toolchain",
    [string]$Clang = 'clang.exe',
    [switch]$CryptoTest,
    [string]$Python = 'python'
)

$ErrorActionPreference = 'Stop'
if ($CryptoTest -and !$WolfSSL) { throw 'The crypto test requires -WolfSSL.' }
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
$zlibSource = Join-Path $PSScriptRoot 'third_party/zlib'
if (!(Test-Path -LiteralPath "$zlibSource/zlib.h")) {
    throw 'Initialize the pinned zlib submodule with git submodule update --init third_party/zlib.'
}
$zlibSource = (Resolve-Path -LiteralPath $zlibSource).Path
$include = @('.', 'NES', 'NES/Mapper', 'NES/ApuEX', 'NES/ApuEX/emu2413', 'NES/PadEX', 'zlib', $zlibSource, $objects)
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
$zlibBuild = Join-Path $objects 'zlib'
$zip = if ($Zlib) { '"' + (Resolve-Path -LiteralPath $Zlib).Path + '"' } else { '"' + $zlibBuild + '/zlib.lib"' }
$commands = @('@echo off', "call `"$compiler`" $compilerArg", "cd /d `"$source`"", 'if errorlevel 1 exit /b 1')
if (!$Zlib) {
    $zlibFiles = 'adler32', 'compress', 'crc32', 'deflate', 'gzclose', 'gzlib', 'gzread', 'gzwrite', 'infback', 'inffast', 'inflate', 'inftrees', 'trees', 'uncompr', 'zutil'
    $zlibLib = Join-Path $zlibBuild 'zlib.lib'
    if (!$Incremental -or !(Test-Path -LiteralPath $zlibLib)) {
        New-Item -ItemType Directory -Force -Path $zlibBuild | Out-Null
        $zlibObjects = @()
        foreach ($name in $zlibFiles) {
            $zlibObject = Join-Path $zlibBuild "$name.obj"
            $commands += "cl /nologo /c /O2 /MT /DWIN32 /D_CRT_SECURE_NO_WARNINGS /I `"$zlibSource`" /Fo`"$zlibObject`" `"$zlibSource\$name.c`""
            $commands += 'if errorlevel 1 exit /b 1'
            $zlibObjects += '"' + $zlibObject + '"'
        }
        $commands += "lib /nologo /out:`"$zlibLib`" $($zlibObjects -join ' ')"
        $commands += 'if errorlevel 1 exit /b 1'
    }
}
$wolfLib = ''
$wolfInclude = ''
$windowsVersion = '0x0400'
if ($WolfSSL) {
    $wolfSource = Join-Path $PSScriptRoot 'third_party/wolfssl'
    $curlSource = Join-Path $PSScriptRoot 'third_party/curl'
    if (!(Test-Path -LiteralPath "$wolfSource/CMakeLists.txt") -or !(Test-Path -LiteralPath "$curlSource/CMakeLists.txt")) {
        throw 'Initialize the wolfSSL and curl submodules with git submodule update --init third_party/wolfssl third_party/curl.'
    }
    $cmake = Get-Command cmake.exe -ErrorAction SilentlyContinue
    $cmakePath = if ($cmake) { $cmake.Source } else {
        Join-Path (Split-Path $compiler -Parent) '../../../Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
    }
    $cmakePath = (Resolve-Path -LiteralPath $cmakePath).Path
    $wolfBuild = Join-Path $objects 'wolfssl-build'
    $curlBuild = Join-Path $objects 'curl-build'
    $aesObject = Join-Path $wolfBuild 'aesni.obj'
    $entropyObject = Join-Path $wolfBuild 'wolfentropy.obj'
    $entropySource = "$wolfSource/wolfcrypt/src/wolfentropy.c"
    $entropyHeader = "$PSScriptRoot/third_party/win-entropy.h"
    $wolfLib = "`"$curlBuild/lib/libcurl.lib`" `"$wolfBuild/wolfssl.lib`" `"$aesObject`" `"$entropyObject`" iphlpapi.lib"
    $aesFlags = if ($arch -eq 'x86') { '/arch:IA32 /DWOLFSSL_AESNI' } else { '/DWOLFSSL_AESNI' }
    $aesScript = Join-Path $PSScriptRoot 'third_party/build-aes.ps1'
    if ($arch -eq 'x64') { $wolfLib += " `"$wolfBuild/aesgcm.obj`"" }
    $wolfProcessor = if ($arch -eq 'x64') { 'AMD64' } else { 'x86' }
    $compileFlags += " /DVNK_WOLFSSL /DCURL_STATICLIB $aesFlags"
    $wolfInclude = " /I`"$wolfBuild`" /I`"$wolfSource`" /I`"$curlSource/include`""
    $windowsVersion = '0x0601'
    $i386Gcm = if ($arch -eq 'x86') { '"-DCMAKE_PROJECT_INCLUDE=' + "$PSScriptRoot/third_party/wolf-i386.cmake" + '"' }
    $wolfOptions = @(
        $i386Gcm, '-DCMAKE_SYSTEM_NAME=Windows', "-DCMAKE_SYSTEM_PROCESSOR=$wolfProcessor",
        '-DCMAKE_BUILD_TYPE=Release', "`"-DCMAKE_C_FLAGS=$aesFlags /DCUSTOM_RAND_GENERATE_SEED=WinNetRandomSeed`"", '-DCMAKE_POLICY_DEFAULT_CMP0091=NEW', '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded',
        '-DBUILD_SHARED_LIBS=OFF', '-DWOLFSSL_EXAMPLES=no', '-DWOLFSSL_CRYPT_TESTS=no', '-DWOLFSSL_X86_64_BUILD_ASM=no',
        '-DWOLFSSL_TLS13=yes', '-DWOLFSSL_DTLS=yes', '-DWOLFSSL_DTLS13=yes', '-DWOLFSSL_DTLS_MTU=yes',
        '-DWOLFSSL_TLSV12=no', '-DWOLFSSL_OLD_TLS=no', '-DWOLFSSL_SSLV3=no', '-DWOLFSSL_TLSV10=no',
        '-DWOLFSSL_CURVE25519=yes', '-DWOLFSSL_MLKEM=yes', '-DWOLFSSL_PQC_HYBRIDS=yes',
        '-DWOLFSSL_AESCBC=no', '-DWOLFSSL_ARC4=no', '-DWOLFSSL_DES3=no', '-DWOLFSSL_DSA=no',
        '-DWOLFSSL_AESGCM=yes', '-DWOLFSSL_SHA384=yes', '-DWOLFSSL_CHACHA=yes', '-DWOLFSSL_POLY1305=yes',
        '-DWOLFSSL_KEYGEN=yes', '-DWOLFSSL_CERTGEN=yes', '-DWOLFSSL_OPENSSLEXTRA=yes', '-DWOLFSSL_SESSION_TICKET=yes',
        '-DWOLFSSL_SNI=yes', '-DWOLFSSL_IP_ALT_NAME=yes', '-DWOLFSSL_SYS_CA_CERTS=no'
    ) -join ' '
    $commands += "`"$cmakePath`" -S `"$wolfSource`" -B `"$wolfBuild`" -G `"NMake Makefiles`" $wolfOptions"
    $commands += 'if errorlevel 1 exit /b 1'
    $commands += "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$aesScript`" -WolfSSL `"$wolfSource`" -Output `"$aesObject`" -Architecture $arch -Clang `"$Clang`""
    $commands += 'if errorlevel 1 exit /b 1'
    $commands += "`"$cmakePath`" --build `"$wolfBuild`" --target wolfssl"
    $commands += 'if errorlevel 1 exit /b 1'
    $curlOptions = @(
        '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_POLICY_DEFAULT_CMP0091=NEW', '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded',
        "`"-DCMAKE_PROJECT_INCLUDE=$PSScriptRoot/third_party/curl-win.cmake`"",
        "`"-DWOLFSSL_OPTIONS_DIR=$wolfBuild`"", "`"-DWOLFSSL_INCLUDE_DIR=$wolfSource`"",
        "`"-DWOLFSSL_LIBRARY=$wolfBuild/wolfssl.lib`""
    ) -join ' '
    if ($arch -eq 'x86') { $curlOptions += ' -DCMAKE_C_FLAGS=/arch:IA32' }
    $commands += "`"$cmakePath`" -C `"$PSScriptRoot/third_party/build-curl.cmake`" -S `"$curlSource`" -B `"$curlBuild`" -G `"NMake Makefiles`" $curlOptions"
    $commands += 'if errorlevel 1 exit /b 1'
    $commands += "`"$cmakePath`" --build `"$curlBuild`" --target libcurl_static"
    $commands += 'if errorlevel 1 exit /b 1'
    $commands += "`"$Python`" -B `"$PSScriptRoot/third_party/mkca.py`" `"$objects/rootca.h`" --offline"
    $commands += 'if errorlevel 1 exit /b 1'
    $commands += "cl /nologo /c /O2 /MT $aesFlags $wolfInclude /DHAVE_ENTROPY_MEMUSE /FI`"$wolfBuild/wolfssl/options.h`" /FI`"$entropyHeader`" /Fo`"$entropyObject`" `"$entropySource`""
    $commands += 'if errorlevel 1 exit /b 1'
    if ($CryptoTest) {
        $aesTest = Join-Path $wolfBuild 'aestest.exe'
        $commands += "cl /nologo /O2 /MT $aesFlags $wolfInclude /DVNK_WOLFSSL /Fo`"$wolfBuild/`" /Fe`"$aesTest`" `"$PSScriptRoot/aestest.c`" KEntropy.c $wolfLib ws2_32.lib advapi32.lib"
        $commands += 'if errorlevel 1 exit /b 1'
        $commands += "`"$aesTest`""
        $commands += 'if errorlevel 1 exit /b 1'
        $commands += "`"$aesTest`" --software"
        $commands += 'if errorlevel 1 exit /b 1'
    }
}
$objectPaths = @()
$lastHeader = (Get-ChildItem -LiteralPath $source -Recurse -Filter '*.h' | Measure-Object -Property LastWriteTimeUtc -Maximum).Maximum
foreach ($file in $sources) {
    $obj = Join-Path $objects (($file.Substring(2) -replace '[\\/]', '_') + '.obj')
    $existing = Get-Item -LiteralPath $obj -ErrorAction SilentlyContinue
    if (!$Incremental -or !$existing -or $existing.LastWriteTimeUtc -lt $lastHeader -or
        ($WolfSSL -and $file -in '.\KNet.cpp','.\KEntropy.c','.\KCa.c') -or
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
