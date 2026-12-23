# Encrypted netplay: host = x64 wolfSSL VirtuaNES-K on this machine, guest = Win32s build in the NT 3.1 VM (QMP 4462).
param([int]$Port = 47021, [string]$Out = 'C:\Users\john\work\vnkwolf\nt-out', [ValidateSet(0,1,2)][int]$Mode = 2, [switch]$Udp, [switch]$KeepVM,
      [int]$BootWait = 85, [string]$HostDir = 'C:\Users\john\work\vnkwolf\x64')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
. C:\Users\john\work\vt.ps1
$env:QMP_PORT = 4462
. C:\Users\john\work\vm\qm.ps1
New-Item -ItemType Directory -Force $Out | Out-Null
$repo = 'C:\Users\john\Documents\github\virtuanes-k'
$xfer = 'C:\Users\john\work\vnkwolf\xfer-nt'
if (Test-Path $xfer) { Remove-Item $xfer -Recurse -Force }
$x = "$xfer\VNK"
New-Item -ItemType Directory -Force $x | Out-Null
Copy-Item "$repo\build\win32s\VNESK.EXE", "$repo\build\win32s\English.vlp", "$repo\build\win32s\W32AUTO.EXE" $x -Force
Copy-Item C:\Users\john\work\dbx\host\VNK\MARIO.NES $x -Force
Set-Content "$x\VNESK.INI" @('[Win32s]', 'Trace=1', '[Netplay]', 'RecnetHostNum=1', "RecentHost00=10.0.2.2:$Port") -Encoding Ascii
$auto = @('run d:\vnk\vnesk.exe d:\vnk\mario.nes', 'wait 8000', 'window VirtuaNES', 'cmd 0x80D0', 'wait 4000', 'dialog VirtuaNES-K Netplay',
  'radio 8100 8102 8102', 'wait 500')
if ($Udp) { $auto += 'select 8155 1', 'wait 500' }
$auto += 'click 8148', 'wait 500', "select 8145 $Mode", 'wait 500', 'read 8106', 'read 8145', 'ok', 'wait 3000', 'read 8115', 'wait 10000', 'read 8115', 'read 8160', 'wait 20000', 'read 8115', 'read 8160', 'run notepad.exe d:\vnk\vnesk.log', 'wait 90000', 'quit'
Set-Content "$x\AUTO.TXT" -Encoding Ascii $auto

$h = 'C:\Users\john\work\vnkwolf\hostplayer'
if (Test-Path $h) { Remove-Item $h -Recurse -Force }
New-Item -ItemType Directory -Force $h | Out-Null
Copy-Item "$HostDir\VirtuaNES-K.exe", "$HostDir\English.vlp" $h -Force
Copy-Item C:\Users\john\work\dbx\host\VNK\MARIO.NES "$h\mario.nes" -Force
Set-Content "$h\VirtuaNES.ini" -Encoding Ascii @('[General]', 'DoubleExecute=0', '[Emulation]', 'Background=1', '[Netplay]', "RecentPort00=$Port")
$hp = Start-Process "$h\VirtuaNES-K.exe" -WorkingDirectory $h -ArgumentList "`"$h\mario.nes`"" -PassThru
function WaitFor($what, [scriptblock]$test, [int]$seconds = 60) {
  $t0 = Get-Date
  while (((Get-Date) - $t0).TotalSeconds -lt $seconds) { $r = & $test; if ($r) { return $r }; Start-Sleep -Milliseconds 500 }
  throw "timed out: $what"
}
$main = WaitFor 'host main window' { $w = [VirtuaTest]::Find($hp.Id, 'VirtuaNES-K 0.97.2 - mario'); if ($w -ne [IntPtr]::Zero) { $w } }
Start-Sleep 1
[VirtuaTest]::Command($main, 0x80d0)
$dlg = WaitFor 'host netplay dialog' { $w = [VirtuaTest]::Find($hp.Id, 'VirtuaNES-K Netplay'); if ($w -ne [IntPtr]::Zero) { $w } }
[VirtuaTest]::SetText($dlg, 8105, "$Port")
if ($Udp) { [VirtuaTest]::ChooseCombo($dlg, 8155, 1) }
[VirtuaTest]::ChooseCombo($dlg, 8145, $Mode)
Start-Sleep 1
"host encryption combo now: " + [VirtuaTest]::Read($dlg, 8145)
[VirtuaTest]::Command($dlg, 1)
WaitFor 'host listening' { [VirtuaTest]::Read($dlg, 8115) -match 'Waiting' } | Out-Null
"host: " + [VirtuaTest]::Read($dlg, 8115)

& C:\Users\john\work\vnkwolf\nt-start.ps1 -Xfer $xfer
Start-Sleep $BootWait
Q-Shot "$Out\g0-desktop.png"
Q-Type '{alt-f}'; Start-Sleep 1; Q-Type 'r'; Start-Sleep 2
Q-Type 'd:\vnk\w32auto.exe d:\vnk\auto.txt{ret}'
$t0 = Get-Date
try {
  for ($k = 0; $k -lt 14; $k++) { Start-Sleep 3; Q-Shot "$Out\step$k.png" }
  WaitFor 'guest to join' { [VirtuaTest]::Read($dlg, 8115) -match '2 players' } 120 | Out-Null
  "host: " + [VirtuaTest]::Read($dlg, 8115) + "  (joined $([int]((Get-Date)-$t0).TotalSeconds) s after the script started)"
  "host connection: " + [VirtuaTest]::Read($dlg, 8160)
  Q-Shot "$Out\g1-joined.png"
  [VirtuaTest]::Command($dlg, 1)
  Start-Sleep 15
  Q-Shot "$Out\g2-playing.png"
  & C:\Users\john\work\shot.ps1 -ProcessId $hp.Id -Out "$Out\h2-playing.png" | Out-Null
  Start-Sleep 10
  Q-Shot "$Out\g3-playing.png"
  & C:\Users\john\work\shot.ps1 -ProcessId $hp.Id -Out "$Out\h3-playing.png" | Out-Null
  Start-Sleep 50
  Q-Type '{ctrl-end}'; Start-Sleep 2; Q-Shot "$Out\g4-log.png"; Q-Type '{ctrl-home}'; Start-Sleep 1; Q-Type '{alt-s}'; Start-Sleep 1; Q-Type 'f'; Start-Sleep 2; Q-Type 'handshake starts{ret}'; Start-Sleep 3; Q-Type '{esc}'; Start-Sleep 1; Q-Type '{down}{down}{down}{down}{down}{down}{down}{down}{down}{down}'; Start-Sleep 1; Q-Shot "$Out\g5-log.png"
  'netplay running'
} catch {
  "error: $_"
  Q-Shot "$Out\gerr.png"
  "host status: " + [VirtuaTest]::Read($dlg, 8115)
  Start-Sleep 60
  Q-Shot "$Out\gerr-log.png"
} finally {
  if (!$KeepVM) { Q-Quit }
  if (!$hp.HasExited) { $hp.Kill() }
}



