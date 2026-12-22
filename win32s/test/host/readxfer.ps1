# Copies files out of a raw FAT transfer image: converts it to a VHD, mounts it, copies, dismounts.
param([string]$Image = 'C:\Users\john\work\test\wfw\xfer.img', [string]$Pattern = 'VNK\*.LOG', [string]$To = 'C:\Users\john\work\test\out')
$vhd = [IO.Path]::ChangeExtension($Image, '.vhd')
Remove-Item $vhd -ErrorAction SilentlyContinue
& C:\Users\john\tools\qemu\qemu-img.exe convert -f raw -O vpc -o subformat=fixed $Image $vhd
$d = Mount-DiskImage -ImagePath $vhd -PassThru -Access ReadOnly
Start-Sleep 2
$letter = ($d | Get-Disk | Get-Partition | Get-Volume).DriveLetter
New-Item -ItemType Directory -Force $To | Out-Null
Copy-Item "${letter}:\$Pattern" $To -Force -ErrorAction SilentlyContinue
Get-ChildItem "${letter}:\" -Recurse | ? { $_.LastWriteTime -gt (Get-Date).AddHours(-2) } | % { "new: $($_.FullName) $($_.Length)" }
Dismount-DiskImage -ImagePath $vhd | Out-Null
