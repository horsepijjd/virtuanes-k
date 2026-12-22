# Builds a raw FAT16 hard disk image from a host folder (qemu-img reads it through vvfat once).
param([Parameter(Mandatory=$true)][string]$Source, [Parameter(Mandatory=$true)][string]$Out)
& C:\Users\john\tools\qemu\qemu-img.exe convert -f vvfat "fat:16:$Source" -O raw $Out
if ($LASTEXITCODE) { throw 'qemu-img failed' }
