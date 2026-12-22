<#
Runs two harness instances (and a local test server) on this host. Usage:
  tests\run-pair.ps1 -Mode server|p2p [-Frames 600] [-Conn 2] [-OldDll path] [-Resize 320x240]
-OldDll replaces the DLL of the second player (interoperability: the n02 kailleraclient.dll).
-Dll1 replaces the DLL of the first player.
#>
param([string]$Mode = 'server', [int]$Frames = 600, [int]$Conn = 2, [string]$OldDll = '', [string]$Resize = '',
      [int]$Burst = 0, [string]$Strict2 = '1', [int]$Delay = 1, [switch]$NoServer, [switch]$Debug, [string]$Dll1 = '')
$ErrorActionPreference = 'Stop'
$out = (Resolve-Path (Join-Path $PSScriptRoot '..\out')).Path
Get-Process kaillera-test, ktestserver -ErrorAction SilentlyContinue | Stop-Process -Force
foreach ($p in 'p1', 'p2') {
    New-Item -ItemType Directory -Force "$out\$p\shots" | Out-Null
    Remove-Item "$out\$p\shots\*", "$out\$p\out.log", "$out\$p\*.ini", "$out\$p\*.log" -ErrorAction SilentlyContinue
    Copy-Item "$out\kailleraclient.dll", "$out\kaillera-test.exe" "$out\$p" -Force
}
if ($Debug) { foreach ($p in 'p1','p2') { Set-Content -Encoding Ascii "$out\$p\kailleraclient.ini" "[Settings]`r`nDebug=1" } }
if ($OldDll) { Copy-Item $OldDll "$out\p2\kailleraclient.dll" -Force }
if ($Dll1) { Copy-Item $Dll1 "$out\p1\kailleraclient.dll" -Force }
if ($Mode -eq 'server' -and -not $NoServer) {
    Start-Process "$out\ktestserver.exe" -ArgumentList "27888 $Delay" -RedirectStandardOutput "$out\server.log" -WindowStyle Hidden | Out-Null
    Start-Sleep 1
}
$rs = if ($Resize) { "--resize $Resize" } else { '' }
if ($Mode -eq 'server') {
    $a1 = "--role create --nick Alice --players 2 --frames $Frames --conn $Conn --chat hello_from_Alice --shots shots --burst $Burst $rs"
    $a2 = "--role join --nick Bob --frames $Frames --conn $Conn --chat hello_from_Bob --shots shots --burst $Burst $rs"
} else {
    $a1 = "--mode p2p --role host --nick Alice --frames $Frames --chat hello_from_Alice --shots shots --burst $Burst $rs --port 27999"
    $a2 = "--mode p2p --role guest --nick Bob --addr 127.0.0.1:27999 --frames $Frames --chat hello_from_Bob --shots shots --burst $Burst $rs"
}
if ($Strict2 -eq '0') { $a2 += ' --strict 0' }
$p1 = Start-Process "$out\p1\kaillera-test.exe" -ArgumentList $a1 -WorkingDirectory "$out\p1" -RedirectStandardOutput "$out\p1\out.log" -PassThru -WindowStyle Hidden
Start-Sleep 2
$p2 = Start-Process "$out\p2\kaillera-test.exe" -ArgumentList $a2 -WorkingDirectory "$out\p2" -RedirectStandardOutput "$out\p2\out.log" -PassThru -WindowStyle Hidden
$deadline = (Get-Date).AddSeconds(120)
while ((-not $p1.HasExited -or -not $p2.HasExited) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 300 }
foreach ($p in $p1, $p2) { if (-not $p.HasExited) { Write-Host "TIMEOUT: killing $($p.Id)"; $p.Kill() } }
"--- player 1 (exit $($p1.ExitCode))"; Get-Content "$out\p1\out.log"
"--- player 2 (exit $($p2.ExitCode))"; Get-Content "$out\p2\out.log"
if ($Mode -eq 'server' -and (Test-Path "$out\server.log")) { "--- server"; Get-Content "$out\server.log" | Select-Object -Last 12 }
Get-Process ktestserver -ErrorAction SilentlyContinue | Stop-Process -Force
foreach ($p in 'p1', 'p2') { & powershell -File "$PSScriptRoot\bmp2png.ps1" "$out\$p\shots" }
