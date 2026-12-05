param([string]$ClientExe = "$PSScriptRoot\build\vc6\VirtuaNES-K.exe")
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $ClientExe).Path
$key = 'HKCU:\Software\Classes\virtuanes'
$command = '"' + $exe + '" "%1"'
if (Test-Path -LiteralPath $key) {
    $current = Get-Item -LiteralPath "$key\shell\open\command" -ErrorAction SilentlyContinue
    if (!$current -or $current.GetValue('') -ne $command) {
        throw "An existing VirtuaNES URL handler is registered. Review $key before changing it."
    }
}
New-Item -Path "$key\shell\open\command" -Force | Out-Null
Set-Item -LiteralPath $key -Value 'URL:VirtuaNES netplay'
New-ItemProperty -LiteralPath $key -Name 'URL Protocol' -Value '' -Force | Out-Null
Set-Item -LiteralPath "$key\shell\open\command" -Value $command
"Registered virtuanes:// with $exe"
