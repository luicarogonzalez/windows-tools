<#
Installs Flowrate for the current user and imports what is set up in NZXT CAM. Run it without administrator rights: it
only asks for them for the part that needs them. It can be run again to update it.
To undo it: uninstall.ps1. To remove CAM once everything is known to work: remove-cam.ps1
#>
param(
    [switch]$CloseCam,   # closes NZXT CAM and keeps it from starting again, without uninstalling it
    [switch]$WithPawnIO, # installs the signed PawnIO driver, needed for the CPU temperature
    [switch]$AdminPart   # internal use
)
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:ProgramFiles 'Flowrate'
$out = Join-Path $PSScriptRoot 'out'
$service = 'FlowrateTemperature'
$log = Join-Path $env:TEMP 'flowrate-install.txt'

if ($AdminPart) {
    try {
        if ($CloseCam -and (Get-Service CAMService -ErrorAction SilentlyContinue)) {
            Set-Service CAMService -StartupType Disabled
            Stop-Service CAMService -Force
        }
        if ($CloseCam) { Get-Process 'NZXT CAM', cam_helper -ErrorAction SilentlyContinue | Stop-Process -Force }

        if (Get-Service $service -ErrorAction SilentlyContinue) { Stop-Service $service }
        New-Item -ItemType Directory -Force $destination | Out-Null
        # The service runs with high privileges: it must be in a folder only an administrator can change.
        foreach ($file in 'Flowrate.exe', 'AMDFamily17.bin') { Copy-Item (Join-Path $out $file) $destination -Force }
        Copy-Item (Join-Path $PSScriptRoot 'pawnio\LICENSE.txt') (Join-Path $destination 'AMDFamily17-LICENSE.txt') -Force
        if (-not (Get-Service $service -ErrorAction SilentlyContinue)) {
            New-Service -Name $service -DisplayName 'Flowrate: CPU temperature' -StartupType Manual -BinaryPathName "`"$destination\Flowrate.exe`" --service" `
                -Description 'Reads the processor temperature while Flowrate shows or uses it, and then closes by itself.' | Out-Null
        }
        # The default permissions, plus one: whoever is signed in (IU) can start it (RP), but not stop or change it.
        & sc.exe sdset $service 'D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWLOCRRCRP;;;IU)' | Out-Null
        if ($LASTEXITCODE -ne 0) { throw 'The service permissions could not be set' }

        if ($WithPawnIO -and -not (Get-Service PawnIO -ErrorAction SilentlyContinue)) {
            & winget install --id namazso.PawnIO --exact --source winget --silent --accept-package-agreements --accept-source-agreements | Out-File $log -Encoding utf8
            if (-not (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\PawnIO')) { throw "PawnIO was not installed: $(Get-Content $log -Raw)" }
        }
        exit 0
    }
    catch {
        $_ | Out-String | Set-Content $log -Encoding utf8
        exit 1
    }
}

Write-Host 'Building...'
& (Join-Path $PSScriptRoot 'build.ps1') | Out-Null

$program = Join-Path $destination 'Flowrate.exe'
if (Get-Process Flowrate -ErrorAction SilentlyContinue) {
    Start-Process (Join-Path $out 'Flowrate.exe') -ArgumentList '--exit' -Wait
    Get-Process Flowrate -ErrorAction SilentlyContinue | Wait-Process -Timeout 15
}

$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$own = 'HKCU:\Software\Flowrate'
$camStartup = (Get-ItemProperty $run).'NZXT.CAM'
if ($CloseCam -and $camStartup) {
    New-Item $own -Force | Out-Null
    Set-ItemProperty $own CamStartup $camStartup # to be able to put it back
    Remove-ItemProperty $run 'NZXT.CAM'
}

Write-Host 'Installing (Windows will ask for permission)...'
$arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -AdminPart"
if ($CloseCam) { $arguments += ' -CloseCam' }
if ($WithPawnIO) { $arguments += ' -WithPawnIO' }
$process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
if ($process.ExitCode -ne 0) { throw "The installation failed. Details in $log" }

& (Join-Path $PSScriptRoot 'import-cam.ps1')
$shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path ([Environment]::GetFolderPath('Programs')) 'Flowrate.lnk'))
$shortcut.TargetPath = $program
$shortcut.Save()
Set-ItemProperty $run Flowrate "`"$program`" --hidden"
Start-Process $program # with its window open; when the computer starts it only appears as an icon next to the clock

Write-Host 'Done.'
if (Get-Process 'NZXT CAM' -ErrorAction SilentlyContinue) {
    Write-Host 'NZXT CAM is still open and does not let anything else use the Kraken. Close it, or use: install.ps1 -CloseCam'
}
