<#
Keeps TextInputHost, the Windows touch keyboard, from starting, to free the memory it takes up, or restores it.

    .\touch-keyboard.ps1 -Block
    .\touch-keyboard.ps1 -Restore

It does not delete or modify Windows files: it uses the "Debugger" registry value, which makes opening TextInputHost.exe
run another program instead. That program is systray.exe, a part of Windows that ends right away.
While it is blocked, the emoji panel (Win+period) and the clipboard history (Win+V) do not work either.
#>
param(
    [switch]$Block,
    [switch]$Restore,
    [switch]$AdminPart # internal use
)
$ErrorActionPreference = 'Stop'
if ($Block -eq $Restore) { throw 'Specify -Block or -Restore' }

$key = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\TextInputHost.exe'
$replacement = "$env:SystemRoot\System32\systray.exe"
$log = Join-Path $env:TEMP 'taskbar-touch-keyboard.txt'

if (-not $AdminPart) {
    $action = if ($Block) { '-Block' } else { '-Restore' }
    $arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" $action -AdminPart"
    $process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "It could not be completed. Details in $log" }
    if ($Block) { Write-Host 'Done: the touch keyboard is blocked.' }
    else { Write-Host 'Done: the touch keyboard works again.' }
    return
}

try {
    $current = if (Test-Path $key) { (Get-ItemProperty $key).Debugger }
    if ($current -and $current -ne $replacement) { throw "TextInputHost.exe already has another Debugger value, set by another program: $current" }

    if ($Block) {
        if (-not (Test-Path $key)) { New-Item $key | Out-Null }
        Set-ItemProperty $key Debugger $replacement
        Get-Process TextInputHost -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -like "$env:SystemRoot\SystemApps\*" } |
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
