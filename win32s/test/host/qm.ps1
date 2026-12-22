# QEMU driver helpers: dot-source this file.
$script:Q = 'C:\Users\john\tools\qemu\qemu-system-i386.exe'
$script:QImg = 'C:\Users\john\tools\qemu\qemu-img.exe'
$script:QPort = if ($env:QMP_PORT) { [int]$env:QMP_PORT } else { 4444 }

function Qmp([string]$cmd) {
    $c = New-Object Net.Sockets.TcpClient('127.0.0.1', $script:QPort)
    $s = $c.GetStream(); $r = New-Object IO.StreamReader($s); $w = New-Object IO.StreamWriter($s); $w.AutoFlush = $true
    $null = $r.ReadLine()
    $w.WriteLine('{"execute":"qmp_capabilities"}'); $null = $r.ReadLine()
    $esc = $cmd.Replace('\', '\\').Replace('"', '\"')
    $w.WriteLine('{"execute":"human-monitor-command","arguments":{"command-line":"' + $esc + '"}}')
    $resp = $r.ReadLine()
    $c.Close()
    $resp
}

function Q-Start([string[]]$qargs) {
    $script:QProc = Start-Process $script:Q -ArgumentList ($qargs + @('-qmp', "tcp:127.0.0.1:$($script:QPort),server,nowait")) -WindowStyle Hidden -RedirectStandardError "$env:TEMP\qemu-err.txt" -PassThru
    Start-Sleep 2
    if ($script:QProc.HasExited) { Get-Content "$env:TEMP\qemu-err.txt"; throw 'qemu exited' }
}
function Q-Quit { try { Qmp 'quit' | Out-Null } catch {} }

$script:keymap = @{ ' '='spc'; "`n"='ret'; '.'='dot'; ','='comma'; '/'='slash'; '\'='backslash'; ':'='shift-semicolon'; ';'='semicolon'; '-'='minus'; '_'='shift-minus'; '='='equal'; '+'='shift-equal'; '*'='shift-8'; '"'='shift-apostrophe'; "'"='apostrophe'; '('='shift-9'; ')'='shift-0'; '['='bracket_left'; ']'='bracket_right'; '<'='shift-comma'; '>'='shift-dot'; '|'='shift-backslash'; '?'='shift-slash'; '!'='shift-1'; '@'='shift-2'; '#'='shift-3'; '$'='shift-4'; '%'='shift-5'; '&'='shift-7'; '~'='shift-grave_accent'; '`'='grave_accent' }
# Type text; "{ENTER}" style tokens: {ret} {esc} {tab} {alt-f4} etc.
function Q-Type([string]$text, [int]$delay = 120) {
    $i = 0
    while ($i -lt $text.Length) {
        $ch = $text[$i]
        if ($ch -eq '{') { $j = $text.IndexOf('}', $i); $k = $text.Substring($i + 1, $j - $i - 1); $i = $j + 1 }
        elseif ($script:keymap.ContainsKey([string]$ch)) { $k = $script:keymap[[string]$ch]; $i++ }
        elseif ([char]::IsUpper($ch)) { $k = 'shift-' + [char]::ToLower($ch); $i++ }
        else { $k = [string]$ch; $i++ }
        Qmp "sendkey $k" | Out-Null
        Start-Sleep -Milliseconds $delay
    }
}
function Q-Shot([string]$path) { Qmp "screendump $path -f png" | Out-Null; Start-Sleep -Milliseconds 400 }
function Q-Change([string]$dev, [string]$file) { Qmp "change $dev `"$file`"" }

