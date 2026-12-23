param([string]$Xfer, [string]$Disk = 'C:\Users\john\work\test\nt31\disk.img')
$env:QMP_PORT = 4462
. C:\Users\john\work\vm\qm.ps1
$a = @(
  '-name', 'nt31vnkwolf', '-m', '64', '-cpu', 'pentium', '-M', 'pc,acpi=off',
  '-drive', "file=$Disk,format=raw,if=ide,index=0",
  '-drive', "file=fat:16:$Xfer,format=vvfat,if=ide,index=2,snapshot=on",
  '-netdev', 'user,id=n0', '-device', 'ne2k_isa,netdev=n0,iobase=0x300,irq=3',
  '-audiodev', 'none,id=snd0', '-device', 'sb16,audiodev=snd0',
  '-vga', 'std', '-display', 'none'
)
Q-Start $a
