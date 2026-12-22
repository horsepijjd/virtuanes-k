# Posts WM_KEYDOWN/WM_KEYUP for a letter key to the DOSBox-X window (no focus change, nothing
# reaches other windows). Used with joy.map to drive DOSBox-X's emulated joystick.
param([Parameter(Mandatory=$true)][char]$Key, [ValidateSet('down','up','tap')][string]$Action = 'tap', [int]$Ms = 150)
Add-Type -Namespace W -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
'@ -ErrorAction SilentlyContinue
$p = Get-Process dosbox-x -ErrorAction Stop | Select-Object -First 1
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { throw 'DOSBox-X has no main window' }
$vk = [uint32][char]::ToUpper($Key)
$scan = [W.U]::MapVirtualKey($vk, 0)
$down = [IntPtr](1 -bor ($scan -shl 16))
$up = [IntPtr]([int64](1 -bor ($scan -shl 16)) -bor 0xC0000000L)
if ($Action -ne 'up') { [W.U]::PostMessage($h, 0x100, [IntPtr]$vk, $down) | Out-Null }
if ($Action -eq 'tap') { Start-Sleep -Milliseconds $Ms }
if ($Action -ne 'down') { [W.U]::PostMessage($h, 0x101, [IntPtr]$vk, $up) | Out-Null }
