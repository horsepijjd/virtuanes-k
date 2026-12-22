<#
Byte-preserving literal replacement for the Shift-JIS/CRLF VirtuaNES sources (the files are read
and written as ISO-8859-1, so every byte round-trips). Old/New are given with LF line breaks and
converted to the file's CRLF. Fails unless Old occurs exactly once (or -All).
#>
param([Parameter(Mandatory=$true)][string]$Path, [Parameter(Mandatory=$true)][string]$Old, [Parameter(Mandatory=$true)][AllowEmptyString()][string]$New, [switch]$All)
$ErrorActionPreference = 'Stop'
$latin = [Text.Encoding]::GetEncoding(28591)
$full = (Resolve-Path -LiteralPath $Path).Path
$text = [IO.File]::ReadAllText($full, $latin)
$crlf = $text.Contains("`r`n")
$o = $Old.Replace("`r`n", "`n"); $n = $New.Replace("`r`n", "`n")
if ($crlf) { $o = $o.Replace("`n", "`r`n"); $n = $n.Replace("`n", "`r`n") }
$count = ([regex]::Matches($text, [regex]::Escape($o))).Count
if ($count -eq 0) { throw "Not found in ${Path}: $Old" }
if ($count -gt 1 -and !$All) { throw "Found $count times in ${Path}: $Old" }
[IO.File]::WriteAllText($full, $text.Replace($o, $n), $latin)
Write-Host "patched $Path ($count)"
