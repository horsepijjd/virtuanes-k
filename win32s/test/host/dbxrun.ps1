# Runs WfW 3.11 under DOSBox-X: C: = copy of the WfW disk image (DOSBox's own DOS mounts it),
# D: = host folder C:\Users\john\work\dbx\host. Starts "WIN <Program>" and screenshots the window.
param([string]$Program = '', [int]$Wait = 40, [string]$Shot = 'C:\Users\john\work\dbx\shot.png', [switch]$Keep,
      [string]$Machine = 'svga_s3', [int]$Width = 0, [int]$Height = 0, [int]$Depth = 0, [switch]$Fresh, [string[]]$Pre = @(), [string]$Mapper = '')
$d = 'C:\Users\john\work\dbx'
# Only this script's previous DOSBox-X (other agents run their own instances).
if (Test-Path "$d\dbx.pid") { $old = Get-Content "$d\dbx.pid"; Get-Process -Id $old -ErrorAction SilentlyContinue | ? { $_.ProcessName -eq 'dosbox-x' } | Stop-Process -Force }
Start-Sleep 1
if ($Fresh -or !(Test-Path "$d\wfw.img")) { Copy-Item C:\Users\john\work\vm\wfw311\base.img "$d\wfw.img" -Force }
$conf = Get-Content C:\Users\john\work\vm\wfw311\dosbox-x.conf | ? { $_ -notmatch '^\s*machine\s*=' }
$conf = $conf -replace '^\[dosbox\]', "[dosbox]`nmachine = $Machine" -replace '^\s*core\s*=.*', 'core = dynamic'
if ($Mapper) { $conf = $conf | ? { $_ -notmatch '^\s*(mapperfile|usescancodes)\s*=' }; $conf = $conf -replace '^\[sdl\]', "[sdl]`nmapperfile = $Mapper`nusescancodes = false" }
$sys = Get-Content "$d\host\SYSNONET.INI"
if ($Width) { $sys = $sys -replace '^Width=\d+', "Width=$Width" -replace '^Height=\d+', "Height=$Height" }
if ($Depth) { $sys = $sys -replace '^Depth=\d+', "Depth=$Depth" }
$sys | Set-Content -Encoding Ascii "$d\host\SYSRUN.INI"
$mode = ''
if ($Width) { $mode = "echo [vbesvga.drv]> nul" }
$auto = @(@('[autoexec]', 'ver set 6 22',
  "imgmount c $d\wfw.img -t hdd -size 512,63,16,812 -fs fat",
  "mount d $d\host", 'copy d:\SYSRUN.INI c:\windows\system.ini > nul', 'c:', 'set PATH=C:\DOS;C:\WINDOWS', 'set TEMP=C:\TMP') + $Pre + @(
  "c:\windows\win.com $Program"))
($conf + $auto) | Set-Content -Encoding Ascii "$d\run.conf"
if ($Mapper) { $env:SDL_VIDEODRIVER = 'windib' }
$p = Start-Process C:\DOSBox-X\dosbox-x.exe -ArgumentList '-conf', "$d\run.conf", '-nopromptfolder' -PassThru
Set-Content "$d\dbx.pid" $p.Id
Start-Sleep $Wait
& C:\Users\john\work\shot.ps1 -ProcessId $p.Id -Out $Shot
if (!$Keep) { $p.Kill() }


