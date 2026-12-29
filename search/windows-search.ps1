<#
Keeps Windows Search (SearchApp) from starting, to free the memory it takes up, or restores it.

    .\windows-search.ps1 -Block
    .\windows-search.ps1 -Restore

It does not delete or modify Windows files: it uses the "Debugger" registry value, which makes opening SearchApp.exe
run another program instead. That program is systray.exe, a part of Windows that ends right away.
It also removes its permission to work in the background, so that Windows does not keep trying to open it.
While search is blocked, typing in the Start menu does not search.
#>
param(
    [switch]$Block,
    [switch]$Restore,
    [switch]$AdminPart # internal use
)
$ErrorActionPreference = 'Stop'
if ($Block -eq $Restore) { throw 'Specify -Block or -Restore' }

$key = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\SearchApp.exe'
$replacement = "$env:SystemRoot\System32\systray.exe"
$log = Join-Path $env:TEMP 'quicksearch-install.txt'

if (-not $AdminPart) {
    $action = if ($Block) { '-Block' } else { '-Restore' }
    $arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" $action -AdminPart"
    $process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "It could not be completed. Details in $log" }

    $background = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\BackgroundAccessApplications\Microsoft.Windows.Search_cw5n1h2txyewy'
    foreach ($value in 'Disabled', 'DisabledByUser') {
        if ($Block) {
            if (-not (Test-Path $background)) { New-Item $background -Force | Out-Null }
            Set-ItemProperty $background $value 1 -Type DWord
        }
        else { Remove-ItemProperty $background $value -ErrorAction SilentlyContinue }
    }

    if ($Block) { Write-Host 'Done: Windows Search is blocked.' }
    else { Write-Host 'Done: Windows Search works again.' }
    return
}

try {
    $current = if (Test-Path $key) { (Get-ItemProperty $key).Debugger }
    if ($current -and $current -ne $replacement) { throw "SearchApp.exe already has another Debugger value, set by another program: $current" }

    if ($Block) {
        if (-not (Test-Path $key)) { New-Item $key | Out-Null }
        Set-ItemProperty $key Debugger $replacement
        Get-Process SearchApp -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -like "$env:SystemRoot\SystemApps\Microsoft.Windows.Search_*" } |
            Stop-Process -Force
    }
    elseif ($current) {
        Remove-ItemProperty $key Debugger
        $rest = Get-Item $key
        if ($rest.ValueCount -eq 0 -and $rest.SubKeyCount -eq 0) { Remove-Item $key }
    }
    exit 0
}
catch {
    $_ | Out-String | Set-Content $log -Encoding utf8
    exit 1
}
