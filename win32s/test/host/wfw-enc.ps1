# Netplay between the host (x64 VirtuaNES-K, hosting) and WfW 3.11 + Win32s under QEMU (TCP/IP-32,
# NE2000), joining 10.0.2.2:<port>. Afterwards the transfer image holds AUTO.LOG and VNESK.LOG.
param([int]$Port = 47003, [string]$Out = 'C:\Users\john\work\vnkwolf\wfw-out', [int]$Mode = 2, [switch]$Udp)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
. C:\Users\john\work\vt.ps1
$env:QMP_PORT = 4461
. C:\Users\john\work\vm\qm.ps1
New-Item -ItemType Directory -Force $Out | Out-Null
$repo = 'C:\Users\john\Documents\github\virtuanes-k'
if (Test-Path 'C:\Users\john\work\vnkwolf\xfer-wfw') { Remove-Item 'C:\Users\john\work\vnkwolf\xfer-wfw' -Recurse -Force }
$x = 'C:\Users\john\work\vnkwolf\xfer-wfw\VNK'
New-Item -ItemType Directory -Force $x | Out-Null
Copy-Item "$repo\build\win32s\VNESK.EXE", "$repo\build\win32s\English.vlp", "$repo\build\win32s\W32AUTO.EXE" $x -Force
Copy-Item C:\Users\john\work\dbx\host\VNK\MARIO.NES $x -Force
Remove-Item "$x\AUTO.LOG", "$x\VNESK.LOG" -ErrorAction SilentlyContinue
Set-Content "$x\VNESK.INI" @('[Win32s]', 'Trace=1', '[Netplay]', 'RecnetHostNum=1', "RecentHost00=10.0.2.2:$Port") -Encoding Ascii
Set-Content "$x\AUTO.TXT" -Encoding Ascii @(
  'run d:\vnk\vnesk.exe d:\vnk\mario.nes', 'wait 10000', 'window VirtuaNES', 'key 0x0D 200', 'wait 8000',
  'cmd 0x80D0', 'wait 5000', 'dialog VirtuaNES-K Netplay', 'radio 8100 8102 8102', 'wait 500', ($(if ($Udp) { 'select 8155 1' } else { 'wait 100' })), 'click 8148', 'wait 500', "select 8145 $Mode", 'wait 500', 'read 8106', 'ok',
  'wait 5000', 'read 8115', 'wait 10000', 'read 8115', 'wait 20000', 'read 8115', 'wait 80000', 'run notepad.exe d:\vnk\vnesk.log', 'wait 120000', 'quit')

$h = 'C:\Users\john\work\vnkwolf\hostplayerwfw'
New-Item -ItemType Directory -Force $h | Out-Null
Copy-Item C:\Users\john\work\vnkwolf\x64\VirtuaNES-K.exe, C:\Users\john\work\vnkwolf\x64\English.vlp $h -Force
Copy-Item C:\Users\john\work\dbx\host\VNK\MARIO.NES "$h\mario.nes" -Force
Set-Content "$h\VirtuaNES.ini" -Encoding Ascii @('[General]', 'DoubleExecute=0', '[Emulation]', 'Background=1', '[Netplay]', "RecentPort00=$Port")
$hp = Start-Process "$h\VirtuaNES-K.exe" -WorkingDirectory $h -ArgumentList "`"$h\mario.nes`"" -PassThru
function WaitFor($what, [scriptblock]$test, [int]$seconds = 60) {
  $t0 = Get-Date
  while (((Get-Date) - $t0).TotalSeconds -lt $seconds) { $r = & $test; if ($r) { return $r }; Start-Sleep -Milliseconds 500 }
  throw "timed out: $what"
}
try {
  $main = WaitFor 'host main window' { $w = [VirtuaTest]::Find($hp.Id, 'VirtuaNES-K 0.97.2 - mario'); if ($w -ne [IntPtr]::Zero) { $w } }
  Start-Sleep 1
  [VirtuaTest]::Command($main, 0x80d0)
  $dlg = WaitFor 'host netplay dialog' { $w = [VirtuaTest]::Find($hp.Id, 'VirtuaNES-K Netplay'); if ($w -ne [IntPtr]::Zero) { $w } }
  [VirtuaTest]::SetText($dlg, 8105, "$Port")
  if ($Udp) { [VirtuaTest]::ChooseCombo($dlg, 8155, 1) }
  [VirtuaTest]::ChooseCombo($dlg, 8145, $Mode)
  [VirtuaTest]::Command($dlg, 1)
  WaitFor 'host listening' { [VirtuaTest]::Read($dlg, 8115) -match 'Waiting' } | Out-Null
  & C:\Users\john\work\vnkwolf\wfwrun-enc.ps1 -Command 'd:\vnk\w32auto.exe d:\vnk\auto.txt' -Wait 5 -Shot "$Out\started.png"
  for ($k = 0; $k -lt 30; $k++) { Start-Sleep 3; Q-Shot ("$Out\s{0:D2}.png" -f $k) }
  WaitFor 'guest to join' { [VirtuaTest]::Read($dlg, 8115) -match '2 players' } 240 | Out-Null
  "host: " + [VirtuaTest]::Read($dlg, 8115)
  [VirtuaTest]::Command($dlg, 1)
  Start-Sleep 15
  Q-Shot "$Out\n1-playing.png"
  & C:\Users\john\work\shot.ps1 -ProcessId $hp.Id -Out "$Out\h1-playing.png" | Out-Null
  Start-Sleep 10
  Q-Shot "$Out\n2-playing.png"
  Start-Sleep 90; Q-Type '{alt-e}'; Start-Sleep 1; Q-Type 'w'; Start-Sleep 2; Q-Type '{ctrl-end}'; Start-Sleep 2; Q-Shot "$Out\n3-log.png"; Q-Type '{ctrl-home}'; Start-Sleep 1; Q-Type '{alt-s}'; Start-Sleep 1; Q-Type 'f'; Start-Sleep 2; Q-Type 'handshake starts{ret}'; Start-Sleep 3; Q-Type '{esc}'; Start-Sleep 1; Q-Type '{down}{down}{down}{down}{down}{down}{down}{down}{down}{down}{down}{down}'; Start-Sleep 1; Q-Shot "$Out\n4-log.png"
  'netplay running'
} catch {
  "error: $_"
  Q-Shot "$Out\err.png"
  if ($dlg) { "host status: " + [VirtuaTest]::Read($dlg, 8115) }
} finally {
  Q-Quit
  Start-Sleep 3
  if (!$hp.HasExited) { $hp.Kill() }
}



