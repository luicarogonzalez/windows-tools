<# Removes the taskbar from "Program Files". If it was replacing Explorer in this account, Explorer is restored first. #>
param([switch]$AdminPart) # internal use
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:ProgramFiles 'Taskbar'
$log = Join-Path $env:TEMP 'taskbar-install.txt'

if ($AdminPart) {
    try {
        # Another account with the taskbar activated would be left with nothing to open at sign-in.
        foreach ($user in Get-ChildItem Registry::HKEY_USERS) {
            $key = "Registry::$($user.Name)\Software\Microsoft\Windows NT\CurrentVersion\Winlogon"
            if ((Get-ItemProperty $key -ErrorAction SilentlyContinue).Shell -like "*$destination*") { throw "The taskbar is still activated in the account $($user.PSChildName)" }
        }
        foreach ($folder in $destination, "$env:ProgramData\Taskbar") { if (Test-Path $folder) { Remove-Item $folder -Recurse -Force } }
        exit 0
    }
    catch {
        $_ | Out-String | Set-Content $log -Encoding utf8
        exit 1
    }
}

if (Get-LocalUser TaskbarTest -ErrorAction SilentlyContinue) { throw 'Delete the test account first: test\account.ps1 -Delete' }
if (Test-Path "$destination\Guardian.exe") {
    & "$destination\Guardian.exe" --restore
    Get-Process Guardian -ErrorAction SilentlyContinue | Where-Object Path -eq "$destination\Guardian.exe" | Wait-Process -Timeout 30
}
$arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -AdminPart"
$process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
if ($process.ExitCode -ne 0) { throw "It could not be removed. Details in $log" }
Write-Host 'Done.'
