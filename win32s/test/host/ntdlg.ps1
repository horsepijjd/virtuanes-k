# VirtuaNES-K Win32s build on Windows NT 3.1 (QEMU test copy): game, every settings dialog,
# fullscreen in and out, with the audio captured to a WAV file.
param([string]$Out = 'C:\Users\john\work\net\nt31dlg', [int]$BootWait = 85)
$ErrorActionPreference = 'Stop'
$env:QMP_PORT = 4462
. C:\Users\john\work\vm\qm.ps1
New-Item -ItemType Directory -Force $Out | Out-Null
$repo = 'C:\Users\john\Documents\github\virtuanes-k'
$x = 'C:\Users\john\work\xfer\VNK'
New-Item -ItemType Directory -Force $x | Out-Null
Copy-Item "$repo\build\win32s\VNESK.EXE", "$repo\build\win32s\English.vlp", "$repo\build\win32s\W32AUTO.EXE" $x -Force
Copy-Item C:\Users\john\work\dbx\host\VNK\MARIO.NES $x -Force
Set-Content "$x\VNESK.INI" @('[Win32s]', 'Trace=1') -Encoding Ascii
$ids = '8200', '8201', '8202', '8203', '8204', '8205', '8209', '820A', '8800', '8801'
$script = @('run d:\vnk\vnesk.exe d:\vnk\mario.nes', 'wait 8000', 'window VirtuaNES', 'key 0x0D 200', 'wait 10000')
foreach ($i in $ids) { $script += "cmd 0x$i"; $script += 'wait 6000'; $script += 'cancel'; $script += 'wait 2000' }
$script += 'cmd 0x9003', 'wait 6000', 'cmd 0x9003', 'wait 6000', 'quit'
Set-Content "$x\AUTO.TXT" -Encoding Ascii $script
$wav = "$Out\nt31.wav"
Remove-Item $wav -ErrorAction SilentlyContinue
& C:\Users\john\work\test\nt31\start.ps1 -Disk C:\Users\john\work\test\nt31\disk.img -Wav $wav
Start-Sleep $BootWait
Q-Type '{alt-f}'; Start-Sleep 1; Q-Type 'r'; Start-Sleep 2
Q-Type 'd:\vnk\w32auto.exe d:\vnk\auto.txt{ret}'
# 8 s start + 10 s play, then 8 s per dialog, then fullscreen.
Start-Sleep 18
Q-Shot "$Out\game.png"
for ($k = 0; $k -lt $ids.Count; $k++) { Start-Sleep 4; Q-Shot "$Out\d$($ids[$k]).png"; Start-Sleep 4 }
Start-Sleep 4; Q-Shot "$Out\full.png"
Start-Sleep 6; Q-Shot "$Out\back.png"
Start-Sleep 3
Q-Quit
