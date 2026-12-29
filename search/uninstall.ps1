<# Removes QuickSearch, restores Windows Search and leaves everything as it was before install.ps1. #>
param([switch]$AdminPart) # internal use
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:ProgramFiles 'QuickSearch'

if ($AdminPart) {
    try {
        if (Get-Service QuickSearch -ErrorAction SilentlyContinue) {
            Stop-Service QuickSearch
            & sc.exe delete QuickSearch | Out-Null
            if ($LASTEXITCODE -ne 0) { throw 'The service could not be removed' }
        }
        if (Test-Path $destination) { Remove-Item $destination -Recurse -Force }
        exit 0
    }
    catch {
        $_ | Out-String | Set-Content (Join-Path $env:TEMP 'quicksearch-install.txt') -Encoding utf8
        exit 1
    }
}

$window = Join-Path $destination 'QuickSearch.exe'
if (Test-Path $window) {
    & $window --exit | Out-Null
    Get-Process QuickSearch -ErrorAction SilentlyContinue | Wait-Process -Timeout 10
}

$arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -AdminPart"
$process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
if ($process.ExitCode -ne 0) { throw "Removing the service failed. Details in $env:TEMP\quicksearch-install.txt" }

& (Join-Path $PSScriptRoot 'windows-search.ps1') -Restore

Remove-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' QuickSearch -ErrorAction SilentlyContinue
foreach ($class in 'Directory', 'Directory\Background', 'Drive') {
    Remove-Item "HKCU:\Software\Classes\$class\shell\QuickSearch" -Recurse -ErrorAction SilentlyContinue
}

$advanced = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
$own = 'HKCU:\Software\QuickSearch'
if (Test-Path $own) {
    $before = [string](Get-ItemProperty $own).DisabledHotkeysBefore
    if ($before) { Set-ItemProperty $advanced DisabledHotkeys $before }
    else { Remove-ItemProperty $advanced DisabledHotkeys -ErrorAction SilentlyContinue }
    Remove-Item $own -Recurse
}
Write-Host 'Done. Win+S opens Windows Search again after you sign out or restart.'
