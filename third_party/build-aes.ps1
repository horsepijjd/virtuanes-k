# Assemble wolfSSL's AES-NI entry points without changing the C target ISA.
param(
    [Parameter(Mandatory)][string]$WolfSSL,
    [Parameter(Mandatory)][string]$Output,
    [ValidateSet('x86','x64')][string]$Architecture = 'x86',
    [string]$Clang = 'clang.exe'
)
$ErrorActionPreference = 'Stop'
$source = Join-Path $WolfSSL 'wolfcrypt/src'
if ($Architecture -eq 'x64') {
    $gcm = Join-Path (Split-Path -Parent $Output) 'aesgcm.obj'
    & ml64.exe /nologo /c "/Fo$gcm" "$source/aes_gcm_asm.asm"
    if ($LASTEXITCODE -ne 0) { throw 'wolfSSL AES-GCM assembly failed.' }
    & ml64.exe /nologo /c "/Fo$Output" "$source/aes_x86_64_asm.asm"
} else {
    if ($Clang -eq 'clang.exe' -and !(Get-Command $Clang -ErrorAction SilentlyContinue)) {
        $Clang = Join-Path $env:ProgramFiles 'LLVM/bin/clang.exe'
        if (!(Test-Path -LiteralPath $Clang)) { throw 'Install LLVM Clang or supply -Clang for the x86 wolfSSL build.' }
    }
    # MSVC's 32-bit C ABI puts a leading underscore on external symbols.
    $symbols = Select-String -LiteralPath "$source/aes_asm.S" -Pattern '^\.globl (AES_\w+)$'
    $aliases = foreach ($match in $symbols) {
        $symbol = $match.Matches[0].Groups[1].Value
        "-D$symbol=_$symbol"
    }
    # This assembly needs the x86 definitions and no Windows SDK headers.
    & $Clang --target=i686-pc-windows-msvc -U_WIN32 -U_MSC_VER -DWOLFSSL_X86_BUILD @aliases "-I$WolfSSL" -c "$source/aes_asm.S" -o $Output
}
if ($LASTEXITCODE -ne 0) { throw "wolfSSL $Architecture AES-NI assembly failed ($LASTEXITCODE)." }
