# Reads a file from a raw FAT16 hard disk image (MBR + one partition), e.g. the WfW transfer image. Path like 'VNK\VNESK.LOG'.
param([string]$Image, [string]$Path, [string]$To)
$fs = [IO.File]::Open($Image, 'Open', 'Read', 'ReadWrite')
function ReadAt([long]$off, [int]$n) { $b = New-Object byte[] $n; $fs.Position = $off; [void]$fs.Read($b, 0, $n); ,$b }
$mbr = ReadAt 0 512
$part = if ($mbr[510] -eq 0x55 -and $mbr[0x1C2] -ne 0) { [BitConverter]::ToUInt32($mbr, 0x1C6) * 512 } else { 0 }
$bs = ReadAt $part 512
$bps = [BitConverter]::ToUInt16($bs, 11); $spc = $bs[13]; $res = [BitConverter]::ToUInt16($bs, 14); $nf = $bs[16]
$rootN = [BitConverter]::ToUInt16($bs, 17); $spf = [BitConverter]::ToUInt16($bs, 22)
$fat = $part + $res * $bps; $root = $fat + $nf * $spf * $bps; $data = $root + $rootN * 32
$cs = $spc * $bps
function Chain([int]$c) { $l = @(); while ($c -ge 2 -and $c -lt 0xFFF8) { $l += $c; $c = [BitConverter]::ToUInt16((ReadAt ($fat + 2 * $c) 2), 0) }; $l }
function Entries([byte[]]$buf) { for ($i = 0; $i -lt $buf.Length; $i += 32) { if ($buf[$i] -eq 0) { break }; if ($buf[$i] -eq 0xE5 -or $buf[$i + 11] -eq 0x0F) { continue }
  $n = [Text.Encoding]::ASCII.GetString($buf, $i, 8).Trim(); $e = [Text.Encoding]::ASCII.GetString($buf, $i + 8, 3).Trim(); if ($e) { $n += ".$e" }
  [pscustomobject]@{ Name = $n; Attr = $buf[$i + 11]; Cluster = [BitConverter]::ToUInt16($buf, $i + 26); Size = [BitConverter]::ToUInt32($buf, $i + 28) } } }
function ReadChain([int]$c) { $ms = New-Object IO.MemoryStream; foreach ($k in (Chain $c)) { $b = ReadAt ($data + ($k - 2) * $cs) $cs; $ms.Write($b, 0, $b.Length) }; ,$ms.ToArray() }
$dir = ReadAt $root ($rootN * 32)
$parts = $Path.Split('\')
for ($i = 0; $i -lt $parts.Count; $i++) {
  $e = Entries $dir | ? { $_.Name -eq $parts[$i].ToUpper() } | select -First 1
  if (!$e) { $fs.Close(); throw "not found: $($parts[$i])" }
  if ($i -lt $parts.Count - 1) { $dir = ReadChain $e.Cluster } else { $b = ReadChain $e.Cluster; [IO.File]::WriteAllBytes($To, $b[0..($e.Size - 1)]) }
}
$fs.Close()

