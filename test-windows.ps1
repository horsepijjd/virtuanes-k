param(
    [ValidateSet('vc6', 'x86', 'x64')][string]$HostBuild = 'vc6',
    [ValidateSet('vc6', 'x86', 'x64')][string]$GuestBuild = 'x64',
    [string]$BuildDirectory,
    [string]$Evidence = "$PSScriptRoot/build/test-evidence",
    [AllowEmptyCollection()][ValidateSet(2, 3, 4)][int[]]$PlayerCounts = @(2, 3, 4),
    [string]$KailleraFixture,
    [string]$OriginalVirtuaNES,
    [string]$DirectoryExecutable = "$PSScriptRoot/../ZBattle-II/target/release/zbattle-ii.exe",
    [string]$KnownRom = "$PSScriptRoot/TESTROM/Mario_Bros.nes",
    [string]$BrowserExe,
    [switch]$BrowserWithoutSandbox,
    [switch]$KailleraBrowser,
    [switch]$KailleraOnly,
    [switch]$DiskOnly,
    [switch]$DefaultFocusBehavior,
    [switch]$SpectatorsOnly,
    [switch]$DeferredHostOnly,
    [switch]$BackBuffer,
    [switch]$RollbackOnly,
    [switch]$UdpNetplay,
    [switch]$SecureBuild
)

$ErrorActionPreference = 'Stop'
$root = (New-Item -ItemType Directory -Force -Path $Evidence).FullName
$work = (New-Item -ItemType Directory -Path (Join-Path $root (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))).FullName
Write-Output "Test artifacts $(Split-Path -Leaf $work)"
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public static class VirtuaTest {
    private delegate bool WindowCallback(IntPtr hwnd, IntPtr context);
    [StructLayout(LayoutKind.Sequential)]
    private struct Rect { public int left, top, right, bottom; }
    [DllImport("user32.dll")] private static extern bool EnumWindows(WindowCallback callback, IntPtr context);
    [DllImport("user32.dll")] private static extern bool EnumChildWindows(IntPtr hwnd, WindowCallback callback, IntPtr context);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint process);
    [DllImport("user32.dll", CharSet=CharSet.Auto)] private static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll", CharSet=CharSet.Auto)] private static extern int GetClassName(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(IntPtr hwnd, out Rect rect);
    [DllImport("user32.dll")] private static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool PrintWindow(IntPtr hwnd, IntPtr dc, uint flags);
    [DllImport("user32.dll")] private static extern IntPtr GetMenu(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern IntPtr GetSubMenu(IntPtr menu, int index);
    [DllImport("user32.dll")] private static extern int GetMenuItemCount(IntPtr menu);
    [DllImport("user32.dll")] private static extern uint GetMenuItemID(IntPtr menu, int index);
    [DllImport("user32.dll")] private static extern uint GetMenuState(IntPtr menu, uint command, uint flags);
    [DllImport("user32.dll", CharSet=CharSet.Auto)] private static extern int GetMenuString(IntPtr menu, uint command, StringBuilder text, int length, uint flags);
    [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr hwnd, int id);
    [DllImport("user32.dll")] public static extern bool CheckRadioButton(IntPtr hwnd, int first, int last, int selected);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll", CharSet=CharSet.Auto)] private static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr wp, string lp);
    [DllImport("user32.dll", CharSet=CharSet.Auto)] private static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr wp, StringBuilder lp);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp);

    public static IntPtr Find(int process, string caption) {
        IntPtr result = IntPtr.Zero;
        EnumWindows(delegate(IntPtr hwnd, IntPtr context) {
            uint pid;
            GetWindowThreadProcessId(hwnd, out pid);
            if (pid != process || !IsWindowVisible(hwnd)) return true;
            var name = new StringBuilder(256);
            GetWindowText(hwnd, name, name.Capacity);
            if (!name.ToString().StartsWith(caption, StringComparison.OrdinalIgnoreCase)) return true;
            result = hwnd;
            return false;
        }, IntPtr.Zero);
        return result;
    }

    public static string DialogText(IntPtr hwnd) {
        var result = new StringBuilder();
        EnumChildWindows(hwnd, delegate(IntPtr item, IntPtr context) {
            var text = new StringBuilder(512);
            SendMessage(item, 0x0d, (IntPtr)text.Capacity, text);
            if (text.Length > 0) result.AppendLine(text.ToString());
            return true;
        }, IntPtr.Zero);
        return result.ToString();
    }

    public static IntPtr OtherWindow(int process, IntPtr main) {
        IntPtr result = IntPtr.Zero;
        EnumWindows(delegate(IntPtr hwnd, IntPtr context) {
            uint pid;
            GetWindowThreadProcessId(hwnd, out pid);
            if (pid != process || hwnd == main || !IsWindowVisible(hwnd)) return true;
            var name = new StringBuilder(256);
            if (GetWindowText(hwnd, name, name.Capacity) == 0) return true;
            result = hwnd;
            return false;
        }, IntPtr.Zero);
        return result;
    }

    public static void Command(IntPtr hwnd, int command) { PostMessage(hwnd, 0x111, (IntPtr)command, IntPtr.Zero); }
    public static void Key(IntPtr hwnd, int key) {
        PostMessage(hwnd, 0x100, (IntPtr)key, (IntPtr)1);
        PostMessage(hwnd, 0x101, (IntPtr)key, new IntPtr(unchecked((int)0xc0000001)));
    }
    private static IntPtr FindMenu(IntPtr hwnd, IntPtr menu, uint command) {
        for (int i = 0; i < GetMenuItemCount(menu); ++i) {
            if (GetMenuItemID(menu, i) == command) return menu;
            IntPtr submenu = GetSubMenu(menu, i);
            if (submenu == IntPtr.Zero) continue;
            SendMessage(hwnd, 0x117, submenu, (IntPtr)i);
            IntPtr result = FindMenu(hwnd, submenu, command);
            if (result != IntPtr.Zero) return result;
        }
        return IntPtr.Zero;
    }
    public static string MenuText(IntPtr hwnd, uint command) {
        var label = new StringBuilder(128);
        GetMenuString(FindMenu(hwnd, GetMenu(hwnd), command), command, label, label.Capacity, 0);
        return label.ToString();
    }
    public static bool MenuEnabled(IntPtr hwnd, uint command) {
        return (GetMenuState(FindMenu(hwnd, GetMenu(hwnd), command), command, 0) & 3) == 0;
    }
    public static bool Fits(IntPtr hwnd, int width, int height) {
        Rect rect;
        return GetWindowRect(hwnd, out rect) && rect.right - rect.left <= width && rect.bottom - rect.top <= height;
    }
    public static void SetText(IntPtr dialog, int field, string text) { SendMessage(GetDlgItem(dialog, field), 0x0c, IntPtr.Zero, text); }
    public static void SetFileName(IntPtr dialog, string path) {
        SendMessage(dialog, 0x464, (IntPtr)0x480, path);
        EnumChildWindows(dialog, delegate(IntPtr item, IntPtr context) {
            var name = new StringBuilder(32);
            GetClassName(item, name, name.Capacity);
            if (name.ToString() == "Edit" && IsWindowVisible(item)) SendMessage(item, 0x0c, IntPtr.Zero, path);
            return true;
        }, IntPtr.Zero);
        PostMessage(GetDlgItem(dialog, 1), 0xf5, IntPtr.Zero, IntPtr.Zero);
    }
    public static bool ChooseFile(IntPtr dialog, string path) {
        IntPtr edit = GetDlgItem(dialog, 0x480);
        if (edit == IntPtr.Zero) {
            IntPtr combo = GetDlgItem(dialog, 0x47c);
            if (combo == IntPtr.Zero) combo = dialog;
            EnumChildWindows(combo, delegate(IntPtr item, IntPtr context) {
                var type = new StringBuilder(40);
                GetClassName(item, type, type.Capacity);
                if (!IsWindowVisible(item) || type.ToString() != "Edit") return true;
                edit = item;
                return false;
            }, IntPtr.Zero);
        }
        if (edit == IntPtr.Zero) return false;
        SendMessage(edit, 0x0c, IntPtr.Zero, path);
        PostMessage(dialog, 0x111, (IntPtr)1, GetDlgItem(dialog, 1));
        return true;
    }
    public static void SetCheck(IntPtr dialog, int field, bool value) { SendMessage(GetDlgItem(dialog, field), 0xf1, (IntPtr)(value ? 1 : 0), IntPtr.Zero); }
    public static void Select(IntPtr dialog, int field, int index) { SendMessage(GetDlgItem(dialog, field), 0x14e, (IntPtr)index, IntPtr.Zero); }
    public static void ChooseCombo(IntPtr dialog, int field, int index) {
        Select(dialog, field, index);
        SendMessage(dialog, 0x111, (IntPtr)(0x10000 | field), GetDlgItem(dialog, field));
    }
    public static string FirstGame(IntPtr dialog) {
        var label = new StringBuilder(512);
        SendMessage(GetDlgItem(dialog, 8114), 0x189, IntPtr.Zero, label);
        return label.ToString();
    }
    public static void ChooseFirstGame(IntPtr dialog) {
        IntPtr list = GetDlgItem(dialog, 8114);
        SendMessage(list, 0x186, IntPtr.Zero, IntPtr.Zero);
        SendMessage(dialog, 0x111, (IntPtr)(0x10000 | 8114), list);
    }
    public static string Read(IntPtr dialog, int field) {
        var text = new StringBuilder(256);
        SendMessage(GetDlgItem(dialog, field), 0x0d, (IntPtr)256, text);
        return text.ToString();
    }
    public static void Type(IntPtr hwnd, string text) {
        foreach (char c in text) PostMessage(hwnd, 0x102, (IntPtr)c, IntPtr.Zero);
    }
    public static void Place(IntPtr hwnd, int x, int y) { SetWindowPos(hwnd, IntPtr.Zero, x, y, 0, 0, 0x11); }
    public static void Focus(IntPtr hwnd) { SetForegroundWindow(hwnd); }
    public static bool ComposerCursor(string path) {
        using (var image = new Bitmap(path)) {
            for (int y = image.Height - 28; y < image.Height - 3; ++y) {
                for (int x = 24; x < 39; ++x) {
                    int lit = 0;
                    for (int col = x; col < x + 4; ++col) {
                        Color c = image.GetPixel(col, y);
                        if (c.R > 220 && c.G > 220 && c.B > 220) ++lit;
                    }
                    if (lit == 4) return true;
                }
            }
            return false;
        }
    }
    public static bool SameCaption(string reference, string candidate) {
        using (var first = new Bitmap(reference))
        using (var next = new Bitmap(candidate)) {
            int count = 0;
            if (first.Height != next.Height) return false;
            for (int y = next.Height - 32; y < next.Height - 2; ++y) {
                for (int x = 14; x < Math.Min(255, next.Width); ++x) {
                    Color a = first.GetPixel(x, y);
                    Color b = next.GetPixel(x, y);
                    bool onA = a.R > 220 && a.G > 220 && a.B > 220;
                    bool onB = b.R > 220 && b.G > 220 && b.B > 220;
                    if (onA != onB) return false;
                    if (onA) ++count;
                }
            }
            return count > 20;
        }
    }
    private static string GlyphMask(Bitmap image, Rectangle region, out int height) {
        var pixels = new System.Collections.Generic.List<Point>();
        int left = region.Right, top = region.Bottom, bottom = region.Top;
        for (int y = region.Top; y < region.Bottom; ++y) {
            for (int x = region.Left; x < region.Right; ++x) {
                Color color = image.GetPixel(x, y);
                if (color.R <= 220 || color.G <= 220 || color.B <= 220) continue;
                pixels.Add(new Point(x, y));
                left = Math.Min(left, x);
                top = Math.Min(top, y);
                bottom = y;
            }
        }
        height = pixels.Count == 0 ? 0 : bottom - top + 1;
        var mask = new StringBuilder();
        foreach (Point dot in pixels) mask.AppendFormat("{0},{1};", dot.X - left, dot.Y - top);
        return mask.ToString();
    }
    public static void CaptureAviChat(string enabled, string disabled, string live, string path) {
        const int bytes = 256 * 240 * 3;
        byte[] on = null, off = null;
        int index = 0;
        using (var reader = new BinaryReader(File.OpenRead(enabled))) {
            foreach (byte[] frame in AviFrames(reader, reader.BaseStream.Length)) {
                if (WhitePixels(frame) > 16) { on = frame; break; }
                ++index;
            }
        }
        if (on == null) throw new InvalidOperationException("AVI with chat has no chat pixels.");
        using (var reader = new BinaryReader(File.OpenRead(disabled))) {
            int current = 0;
            foreach (byte[] frame in AviFrames(reader, reader.BaseStream.Length)) {
                if (current++ == index) off = frame;
                if (WhitePixels(frame) != 0) throw new InvalidOperationException("AVI with chat disabled contains overlay pixels.");
            }
        }
        if (off == null || on.Length != bytes || off.Length != bytes) throw new InvalidOperationException("AVI frames are missing.");
        using (var image = new Bitmap(512, 240)) {
            for (int y = 0; y < 240; ++y) {
                for (int x = 0; x < 256; ++x) {
                    int offset = ((239 - y) * 256 + x) * 3;
                    image.SetPixel(x, y, Color.FromArgb(off[offset + 2], off[offset + 1], off[offset]));
                    image.SetPixel(x + 256, y, Color.FromArgb(on[offset + 2], on[offset + 1], on[offset]));
                }
            }
            image.Save(path, ImageFormat.Png);
            int aviHeight, liveHeight;
            string aviMask = GlyphMask(image, new Rectangle(256, 176, 256, 64), out aviHeight);
            using (var screenshot = new Bitmap(live)) {
                string liveMask = GlyphMask(screenshot, new Rectangle(14, screenshot.Height - 64, 250, 62), out liveHeight);
                if (aviHeight <= 6 || liveHeight <= 6) throw new InvalidOperationException("The long chat did not wrap in both views.");
                if (liveMask != aviMask) throw new InvalidOperationException("AVI chat pixels differ from the VirtuaNES live font.");
            }
        }
    }
    private static int WhitePixels(byte[] frame) {
        int count = 0;
        for (int i = 0; i < 45 * 256 * 3; i += 3)
            if (frame[i] >= 235 && frame[i + 1] >= 235 && frame[i + 2] >= 235) ++count;
        return count;
    }
    private static System.Collections.Generic.IEnumerable<byte[]> AviFrames(BinaryReader reader, long end) {
        Stream stream = reader.BaseStream;
        while (stream.Position + 8 <= end) {
            string type = Encoding.ASCII.GetString(reader.ReadBytes(4));
            uint count = reader.ReadUInt32();
            long next = stream.Position + count;
            if (next > end || count == 0) { if (count == 0) continue; yield break; }
            if ((type == "RIFF" || type == "LIST") && count >= 4) {
                stream.Position += 4;
                foreach (byte[] frame in AviFrames(reader, next)) yield return frame;
            } else if ((type == "00db" || type == "00dc") && count == 256 * 240 * 3) {
                yield return reader.ReadBytes((int)count);
            }
            stream.Position = next + (count & 1);
        }
    }
    public static void Capture(IntPtr[] windows, string path) {
        var captures = new Bitmap[windows.Length];
        int width = 0, height = 0;
        try {
            for (int i = 0; i < windows.Length; ++i) {
                SetWindowPos(windows[i], IntPtr.Zero, 0, 0, 0, 0, 3);
                SetForegroundWindow(windows[i]);
                Thread.Sleep(160);
                Rect rect;
                if (!GetWindowRect(windows[i], out rect)) throw new InvalidOperationException("Window missing.");
                var bitmap = new Bitmap(rect.right - rect.left, rect.bottom - rect.top);
                using (Graphics graphics = Graphics.FromImage(bitmap)) {
                    try { graphics.CopyFromScreen(rect.left, rect.top, 0, 0, bitmap.Size); }
                    catch (System.ComponentModel.Win32Exception) {
                        IntPtr dc = graphics.GetHdc();
                        try { if (!PrintWindow(windows[i], dc, 2)) throw; }
                        finally { graphics.ReleaseHdc(dc); }
                    }
                }
                captures[i] = bitmap;
                width += bitmap.Width;
                height = Math.Max(height, bitmap.Height);
            }
            using (var output = new Bitmap(width, height)) {
                using (Graphics graphics = Graphics.FromImage(output)) {
                    graphics.Clear(Color.FromArgb(32, 34, 39));
                    int x = 0;
                    foreach (Bitmap capture in captures) { graphics.DrawImageUnscaled(capture, x, 0); x += capture.Width; }
                }
                output.Save(path, ImageFormat.Png);
            }
        } finally { foreach (Bitmap capture in captures) if (capture != null) capture.Dispose(); }
    }
}
'@

function Wait-For($Description, [scriptblock]$Condition, [int]$Seconds = 12) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    do {
        $result = & $Condition
        if ($result) { return $result }
        Start-Sleep -Milliseconds 70
    } while ($timer.Elapsed.TotalSeconds -lt $Seconds)
    throw "Timed out waiting for $Description"
}

function Find-Window($Process, $Title) {
    Wait-For "$Title in PID $($Process.Id)" {
        $window = [VirtuaTest]::Find($Process.Id, $Title)
        if ($window -ne [IntPtr]::Zero) { $window }
        elseif ($Process.HasExited) { throw "Emulator exited ($($Process.ExitCode))" }
        else {
            $problem = [VirtuaTest]::Find($Process.Id, 'ERROR')
            if ($problem -ne [IntPtr]::Zero) { throw ('Emulator error ' + [VirtuaTest]::DialogText($problem)) }
        }
    }
}

function Free-Port([switch]$Udp) {
    if ($Udp) {
        $probe = [Net.Sockets.UdpClient]::new([Net.IPEndPoint]::new([Net.IPAddress]::Loopback, 0))
        try { return $probe.Client.LocalEndPoint.Port } finally { $probe.Dispose() }
    }
    $probe = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    $probe.Start()
    try { $probe.LocalEndpoint.Port } finally { $probe.Stop() }
}

function New-Fixture($Folder) {
    $image = New-Object byte[] (16 + 16384 + 8192)
    [byte[]]$header = 0x4e,0x45,0x53,0x1a,1,1,2,0
    [Array]::Copy($header, $image, $header.Length)
    [byte[]]$code = 0x78,0xd8,0xa2,0xff,0x9a,0xa9,0,0x8d,0,0x20,0x8d,1,0x20,
        0xa9,0x3f,0x8d,6,0x20,0xa9,0,0x8d,6,0x20,0xa9,0x21,0x8d,7,0x20,
        0x4c,0x1c,0x80
    [Array]::Copy($code, 0, $image, 16, $code.Length)
    foreach ($index in 0x3ffa,0x3ffc,0x3ffe) { $image[16 + $index + 1] = 0x80 }
    [IO.File]::WriteAllBytes((Join-Path $Folder 'NetplayFixture.nes'), $image)
    return (Join-Path $Folder 'NetplayFixture.nes')
}

function Start-Player($Folder, $Build, $Rom, $DirectoryPort, $Port, $Offline = 0, $Fixture = '', $ShowChat = 1, $ChatWindow = 0, $LiveChat = 1, $FourPlayer = 1) {
    New-Item -ItemType Directory -Force -Path $Folder | Out-Null
    $buildFolder = if ($BuildDirectory) { Join-Path $BuildDirectory $Build }
        elseif ($SecureBuild) { "$PSScriptRoot/build/secure/$Build" }
        else { "$PSScriptRoot/build/$Build" }
    foreach ($file in 'VirtuaNES-K.exe','English.vlp') {
        Copy-Item -LiteralPath "$buildFolder/$file" -Destination $Folder
    }
    $dll = "$buildFolder/kailleraclient.dll"
    if (Test-Path -LiteralPath $dll) { Copy-Item -LiteralPath $dll -Destination $Folder }
    if ($Fixture) { Copy-Item -LiteralPath $Fixture -Destination "$Folder/kailleraclient.dll" -Force }
    @"
[General]
DoubleExecute=0
[Emulation]
Background=$(if ($DefaultFocusBehavior) {0} else {1})
FourPlayer=$FourPlayer
[Graphics]
SystemMemory=1
[Path]
SavePathUse=0
[Movie]
AutoOffline=$Offline
AutoNetplay=1
AutoKaillera=1
RecordChat=1
PlayChat=$ShowChat
ChatWindow=$ChatWindow
LiveChat=$LiveChat
LoopPlay=1
[Netplay]
TransferROM=1
TransferState=1
WaitingGameDirectory=127.0.0.1:$DirectoryPort
RecentPort00=$Port
"@ | Set-Content -Encoding Ascii -LiteralPath "$Folder/VirtuaNES.ini"
    $params = @{ FilePath = "$Folder/VirtuaNES-K.exe"; WorkingDirectory = $Folder; PassThru = $true }
    if ($Rom) { $params.ArgumentList = '"' + $Rom + '"' }
    Start-Process @params
}

function Stop-Player($Process) {
    if (!$Process.HasExited) {
        $window = [VirtuaTest]::Find($Process.Id, 'VirtuaNES-K')
        if ($window -ne [IntPtr]::Zero) { [void][VirtuaTest]::PostMessage($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) }
        if (!$Process.WaitForExit(3500)) { Stop-Process -Id $Process.Id -Force }
    }
}

function Read-Listing($Port, $Command = 'LIST3') {
    $client = [Net.Sockets.TcpClient]::new('127.0.0.1', $Port)
    try {
        $stream = $client.GetStream()
        $stream.ReadTimeout = 1500
        $query = [Text.Encoding]::ASCII.GetBytes("$Command`n")
        $stream.Write($query, 0, $query.Length)
        $reader = [IO.StreamReader]::new($stream)
        $reader.ReadToEnd()
    } finally { $client.Dispose() }
}

function Wait-Roster($Port, $Current, $Maximum) {
    [void](Wait-For "$Current/$Maximum players in the waiting-game directory" {
        (Read-Listing $directoryPort $(if ($UdpNetplay) { 'LISTUDP' } else { 'LIST3' })).Contains("127.0.0.1:$Port`t$Current`t$Maximum`t")
    })
}

function Find-File($Folder, $Filter) {
    Get-ChildItem -LiteralPath $Folder -Filter $Filter -Recurse -File | Select-Object -First 1 -ExpandProperty FullName
}

function Assert-MovieChat($Movie, $Text) {
    $vmv = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($Movie))
    if ($vmv.Contains($Text)) { throw "Chat was embedded in $Movie" }
    if (!(Test-Path -LiteralPath "$Movie.chat") -or ![IO.File]::ReadAllText("$Movie.chat").Contains($Text)) {
        throw "Chat missing from $Movie.chat"
    }
}

function Assert-Adapter($Movie, [bool]$Expected) {
    $bytes = [IO.File]::ReadAllBytes($Movie)
    $flags = [BitConverter]::ToUInt32($bytes, 16)
    if (($flags -band 0x10) -eq 0 -or (($flags -band 0x20) -ne 0) -ne $Expected) {
        throw "The recording has the wrong Four Score setting (expected $Expected)"
    }
}

function Capture-Web($Body, $Mime, $Picture) {
    $data = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($Body))
    $target = "data:$Mime;charset=utf-8;base64,$data"
    $arguments = @(
        '--headless=new','--disable-gpu','--no-first-run','--disable-background-networking',
        ('--user-data-dir="' + "$work/browser-data" + '"'), '--window-size=1000,620',
        ('--screenshot="' + $Picture + '"'), $target)
    if ($BrowserWithoutSandbox) { $arguments = @('--no-sandbox') + $arguments }
    $browser = Start-Process -WindowStyle Hidden -FilePath $BrowserExe -PassThru -ArgumentList $arguments `
        -RedirectStandardError "$Picture.stderr" -RedirectStandardOutput "$Picture.stdout"
    if (!$browser.WaitForExit(12000)) {
        Stop-Process -Id $browser.Id
        throw 'Browser did not finish capturing the waiting list'
    }
    if (!(Test-Path -LiteralPath $Picture)) { throw 'Browser screenshot is missing' }
}

function Test-ZippedRom {
    $case = (New-Item -ItemType Directory -Path "$work/zip-header").FullName
    $rom = New-Fixture $case
    $image = [IO.File]::ReadAllBytes($rom)
    $image[12] = 0x44
    [IO.File]::WriteAllBytes($rom, $image)
    $zip = "$case/NetplayFixture.zip"
    Compress-Archive -LiteralPath $rom -DestinationPath $zip
    $player = Start-Player $case $GuestBuild $zip $directoryPort (Free-Port)
    try {
        $window = Find-Window $player 'VirtuaNES-K 0.97.2 - NetplayFixture'
        if ([VirtuaTest]::OtherWindow($player.Id, $window) -ne [IntPtr]::Zero) { throw 'ZIP load opened a confirmation dialog' }
        [VirtuaTest]::Capture(@($window), "$case/01-zipped-rom.png")
        Write-Output "PASS $GuestBuild ZIP with nonzero reserved header bytes loaded directly"
    } finally { Stop-Player $player }
}

function Test-CartridgeGraphics($Build) {
    $case = (New-Item -ItemType Directory -Path "$work/cartridge-graphics-$Build").FullName
    $rom = New-Fixture $case
    $image = [IO.File]::ReadAllBytes($rom)
    # Set the background palette, enable rendering, and display tile zero from CHR ROM.
    [byte[]]$program = 0x78,0xd8,0xa2,0xff,0x9a,
        0xa9,0,0x8d,0,0x20,0x8d,1,0x20,
        0xa9,0x3f,0x8d,6,0x20,0xa9,0,0x8d,6,0x20,
        0xa9,0x0f,0x8d,7,0x20,0xa9,0x21,0x8d,7,0x20,
        0xa9,0,0x8d,6,0x20,0x8d,6,0x20,0x8d,5,0x20,0x8d,5,0x20,
        0xa9,8,0x8d,1,0x20,0x4c,0x34,0x80
    [Array]::Copy($program, 0, $image, 16, $program.Length)
    for ($row = 0; $row -lt 8; $row++) { $image[16 + 16384 + $row] = 0xaa }
    [IO.File]::WriteAllBytes($rom, $image)

    $player = Start-Player $case $Build $rom 0 (Free-Port)
    try {
        $window = Find-Window $player 'VirtuaNES-K 0.97.2 - NetplayFixture'
        Start-Sleep -Milliseconds 800
        [VirtuaTest]::Command($window, 0x900c)
        $snapshot = Wait-For 'a cartridge graphics snapshot' { Find-File $case '*.bmp' }
        $screen = [Drawing.Bitmap]::new($snapshot)
        try {
            $left = $screen.GetPixel(32, 100).ToArgb()
            $right = $screen.GetPixel(33, 100).ToArgb()
            $blue = [Drawing.Color]::FromArgb(96, 160, 255).ToArgb()
            if ($left -eq $right -or ($left -ne $blue -and $right -ne $blue)) {
                throw "$Build did not render the tile from cartridge CHR ROM"
            }
        } finally { $screen.Dispose() }
        Write-Output "PASS $Build renders cartridge CHR ROM with mapper 0"
    } finally { Stop-Player $player }
}

function Test-OfflineMovie {
    $case = (New-Item -ItemType Directory -Path "$work/offline-chat").FullName
    $rom = New-Fixture $case
    $player = Start-Player $case $GuestBuild $rom $directoryPort (Free-Port) 1
    try {
        $window = Find-Window $player 'VirtuaNES-K 0.97.2 - NetplayFixture'
        $movie = Wait-For 'offline automatic movie' { Find-File $case '*.vmv' }
        if ([VirtuaTest]::MenuText($window, 0x8ef1) -notmatch '^Kaillera\(&K\).*\tCtrl\+K$') { throw 'Kaillera menu mnemonic or shortcut is missing' }
        if ([VirtuaTest]::MenuText($window, 0x8ef0) -notmatch '^Automatic Movies and Chat\(&A\).*\tCtrl\+M$') { throw 'Automatic Movies and Chat menu mnemonic or shortcut is missing' }
        [VirtuaTest]::Command($window, 0x8204)
        $shortcuts = Wait-For 'shortcut configuration' {
            $other = [VirtuaTest]::OtherWindow($player.Id, $window)
            if ($other -ne [IntPtr]::Zero) { $other }
        }
        [VirtuaTest]::Capture(@($shortcuts), "$case/01-shortcuts.png")
        [VirtuaTest]::Command($shortcuts, 2)
        [VirtuaTest]::Focus($window)
        [VirtuaTest]::Key($window, 0x54)
        [VirtuaTest]::Type($window, 'Offline movie note')
        [VirtuaTest]::Capture(@($window), "$case/02-offline-chat-composer.png")
        [VirtuaTest]::Type($window, "`r")
        Start-Sleep -Milliseconds 300
        [VirtuaTest]::Capture(@($window), "$case/03-offline-chat-sent.png")
        if (![VirtuaTest]::MenuEnabled($window, 0x8ef2)) { throw 'The chat window is not available during offline recording' }
        [VirtuaTest]::Command($window, 0x8ef2)
        $chat = Find-Window $player 'Movie chat'
        if ([VirtuaTest]::Read($chat, 8100) -notmatch 'Offline movie note') { throw 'Earlier movie chat is missing from the window' }
        $localLine = 'This long local message wraps across the screen and is sent directly from the offline movie chat window.'
        [VirtuaTest]::SetText($chat, 8101, $localLine)
        [VirtuaTest]::Command($chat, 8110)
        [void](Wait-For 'the movie chat window to display the sent message' { [VirtuaTest]::Read($chat, 8100).Contains($localLine) })
        [VirtuaTest]::Capture(@($window, $chat), "$case/06-offline-recording-chat-window.png")
        Start-Sleep -Milliseconds 1500
        [VirtuaTest]::Command($window, 0x80e3)
        [void](Wait-For 'offline movie chat companion' { Test-Path -LiteralPath "$movie.chat" })
        Assert-MovieChat $movie 'Offline movie note'
        if ([IO.File]::ReadAllText("$movie.chat") -notmatch '(?m)^\d+\tOffline movie note\r?$') { throw 'Offline chat included a nickname' }
        Assert-MovieChat $movie $localLine
        [void][VirtuaTest]::PostMessage($chat, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
        [VirtuaTest]::Command($window, 0x8ef0)
        $options = Find-Window $player 'Automatic Movies and Chat'
        [VirtuaTest]::Capture(@($options), "$case/05-independent-chat-options.png")
        [VirtuaTest]::Command($options, 2)
        [VirtuaTest]::Command($window, 0x80e2)
        $picker = Wait-For 'offline movie picker' {
            $other = [VirtuaTest]::OtherWindow($player.Id, $window)
            if ($other -ne [IntPtr]::Zero -and $other -ne $chat -and $other -ne $options) { $other }
        }
        if (![VirtuaTest]::ChooseFile($picker, $movie)) { throw 'Movie picker has no file name field' }
        [void](Wait-For 'the chat window menu to enable during playback' { [VirtuaTest]::MenuEnabled($window, 0x8ef2) })
        [VirtuaTest]::Command($window, 0x8ef2)
        $chat = Find-Window $player 'Movie chat'
        if ([VirtuaTest]::IsWindowEnabled([VirtuaTest]::GetDlgItem($chat, 8101))) { throw 'Playback chat window accepts input' }
        [void](Wait-For 'recorded chat in the playback transcript' { [VirtuaTest]::Read($chat, 8100).Contains($localLine) })
        [VirtuaTest]::Capture(@($window, $chat), "$case/07-offline-playback-chat-window.png")
        Write-Output 'PASS menu shortcuts, offline chat window in recording and playback, wrapped chat, and separate VMV chat companion'
    } finally { Stop-Player $player }

    if ($OriginalVirtuaNES) {
        $stock = (New-Item -ItemType Directory -Path "$case/original-097").FullName
        foreach ($file in 'VirtuaNES.exe','English.vlp') { Copy-Item -LiteralPath "$OriginalVirtuaNES/$file" -Destination $stock }
        $config = "[Graphics]`r`nSystemMemory=1`r`n[Movie]`r`nLoopPlay=1`r`n[Emulation]`r`nBackground=1"
        $config | Set-Content -Encoding Ascii -LiteralPath "$stock/VirtuaNES.ini"
        $player = Start-Process -FilePath "$stock/VirtuaNES.exe" -WorkingDirectory $stock -PassThru
        try {
            $window = Find-Window $player 'VirtuaNES'
            [VirtuaTest]::Command($window, 0x8000)
            $picker = Find-Window $player 'Open'
            if (![VirtuaTest]::ChooseFile($picker, $rom)) { throw 'Stock ROM picker has no file name field' }
            $window = Find-Window $player 'VirtuaNES - NetplayFixture'
            [VirtuaTest]::Command($window, 0x80e2)
            $picker = Wait-For 'stock movie picker' {
                $other = [VirtuaTest]::OtherWindow($player.Id, $window)
                if ($other -ne [IntPtr]::Zero) { $other }
            }
            if (![VirtuaTest]::ChooseFile($picker, $movie)) { throw 'Stock movie picker has no file name field' }
            [void](Wait-For 'stock movie playback to enable Stop' {
                if ([VirtuaTest]::OtherWindow($player.Id, $window) -eq [IntPtr]::Zero) {
                    [VirtuaTest]::MenuEnabled($window, 0x80e3)
                }
            })
            [VirtuaTest]::Capture(@($window), "$case/04-original-097-vmv-playback.png")
            Write-Output 'PASS original VirtuaNES 0.97 opened and played the new VMV'
        } finally {
            if (!$player.HasExited) {
                if ($window) { [void][VirtuaTest]::PostMessage($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) }
                if (!$player.WaitForExit(2000)) { Stop-Process -Id $player.Id }
            }
        }
    }
}

function Enter-Kaillera($Process, $Main) {
    [VirtuaTest]::Command($Main, 0x8ef1)
}

function Test-AviChat($Case, $Rom, $Movie) {
    $aviPaths = @()
    foreach ($enabled in 0,1) {
        $folder = (New-Item -ItemType Directory -Path "$Case/avi-chat-$enabled").FullName
        $player = Start-Player $folder $GuestBuild $Rom $directoryPort (Free-Port) 0 '' $enabled
        $child = $null
        try {
            $window = Find-Window $player 'VirtuaNES-K 0.97.2 - '
            if (![VirtuaTest]::MenuEnabled($window, 0x80e8)) { throw 'AVI conversion is grayed out during gameplay' }
            [VirtuaTest]::Command($window, 0x80e8)
            $child = Wait-For 'the standalone converter process' {
                Get-Process -Name 'VirtuaNES-K' | Where-Object {
                    $_.Id -ne $player.Id -and $_.Path -eq $player.Path
                } | Select-Object -First 1
            }
            $converter = Find-Window $child ''
            $avi = "$folder/test.avi"
            if ([VirtuaTest]::Read($converter, 5003) -ne $Rom) { throw 'Converter did not prefill the running ROM' }
            Copy-Item -LiteralPath $Rom -Destination "$folder/fixture.nes"
            Copy-Item -LiteralPath $Movie -Destination "$folder/session.vmv"
            Copy-Item -LiteralPath "$Movie.chat" -Destination "$folder/session.vmv.chat"
            [VirtuaTest]::SetText($converter, 5003, '.\fixture.nes')
            [VirtuaTest]::SetText($converter, 5004, '.\session.vmv')
            [VirtuaTest]::SetText($converter, 5005, '.\test.avi')
            $convert = [VirtuaTest]::GetDlgItem($converter, 5006)
            if (![VirtuaTest]::IsWindowEnabled($convert)) { throw 'The default AVI Convert button is grayed out' }
            [VirtuaTest]::Capture(@($window, $converter), "$folder/converter-with-rom-open.png")
            [void][VirtuaTest]::PostMessage($convert, 0xf5, [IntPtr]::Zero, [IntPtr]::Zero)
            $done = Wait-For 'AVI conversion to finish' {
                $other = [VirtuaTest]::OtherWindow($child.Id, $converter)
                if ($other -ne [IntPtr]::Zero) { $other }
            } 20
            [VirtuaTest]::Capture(@($done), "$folder/conversion.png")
            if ([VirtuaTest]::DialogText($done) -notmatch 'Convert Finished' -or !(Test-Path -LiteralPath $avi)) { throw 'AVI converter did not report success' }
            [VirtuaTest]::Command($done, 1)
            [VirtuaTest]::Command($converter, 2)
            $aviPaths += $avi
        } finally {
            if ($child -and !$child.WaitForExit(2000)) { Stop-Process -Id $child.Id }
            Stop-Player $player
        }
    }
    [VirtuaTest]::CaptureAviChat($aviPaths[1], $aviPaths[0], "$Case/04-chat-during-game.png", "$Case/07-avi-chat-off-and-on.png")
    Write-Output 'PASS AVI conversion with chat off and on, wrapping, and the same glyph pixels as live chat'
}

function Test-Kaillera($Fixture, [switch]$Browser, [int]$SessionPlayers = 2) {
    $case = (New-Item -ItemType Directory -Path "$work/kaillera-$(if ($Browser) {'browser'} else {"$SessionPlayers-players"})").FullName
    $folder = (New-Item -ItemType Directory -Path "$case/roms").FullName
    $openedRom = ''
    if ($Browser -and (Test-Path -LiteralPath $KnownRom)) { Copy-Item -LiteralPath $KnownRom -Destination $folder }
    elseif (!$Browser -and $SessionPlayers -eq 1) {
        $outside = (New-Item -ItemType Directory -Path "$case/other-folder").FullName
        $openedRom = New-Fixture $outside
    }
    else { [void](New-Fixture $folder) }
    if (!$Browser) { Set-Content -LiteralPath "$case/kaillera-fixture-players.txt" -Value $SessionPlayers -Encoding Ascii }
    $player = Start-Player $case $GuestBuild $openedRom $directoryPort (Free-Port) 0 $Fixture 1 0 1 ([int]($SessionPlayers -lt 3))
    try {
        $window = Find-Window $player $(if ($openedRom) { 'VirtuaNES-K 0.97.2 - NetplayFixture' } else { 'VirtuaNES-K' })
        [VirtuaTest]::Place($window, 80, 80)
        Enter-Kaillera $player $window
        if ($Browser) {
            $dialog = Wait-For 'the packaged Kaillera browser' {
                $other = [VirtuaTest]::OtherWindow($player.Id, $window)
                if ($other -ne [IntPtr]::Zero) { $other }
            }
            [VirtuaTest]::Capture(@($dialog), "$case/01-kaillera-browser.png")
            [void][VirtuaTest]::PostMessage($dialog, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
            Write-Output "PASS packaged $GuestBuild Kaillera browser opened"
            return
        }
        $window = Find-Window $player 'VirtuaNES-K 0.97.2 - NetplayFixture'
        [void](Wait-For 'Kaillera automatic movie' { Find-File $case '*.vmv' })
        if ((Get-Content -Raw "$case/kaillera-fixture-title.txt") -notmatch '^NetplayFixture\.nes \[[\dA-F]{8}\]$') { throw 'Kaillera fallback name has the wrong format' }
        if ((Get-Content -Raw "$case/kaillera-fixture-app.txt") -ne 'VirtuaNES-K 0.97.2') { throw 'Kaillera app name contains an unexpected version or suffix' }
        [VirtuaTest]::Key($window, 0x54)
        Start-Sleep -Milliseconds 90
        [VirtuaTest]::Type($window, "Kaillera chat and movie`r")
        Start-Sleep -Milliseconds 200
        [VirtuaTest]::Capture(@($window), "$case/01-kaillera-chat.png")
        [VirtuaTest]::Command($window, 0x8150)
        [void](Wait-For 'Kaillera state slot 0' { Find-File $case '*.st0' })
        [VirtuaTest]::Command($window, 0x8140)
        [void](Wait-For 'second Kaillera movie after state transfer' { @(Get-ChildItem "$case/movie" -Filter '*.vmv').Count -ge 2 })
        [VirtuaTest]::Capture(@($window), "$case/02-kaillera-state.png")
        [VirtuaTest]::Command($window, 0x80d1)
        Start-Sleep -Milliseconds 300
        $first = Get-ChildItem "$case/movie" -Filter '*.vmv' | Sort-Object Name | Select-Object -First 1
        Assert-MovieChat $first.FullName 'Kaillera fixture: Kaillera chat and movie'
        Assert-Adapter $first.FullName ($SessionPlayers -gt 2)
        if ($openedRom) {
            if (Get-ChildItem -LiteralPath $folder -File) { throw 'Kaillera copied the external ROM into the configured folder' }
            Write-Output 'PASS Kaillera identified and hosted an opened ROM outside the configured ROM folder'
        }
        Write-Output "PASS $GuestBuild Kaillera API fixture ($SessionPlayers players), automatic Four Score, app version, ROM title, chat, movie and state"
    } finally { Stop-Player $player }

    if (!$Browser -and $SessionPlayers -eq 2 -and (Test-Path -LiteralPath $KnownRom)) {
        $known = (New-Item -ItemType Directory -Path "$case/known-title").FullName
        $folder = (New-Item -ItemType Directory -Path "$known/roms").FullName
        # The No-Intro headered DAT includes all 16 header bytes in its digest.
        Copy-Item -LiteralPath $KnownRom -Destination "$folder/Renamed.nes"
        $player = Start-Player $known $GuestBuild '' $directoryPort (Free-Port) 0 $Fixture
        try {
            $window = Find-Window $player 'VirtuaNES-K'
            Enter-Kaillera $player $window
            $window = Find-Window $player 'VirtuaNES-K 0.97.2 - Renamed'
            [void](Wait-For 'known ROM movie' { Find-File $known '*.vmv' })
            if ((Get-Content -Raw "$known/kaillera-fixture-title.txt") -ne 'Mario Bros. (World)') { throw 'Compiled database did not recognize the renamed cartridge' }
            [VirtuaTest]::Capture(@($window), "$case/03-known-rom-title.png")
            Write-Output 'PASS compiled SHA-256 title and Kaillera startup for a renamed NES 2.0 cartridge'
        } finally { Stop-Player $player }
    }
}

function Read-KailleraCatalog($Case, $Fixture, $Phase) {
    $path = "$Case/kaillera-fixture-games.txt"
    if (Test-Path -LiteralPath $path) { Move-Item -LiteralPath $path -Destination "$Case/catalog-before-$Phase.txt" }
    $player = Start-Player $Case $GuestBuild '' $directoryPort (Free-Port) 0 $Fixture
    try {
        $window = Find-Window $player 'VirtuaNES-K'
        Enter-Kaillera $player $window
        [void](Wait-For 'the Kaillera ROM catalog' { Test-Path -LiteralPath $path })
    } finally { Stop-Player $player }
    Get-Content -LiteralPath $path
}

function Test-RomCache($Fixture) {
    $case = (New-Item -ItemType Directory -Path "$work/rom-cache").FullName
    $folder = (New-Item -ItemType Directory -Path "$case/roms/nested" -Force).FullName
    $rom = New-Fixture $folder
    foreach ($name in 'Kept','Changed','Removed') { Copy-Item -LiteralPath $rom -Destination "$folder/$name.nes" }
    $image = [IO.File]::ReadAllBytes($rom)
    $image[7] = $image[7] -bor 8
    $image[12] = 2
    [IO.File]::WriteAllBytes("$folder/Nes2.nes", $image)
    Compress-Archive -LiteralPath "$folder/Nes2.nes" -DestinationPath "$folder/Nes2.zip"
    $image[9] = 1
    [IO.File]::WriteAllBytes("$folder/ExtendedSize.nes", $image)
    New-Item -ItemType File -Path "$case/kaillera-fixture-list-only.txt" | Out-Null
    $first = @(Read-KailleraCatalog $case $Fixture 'first')
    if ($first.Count -ne 6 -or !(Test-Path -LiteralPath "$case/rom-list.cache")) { throw 'The initial ROM cache is incomplete' }
    $nes2 = @($first | Where-Object { $_ -match '^Nes2\.(nes|zip) \[[0-9A-F]{8}\]$' })
    if ($nes2.Count -ne 2 -or $first -like 'ExtendedSize.nes *') { throw 'The catalog did not recognize the supported NES 2.0 layouts' }
    $kept = $first | Where-Object { $_ -like 'Kept.nes *' }
    $oldTitle = $first | Where-Object { $_ -like 'Changed.nes *' }
    $bytes = [IO.File]::ReadAllBytes("$folder/Changed.nes")
    $bytes[100] = 43
    [IO.File]::WriteAllBytes("$folder/Changed.nes", $bytes)
    Copy-Item -LiteralPath $rom -Destination "$folder/Added.nes"
    Move-Item -LiteralPath "$folder/Removed.nes" -Destination "$case/Removed.nes"
    $held = [IO.File]::Open("$folder/Kept.nes", 'Open', 'ReadWrite', 'None')
    try {
        $next = @(Read-KailleraCatalog $case $Fixture 'updated')
        $newTitle = $next | Where-Object { $_ -like 'Changed.nes *' }
        if ($next.Count -ne 6 -or $next -notcontains $kept -or !$newTitle -or $newTitle -eq $oldTitle -or
            $next -like 'Removed.nes *' -or !($next -like 'Added.nes *')) { throw 'The ROM cache did not reuse, rescan, add, and remove the expected entries' }
        $time = (Get-Item -LiteralPath "$case/rom-list.cache").LastWriteTimeUtc
        $again = @(Read-KailleraCatalog $case $Fixture 'unchanged')
        if (($again -join "`n") -ne ($next -join "`n") -or (Get-Item -LiteralPath "$case/rom-list.cache").LastWriteTimeUtc -ne $time) {
            throw 'An unchanged ROM scan rebuilt the cache'
        }
    } finally { $held.Dispose() }
    Write-Output 'PASS persistent ROM cache reuses locked unchanged metadata, rescans changes, adds new ROMs, and removes missing ROMs'
}

function New-DiskFixture($Folder, [switch]$Headered) {
    $bios = New-Object byte[] 8192
    $bios[0] = 0x4c
    $bios[2] = 0xe0
    foreach ($index in 8187,8189,8191) { $bios[$index] = 0xe0 }
    [IO.File]::WriteAllBytes("$Folder/DISKSYS.ROM", $bios)
    $offset = if ($Headered) { 16 } else { 0 }
    $disk = New-Object byte[] (131000 + $offset)
    if ($Headered) { [Array]::Copy([byte[]](70,68,83,26,2), $disk, 5) }
    foreach ($side in 0,65500) {
        $disk[$offset + $side] = 1
        [Array]::Copy([Text.Encoding]::ASCII.GetBytes('*NINTENDO-HVC*'), 0, $disk, ($offset + $side + 1), 14)
    }
    [IO.File]::WriteAllBytes("$Folder/roms/DiskFixture.fds", $disk)
}

function Test-KailleraDisk($Fixture, [switch]$Headered) {
    $case = (New-Item -ItemType Directory -Path "$work/disk-$Headered").FullName
    New-Item -ItemType Directory -Path "$case/roms" | Out-Null
    New-DiskFixture $case -Headered:$Headered
    $player = Start-Player $case $GuestBuild '' 0 (Free-Port) 0 $Fixture
    try {
        Enter-Kaillera $player (Find-Window $player 'VirtuaNES-K')
        $window = Find-Window $player 'VirtuaNES-K 0.97.2 - DiskFixture'
        [void](Wait-For 'FDS movie' { Find-File $case '*.vmv' })
        [VirtuaTest]::Command($window, 0x8120)
        [VirtuaTest]::Command($window, 0x8122)
        [void](Wait-For 'FDS eject and side B' {
            (Test-Path "$case/kaillera-disk.txt") -and ((Get-Content "$case/kaillera-disk.txt") -join ',') -eq '1,3'
        })
        Write-Output "PASS Kaillera FDS startup, eject and side B (headered=$Headered)"
    } finally { Stop-Player $player }
}

function Test-DirectDisk {
    $port = Free-Port -Udp:$UdpNetplay
    $players = @()
    $windows = @()
    $folders = @()
    try {
        foreach ($n in 0,1) {
            $folder = (New-Item -ItemType Directory "$work/direct-disk-$n").FullName
            $folders += $folder
            New-Item -ItemType Directory "$folder/roms" | Out-Null
            New-DiskFixture $folder -Headered:($n -eq 1)
            $save = New-Object byte[] 32
            [Array]::Copy([Text.Encoding]::ASCII.GetBytes('VirtuaNES DI'), $save, 12)
            $save[12] = 16
            $save[13] = 2
            $save[22] = 2
            $save[24] = 1
            $save[28] = 120
            $save[31] = 65 + $n
            [IO.File]::WriteAllBytes("$folder/roms/DiskFixture.dsv", $save)
            $players += Start-Player $folder $GuestBuild "$folder/roms/DiskFixture.fds" 0 $port
            $windows += Find-Window $players[$n] 'VirtuaNES-K 0.97.2 - DiskFixture'
            [VirtuaTest]::Command($windows[$n], 0x80d0)
            $dialog = Find-Window $players[$n] 'VirtuaNES-K Netplay'
            [VirtuaTest]::ChooseCombo($dialog, 8155, [int]$UdpNetplay.IsPresent)
            if ($n -eq 0) {
                $hosting = $dialog
                [VirtuaTest]::ChooseCombo($dialog, 8104, 0)
                [VirtuaTest]::SetText($dialog, 8105, [string]$port)
            } else {
                [void][VirtuaTest]::CheckRadioButton($dialog, 8100, 8102, 8102)
                [VirtuaTest]::Command($dialog, 8102)
                [VirtuaTest]::SetText($dialog, 8106, "127.0.0.1:$port")
            }
            [VirtuaTest]::SetCheck($dialog, 8108, $false)
            [VirtuaTest]::SetText($dialog, 8107, "Player$n")
            [VirtuaTest]::Command($dialog, 1)
        }
        [void](Wait-For 'FDS admission' { [VirtuaTest]::Read($hosting, 8115) -eq '2 players connected.' })
        [VirtuaTest]::Command($hosting, 1)
        foreach ($folder in $folders) { [void](Wait-For 'FDS movie' { Find-File $folder '*.vmv' }) }
        Start-Sleep -Milliseconds 600
        [VirtuaTest]::Command($windows[0], 0x8120)
        Start-Sleep -Milliseconds 300
        [VirtuaTest]::Command($windows[0], 0x8122)
        Start-Sleep -Milliseconds 700
        foreach ($window in $windows) { [VirtuaTest]::Command($window, 0x80d1) }
        Start-Sleep -Milliseconds 500
        $reference = $null
        foreach ($folder in $folders) {
            $movie = Find-File $folder '*.vmv'
            $bytes = [IO.File]::ReadAllBytes($movie)
            $start = [BitConverter]::ToInt32($bytes, 44)
            $end = [BitConverter]::ToInt32($bytes, 48)
            $inputs = [BitConverter]::ToInt32($bytes, 52)
            $snapshot = [BitConverter]::ToString($bytes, $start, ($inputs - $start))
            $commands = [BitConverter]::ToString($bytes, $inputs, ($end - $inputs))
            if ($commands -notmatch 'F0-06-00.*F0-08-00') { throw "Missing synchronized disk commands in $movie" }
            if (!$snapshot.Contains('78-00-00-41')) { throw "Missing host disk change in $movie" }
            if ($reference -and $snapshot -ne $reference) { throw 'FDS starting states differ' }
            $reference = $snapshot
        }
    } finally { foreach ($player in $players) { Stop-Player $player } }
    if ([IO.File]::ReadAllBytes("$($folders[1])/roms/DiskFixture.dsv")[31] -ne 66) { throw 'Guest disk save overwritten' }
    Write-Output "PASS direct FDS netplay, disk changes and guest save isolation (UDP=$UdpNetplay)"
}

if ($DiskOnly) {
    Test-DirectDisk
    return
}

if ($KailleraOnly) {
    $directoryPort = Free-Port
    $dll = (Resolve-Path -LiteralPath $KailleraFixture).Path
    foreach ($count in 1,2,3,4) { Test-Kaillera $dll -SessionPlayers $count }
    Test-RomCache $dll
    Test-KailleraDisk $dll
    Test-KailleraDisk $dll -Headered
    return
}

function Send-GamePacket($Stream, [byte]$Kind, [byte[]]$Body, [switch]$Split) {
    [byte[]]$packet = @($Kind) + [BitConverter]::GetBytes([uint32]$Body.Length) + $Body
    if ($Split) {
        $Stream.Write($packet, 0, 2)
        Start-Sleep -Milliseconds 60
        $Stream.Write($packet, 2, 5)
        Start-Sleep -Milliseconds 60
        if ($Stream.DataAvailable) { throw 'Host confirmed an incomplete input packet' }
        $Stream.Write($packet, 7, $packet.Length - 7)
    } else {
        $Stream.Write($packet, 0, $packet.Length)
    }
}

function Read-GameBytes($Stream, [int]$Length) {
    $bytes = New-Object byte[] $Length
    $offset = 0
    while ($offset -lt $Length) {
        $count = $Stream.Read($bytes, $offset, $Length - $offset)
        if (!$count) { throw 'Game connection closed' }
        $offset += $count
    }
    return ,$bytes
}

function Read-GamePacket($Stream) {
    $header = Read-GameBytes $Stream 5
    $length = [BitConverter]::ToUInt32($header, 1)
    if ($length -gt 512KB) { throw "Unexpected game packet size $length" }
    @{ Kind = $header[0]; Body = (Read-GameBytes $Stream $length) }
}

function Read-RollbackFixtureRam($State) {
    $bytes = [IO.File]::ReadAllBytes($State)
    $ram = [Text.Encoding]::ASCII.GetString($bytes).IndexOf('RAM DATA')
    if ($ram -lt 0) { throw 'Rollback fixture state has no RAM block' }
    return @($bytes[$ram + 16], $bytes[$ram + 17])
}

function Test-Rollback([bool]$Enabled) {
    $case = (New-Item -ItemType Directory -Path "$work/rollback-$Enabled").FullName
    $rom = New-Fixture $case
    $image = [IO.File]::ReadAllBytes($rom)
    # Count vblanks and P2 A presses in the internal RAM cleared at game start.
    # The backdrop is red during vblanks 5 through 11 and green otherwise.
    [byte[]]$code = 0x78,0xd8,0xa2,0xff,0x9a,0xa9,0,0x8d,0,0x20,0x8d,1,0x20,
        0x2c,2,0x20,0x10,0xfb,0xee,0,0,0xa9,1,0x8d,0x16,0x40,0x4a,0x8d,0x16,0x40,
        0xad,0x17,0x40,0x29,1,0x18,0x6d,1,0,0x8d,1,0,
        0xa9,0x3f,0x8d,6,0x20,0xa9,0,0x8d,6,0x20,0xa5,0,
        0xc9,5,0x90,8,0xc9,12,0xb0,4,0xa9,0x16,0xd0,2,0xa9,0x1a,
        0x8d,7,0x20,0xa9,0,0x8d,6,0x20,0x8d,6,0x20,0x4c,0x0d,0x80
    [Array]::Copy($code, 0, $image, 16, $code.Length)
    [IO.File]::WriteAllBytes($rom, $image)
    $hash = [Security.Cryptography.SHA256]::Create()
    try { $identity = $hash.ComputeHash($image) } finally { $hash.Dispose() }
    $port = Free-Port
    $client = [Net.Sockets.TcpClient]::new()
    $instance = Start-Player "$case/host" $HostBuild $rom 0 $port
    try {
        $main = Find-Window $instance 'VirtuaNES-K 0.97.2 - NetplayFixture'
        Start-Sleep -Milliseconds 300
        [VirtuaTest]::Command($main, 0x80d0)
        $hosting = Find-Window $instance 'VirtuaNES-K Netplay'
        [VirtuaTest]::ChooseCombo($hosting, 8104, 0)
        [VirtuaTest]::SetCheck($hosting, 8103, $Enabled)
        if (!$Enabled) { [VirtuaTest]::ChooseCombo($hosting, 8131, 1) }
        [VirtuaTest]::Command($hosting, 1)
        [void](Wait-For 'the rollback host to listen' { [VirtuaTest]::Read($hosting, 8115) -match 'Waiting for a player' })
        $client.NoDelay = $true
        $client.Connect('127.0.0.1', $port)
        $stream = $client.GetStream()
        $stream.ReadTimeout = 4500
        $capabilities = if ($Enabled) { 34 } else { 2 }
        [byte[]]$hello = [Text.Encoding]::ASCII.GetBytes('VNK3') + @($capabilities) + $identity + [Text.Encoding]::ASCII.GetBytes('Split input fixture')
        Send-GamePacket $stream 1 $hello
        $starting = $false
        do {
            $packet = Read-GamePacket $stream
            if ($packet.Kind -eq 8) { Send-GamePacket $stream 8 $packet.Body }
            if ($packet.Kind -eq 9) {
                Send-GamePacket $stream 9 @(255)
                if (!$starting) {
                    [void](Wait-For 'the split input fixture to join' { [VirtuaTest]::Read($hosting, 8115) -match '2 players' })
                    [VirtuaTest]::Command($hosting, 1)
                    $starting = $true
                }
            }
        } while ($packet.Kind -in 8,9)
        if ($packet.Kind -ne 2 -or $packet.Body.Length -lt 45 -or
            [bool]($packet.Body[3] -band 2) -ne $Enabled -or $packet.Body[41] -or $packet.Body[42]) {
            throw 'Host did not select the expected Back Buffer mode and zero delay'
        }
        foreach ($kind in 3,4,5) {
            if ((Read-GamePacket $stream).Kind -ne $kind) { throw 'Unexpected setup packet' }
        }
        if ($Enabled) {
            # Give the host time to fill the prediction window before saving confirmed RAM.
            Start-Sleep -Milliseconds 250
            $preview = "$case/predicted-frame.png"
            [VirtuaTest]::Capture(@($main), $preview)
            $bitmap = [Drawing.Bitmap]::new($preview)
            try {
                $pixel = $bitmap.GetPixel([int]($bitmap.Width / 2), [int]($bitmap.Height / 2))
                if ($pixel.R -le $pixel.G -or $pixel.R -le $pixel.B) {
                    throw 'The host did not display the predicted backdrop while waiting for input'
                }
            } finally { $bitmap.Dispose() }
            [VirtuaTest]::Command($main, 0x8150)
            $state = Wait-For 'a confirmed state while remote input is pending' { Find-File "$case/host" '*.st0' }
            if ((Read-RollbackFixtureRam $state) -join ',' -ne '0,0') { throw 'The saved state contains predicted frames' }
        }
        foreach ($tick in 0..7) {
            $pad = [byte]($tick -eq 3)
            [byte[]]$padPacket = [BitConverter]::GetBytes([uint32]$tick) + @($pad)
            Send-GamePacket $stream 6 $padPacket -Split:($tick -eq 3)
            $frame = Read-GamePacket $stream
            if ($frame.Kind -ne 7 -or [BitConverter]::ToUInt32($frame.Body, 0) -ne $tick -or $frame.Body[5] -ne $pad) {
                throw "Incorrect confirmed input for frame $tick"
            }
        }
        if ($Enabled) {
            [VirtuaTest]::Command($main, 0x8151)
            $state = Wait-For 'confirmed state after the late button press' { Find-File "$case/host" '*.st1' }
            $ram = Read-RollbackFixtureRam $state
            if ($ram[0] -lt 7 -or $ram[0] -gt 8 -or $ram[1] -ne 1) {
                throw "Late input should affect confirmed RAM exactly once, got $($ram -join ',')"
            }
        }
    } finally {
        $client.Dispose()
        Stop-Player $instance
    }
    $movie = Find-File "$case/host" '*.vmv'
    if (!$movie -or [BitConverter]::ToUInt32([IO.File]::ReadAllBytes($movie), 56) -ne 8) {
        throw 'The movie should contain exactly the eight confirmed frames'
    }
    Write-Output "PASS Back Buffer $Enabled with split TCP input, confirmed frame ordering, and movie frame count"
}

function Test-Spectators {
    $case = (New-Item -ItemType Directory -Path "$work/spectators").FullName
    $rom = New-Fixture $case
    [byte[]]$save = 0..8191 | ForEach-Object { [byte](($_ * 31 + 73) -band 255) }
    [IO.File]::WriteAllBytes("$case/NetplayFixture.sav", $save)
    $port = Free-Port
    $instances = @()
    try {
        $instances += Start-Player "$case/host" $HostBuild $rom 0 $port 0 '' 1 1
        $hostMain = Find-Window $instances[0] 'VirtuaNES-K 0.97.2 - NetplayFixture'
        [VirtuaTest]::Command($hostMain, 0x80d0)
        $hosting = Find-Window $instances[0] 'VirtuaNES-K Netplay'
        [VirtuaTest]::ChooseCombo($hosting, 8104, 0)
        [VirtuaTest]::SetText($hosting, 8105, [string]$port)
        [VirtuaTest]::SetText($hosting, 8107, 'Host')
        [VirtuaTest]::SetCheck($hosting, 8117, $true)
        [VirtuaTest]::SetCheck($hosting, 8119, $true)
        [VirtuaTest]::SetCheck($hosting, 8103, $BackBuffer)
        [VirtuaTest]::Command($hosting, 1)

        foreach ($name in 'Viewer','LatePlayer','Overflow') {
            $peerDir = (New-Item -ItemType Directory -Path "$case/$name").FullName
            $localRom = "$peerDir/NetplayFixture.nes"
            Copy-Item -LiteralPath $rom -Destination $localRom
            [IO.File]::WriteAllBytes("$peerDir/NetplayFixture.sav", (New-Object byte[] 8192))
            $peer = Start-Player $peerDir $GuestBuild $localRom 0 $port 0 '' 1 1
            $instances += $peer
            $main = Find-Window $peer 'VirtuaNES-K 0.97.2 - NetplayFixture'
            [VirtuaTest]::Command($main, 0x80d0)
            $join = Find-Window $peer 'VirtuaNES-K Netplay'
            [void][VirtuaTest]::CheckRadioButton($join, 8100, 8102, 8102)
            [VirtuaTest]::Command($join, 8102)
            [void](Wait-For 'the Back Buffer checkbox to become disabled for the guest' {
                ![VirtuaTest]::IsWindowEnabled([VirtuaTest]::GetDlgItem($join, 8103))
            })
            [VirtuaTest]::SetText($join, 8106, "127.0.0.1:$port")
            [VirtuaTest]::SetText($join, 8107, $name)
            [VirtuaTest]::SetCheck($join, 8118, ($name -eq 'Viewer'))
            [VirtuaTest]::Command($join, 1)

            if ($name -eq 'Viewer') {
                [void](Wait-For 'spectator in the waiting game' { [VirtuaTest]::Read($join, 8115) -match 'Spectating' })
                [VirtuaTest]::Command($hosting, 1)
                $hostChat = Find-Window $instances[0] 'Netplay chat'
            }
            $chat = Find-Window $peer $(if ($name -eq 'LatePlayer') {'Netplay chat'} else {'Spectator chat'})
            if ([VirtuaTest]::IsWindowEnabled([VirtuaTest]::GetDlgItem($chat, 8110)) -ne ($name -eq 'LatePlayer')) {
                throw "Unexpected chat permissions for $name"
            }
            if ($name -ne 'LatePlayer') {
                foreach ($command in 0x8000,0x8103,0x8140) {
                    if ([VirtuaTest]::MenuEnabled($main, $command)) {
                        throw "Spectator $name could open a ROM or load a state"
                    }
                }
            }
            [VirtuaTest]::SetText($hostChat, 8101, "Game continued with $name")
            [VirtuaTest]::Command($hostChat, 8110)
            [void](Wait-For "$name to receive a live frame" {
                [VirtuaTest]::Read($chat, 8100).Contains("Host: Game continued with $name")
            })
            [VirtuaTest]::Command($main, 0x8150)
            $saved = Wait-For "$name to save an emulated frame" { Find-File $peerDir '*.st0' }
            $bytes = [IO.File]::ReadAllBytes($saved)
            $ram = [Text.Encoding]::ASCII.GetString($bytes).IndexOf('RAM DATA')
            if ($ram -lt 0) { throw "No RAM in $name snapshot" }
            $size = [BitConverter]::ToUInt32($bytes, $ram + 12)
            $offset = $ram + 16 + $size - $save.Length
            if ([Convert]::ToBase64String($bytes, $offset, $save.Length) -ne [Convert]::ToBase64String($save)) {
                throw "Host SRAM was not synchronized to $name"
            }
        }
        Stop-Player $instances[3]
        [VirtuaTest]::SetText($hostChat, 8101, 'Game continued after spectator left')
        [VirtuaTest]::Command($hostChat, 8110)
        $lateChat = Find-Window $instances[2] 'Netplay chat'
        [void](Wait-For 'play to continue after spectator disconnect' {
            [VirtuaTest]::Read($lateChat, 8100).Contains('Host: Game continued after spectator left')
        })
        Write-Output 'PASS waiting spectator, live player join, overflow spectator, synchronized SRAM, and spectator disconnect'
    } finally {
        foreach ($instance in $instances) { Stop-Player $instance }
    }
}

function Test-DeferredHost {
    $case = (New-Item -ItemType Directory -Path "$work/deferred-host").FullName
    $rom = New-Fixture $case
    $port = Free-Port -Udp:$UdpNetplay
    $instances = @()
    $chatWindow = [int]$SecureBuild.IsPresent
    try {
        $instances += Start-Player "$case/host" $HostBuild '' 0 $port 0 '' 1 $chatWindow
        $hostMain = Find-Window $instances[0] 'VirtuaNES-K 0.97.2'
        [VirtuaTest]::Command($hostMain, 0x80d0)
        $hosting = Find-Window $instances[0] 'VirtuaNES-K Netplay'
        [void][VirtuaTest]::CheckRadioButton($hosting, 8100, 8102, 8100)
        [VirtuaTest]::Command($hosting, 8100)
        [VirtuaTest]::SetText($hosting, 8105, [string]$port)
        if ($UdpNetplay) { [VirtuaTest]::ChooseCombo($hosting, 8155, 1) }
        if ($SecureBuild) {
            [VirtuaTest]::Command($hosting, 8152)
            $encryption = Find-Window $instances[0] 'Netplay Encryption'
            [VirtuaTest]::Command($encryption, 8159)
            $advanced = Find-Window $instances[0] 'Advanced Encryption'
            [VirtuaTest]::ChooseCombo($advanced, 8161, 2)
            [VirtuaTest]::ChooseCombo($advanced, 8164, 2)
            [VirtuaTest]::ChooseCombo($advanced, 8165, 1)
            [VirtuaTest]::Command($advanced, 2)
            [VirtuaTest]::Command($encryption, 2)
        }
        [VirtuaTest]::Command($hosting, 1)
        $picker = Find-Window $instances[0] 'Choose a ROM to host'
        [VirtuaTest]::SetFileName($picker, $rom)
        try {
            [void](Wait-For 'host to wait after selecting a ROM' {
                [VirtuaTest]::Read($hosting, 8115).Contains('Waiting for a player')
            })
        } catch {
            $status = [VirtuaTest]::Read($hosting, 8115)
            throw "$_. Netplay status was '$status'."
        }
        if ([VirtuaTest]::Find($instances[0].Id, 'VirtuaNES-K 0.97.2 - NetplayFixture') -ne [IntPtr]::Zero) {
            throw 'The host started its ROM before starting the netplay game.'
        }
        $link = "virtuanes://127.0.0.1:$port" + $(if ($UdpNetplay) { '?transport=udp' } else { '' })
        $instances += Start-Player "$case/guest" $GuestBuild $link 0 $port 0 '' 1 $chatWindow
        $joining = Find-Window $instances[1] 'VirtuaNES-K Netplay'
        if ([VirtuaTest]::Read($joining, 8106) -ne "127.0.0.1:$port") { throw 'The link did not prefill the host address.' }
        if ($SecureBuild) {
            [VirtuaTest]::Command($joining, 8152)
            $encryption = Find-Window $instances[1] 'Netplay Encryption'
            [VirtuaTest]::Command($encryption, 8159)
            $advanced = Find-Window $instances[1] 'Advanced Encryption'
            [VirtuaTest]::ChooseCombo($advanced, 8163, 1)
            [VirtuaTest]::Command($advanced, 2)
            [VirtuaTest]::Command($encryption, 2)
        }
        [VirtuaTest]::Command($joining, 1)
        [void](Wait-For 'guest to join by URL' { [VirtuaTest]::Read($joining, 8115).Contains('Joined as P2') })
        [VirtuaTest]::Command($hosting, 1)
        foreach ($instance in $instances) { [void](Find-Window $instance 'VirtuaNES-K 0.97.2 -') }
        if ($SecureBuild) {
            $game = Find-Window $instances[1] 'VirtuaNES-K 0.97.2 -'
            [VirtuaTest]::Command($game, 0x8ef4)
            $encryption = Find-Window $instances[1] 'Netplay Encryption'
            $version = if ($UdpNetplay) { 'DTLSv?1\.3' } else { 'TLSv?1\.3' }
            $connection = [VirtuaTest]::Read($encryption, 8160)
            if ($connection -notmatch $version -or $connection -notmatch 'CHACHA20-POLY1305' -or $connection -notmatch 'X25519MLKEM768') {
                throw "The connection info did not show the preferred cipher, group, and negotiated protocol. $connection"
            }
            [VirtuaTest]::Command($encryption, 2)
            Write-Output 'PASS advanced cipher and key exchange policies and live encryption info'
            $hostChat = Find-Window $instances[0] 'Netplay chat'
            $guestChat = Find-Window $instances[1] 'Netplay chat'
            [VirtuaTest]::SetText($hostChat, 8101, 'Encrypted host message')
            [VirtuaTest]::Command($hostChat, 8110)
            [void](Wait-For 'encrypted host chat on the guest' {
                [VirtuaTest]::Read($guestChat, 8100).Contains('Encrypted host message')
            })
            [VirtuaTest]::SetText($guestChat, 8101, 'Encrypted guest reply')
            [VirtuaTest]::Command($guestChat, 8110)
            [void](Wait-For 'encrypted guest chat on the host' {
                [VirtuaTest]::Read($hostChat, 8100).Contains('Encrypted guest reply')
            })
            Start-Sleep -Milliseconds 1000
            foreach ($instance in $instances) {
                $window = Find-Window $instance 'VirtuaNES-K 0.97.2 -'
                [VirtuaTest]::Command($window, 0x80d1)
            }
            foreach ($role in 'host','guest') {
                $movie = Wait-For "the $role movie to record netplay frames" {
                    $path = Find-File "$case/$role" '*.vmv'
                    if ($path -and [BitConverter]::ToUInt32([IO.File]::ReadAllBytes($path), 56) -ge 30) { $path }
                }
                Assert-MovieChat $movie 'Encrypted host message'
                Assert-MovieChat $movie 'Encrypted guest reply'
            }
            Write-Output 'PASS encrypted game frames and bidirectional chat in both netplay movies'
        }
        Write-Output 'PASS ROM selection without starting emulation, VirtuaNES URL join, and explicit game start'
    } finally {
        foreach ($instance in $instances) { Stop-Player $instance }
    }
}

if ($RollbackOnly) {
    Test-Rollback $true
    Test-Rollback $false
    return
}

if ($DeferredHostOnly) {
    Test-DeferredHost
    return
}

if ($SpectatorsOnly) {
    Test-Spectators
    return
}

$directoryPort = Free-Port
$httpPort = Free-Port
$httpBase = "http://127.0.0.1:$httpPort"
@{
    netplay_host = '127.0.0.1'
    netplay_port = $directoryPort
    zsnes = $false
    web_text = @{ title = 'NES Game Directory' }
} | ConvertTo-Json | Set-Content -Encoding Ascii -LiteralPath "$work/directory.json"
$directory = Start-Process -WindowStyle Hidden -FilePath $DirectoryExecutable -ArgumentList @('--config', ('"' + "$work/directory.json" + '"'), '--port', $httpPort) -PassThru -RedirectStandardOutput "$work/directory.log" -RedirectStandardError "$work/directory.err"
$players = @()
$failures = @()
$webEvidence = $null
try {
    [void](Wait-For 'ZBattle II to listen' { try { (Read-Listing $directoryPort) -eq "END`n" } catch { $false } })
    foreach ($build in @($HostBuild, $GuestBuild) | Select-Object -Unique) {
        try { Test-CartridgeGraphics $build }
        catch { $failures += "Cartridge graphics ($build) - $_"; Write-Warning $failures[-1] }
    }
    try { Test-ZippedRom }
    catch { $failures += "ZIP load - $_"; Write-Warning $failures[-1] }
    try { Test-OfflineMovie }
    catch { $failures += "Offline movie - $_"; Write-Warning $failures[-1] }
    try { Test-DeferredHost }
    catch { $failures += "Deferred host - $_"; Write-Warning $failures[-1] }
    foreach ($count in $PlayerCounts) {
        $case = (New-Item -ItemType Directory -Path "$work/$count-players").FullName
        $players = @()
        $windows = @()
        $dialogs = @()
        $capacity = $count
        $localLookup = $count -eq 3
        $port = Free-Port -Udp:$UdpNetplay
        $hostDir = (New-Item -ItemType Directory -Path "$case/1").FullName
        $romFolder = (New-Item -ItemType Directory -Path "$case/opened-roms").FullName
        $rom = New-Fixture $romFolder
        [byte[]]$save = 0..8191 | ForEach-Object { [byte]((($_ * 13) + 0xf0) -band 255) }
        [IO.File]::WriteAllBytes("$romFolder/NetplayFixture.sav", $save)

        try {
            $players += Start-Player $hostDir $HostBuild $rom $directoryPort $port 1 '' 1 0 1 ([int]($count -lt 3))
            $windows += Find-Window $players[0] 'VirtuaNES-K 0.97.2 - NetplayFixture'
            [VirtuaTest]::Place($windows[0], 40, 40)
            [VirtuaTest]::Focus($windows[0])
            [void](Wait-For 'offline automatic movie' { Find-File $hostDir '*.vmv' })
            [VirtuaTest]::Capture(@($windows[0]), "$case/00-offline-movie.png")
            [VirtuaTest]::Command($windows[0], 0x80d0)
            $dialogs += Find-Window $players[0] 'VirtuaNES-K Netplay'
            $hostDialog = $dialogs[0]
            if (![VirtuaTest]::Fits($hostDialog, 600, 400)) { throw 'The main netplay dialog exceeds 600 x 400' }
            [VirtuaTest]::ChooseCombo($hostDialog, 8155, [int]$UdpNetplay.IsPresent)
            [VirtuaTest]::SetText($hostDialog, 8105, [string]$port)
            [VirtuaTest]::SetText($hostDialog, 8107, 'Host')
            [VirtuaTest]::ChooseCombo($hostDialog, 8104, ($capacity - 2))
            [VirtuaTest]::SetCheck($hostDialog, 8108, !$localLookup)
            [VirtuaTest]::Command($hostDialog, 8153)
            $hostBrowser = Find-Window $players[0] 'Waiting Games'
            [VirtuaTest]::SetCheck($hostBrowser, 8111, $true)
            [VirtuaTest]::Command($hostBrowser, 2)
            [VirtuaTest]::SetCheck($hostDialog, 8110, $true)
            [VirtuaTest]::SetCheck($hostDialog, 8103, $BackBuffer)
            [VirtuaTest]::Command($hostDialog, 1)
            Wait-Roster $port 1 $capacity
            if ([VirtuaTest]::IsWindowEnabled([VirtuaTest]::GetDlgItem($hostDialog, 1))) { throw 'The host can start before a player joins' }
            [VirtuaTest]::Capture(@($hostDialog), "$case/01-host-waiting.png")
            $json = (Invoke-WebRequest -UseBasicParsing "$httpBase/api/v1/games").Content
            $entries = $json | ConvertFrom-Json
            $listing = $entries | Where-Object address -eq "127.0.0.1:$port"
            if ($listing.platform -ne 'virtuanes' -or $listing.server -ne 'Host' -or $listing.players -ne 1 -or $listing.limit -ne $capacity -or $listing.name -notmatch 'NetplayFixture') { throw 'The JSON listing did not show the host, roster, and game' }
            $expectedTransport = if ($UdpNetplay) { 'UDP' } else { 'TCP' }
            $expectedLink = "virtuanes://127.0.0.1:$port" + $(if ($UdpNetplay) { '?transport=udp' } else { '' })
            if ($listing.transport -ne $expectedTransport -or $listing.url -ne $expectedLink) { throw 'The listing has the wrong transport or protocol link' }
            $html = (Invoke-WebRequest -UseBasicParsing "$httpBase/games").Content
            if ($html -notmatch 'NES Game Directory' -or $html -notmatch "<td>1/$capacity(?:</td>|<td>)") { throw 'The web listing did not show the configured title and roster' }
            if ($BrowserExe -and $count -eq 2) { $webEvidence = @{ Folder = $case; Html = $html; Json = $json } }

            for ($i = 1; $i -lt $count; $i++) {
                $playerDir = "$case/$($i + 1)"
                $loadedRom = ''
                if ($localLookup) {
                    $library = (New-Item -ItemType Directory -Path "$playerDir/roms/nested" -Force).FullName
                    Copy-Item -LiteralPath $rom -Destination "$library/MatchingLocal.nes"
                    if ($i -eq 1) {
                        $outside = (New-Item -ItemType Directory -Path "$playerDir/another-game").FullName
                        $loadedRom = Join-Path $outside 'WrongGame.nes'
                        $bytes = [IO.File]::ReadAllBytes($rom)
                        $bytes[100] = 42
                        [IO.File]::WriteAllBytes($loadedRom, $bytes)
                    }
                }
                $players += Start-Player $playerDir $GuestBuild $loadedRom $directoryPort $port 0 '' 1 ([int]($i -eq 1)) ([int]($i -ne 1)) ([int]($count -lt 3))
                $windows += Find-Window $players[$i] $(if ($loadedRom) {'VirtuaNES-K 0.97.2 - WrongGame'} else {'VirtuaNES-K'})
                [VirtuaTest]::Place($windows[$i], (40 + ($i % 2) * 430), (40 + [Math]::Floor($i / 2) * 325))
                [VirtuaTest]::Command($windows[$i], 0x80d0)
                $dialogs += Find-Window $players[$i] 'VirtuaNES-K Netplay'
                $join = $dialogs[$i]
                [VirtuaTest]::ChooseCombo($join, 8155, [int]$UdpNetplay.IsPresent)
                [VirtuaTest]::SetText($join, 8107, "Guest$i")
                [VirtuaTest]::SetText($join, 8106, "127.0.0.1:$port")
                [VirtuaTest]::SetCheck($join, 8108, !$localLookup)
                if ($i -eq 1) {
                    [VirtuaTest]::Command($join, 8153)
                    $browser = Find-Window $players[$i] 'Waiting Games'
                    [VirtuaTest]::Command($browser, 8113)
                    [void](Wait-For 'the directory row in the emulator' { [VirtuaTest]::Read($browser, 8156) -match 'Select a game' })
                    $row = [VirtuaTest]::FirstGame($browser)
                    if (!$row.StartsWith("1/$capacity players  Host - NetplayFixture")) { throw 'The emulator listing did not show the host nickname and roster' }
                    [VirtuaTest]::Capture(@($browser), "$case/02-directory-list.png")
                    [VirtuaTest]::ChooseFirstGame($browser)
                    [VirtuaTest]::Command($browser, 2)
                }
                if ($count -eq 2) {
                    [VirtuaTest]::SetCheck($join, 8108, $false)
                    [VirtuaTest]::Command($join, 1)
                    [void](Wait-For 'ROM transfer to respect the disabled option' { [VirtuaTest]::Read($join, 8115) -match 'allow ROM transfer' })
                    [VirtuaTest]::Capture(@($join), "$case/02a-rom-transfer-disabled.png")
                    [VirtuaTest]::SetCheck($join, 8108, $true)
                    [VirtuaTest]::SetCheck($join, 8109, $false)
                    [VirtuaTest]::Command($join, 1)
                    [void](Wait-For 'host state to require guest opt-in' { [VirtuaTest]::Read($join, 8115) -match 'requires state transfer' })
                    [VirtuaTest]::Capture(@($join), "$case/02b-state-transfer-disabled.png")
                    [VirtuaTest]::SetCheck($join, 8109, $true)
                }
                [VirtuaTest]::Command($join, 1)
                [void](Wait-For "admission of player $($i + 1)" { [VirtuaTest]::Read($hostDialog, 8115) -eq "$($i + 1) players connected." })
                Wait-Roster $port ($i + 1) $capacity
                if (![VirtuaTest]::IsWindowEnabled([VirtuaTest]::GetDlgItem($hostDialog, 1))) { throw 'Start game must be available as soon as two players are connected' }
                if ($i -eq 1 -and $count -gt 2) { [VirtuaTest]::Capture(@($hostDialog), "$case/02c-two-connected-with-open-slots.png") }
            }

            if ($count -eq 2) {
                $extra = Start-Player "$case/overflow" $GuestBuild '' $directoryPort $port
                try {
                    $extraWindow = Find-Window $extra 'VirtuaNES-K'
                    [VirtuaTest]::Command($extraWindow, 0x80d0)
                    $extraJoin = Find-Window $extra 'VirtuaNES-K Netplay'
                    [VirtuaTest]::Command($extraJoin, 8153)
                    $extraBrowser = Find-Window $extra 'Waiting Games'
                    [VirtuaTest]::Command($extraBrowser, 8113)
                    [void](Wait-For 'a full waiting-game row' { [VirtuaTest]::FirstGame($extraBrowser).Contains('2/2 players') })
                    [VirtuaTest]::ChooseFirstGame($extraBrowser)
                    [VirtuaTest]::Command($extraBrowser, 2)
                    [VirtuaTest]::Command($extraJoin, 1)
                    [void](Wait-For 'a full game to reject an extra guest' { [VirtuaTest]::Read($extraJoin, 8115) -match 'waiting game is full' })
                    [VirtuaTest]::Capture(@($extraJoin), "$case/02d-full-waiting-game.png")
                } finally { Stop-Player $extra }
                [VirtuaTest]::Command($dialogs[1], 2)
                Wait-Roster $port 1 $capacity
                [VirtuaTest]::Command($windows[1], 0x80d0)
                $dialogs[1] = Find-Window $players[1] 'VirtuaNES-K Netplay'
                [VirtuaTest]::SetText($dialogs[1], 8106, "127.0.0.1:$port")
                [VirtuaTest]::Command($dialogs[1], 1)
                Wait-Roster $port 2 $capacity
                $json = (Invoke-WebRequest -UseBasicParsing "$httpBase/api/v1/games").Content
                $entries = $json | ConvertFrom-Json
                $listing = $entries | Where-Object address -eq "127.0.0.1:$port"
                $html = (Invoke-WebRequest -UseBasicParsing "$httpBase/games").Content
                if ($listing -or $html.Contains("virtuanes://127.0.0.1:$port")) { throw 'A full game remained in the web listing' }
                Write-Output 'PASS native waiting roster updates, full games reject extras, and the web listing shows only games with open seats'
            }

            [void](Wait-For 'all players and their pings in the host dialog' { [VirtuaTest]::Read($hostDialog, 8115) -eq "$count players connected." })
            for ($slot = 0; $slot -lt $count; $slot++) {
                if ([VirtuaTest]::Read($hostDialog, (8141 + $slot)) -notmatch '^\d+ ms$') { throw "Player $($slot + 1) has no displayed ping" }
            }
            if ($count -eq 3) {
                [VirtuaTest]::ChooseCombo($hostDialog, 8131, 4)
                foreach ($slot in 1..2) {
                    [void](Wait-For "player $($slot + 1) to see the shared delay status" { [VirtuaTest]::Read($dialogs[$slot], 8115) -match 'host sets the shared delay' })
                    if ([VirtuaTest]::IsWindowEnabled([VirtuaTest]::GetDlgItem($dialogs[$slot], 8131))) { throw 'A guest could edit the shared delay' }
                }
            }
            if ($count -eq 4) {
                [VirtuaTest]::SetCheck($hostDialog, 8130, $false)
                [VirtuaTest]::Command($hostDialog, 8130)
                for ($slot = 0; $slot -lt $count; $slot++) {
                    [void](Wait-For "player $($slot + 1) to see their delay control" { [VirtuaTest]::IsWindowEnabled([VirtuaTest]::GetDlgItem($dialogs[$slot], 8131)) })
                    [VirtuaTest]::ChooseCombo($dialogs[$slot], 8131, (3 + 2 * $slot))
                }
                [VirtuaTest]::Capture([IntPtr[]]$dialogs, "$case/02e-each-players-delay-choice.png")
            }
            [VirtuaTest]::Capture(@($hostDialog), "$case/02c-player-pings-and-delay.png")
            [VirtuaTest]::Command($hostDialog, 1)

            for ($i = 1; $i -lt $count; $i++) {
                [void](Wait-For "ROM and movie for guest $i" { (Find-File "$case/$($i + 1)" '*.nes') -and (Find-File "$case/$($i + 1)" '*.vmv') })
                if ($localLookup) {
                    $windows[$i] = Find-Window $players[$i] 'VirtuaNES-K 0.97.2 - MatchingLocal'
                    if (Test-Path -LiteralPath "$case/$($i + 1)/received") { throw 'A local match used ROM transfer' }
                }
            }
            if ($localLookup) {
                [VirtuaTest]::Capture([IntPtr[]]$windows, "$case/02f-local-library-rom-loaded.png")
                Write-Output 'PASS list and direct-address joins use matching renamed ROMs in the library with transfer disabled on both sides'
            }
            if ((Read-Listing $directoryPort $(if ($UdpNetplay) { 'LISTUDP' } else { 'LIST3' })) -ne "END`n") { throw 'Started game remained listed' }
            [VirtuaTest]::Capture([IntPtr[]]$windows, "$case/02d-game-input-delay.png")
            [VirtuaTest]::Command($windows[0], 0x8801)
            Start-Sleep -Milliseconds 150
            if ([VirtuaTest]::Find($players[0].Id, 'Cheat') -ne [IntPtr]::Zero) { throw 'Cheat dialog opened during netplay' }

            [VirtuaTest]::Key($windows[0], 0x54)
            if ($count -eq 2) {
                $seen = @{}
                [void](Wait-For 'both blinking cursor phases in the native chat composer' {
                    $probe = "$case/composer-probe.png"
                    [VirtuaTest]::Capture(@($windows[0]), $probe)
                    $cursor = if ([VirtuaTest]::ComposerCursor($probe)) { 'on' } else { 'off' }
                    if (!$seen.ContainsKey($cursor)) {
                        Copy-Item -LiteralPath $probe -Destination "$case/03a-composer-cursor-$cursor.png"
                        $seen[$cursor] = $true
                    }
                    $seen.Count -eq 2
                } 5)
            }
            Start-Sleep -Milliseconds 100
            [VirtuaTest]::Type($windows[0], 'Movie chat verified on this screen. Long messages wrap at spaces and keep the final words.')
            [VirtuaTest]::Capture(@($windows[0]), "$case/03-chat-composer.png")
            [VirtuaTest]::Type($windows[0], "`r")
            Start-Sleep -Milliseconds 250
            [VirtuaTest]::Capture([IntPtr[]]$windows, "$case/04-chat-during-game.png")
            $chatWindow = Find-Window $players[1] 'Netplay chat'
            [void](Wait-For 'chat window to display the native chat message' { [VirtuaTest]::Read($chatWindow, 8100) -match 'Host: Movie chat verified' })
            if ([VirtuaTest]::Find($players[0].Id, 'Netplay chat') -ne [IntPtr]::Zero) { throw 'Host chat window ignored its disabled option' }
            [VirtuaTest]::SetText($chatWindow, 8101, 'Reply from chat window')
            [VirtuaTest]::Command($chatWindow, 8110)
            [void](Wait-For 'sent chat-window message' { [VirtuaTest]::Read($chatWindow, 8100) -match 'Guest1: Reply from chat window' })
            [VirtuaTest]::Capture(@($chatWindow), "$case/04a-separate-chat-window.png")

            [VirtuaTest]::Command($windows[0], 0x8150)
            [void](Wait-For 'host state slot 0' { Find-File $hostDir '*.st0' })
            [VirtuaTest]::Command($windows[0], 0x8140)
            [void](Wait-For 'a new movie after synchronized state load' { @(Get-ChildItem "$case/2/movie" -Filter '*.vmv').Count -ge 2 })
            [VirtuaTest]::Capture([IntPtr[]]$windows, "$case/05-synchronized-state.png")

            for ($i = 1; $i -lt $count; $i++) {
                [VirtuaTest]::Command($windows[$i], 0x8150)
                $statePath = Wait-For "guest $i state slot 0" { Find-File "$case/$($i + 1)" '*.st0' }
                $bytes = [IO.File]::ReadAllBytes($statePath)
                $ram = [Text.Encoding]::ASCII.GetString($bytes).IndexOf('RAM DATA')
                $length = [BitConverter]::ToUInt32($bytes, $ram + 12)
                $saveStart = $ram + 16 + $length - $save.Length
                $actual = [Convert]::ToBase64String($bytes, $saveStart, $save.Length)
                if ($actual -ne [Convert]::ToBase64String($save)) { throw "Guest $i battery save changed during transfer" }
            }
            foreach ($window in $windows) { [VirtuaTest]::Command($window, 0x80d1) }
            Start-Sleep -Milliseconds 300
            foreach ($i in 1..($count - 1)) {
                $segments = @(Get-ChildItem "$case/$($i + 1)/movie" -Filter '*.vmv' | Sort-Object Name)
                Assert-MovieChat $segments[0].FullName 'Host: Movie chat verified'
                Assert-Adapter $segments[0].FullName ($count -gt 2)
            }
            if ($count -eq 2) {
                try { Test-AviChat $case $rom $segments[0].FullName }
                catch { $failures += "AVI chat - $_"; Write-Warning $failures[-1] }
                $viewer = $players[1]
                $viewWindow = $windows[1]
                [VirtuaTest]::Command($viewWindow, 0x80e2)
                $picker = Wait-For 'the movie picker' {
                    $other = [VirtuaTest]::OtherWindow($viewer.Id, $viewWindow)
                    if ($other -ne [IntPtr]::Zero) { $other }
                }
                if (![VirtuaTest]::ChooseFile($picker, $segments[0].FullName)) { throw 'Movie picker has no file name field' }
                $replay = "$case/06-movie-chat-playback.png"
                $replayProbes = (New-Item -ItemType Directory -Path "$case/replay-probes").FullName
                [void](Wait-For 'the recorded chat overlay during playback' {
                    if ([VirtuaTest]::OtherWindow($viewer.Id, $viewWindow) -ne [IntPtr]::Zero) { return $false }
                    $probe = "$replayProbes/$(Get-Date -Format 'HHmmss-fff').png"
                    [VirtuaTest]::Capture(@($viewWindow), $probe)
                    if ([VirtuaTest]::SameCaption("$case/04-chat-during-game.png", $probe)) {
                        Copy-Item -LiteralPath $probe -Destination $replay
                        return $true
                    }
                    $false
                } 8)
            }
            Write-Output "PASS $count players ($HostBuild host, $GuestBuild guests), automatic Four Score, delay and ping, directories, ROM, SRAM, state, chat window and overlay, movies, cheat lockout"
        } catch {
            $visible = foreach ($proc in $players) {
                $found = [VirtuaTest]::Find($proc.Id, 'VirtuaNES-K')
                if ($found -ne [IntPtr]::Zero) { $found }
            }
            if ($visible) {
                try { [VirtuaTest]::Capture([IntPtr[]]$visible, "$case/failure.png") }
                catch { Write-Warning "Window capture failed: $_" }
            }
            $failures += "$count players - $_"
            Write-Warning $failures[-1]
        } finally {
            foreach ($proc in $players) { Stop-Player $proc }
        }
    }
    if ($KailleraFixture) {
        $dll = (Resolve-Path -LiteralPath $KailleraFixture).Path
        try { Test-RomCache $dll }
        catch { $failures += "ROM cache - $_"; Write-Warning $failures[-1] }
        foreach ($count in 1..4) {
            try { Test-Kaillera $dll -SessionPlayers $count }
            catch { $failures += "Kaillera ($count players) - $_"; Write-Warning $failures[-1] }
        }
    }
    if ($KailleraBrowser) {
        try { Test-Kaillera '' -Browser }
        catch { $failures += "Kaillera browser - $_"; Write-Warning $failures[-1] }
    }
    if ($webEvidence) {
        try {
            Capture-Web $webEvidence.Html 'text/html' "$($webEvidence.Folder)/01a-waiting-games-web.png"
            Capture-Web $webEvidence.Json 'text/plain' "$($webEvidence.Folder)/01b-waiting-games-json.png"
        } catch { $failures += "Directory browser capture - $_"; Write-Warning $failures[-1] }
    }
} finally {
    if (!$directory.HasExited) { Stop-Process -Id $directory.Id }
}
if ($failures.Count) { throw ($failures -join "`n") }
