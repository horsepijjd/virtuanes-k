<#
Generates shims.asm from imports.txt and assembles it into shims.obj (COFF, x86).
Every listed import gets an __imp__<name>@<n> pointer and a _<name>@<n> jump thunk, so neither the
EXE nor the DLLs reference the import libraries for these functions.
#>
param(
    [string]$Spec = "$PSScriptRoot/imports.txt",
    [Parameter(Mandatory = $true)][string]$Output,
    [string]$Assembler = 'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Tools\MSVC\14.29.30133\bin\Hostx86\x86\ml.exe',
    [string[]]$Only = @()   # restrict to these DLLs (e.g. kernel32,user32 for a DLL that needs only the CRT shims)
)
$ErrorActionPreference = 'Stop'
$asm = New-Object System.Collections.Generic.List[string]
$data = New-Object System.Collections.Generic.List[string]
$code = New-Object System.Collections.Generic.List[string]
$asm.Add('.386'); $asm.Add('.model flat'); $asm.Add('option casemap:none')
$asm.Add('EXTERN _W32sResolve@16:PROC')
$dlls = @{}
foreach ($raw in Get-Content -LiteralPath $Spec) {
    $line = ($raw -replace '#.*$', '').Trim()
    if (!$line) { continue }
    $f = $line -split '\s+'
    $dll = $f[0]; $name = $f[1]; $bytes = [int]$f[2]; $mode = $f[3]; $missing = if ($f.Count -gt 4) { $f[4] } else { '' }
    if ($Only.Count -and $Only -notcontains $dll) { continue }
    $imp = "__imp__$name@$bytes"
    $asm.Add("PUBLIC $imp"); $asm.Add("PUBLIC _$name@$bytes")
    if ($mode -eq 'own' -or ($mode -eq 'dyn' -and $missing -eq 'fallback')) { $asm.Add("EXTERN _W32s_$name@${bytes}:PROC") }
    if ($mode -eq 'own') {
        $data.Add("$imp DD _W32s_$name@$bytes")
    } else {
        $dlls[$dll] = 1
        $data.Add("$imp DD stub_$name")
        $data.Add("n_$name DB `"$name`",0")
        $target = if ($missing -eq 'fallback') { "_W32s_$name@$bytes" } else { "fail_$name" }
        $code.Add("stub_${name}:")
        $code.Add("  push OFFSET n_$name"); $code.Add("  push OFFSET d_$dll"); $code.Add("  push OFFSET $target"); $code.Add("  push OFFSET $imp")
        $code.Add('  call _W32sResolve@16'); $code.Add('  jmp eax')
        if ($missing -ne 'fallback') {
            $value = [int64]0
            if ($missing -match '^0x') { $value = [Convert]::ToInt64($missing.Substring(2), 16) } else { $value = [int64]$missing }
            $code.Add("fail_${name}:"); $code.Add("  mov eax, $($value -band 0xFFFFFFFF)")
            $code.Add($(if ($bytes) { "  ret $bytes" } else { '  ret' }))
        }
    }
    $code.Add("_$name@${bytes}:"); $code.Add("  jmp DWORD PTR [$imp]")
}
foreach ($dll in $dlls.Keys) { $data.Add("d_$dll DB `"$($dll.ToUpperInvariant()).DLL`",0") }
$asm.Add('.data'); $asm.AddRange($data); $asm.Add('.code'); $asm.AddRange($code); $asm.Add('END')
$source = [IO.Path]::ChangeExtension($Output, '.asm')
$asm | Set-Content -Encoding Ascii -LiteralPath $source
& $Assembler /nologo /c /coff "/Fo$Output" $source | Write-Host
if ($LASTEXITCODE) { throw 'ml failed' }
