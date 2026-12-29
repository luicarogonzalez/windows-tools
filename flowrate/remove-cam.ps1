<#
Uninstalls NZXT CAM. First it checks that Flowrate is running and that the Kraken responds to it, so as not to be left without
control of the pump. CAM's data in %APPDATA% is not touched.
#>
$ErrorActionPreference = 'Stop'
$program = Join-Path $env:ProgramFiles 'Flowrate\Flowrate.exe'
$uninstaller = Join-Path $env:ProgramFiles 'NZXT CAM\Uninstall NZXT CAM.exe'
if (-not (Test-Path $uninstaller)) { Write-Host 'NZXT CAM is not installed.'; return }
if (-not (Get-Process Flowrate -ErrorAction SilentlyContinue)) { throw 'Flowrate is not running. Install it first with install.ps1 -CloseCam' }

$status = Join-Path $env:TEMP 'flowrate-status.txt'
$test = Start-Process $program -ArgumentList "--status `"$status`"" -Wait -PassThru
$text = Get-Content $status -Raw
if ($test.ExitCode -ne 0) { throw "The Kraken does not respond to Flowrate ($text). CAM is not removed." }
Write-Host "Kraken: $text"

Write-Host 'Uninstalling NZXT CAM (Windows will ask for permission)...'
Start-Process $uninstaller -ArgumentList '/S', '/allusers' -Verb RunAs -Wait
# The uninstaller goes on in another process after returning control.
for ($i = 0; $i -lt 60 -and (Test-Path $uninstaller); $i++) { Start-Sleep 1 }
if (Test-Path $uninstaller) { throw 'NZXT CAM is still installed. Uninstall it from Settings > Apps.' }
Write-Host 'Done.'
