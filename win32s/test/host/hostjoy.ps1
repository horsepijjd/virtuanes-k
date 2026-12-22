# Sends real key input (SendInput, scan codes) to the DOSBox-X window, whose mapper file binds those
# keys to the emulated joystick (joy.map). Allowed by the user for joystick tests.
# Every event is sent only while DOSBox-X is the foreground window; otherwise the script stops.
# Usage: hostjoy.ps1 -ProcessId <dosbox-x pid> -Steps @('down l','wait 2000','tap j 400','up l')
param([Parameter(Mandatory=$true)][int]$ProcessId, [Parameter(Mandatory=$true)][string[]]$Steps,
      [string]$Lock = 'C:\Users\john\work\joy-lock.txt')
$ErrorActionPreference = 'Stop'
Add-Type -Namespace J -Name K -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
[StructLayout(LayoutKind.Explicit, Size = 40)] public struct INPUT { [FieldOffset(0)] public uint type; [FieldOffset(8)] public KEYBDINPUT ki; }
[DllImport("user32.dll", SetLastError = true)] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr pid);
[DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
[DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
[DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
public static void Focus(IntPtr h) {
    uint fg = GetWindowThreadProcessId(GetForegroundWindow(), IntPtr.Zero), me = GetCurrentThreadId();
    if (fg != me) AttachThreadInput(me, fg, true);
    BringWindowToTop(h); SetForegroundWindow(h);
    if (fg != me) AttachThreadInput(me, fg, false);
}
public static uint Key(ushort scan, bool up) {
    INPUT[] i = new INPUT[1];
    i[0].type = 1; i[0].ki.wScan = scan; i[0].ki.dwFlags = 8u | (up ? 2u : 0u);
    return SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
}
'@
$p = Get-Process -Id $ProcessId
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { throw 'no DOSBox-X window' }
while (Test-Path $Lock) { Start-Sleep 2 }
Set-Content $Lock "virtuanes-k $PID"
$held = @{}
function Scan([string]$k) { if ($k -eq 'f11') { return [uint16]0x57 }; if ($k -eq 'esc') { return [uint16]1 }; if ($k -eq 'enter') { return [uint16]0x1C }; [uint16][J.K]::MapVirtualKey([uint32][char]::ToUpper($k[0]), 0) }
function Send([string]$k, [bool]$up) {
    if ([J.K]::GetForegroundWindow() -ne $h) { throw "DOSBox-X lost the foreground; stopped" }
    [J.K]::Key((Scan $k), $up) | Out-Null
    if ($up) { $held.Remove($k) } else { $held[$k] = 1 }
}
try {
    [J.K]::ShowWindow($h, 9) | Out-Null
    [J.K]::Focus($h)
    Start-Sleep -Milliseconds 500
    if ([J.K]::GetForegroundWindow() -ne $h) { throw 'could not bring DOSBox-X to the foreground' }
    foreach ($step in $Steps) {
        $w = $step -split ' '
        switch ($w[0]) {
            'down' { Send $w[1] $false }
            'up' { Send $w[1] $true }
            'tap' { Send $w[1] $false; Start-Sleep -Milliseconds ([int]$(if ($w.Count -gt 2) { $w[2] } else { 150 })); Send $w[1] $true }
            'wait' { Start-Sleep -Milliseconds ([int]$w[1]) }
        }
    }
} finally {
    # Release whatever is still held, regardless of the foreground window.
    foreach ($k in @($held.Keys)) { [J.K]::Key((Scan $k), $true) | Out-Null }
    Remove-Item $Lock -ErrorAction SilentlyContinue
}
