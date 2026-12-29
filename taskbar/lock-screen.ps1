<#
Removes the Windows lock screen, the curtain with a picture that comes before the sign-in screen, or restores it.

    .\lock-screen.ps1 -Remove
    .\lock-screen.ps1 -Restore

It is a Store app (LockApp) and gets stuck without Explorer: after locking with Win+L it does not let you reach the
sign-in screen. Removing it does not change security: the computer locks just the same and asks for the password, if
the account has one.

It uses the Windows policy for this (NoLockScreen) and, since the Home edition may ignore it, also the "Debugger" registry
value, which makes opening LockApp.exe run systray.exe instead, a part of Windows that ends right away.
#>
param(
    [switch]$Remove,
    [switch]$Restore,
    [switch]$AdminPart # internal use
)
$ErrorActionPreference = 'Stop'
if ($Remove -eq $Restore) { throw 'Specify -Remove or -Restore' }

$key = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\LockApp.exe'
$policy = 'HKLM:\SOFTWARE\Policies\Microsoft\Windows\Personalization'
$replacement = "$env:SystemRoot\System32\systray.exe"
$log = Join-Path $env:TEMP 'taskbar-lock-screen.txt'

if (-not $AdminPart) {
    $action = if ($Remove) { '-Remove' } else { '-Restore' }
    $arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" $action -AdminPart"
    $process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "It could not be completed. Details in $log" }
    if ($Remove) { Write-Host 'Done: Win+L goes straight to the sign-in screen.' }
    else { Write-Host 'Done: the Windows lock screen is back.' }
    return
}

try {
    $current = if (Test-Path $key) { (Get-ItemProperty $key).Debugger }
    if ($current -and $current -ne $replacement) { throw "LockApp.exe already has another Debugger value, set by another program: $current" }

    if ($Remove) {
        if (-not (Test-Path $key)) { New-Item $key | Out-Null }
        Set-ItemProperty $key Debugger $replacement
        if (-not (Test-Path $policy)) { New-Item $policy -Force | Out-Null }
        Set-ItemProperty $policy NoLockScreen 1 -Type DWord
        Get-Process LockApp -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -like "$env:SystemRoot\SystemApps\*" } |
            Stop-Process -Force
    }
    else {
        foreach ($change in @{ Key = $key; Value = 'Debugger' }, @{ Key = $policy; Value = 'NoLockScreen' }) {
            if (-not (Test-Path $change.Key)) { continue }
            Remove-ItemProperty $change.Key $change.Value -ErrorAction SilentlyContinue
            $rest = Get-Item $change.Key
            if ($rest.ValueCount -eq 0 -and $rest.SubKeyCount -eq 0) { Remove-Item $change.Key }
        }
    }
    exit 0
}
catch {
    $_ | Out-String | Set-Content $log -Encoding utf8
    exit 1
}
