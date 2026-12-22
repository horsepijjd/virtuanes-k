<#
Interoperability with the n02 v0.18 kailleraclient.dll (virtuanes-k\release-assets\x86): one harness uses this
DLL (automated through its dialogs), the other the n02 DLL, driven with fceuxk's n02_ui.ps1 (posted mouse
messages + the kvirt virtual mouse; build it with fceuxk\tests\fceuxk\realdll\build_tools.ps1 -OutDir out\tools).
  tests\run-interop.ps1 -Mode p2p|server -N02 host|guest   (p2p: n02 hosts or joins; server: n02 creates or joins)
#>
param([string]$Mode = 'p2p', [string]$N02 = 'guest', [int]$Frames = 900,
      [string]$OldDll = "$PSScriptRoot\..\..\..\release-assets\x86\kailleraclient.dll",
      [string]$Ui = 'C:\Users\john\Documents\github\fceuxk\tests\fceuxk\realdll\n02_ui.ps1')
$ErrorActionPreference = 'Stop'
$out = (Resolve-Path (Join-Path $PSScriptRoot '..\out')).Path
Get-Process kaillera-test, ktestserver -ErrorAction SilentlyContinue | Stop-Process -Force
foreach ($p in 'p1', 'p2') {
    New-Item -ItemType Directory -Force "$out\$p\shots" | Out-Null
    Remove-Item "$out\$p\shots\*", "$out\$p\out.log", "$out\$p\*.ini", "$out\$p\*.log" -ErrorAction SilentlyContinue
    Copy-Item "$out\kailleraclient.dll", "$out\kaillera-test.exe" "$out\$p" -Force
}
# p1 = this DLL, p2 = n02
Copy-Item $OldDll "$out\p2\kailleraclient.dll" -Force
Copy-Item "$out\tools\kvirt32.dll" "$out\p2" -Force
$p2p = $Mode -eq 'p2p'
Set-Content -Encoding Ascii "$out\p2\n02.ini" @('[license]', 'accepted=1', '[kaillera]', 'ip=127.0.0.1:27888', 'connection=2',
    'servers_ip_count=1', 'servers_ip0=127.0.0.1:27888', 'servers_name_count=1', 'servers_name0=Local', 'nick=N02',
    '[transport]', $(if ($p2p) { 'active=n02.p2p' } else { 'active=n02.kaillera' }), '[p2p]', 'nick=N02', 'ip=127.0.0.1:27999', 'port=27999', 'ips_count=0', 'names_count=0')
if (-not $p2p) {
    Start-Process "$out\ktestserver.exe" -ArgumentList '27888 1' -RedirectStandardOutput "$out\server.log" -WindowStyle Hidden | Out-Null
    Start-Sleep 1
}
# n02 v0.18 repeats a player's first value for about 60 calls: compare the counters after 80 frames.
$common = "--frames $Frames --games 0 --skip 80 --chat hello_from_"
if ($p2p) {
    $mine = if ($N02 -eq 'guest') { "--mode p2p --role host --port 27999" } else { "--mode p2p --role guest --addr 127.0.0.1:27999" }
} else {
    $mine = if ($N02 -eq 'guest') { "--role create --players 2" } else { "--role join" }
}
function Ui([string]$cmd, [string]$title, [string]$a = '', [string]$b = '', [string]$c = '') { & $Ui $cmd $n02.Id $title $a $b $c | Out-Null }
function Wait-UiWindow([string]$re, [int]$sec = 30) {
    $end = (Get-Date).AddSeconds($sec)
    while ((Get-Date) -lt $end) { if (& $Ui list $n02.Id 2>$null | Where-Object { $_ -match "'$re" }) { return $true }; Start-Sleep -Milliseconds 300 }
    "n02 window '$re' not found"; & $Ui list $n02.Id
    return $false
}
function Start-Mine { Start-Process "$out\p1\kaillera-test.exe" -ArgumentList "$mine --nick W32s $common`W32s --shots shots" -WorkingDirectory "$out\p1" -RedirectStandardOutput "$out\p1\out.log" -PassThru -WindowStyle Hidden }
$n02 = Start-Process "$out\p2\kaillera-test.exe" -ArgumentList "--mode external --kvirt kvirt32.dll $common`N02" -WorkingDirectory "$out\p2" -RedirectStandardOutput "$out\p2\out.log" -PassThru
$room = '^(P2P|Connected to|Test Game)'
$main = if ($p2p) { 'n02.p2p' } else { 'n02.kaillera' }
if (Wait-UiWindow 'License' 4) { Start-Sleep -Milliseconds 600; Ui click 'License' 422 326 }
[void](Wait-UiWindow $main 20)
Start-Sleep 1
$p1 = $null
if ($p2p -and $N02 -eq 'guest') {
    $p1 = Start-Mine
    Start-Sleep 4                                   # my host is listening (it also picked the game)
    Ui click $main 422 118                          # Connect to [p2p] ip=
    [void](Wait-UiWindow '(Connected to|Test Game)' 20)
    Start-Sleep 3
    Ui click $room 404 46                           # ready
} elseif ($p2p) {
    Ui click $main 514 118                          # Host on [p2p] port=
    [void](Wait-UiWindow '(P2P|Connected to)' 15)
    Start-Sleep 1
    $p1 = Start-Mine
    [void](Wait-UiWindow 'Connected to' 30)
    Start-Sleep 2
    Ui click $room 480 118                          # select game
    if (Wait-UiWindow 'Select game' 10) { Start-Sleep -Milliseconds 500; Ui click 'Select game' 486 398 }
    Start-Sleep 3
    Ui click $room 404 46                           # ready (my guest clicks Ready once the game is known)
} elseif ($N02 -eq 'guest') {
    Ui click $main 364 118                          # connect
    [void](Wait-UiWindow 'Connected' 20)
    $p1 = Start-Mine                                # creates the room, starts when n02 is in it
    Start-Sleep 9
    Ui click 'Connected' 100 437 double             # join the first room
} else {
    Ui click $main 364 118
    [void](Wait-UiWindow 'Connected' 20)
    Start-Sleep 1
    Ui click 'Connected' 501 385                    # new game
    if (Wait-UiWindow 'Select game' 10) { Start-Sleep -Milliseconds 500; Ui click 'Select game' 486 398 }
    Start-Sleep 1
    $p1 = Start-Mine                                # joins the first room
    Start-Sleep 10
    Ui click 'Connected' 449 380                    # start
}
$deadline = (Get-Date).AddSeconds(90)
while (-not $p1.HasExited -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 300 }
Start-Sleep 3
& 'C:\Users\john\Documents\github\fceuxk\tests\fceuxk\realdll\window_shot.ps1' $n02.Id '.' "$out\p2\shots\n02-window.png" 2>$null | Out-Null
foreach ($p in $p1, $n02) { if ($p -and -not $p.HasExited) { $p.Kill() } }
"--- this DLL (p1)"; Get-Content "$out\p1\out.log"
"--- n02 v0.18 (p2)"; Get-Content "$out\p2\out.log"
if (-not $p2p) { "--- server"; Get-Content "$out\server.log" | Select-Object -Last 10 }
Get-Process ktestserver -ErrorAction SilentlyContinue | Stop-Process -Force
& powershell -File "$PSScriptRoot\bmp2png.ps1" "$out\p1\shots"
