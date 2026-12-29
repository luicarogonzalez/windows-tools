<#
Builds the taskbar and copies it to "Program Files". It can be run again to update it.

It does not change the taskbar you are using. To replace Explorer from the next sign-in, for your account only:
    & "$env:ProgramFiles\Taskbar\Guardian.exe" --activate
To go back to Explorer, any of these:
    right-click the taskbar > "Go back to the Windows taskbar"
    Ctrl+Alt+Shift+E, if the taskbar is not responding
    & "$env:ProgramFiles\Taskbar\Guardian.exe" --restore
#>
param([switch]$AdminPart) # internal use
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:ProgramFiles 'Taskbar'
$out = Join-Path $PSScriptRoot 'out'
$log = Join-Path $env:TEMP 'taskbar-install.txt'

if ($AdminPart) {
    try {
        New-Item -ItemType Directory -Force $destination, "$env:ProgramData\Taskbar" | Out-Null
        Remove-Item "$destination\*.old" -Force -ErrorAction SilentlyContinue
        foreach ($file in 'Taskbar.exe', 'Guardian.exe') {
            # A running program cannot be overwritten, but it can be renamed: it keeps working until it is closed.
            if (Test-Path "$destination\$file") { Move-Item "$destination\$file" "$destination\$file.$(Get-Date -Format HHmmss).old" }
            Copy-Item "$out\$file" $destination
        }
        exit 0
    }
    catch {
        $_ | Out-String | Set-Content $log -Encoding utf8
        exit 1
    }
}

# Only the taskbar itself counts, with no arguments or with --shell. Its helpers (--store, --desktop...) do not: --exit would close
# the installed taskbar, and the guardian would take that as a request to go back to Explorer.
$running = Get-CimInstance Win32_Process -Filter "Name='Taskbar.exe'" |
    Where-Object { $_.ExecutablePath -eq "$out\Taskbar.exe" -and $_.CommandLine -notmatch '--(?!shell)' } |
    ForEach-Object { Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue }
if ($running) {
    & "$out\Taskbar.exe" --exit
    $running | Wait-Process -Timeout 10
}
Write-Host 'Building...'
& (Join-Path $PSScriptRoot 'build.ps1') | Out-Null
if ($running) { Start-Process "$out\Taskbar.exe" }

Write-Host 'Installing (Windows will ask for permission)...'
$arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -AdminPart"
$process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
if ($process.ExitCode -ne 0) { throw "The installation failed. Details in $log" }

# If it already replaces Explorer, closing the taskbar is enough: the guardian opens the new one.
Get-Process Taskbar -ErrorAction SilentlyContinue | Where-Object Path -eq "$destination\Taskbar.exe" | Stop-Process
Write-Host "Done: installed in $destination"
