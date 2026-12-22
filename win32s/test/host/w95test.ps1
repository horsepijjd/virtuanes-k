# VirtuaNES-K Win32s build on Windows 95 RTM (QEMU): gameplay with sound (WAV capture), a dialog,
# fullscreen in and out mid-game, then netplay joining the host's x64 VirtuaNES-K at 10.0.2.2.
param([int]$Port = 47002, [string]$Out = 'C:\Users\john\work\net\w95', [int]$BootWait = 150, [switch]$Fresh)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
. C:\Users\john\work\vt.ps1
$env:QMP_PORT = 4463
. C:\Users\john\work\vm\qm.ps1
New-Item -ItemType Directory -Force $Out | Out-Null
$repo = 'C:\Users\john\Documents\github\virtuanes-k'
$vm = 'C:\Users\john\work\test\win95'
New-Item -ItemType Directory -Force $vm | Out-Null
if ($Fresh -or !(Test-Path "$vm\disk.img")) { Copy-Item C:\Users\john\work\vm\win95\base.img "$vm\disk.img" -Force }
if (!(Test-Path "$vm\disk.img")) { throw 'no disk' }
$xferRoot = 'C:\Users\john\work\xfer95'
$x = "$xferRoot\VNK"
New-Item -ItemType Directory -Force $x | Out-Null
Copy-Item "$repo\build\win32s\VNESK.EXE", "$repo\build\win32s\English.vlp", "$repo\build\win32s\W32AUTO.EXE" $x -Force
Copy-Item C:\Users\john\work\dbx\host\VNK\MARIO.NES $x -Force
Set-Content "$x\VNESK.INI" @('[Win32s]', 'Trace=1', '[Netplay]', 'RecnetHostNum=1', "RecentHost00=10.0.2.2:$Port") -Encoding Ascii
Set-Content "$x\AUTO.TXT" -Encoding Ascii @(
  'run d:\vnk\vnesk.exe d:\vnk\mario.nes', 'wait 8000', 'window VirtuaNES', 'key 0x0D 200', 'wait 12000',
  'cmd 0x8201', 'wait 5000', 'cancel', 'wait 2000',
  'cmd 0x9003', 'wait 6000', 'cmd 0x9003', 'wait 5000',
  'cmd 0x80D0', 'wait 4000', 'dialog VirtuaNES-K Netplay', 'radio 8100 8102 8102', 'wait 500', 'ok', 'wait 120000', 'quit')

# Host player, hosting.
$h = 'C:\Users\john\work\net\hostplayer95'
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
[VirtuaTest]::Command($dlg, 1)
WaitFor 'host listening' { [VirtuaTest]::Read($dlg, 8115) -match 'Waiting' } | Out-Null

$wav = "$Out\w95.wav"
Remove-Item $wav -ErrorAction SilentlyContinue
$qargs = @(
    '-name', 'w95test', '-cpu', 'pentium', '-m', '64', '-icount', 'shift=4',
    '-drive', "file=$vm\disk.img,format=raw,if=none,id=hd0",
    '-device', 'ide-hd,drive=hd0,bus=ide.0,unit=0,cyls=812,heads=16,secs=63,bios-chs-trans=none',
    '-drive', "file=fat:16:$xferRoot,format=vvfat,if=none,id=xf,snapshot=on",
    '-device', 'ide-hd,drive=xf,bus=ide.1,unit=0',
    '-netdev', 'user,id=n0', '-device', 'ne2k_isa,netdev=n0,iobase=0x300,irq=10',
    '-audiodev', "wav,id=snd0,path=$wav", '-device', 'sb16,audiodev=snd0',
    '-vga', 'std', '-display', 'none', '-boot', 'c')
Q-Start $qargs
Start-Sleep $BootWait
Q-Shot "$Out\00-desktop.png"
Q-Type '{ctrl-esc}'; Start-Sleep 2; Q-Type 'r'; Start-Sleep 3
Q-Type 'd:\vnk\w32auto.exe d:\vnk\auto.txt{ret}'
$start = Get-Date
try {
  for ($k = 0; $k -lt 28; $k++) { Start-Sleep 2; Q-Shot ("$Out\s{0:D2}.png" -f $k) }
  WaitFor 'guest to join' { [VirtuaTest]::Read($dlg, 8115) -match '2 players' } 120 | Out-Null
  "host: " + [VirtuaTest]::Read($dlg, 8115)
  [VirtuaTest]::Command($dlg, 1)
  Start-Sleep 15
  Q-Shot "$Out\n1-playing.png"
  & C:\Users\john\work\shot.ps1 -ProcessId $hp.Id -Out "$Out\h1-playing.png" | Out-Null
  Start-Sleep 10
  Q-Shot "$Out\n2-playing.png"
  & C:\Users\john\work\shot.ps1 -ProcessId $hp.Id -Out "$Out\h2-playing.png" | Out-Null
  'netplay running'
} catch {
  "error: $_"
  Q-Shot "$Out\err.png"
  "host status: " + [VirtuaTest]::Read($dlg, 8115)
} finally {
  Q-Quit
  if (!$hp.HasExited) { $hp.Kill() }
}
