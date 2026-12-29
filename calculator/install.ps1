<#
Installs the calculator for the current user in place of the Windows one: Start menu and "calc". It does not need
administrator rights. It can be run again to update it.
To undo it: uninstall.ps1
#>
param([switch]$CloseOriginal) # removes the Windows one even if it is open
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:LOCALAPPDATA 'Programs\Calculator'
$program = Join-Path $destination 'Calculator.exe'

if (Get-Process Calculator -ErrorAction SilentlyContinue | Where-Object Path -eq $program) {
    throw 'The calculator is open. Close it and run this again.'
}

Write-Host 'Building...'
& (Join-Path $PSScriptRoot 'build.ps1') | Out-Null
New-Item -ItemType Directory -Force $destination | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'out\Calculator.exe') $program -Force

$shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path ([Environment]::GetFolderPath('Programs')) 'Calculator.lnk'))
$shortcut.TargetPath = $program
$shortcut.Save()

$original = Get-AppxPackage Microsoft.WindowsCalculator
if ($original) {
    if ((Get-Process CalculatorApp -ErrorAction SilentlyContinue) -and -not $CloseOriginal) {
        Write-Host 'This calculator is installed, but the Windows one could not be removed because it is open.'
        Write-Host 'Close it and run this again, or use: install.ps1 -CloseOriginal'
        exit 0
    }
    Write-Host 'Removing the Windows calculator...'
    $original | Remove-AppxPackage
}

# calc.exe only opens the ms-calculator protocol, so this makes "calc" and Win+R reach this calculator.
# It goes after removing the original, which takes its own keys with it.
foreach ($protocol in 'ms-calculator', 'calculator') {
    $key = "HKCU:\Software\Classes\$protocol"
    New-Item "$key\shell\open\command" -Force | Out-Null
    Set-ItemProperty $key '(default)' 'URL:Calculator'
    Set-ItemProperty $key 'URL Protocol' ''
    Set-ItemProperty "$key\shell\open\command" '(default)' "`"$program`""
}

Write-Host 'Done.'
