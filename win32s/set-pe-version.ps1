<#
Sets the operating system and subsystem version fields of a PE image to 3.10. The VC6 linker
refuses /SUBSYSTEM:WINDOWS,3.10, and Windows NT 3.1 does not run images that ask for 4.0.
Also recomputes nothing else: the checksum stays 0 as the linker leaves it for EXEs and DLLs.
#>
param([Parameter(Mandatory = $true)][string[]]$Path, [int]$Major = 3, [int]$Minor = 10)
$ErrorActionPreference = 'Stop'
foreach ($file in $Path) {
    $bytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $file).Path)
    $pe = [BitConverter]::ToInt32($bytes, 0x3C)
    if ([BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550) { throw "$file is not a PE image" }
    $opt = $pe + 24
    if ([BitConverter]::ToUInt16($bytes, $opt) -ne 0x10B) { throw "$file is not PE32" }
    foreach ($offset in 40, 48) {   # MajorOperatingSystemVersion, MajorSubsystemVersion
        $bytes[$opt + $offset] = [byte]$Major; $bytes[$opt + $offset + 1] = 0
        $bytes[$opt + $offset + 2] = [byte]$Minor; $bytes[$opt + $offset + 3] = 0
    }
    [IO.File]::WriteAllBytes((Resolve-Path -LiteralPath $file).Path, $bytes)
}
