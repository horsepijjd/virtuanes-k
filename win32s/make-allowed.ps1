<#
Builds allowed-imports.txt: the functions exported by both the Windows NT 3.1 DLLs (I386\*.DL_ on the
NT 3.1 SDK CD, expanded) and the Win32s 1.25a DLLs (Setup\*.DL_, expanded). In Win32s, KERNEL32, USER32,
GDI32 and ADVAPI32 resolve to W32SCOMB.DLL.
#>
param(
    [Parameter(Mandatory = $true)][string]$NT31,
    [Parameter(Mandatory = $true)][string]$Win32s,
    [string]$Dumpbin = 'C:\MSVC600\VC98\Bin\DUMPBIN.EXE'
)
$ErrorActionPreference = 'Stop'
$env:PATH = 'C:\MSVC600\Common\MSDev98\Bin;C:\MSVC600\VC98\Bin;' + $env:PATH
function Exports([string]$file) {
    $set = @{}
    foreach ($line in & $Dumpbin /nologo /exports $file) {
        if ($line -match '^\s+(\d+)\s+[0-9A-F]+\s+[0-9A-F]{8}\s+(\S+)') { $set[$matches[2]] = $matches[1] }
        elseif ($line -match '^\s+(\d+)\s+[0-9A-F]+\s+(\S+)\s+\(forwarded to') { $set[$matches[2]] = $matches[1] }
    }
    $set
}
$map = [ordered]@{
    kernel32 = 'w32scomb'; user32 = 'w32scomb'; gdi32 = 'w32scomb'; advapi32 = 'w32scomb'
    comdlg32 = 'comdlg32'; shell32 = 'shell32'; winmm = 'winmm'; wsock32 = 'wsock32'; version = 'version'; lz32 = 'lz32'
}
$combined = Exports (Join-Path $Win32s 'w32scomb.dll')
$out = New-Object System.Collections.Generic.List[string]
foreach ($dll in $map.Keys) {
    $nt = Exports (Join-Path $NT31 "$dll.dll")
    $ws = if ($map[$dll] -eq 'w32scomb') { $combined } else { Exports (Join-Path $Win32s "$($map[$dll]).dll") }
    foreach ($name in $nt.Keys) { if ($ws.ContainsKey($name)) { $out.Add("$dll.dll!$name") } }
    if ($dll -eq 'wsock32') {
        # Import libraries may bind Winsock 1.1 by ordinal; the ordinals are fixed by the Winsock 1.1 spec.
        foreach ($name in $nt.Keys) { if ($ws.ContainsKey($name) -and $ws[$name] -eq $nt[$name]) { $out.Add("wsock32.dll!#$($nt[$name])") } }
    }
}
$out | Sort-Object -Unique | Set-Content -Encoding Ascii "$PSScriptRoot/allowed-imports.txt"
Write-Host "$((Get-Content "$PSScriptRoot/allowed-imports.txt").Count) allowed imports"
