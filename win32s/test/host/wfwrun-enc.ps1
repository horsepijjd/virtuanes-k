# Fresh WfW test boot: rebuild the FAT16 transfer image from xfer2, copy base.img, boot, run a command.
param([string]$Command, [int]$Wait = 30, [string]$Shot = 'C:\Users\john\work\test\wfw\run.png', [string]$Mode, [switch]$NoReset)
$env:QMP_PORT = 4461
. C:\Users\john\work\vm\qm.ps1
$t = 'C:\Users\john\work\test\wfw'; $src = 'C:\Users\john\work\vnkwolf\xfer-wfw'
Q-Quit; Start-Sleep 2
Get-Process qemu-system-i386 -ErrorAction SilentlyContinue | ? { $_.CommandLine -match '4461' } | Stop-Process -Force -ErrorAction SilentlyContinue
& C:\Users\john\work\make-xfer.ps1 -Source $src -Out "$t\vnkwolf-xfer.img"
if (!$NoReset) { Copy-Item C:\Users\john\work\vm\wfw311\base.img "$t\disk.img" -Force }
$args2 = @{ Disk = "$t\disk.img"; Wav = "$t\out.wav"; QmpPort = 4461; Xfer = "$t\vnkwolf-xfer.img" }
if ($Mode) { $args2.Mode = $Mode }
& "$t\start.ps1" @args2
Start-Sleep 45
# Cold boots sometimes stop on a black text screen before DOS; a reset gets past it.
Add-Type -AssemblyName System.Drawing
for ($try = 0; $try -lt 4; $try++) {
    Q-Shot "$t\boot.png"
    $img = [Drawing.Image]::FromFile("$t\boot.png"); $w = $img.Width; $img.Dispose()
    if ($w -ne 720) { break }
    Qmp 'system_reset' | Out-Null
    Start-Sleep 40
}
Start-Sleep 5
if ($Command) {
    Q-Type '{alt-f}'; Start-Sleep 1; Q-Type 'r'; Start-Sleep 2; Q-Type "$Command{ret}"
    Start-Sleep $Wait
}
Q-Shot $Shot

