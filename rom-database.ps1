param([string]$InputFile, [string]$OutputFile)

$ErrorActionPreference = 'Stop'
$records = New-Object 'System.Collections.Generic.SortedDictionary[string,string]' ([StringComparer]::Ordinal)
$hash = ''
foreach ($line in [IO.File]::ReadLines($InputFile, [Text.Encoding]::UTF8)) {
    if ($line -match '^(?:cartridge|disk) sha256:([a-f0-9]{64})$') {
        $hash = $Matches[1]
    } elseif ($hash -and $line -match '^  name:(.+)$') {
        if (!$records.ContainsKey($hash)) { $records.Add($hash, $Matches[1]) }
        $hash = ''
    }
}
if (!$records.Count) { throw 'No ROM names found in cheats.bml.' }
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
