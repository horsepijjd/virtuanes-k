param([string]$Path, [int]$FromSeconds = 0)
# Summarizes a 16-bit PCM WAV written by QEMU's wav audiodev (it may still be growing).
$fs = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
$br = New-Object IO.BinaryReader($fs)
$fs.Position = 22; $ch = $br.ReadUInt16(); $rate = $br.ReadUInt32(); $fs.Position = 34; $bits = $br.ReadUInt16()
$start = 44 + [int64]$FromSeconds * $rate * $ch * ($bits / 8)
$len = $fs.Length - $start
if ($len -le 0) { "no data after $FromSeconds s"; return }
$fs.Position = $start
$bytes = $br.ReadBytes([int][Math]::Min($len, 64MB)); $fs.Close()
$n = [int]($bytes.Length / 2); $loud = 0; $peak = 0
for ($i = 0; $i -lt $n; $i += 1) { $v = [Math]::Abs([BitConverter]::ToInt16($bytes, $i * 2)); if ($v -gt 500) { $loud++ }; if ($v -gt $peak) { $peak = $v } }
"{0} Hz {1} ch {2} bit; {3:N1} s analysed; samples > 500: {4}; peak {5}" -f $rate, $ch, $bits, ($n / $ch / $rate), $loud, $peak
