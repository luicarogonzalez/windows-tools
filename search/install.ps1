<#
Installs QuickSearch for the current user. Run it without administrator rights: it only asks for them for the part that
needs them. It can be run again to update it. To undo it: uninstall.ps1
#>
param(
    [switch]$AdminPart, # internal use
    [string]$User       # internal use: SID of whoever installs it
)
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:ProgramFiles 'QuickSearch'
$out = Join-Path $PSScriptRoot 'out'

if ($AdminPart) {
    try {
        if (Get-Service QuickSearch -ErrorAction SilentlyContinue) { Stop-Service QuickSearch }
        New-Item -ItemType Directory -Force $destination | Out-Null
        # The service runs with high privileges: it must be in a folder only an administrator can change.
        Copy-Item (Join-Path $out '*') $destination -Recurse -Force

        $command = "`"$destination\QuickSearchEngine.exe`" service $User"
        if (-not (Get-Service QuickSearch -ErrorAction SilentlyContinue)) {
            New-Service -Name QuickSearch -DisplayName 'QuickSearch file index' -StartupType Automatic -BinaryPathName $command `
                -Description 'Keeps in memory the index of file names used by the search window (Win+S).' | Out-Null
        }
        & sc.exe failure QuickSearch reset= 86400 actions= restart/5000/restart/60000 | Out-Null
        Start-Service QuickSearch
        exit 0
    }
    catch {
        $_ | Out-String | Set-Content (Join-Path $env:TEMP 'quicksearch-install.txt') -Encoding utf8
        exit 1
    }
}

Write-Host 'Building...'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
foreach ($project in 'engine\engine.csproj', 'window\window.csproj') {
    & dotnet publish (Join-Path $PSScriptRoot $project) -c Release -o $out --nologo -v quiet
    if ($LASTEXITCODE -ne 0) { throw "Could not build $project" }
}

$window = Join-Path $destination 'QuickSearch.exe'
if (Test-Path $window) {
    & $window --exit | Out-Null
    Get-Process QuickSearch -ErrorAction SilentlyContinue | Wait-Process -Timeout 10
}

Write-Host 'Installing the service (Windows will ask for permission)...'
$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -AdminPart -User $sid"
try {
    $process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "The service installation failed. Details in $env:TEMP\quicksearch-install.txt" }
}
catch {
    # Without administrator rights the previous version stays: its window is opened again.
    if (Test-Path $window) { Start-Process $window -ArgumentList '--hidden' -WorkingDirectory $destination }
    throw
}

# Saves how the shortcut was before the first installation, to be able to put it back.
$advanced = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
$own = 'HKCU:\Software\QuickSearch'
$hotkeys = [string](Get-ItemProperty $advanced).DisabledHotkeys
if (-not (Test-Path $own)) {
    New-Item $own | Out-Null
    Set-ItemProperty $own DisabledHotkeysBefore $hotkeys
}
$needsSignIn = $hotkeys -notmatch 'S'
if ($needsSignIn) { Set-ItemProperty $advanced DisabledHotkeys ($hotkeys + 'S') }

# "Search here" on a folder, on the background of an open folder and on a drive.
foreach ($class in 'Directory', 'Directory\Background', 'Drive') {
    $key = "HKCU:\Software\Classes\$class\shell\QuickSearch"
    New-Item "$key\command" -Force | Out-Null
    Set-ItemProperty $key '(default)' 'Search here'
    Set-ItemProperty $key Icon "`"$window`""
    Set-ItemProperty "$key\command" '(default)' "`"$window`" `"%V`""
}

Set-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' QuickSearch "`"$window`" --hidden"
Start-Process $window -ArgumentList '--hidden' -WorkingDirectory $destination

Write-Host 'Done.'
if ($needsSignIn) { Write-Host 'Win+S starts working after you sign out or restart. Until then, use the icon next to the clock.' }
