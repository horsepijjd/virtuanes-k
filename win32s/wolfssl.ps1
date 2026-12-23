# Builds the pinned wolfSSL with VC6 for the Win32s build: with the options of the regular wolfSSL build (build.ps1 -WolfSSL), the
# single-threaded static C runtime (/ML, like the rest of the program) and without WS2_32.
# Adapted from the ZSNES-N Win32s build (zsnes-n-win32s/win32s/wolfssl.ps1).
# Dot-sourced by build.ps1, which provides Invoke-Checked and $CMake.
function Build-Win32sWolfSSL([string]$Source, [string]$Build, [string]$Deps, [string]$ThirdParty) {
    $settings = $Deps.Replace('\','/') + '/vc6-wolfssl.h'
    $barrier = "$PSScriptRoot/wolf-barrier.h".Replace('\','/')
    Invoke-Checked $CMake @('-C',"$Deps/build-wolfssl.cmake",'-S',$Source,'-B',$Build,'-G','NMake Makefiles',
        '-DCMAKE_SYSTEM_NAME=Windows','-DCMAKE_SYSTEM_PROCESSOR=x86','-DCMAKE_BUILD_TYPE=Release',
        # The VC6 optimizer miscompiles ML-KEM, so build without optimization. The policy keeps CMake from
        # adding its own runtime switch: /ML comes from the flags.
        '-DCMAKE_C_FLAGS_RELEASE=/Od /ML /DNDEBUG',
        "-DCMAKE_PROJECT_INCLUDE=$ThirdParty/wolf-i386.cmake",
        '-DCMAKE_POLICY_DEFAULT_CMP0091=OLD',
        '-DWOLFSSL_SYS_CA_CERTS=no',"-DCMAKE_C_FLAGS=/G5 /FI$settings /FI$barrier /DSendData=wolfSSL_InternalSendData /DCUSTOM_RAND_GENERATE_SEED=WinNetRandomSeed") | Out-Null
    function Convert-LongLong([string]$text) {
        $text = $text -replace '\bunsigned long long\b','unsigned __int64' -replace '\blong long\b','__int64'
        $text -replace '\b(0[xX][0-9a-fA-F]+|\d+)[uU][lL][lL]\b','$1ui64' -replace '\b(0[xX][0-9a-fA-F]+|\d+)[lL][lL]\b','$1i64'
    }
    $override = Join-Path $Build 'vc6'
    $root = (Resolve-Path -LiteralPath $Source).Path
    $sources = @(Get-ChildItem -LiteralPath "$root\wolfssl" -Recurse -Filter *.h) + @(Get-ChildItem -LiteralPath "$root\src" -Filter *.c)
    foreach ($file in $sources) {
        $text = [IO.File]::ReadAllText($file.FullName)
        $converted = Convert-LongLong $text
        if ($converted -ne $text) {
            $target = Join-Path $override $file.FullName.Substring($root.Length + 1)
            New-Item -ItemType Directory -Path (Split-Path $target) -Force | Out-Null
            [IO.File]::WriteAllText($target, $converted)
        }
    }
    $aes = Join-Path $Build 'aes-i386.c'
    if (!(Test-Path -LiteralPath $aes)) { throw 'The adapted wolfSSL AES source is missing.' }
    [IO.File]::WriteAllText($aes, (Convert-LongLong ([IO.File]::ReadAllText($aes))))
    $flags = Join-Path $Build 'CMakeFiles/wolfssl.dir/flags.make'
    $text = [IO.File]::ReadAllText($flags)
    if ($text -notmatch '(?m)^C_FLAGS = -Wall ' -or $text -notmatch '(?m)^C_INCLUDES = ') {
        throw 'The wolfSSL CMake flags changed. Review the VC6 adaptation.'
    }
    $text = $text -replace '(?m)^C_FLAGS = -Wall ','C_FLAGS = ' -replace '(?m) -MD\s*$',' ' -replace '(?m)^C_INCLUDES = ',"C_INCLUDES = -I$override "
    [IO.File]::WriteAllText($flags, $text)
    Invoke-Checked $CMake @('--build',$Build,'--target','wolfssl')

    # The library is built without optimization because VC6 miscompiles ML-KEM (and its /O2 SHA-512
    # is pathologically slow). That makes a TLS handshake on a 1990s-speed machine take longer than
    # the 8 s netplay setup limit (KNet.cpp setupTimeout), so the public-key math, hashes and ciphers used by the handshake and the
    # records are compiled again with /O2 and the library is rebuilt from the objects. kdf.c (the TLS 1.3
    # key schedule) stays /Od: at /O2, VC6 breaks it and encrypted netplay times out (found by bisection
    # with win32s/test/test-local-pad.ps1 -SecureNetplay All).
    $fast = 'wolfcrypt/src/sp_int.c', 'wolfcrypt/src/ecc.c', 'wolfcrypt/src/curve25519.c', 'wolfcrypt/src/fe_operations.c',
            'wolfcrypt/src/sha256.c', 'wolfcrypt/src/sha.c', 'wolfcrypt/src/hmac.c', 'wolfcrypt/src/hash.c',
            'wolfcrypt/src/chacha.c', 'wolfcrypt/src/poly1305.c', 'wolfcrypt/src/chacha20_poly1305.c', 'wolfcrypt/src/random.c',
            'wolfcrypt/src/wolfmath.c', 'wolfcrypt/src/integer.c'
    $flagsText = [IO.File]::ReadAllText($flags)
    $defines = ([regex]::Match($flagsText, '(?m)^C_DEFINES = (.*)$')).Groups[1].Value.Trim()
    $includes = ([regex]::Match($flagsText, '(?m)^C_INCLUDES = (.*)$')).Groups[1].Value.Trim()
    $cflags = ([regex]::Match($flagsText, '(?m)^C_FLAGS = (.*)$')).Groups[1].Value.Trim() -replace '/Od', '/O2'
    $objDir = Join-Path $Build 'CMakeFiles/wolfssl.dir'
    foreach ($s in $fast) {
        $o = Join-Path $objDir (($s -replace '/', '\') + '.obj')
        if (!(Test-Path -LiteralPath $o)) { throw "wolfSSL object $o is missing" }
        $rsp = Join-Path $Build 'fast.rsp'
        Set-Content -Encoding Ascii -LiteralPath $rsp "/nologo /c $cflags $defines $includes /Fo`"$o`" `"$root\$($s -replace '/', '\')`""
        Invoke-Checked cl @("@$rsp")
    }
    $objs = Get-ChildItem -LiteralPath $objDir -Recurse -Filter *.obj | ForEach-Object { '"' + $_.FullName + '"' }
    $rsp = Join-Path $Build 'lib.rsp'
    Set-Content -Encoding Ascii -LiteralPath $rsp (@('/nologo', ('/out:"' + (Join-Path $Build 'wolfssl.lib') + '"')) + $objs)
    Invoke-Checked lib @("@$rsp")
}
