<#
Prepares a PE image linked by Visual C++ 6.0 for Win32s 1.25a and Windows NT 3.1:
 * operating system and subsystem version 3.10 (the VC6 linker refuses /SUBSYSTEM:WINDOWS,3.10;
   NT 3.1 does not run images that ask for 4.0);
 * the sections holding the import directory and the import address table become writable.
   VC6 puts them in the read-only .rdata section; Win32s 1.25a fills the import address table in
   place and rejects such images ("Unexpected DOS error: 21" from Program Manager, i.e. WinExec
   error 21). The NT 3.1 SDK linker put them in a writable .idata section.
The checksum stays 0 as the linker leaves it.
#>
param([Parameter(Mandatory = $true)][string[]]$Path, [int]$Major = 3, [int]$Minor = 10)
$ErrorActionPreference = 'Stop'
foreach ($file in $Path) {
    $full = (Resolve-Path -LiteralPath $file).Path
    $bytes = [IO.File]::ReadAllBytes($full)
    $pe = [BitConverter]::ToInt32($bytes, 0x3C)
    if ([BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550) { throw "$file is not a PE image" }
    $opt = $pe + 24
    if ([BitConverter]::ToUInt16($bytes, $opt) -ne 0x10B) { throw "$file is not PE32" }
    foreach ($offset in 40, 48) {   # MajorOperatingSystemVersion, MajorSubsystemVersion
        $bytes[$opt + $offset] = [byte]$Major; $bytes[$opt + $offset + 1] = 0
        $bytes[$opt + $offset + 2] = [byte]$Minor; $bytes[$opt + $offset + 3] = 0
    }
    $sections = [BitConverter]::ToUInt16($bytes, $pe + 6)
    $optSize = [BitConverter]::ToUInt16($bytes, $pe + 20)
    $rvas = @([BitConverter]::ToUInt32($bytes, $opt + 96 + 8), [BitConverter]::ToUInt32($bytes, $opt + 96 + 12 * 8)) | Where-Object { $_ }
    for ($s = 0; $s -lt $sections; $s++) {
        $h = $opt + $optSize + $s * 40
        $va = [BitConverter]::ToUInt32($bytes, $h + 12)
        $size = [Math]::Max([BitConverter]::ToUInt32($bytes, $h + 8), [BitConverter]::ToUInt32($bytes, $h + 16))
        foreach ($rva in $rvas) {
            if ($rva -ge $va -and $rva -lt $va + $size) { $bytes[$h + 39] = $bytes[$h + 39] -bor 0x80 }   # IMAGE_SCN_MEM_WRITE
        }
    }
    [IO.File]::WriteAllBytes($full, $bytes)
}
