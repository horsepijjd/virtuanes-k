# Netplay between the host (x64 VirtuaNES-K, hosting) and the NT 3.1 test VM (Win32s build, joining
# 10.0.2.2:<port> over QEMU user networking). Screenshots go to $Out.
param([int]$Port = 47001, [string]$Out = 'C:\Users\john\work\net\nt31', [switch]$KeepVM, [int]$BootWait = 85, [switch]$Udp)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
. C:\Users\john\work\vt.ps1
$env:QMP_PORT = 4462
. C:\Users\john\work\vm\qm.ps1
New-Item -ItemType Directory -Force $Out | Out-Null
$repo = 'C:\Users\john\Documents\github\virtuanes-k'

# Guest files on the vvfat transfer drive (D:).
$x = 'C:\Users\john\work\xfer\VNK'
New-Item -ItemType Directory -Force $x | Out-Null
Copy-Item "$repo\build\win32s\VNESK.EXE", "$repo\build\win32s\English.vlp", "$repo\build\win32s\W32AUTO.EXE" $x -Force
Copy-Item C:\Users\john\work\dbx\host\VNK\MARIO.NES $x -Force
Set-Content "$x\VNESK.INI" @('[Win32s]', 'Trace=1', '[Netplay]', 'RecnetHostNum=1', "RecentHost00=10.0.2.2:$Port") -Encoding Ascii
Set-Content "$x\AUTO.TXT" -Encoding Ascii @(
  'run d:\vnk\vnesk.exe d:\vnk\mario.nes', 'wait 8000', 'window VirtuaNES', 'cmd 0x80D0', 'wait 4000', 'dialog VirtuaNES-K Netplay',
  'radio 8100 8102 8102', 'wait 500', $(if ($Udp) { 'select 8155 1' } else { 'log tcp' }), 'wait 500', 'read 8106', 'wait 500', 'ok', 'wait 3000', 'read 8115', 'wait 8000', 'read 8115', 'wait 15000', 'read 8115', $(if ($Udp) { 'run notepad.exe d:\vnk\vnesk.log' } else { 'log' }), 'wait 90000', 'quit')

# Host player.
$h = 'C:\Users\john\work\net\hostplayer'
New-Item -ItemType Directory -Force $h | Out-Null
Copy-Item C:\Users\john\work\tb\x64\VirtuaNES-K.exe, C:\Users\john\work\tb\x64\English.vlp $h -Force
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
[VirtuaTest]::Command($dlg, 1)
WaitFor 'host listening' { [VirtuaTest]::Read($dlg, 8115) -match 'Waiting' } | Out-Null
"host: " + [VirtuaTest]::Read($dlg, 8115)

# Guest.
& C:\Users\john\work\test\nt31\start.ps1 -Disk C:\Users\john\work\test\nt31\disk.img
Start-Sleep $BootWait
Q-Shot "$Out\g0-desktop.png"
Q-Type '{alt-f}'; Start-Sleep 1; Q-Type 'r'; Start-Sleep 2
Q-Type 'd:\vnk\w32auto.exe d:\vnk\auto.txt{ret}'
for ($k = 0; $k -lt 16; $k++) { Start-Sleep 3; Q-Shot "$Out\step$k.png" }
try {
  WaitFor 'guest to join' { [VirtuaTest]::Read($dlg, 8115) -match '2 players' } $(if ($Udp) { 190 } else { 120 }) | Out-Null
  "host: " + [VirtuaTest]::Read($dlg, 8115)
  Q-Shot "$Out\g1-joined.png"
  [VirtuaTest]::Command($dlg, 1)
  Start-Sleep 15
  Q-Shot "$Out\g2-playing.png"
  & C:\Users\john\work\shot.ps1 -ProcessId $hp.Id -Out "$Out\h2-playing.png" | Out-Null
  Start-Sleep 10
  Q-Shot "$Out\g3-playing.png"
  & C:\Users\john\work\shot.ps1 -ProcessId $hp.Id -Out "$Out\h3-playing.png" | Out-Null
  'netplay running'
} catch {
  "error: $_"
  Q-Type '{ctrl-end}'; Start-Sleep 1
  Q-Shot "$Out\gerr.png"
  "host status: " + [VirtuaTest]::Read($dlg, 8115)
} finally {
  if (!$KeepVM) { Q-Quit }
  if (!$hp.HasExited) { $hp.Kill() }
}
