# Runs a W32AUTO script in WfW 3.11 under DOSBox-X and saves a screenshot at every "shot <name>".
param([Parameter(Mandatory=$true)][string[]]$Script, [string]$OutDir = 'C:\Users\john\work\dbx\shots', [int]$Timeout = 300,
      [switch]$Fresh, [switch]$Keep, [string]$Mode, [string[]]$Pre = @(), [string]$Mapper = '', [int]$Width = 0, [int]$Height = 0, [int]$Depth = 0)
$d = 'C:\Users\john\work\dbx'
New-Item -ItemType Directory -Force $OutDir | Out-Null
Copy-Item C:\Users\john\Documents\github\virtuanes-k\build\win32s\W32AUTO.EXE "$d\host\" -Force
Set-Content -Encoding Ascii "$d\host\AUTO.TXT" $Script
Remove-Item "$d\host\AUTO.LOG" -ErrorAction SilentlyContinue
$args2 = @{ Program = 'd:\w32auto.exe d:\auto.txt'; Wait = 1; Shot = "$OutDir\start.png"; Keep = $true; Fresh = $Fresh; Pre = $Pre; Mapper = $Mapper; Width = $Width; Height = $Height; Depth = $Depth }
& C:\Users\john\work\dbxrun.ps1 @args2 | Out-Null
$p = Get-Process -Id (Get-Content "$d\dbx.pid")
$seen = 0
$start = Get-Date
while (((Get-Date) - $start).TotalSeconds -lt $Timeout) {
    Start-Sleep -Milliseconds 500
    if (!(Test-Path "$d\host\AUTO.LOG")) { continue }
    $lines = @(Get-Content "$d\host\AUTO.LOG")
    for ($i = $seen; $i -lt $lines.Count; $i++) {
        $line = $lines[$i]
        Write-Output $line
        if ($line -match '^\d+ shot (\S+)') { Start-Sleep -Milliseconds 800; & C:\Users\john\work\shot.ps1 -ProcessId $p.Id -Out "$OutDir\$($matches[1]).png" | Out-Null }
    }
    $seen = $lines.Count
    if ($lines -match ' done ') { break }
}
if (!$Keep) { $p.Kill() }
