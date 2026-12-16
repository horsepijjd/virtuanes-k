param([Parameter(Mandatory=$true)][string]$OutputFile)

$ErrorActionPreference = 'Stop'
$records = New-Object 'System.Collections.Generic.SortedDictionary[string,string]' ([StringComparer]::Ordinal)
foreach ($system in 'nes', 'fds') {
    $dat = New-Object System.Xml.XmlDocument
    $dat.XmlResolver = $null
    $dat.Load("$PSScriptRoot/dat/$system.dat")
    $before = $records.Count
    foreach ($rom in $dat.SelectNodes('/datafile/game/rom')) {
        if (!$rom.GetAttribute('name').EndsWith(".$system", [StringComparison]::OrdinalIgnoreCase)) { continue }
        $title = $rom.ParentNode.GetAttribute('name')
        # Headered NES SHA-256, or headerless disk SHA-1 padded to the same key width.
        if ($system -eq 'fds') {
            $hash = $rom.GetAttribute('sha1')
            if ($hash -notmatch '^[a-f0-9]{40}$') { throw "Missing SHA-1 for $title" }
            $hash = $hash.PadRight(64, '0')
        } else {
            $hash = $rom.GetAttribute('sha256')
            if ($hash -notmatch '^[a-f0-9]{64}$') { throw "Missing SHA-256 for $title" }
        }
        $hash = $hash.ToLowerInvariant()
        if (!$records.ContainsKey($hash)) { $records.Add($hash, $title) }
    }
    if ($records.Count -eq $before) { throw "No ROM names found in $system.dat" }
}
$stream = [IO.File]::Create($OutputFile)
$writer = New-Object IO.BinaryWriter($stream)
try {
    $writer.Write([uint32]$records.Count)
    $offset = 4 + 36 * $records.Count
    foreach ($entry in $records.GetEnumerator()) {
        for ($i = 0; $i -lt 64; $i += 2) {
            $writer.Write([Convert]::ToByte($entry.Key.Substring($i, 2), 16))
        }
        $writer.Write([uint32]$offset)
        $offset += 1 + [Text.Encoding]::UTF8.GetByteCount($entry.Value)
    }
    foreach ($entry in $records.GetEnumerator()) {
        $writer.Write([Text.Encoding]::UTF8.GetBytes($entry.Value))
        $writer.Write([byte]0)
    }
} finally {
    $writer.Dispose()
}
