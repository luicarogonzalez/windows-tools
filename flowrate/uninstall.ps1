<#
Removes Flowrate and, if NZXT CAM is still installed, leaves it as it was. The settings and images stay in %APPDATA%\Flowrate,
unless -DeleteSettings is given. The PawnIO driver is not removed, because other programs may use it: winget uninstall namazso.PawnIO
#>
param([switch]$DeleteSettings, [switch]$AdminPart)
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:ProgramFiles 'Flowrate'
$files = 'Flowrate.exe', 'AMDFamily17.bin', 'AMDFamily17-LICENSE.txt'

if ($AdminPart) {
    if (Get-Service FlowrateTemperature -ErrorAction SilentlyContinue) {
        Stop-Service FlowrateTemperature
        & sc.exe delete FlowrateTemperature | Out-Null
    }
    foreach ($file in $files) { Remove-Item (Join-Path $destination $file) -ErrorAction SilentlyContinue }
    if ((Test-Path $destination) -and -not (Get-ChildItem $destination)) { Remove-Item $destination }
    if (Get-Service CAMService -ErrorAction SilentlyContinue) {
        Set-Service CAMService -StartupType Automatic
        Start-Service CAMService
    }
    exit 0
}

$program = Join-Path $destination 'Flowrate.exe'
if (Test-Path $program) {
    Start-Process $program -ArgumentList '--exit' -Wait
    Get-Process Flowrate -ErrorAction SilentlyContinue | Wait-Process -Timeout 15
}
$process = Start-Process powershell.exe -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -AdminPart" -Verb RunAs -WindowStyle Hidden -Wait -PassThru
if ($process.ExitCode -ne 0) { throw 'The administrator part could not be removed.' }

$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
Remove-ItemProperty $run Flowrate -ErrorAction SilentlyContinue
Remove-Item (Join-Path ([Environment]::GetFolderPath('Programs')) 'Flowrate.lnk') -ErrorAction SilentlyContinue
$camStartup = (Get-ItemProperty 'HKCU:\Software\Flowrate' -ErrorAction SilentlyContinue).CamStartup
$original = Join-Path $env:ProgramFiles 'NZXT CAM\NZXT CAM.exe'
if ($camStartup -and (Test-Path $original)) {
    Set-ItemProperty $run 'NZXT.CAM' $camStartup
    Start-Process $original -ArgumentList '--startup'
}
Remove-Item 'HKCU:\Software\Flowrate' -ErrorAction SilentlyContinue
if ($DeleteSettings) { Remove-Item (Join-Path $env:APPDATA 'Flowrate') -Recurse -ErrorAction SilentlyContinue }
Write-Host 'Done.'
