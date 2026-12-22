# Drags a window by its title bar with real mouse input (SendInput), N times, and checks that the
# cursor ends where it was moved, the window followed, and the program still answers messages.
# Allowed by the user for these tests. Stops if the window loses the foreground.
param([Parameter(Mandatory=$true)][int]$ProcessId, [string]$Title = '', [int]$Drags = 20, [int]$Distance = 200, [int]$Hold = 100, [int]$Step = 30,
      [string]$Lock = 'C:\Users\john\work\joy-lock.txt')
$ErrorActionPreference = 'Stop'
Add-Type -Namespace D -Name M -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
[StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr extra; }
[StructLayout(LayoutKind.Explicit, Size = 40)] public struct INPUT { [FieldOffset(0)] public uint type; [FieldOffset(8)] public MOUSEINPUT mi; }
[DllImport("user32.dll")] public static extern uint SendInput(uint n, INPUT[] i, int size);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr pid);
[DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
[DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
[DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
[DllImport("user32.dll")] public static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
public static void Button(bool down) {
    INPUT[] i = new INPUT[1]; i[0].type = 0; i[0].mi.dwFlags = down ? 2u : 4u;
    SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
}
public static void Move(int x, int y) {
    INPUT[] i = new INPUT[1]; i[0].type = 0;
    i[0].mi.dx = (int)((x * 65535L) / (GetSystemMetrics(0) - 1)); i[0].mi.dy = (int)((y * 65535L) / (GetSystemMetrics(1) - 1));
    i[0].mi.dwFlags = 0x8001;   // MOVE | ABSOLUTE
    SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
}
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
public static void MoveWindowTo(IntPtr h, int x, int y) { SetWindowPos(h, IntPtr.Zero, x, y, 0, 0, 0x15); }
[StructLayout(LayoutKind.Sequential)] public struct GUITHREADINFO { public int cbSize; public uint flags; public IntPtr active, focus, capture, menuOwner, moveSize, caret; public RECT caretRect; }
[DllImport("user32.dll")] public static extern bool GetGUIThreadInfo(uint thread, ref GUITHREADINFO info);
public static string Gui(IntPtr h) { GUITHREADINFO g = new GUITHREADINFO(); g.cbSize = Marshal.SizeOf(typeof(GUITHREADINFO)); GetGUIThreadInfo(GetWindowThreadProcessId(h, IntPtr.Zero), ref g); System.Text.StringBuilder sb = new System.Text.StringBuilder(64); GetClassName(g.capture, sb, 64); return string.Format("flags {0:X} capture {1} ({3}) movesize {2} main {4}", g.flags, g.capture, g.moveSize, sb, h); }
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, System.Text.StringBuilder s, int n);
public static void Focus(IntPtr h) {
    uint fg = GetWindowThreadProcessId(GetForegroundWindow(), IntPtr.Zero), me = GetCurrentThreadId();
    if (fg != me) AttachThreadInput(me, fg, true);
    BringWindowToTop(h); SetForegroundWindow(h);
    if (fg != me) AttachThreadInput(me, fg, false);
}
'@
$p = Get-Process -Id $ProcessId
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { throw 'no window' }
while (Test-Path $Lock) { Start-Sleep 2 }
Set-Content $Lock "drag $PID"
$down = $false
$problems = 0
try {
    [D.M]::MoveWindowTo($h, 400, 300)
    [D.M]::Focus($h); Start-Sleep -Milliseconds 400
    for ($n = 0; $n -lt $Drags; $n++) {
        if ([D.M]::GetForegroundWindow() -ne $h) { throw "window lost the foreground at drag $n" }
        $r = New-Object D.M+RECT; [D.M]::GetWindowRect($h, [ref]$r) | Out-Null
        $x = $r.L + 60; $y = $r.T + 18   # left part of the caption: narrow windows have the caption buttons in the middle
        $dx = if ($n % 2) { -$Distance } else { $Distance }; $dy = if ($n % 4 -lt 2) { 40 } else { -40 }
        [D.M]::Move($x, $y); Start-Sleep -Milliseconds 100
        [D.M]::Button($true); $down = $true
        for ($s = 1; $s -le 10; $s++) { [D.M]::Move($x + [int]($dx * $s / 10), $y + [int]($dy * $s / 10)); Start-Sleep -Milliseconds $Step }
        Start-Sleep -Milliseconds 100
        if ($n -lt 2) { "drag $n mid: " + [D.M]::Gui($h) }
        [D.M]::Button($false); $down = $false
        Start-Sleep -Milliseconds 300
        $c = New-Object D.M+POINT; [D.M]::GetCursorPos([ref]$c) | Out-Null
        $r2 = New-Object D.M+RECT; [D.M]::GetWindowRect($h, [ref]$r2) | Out-Null
        $cursorOff = [Math]::Abs($c.X - ($x + $dx)) + [Math]::Abs($c.Y - ($y + $dy))
        $moved = ($r2.L - $r.L) -eq $dx -and ($r2.T - $r.T) -eq $dy
        if ($cursorOff -gt 4 -or !$moved) { $problems++; "drag ${n}: cursor off by $cursorOff px, window moved $($r2.L - $r.L),$($r2.T - $r.T) (expected $dx,$dy)" }
    }
} finally {
    if ($down) { [D.M]::Button($false) }
    Remove-Item $Lock -ErrorAction SilentlyContinue
}
$result = [IntPtr]::Zero
$alive = [D.M]::SendMessageTimeout($h, 0, [IntPtr]::Zero, [IntPtr]::Zero, 2, 5000, [ref]$result) -ne [IntPtr]::Zero
"drags $Drags, problems $problems, responding $alive"
