param([string]$Dir)
Add-Type -AssemblyName System.Drawing
Get-ChildItem $Dir -Filter *.bmp | ForEach-Object {
    $bmp = [System.Drawing.Image]::FromFile($_.FullName)
    $bmp.Save([IO.Path]::ChangeExtension($_.FullName, '.png'), [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
}
