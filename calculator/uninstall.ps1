<# Removes the calculator and puts the Windows one back. #>
$ErrorActionPreference = 'Stop'
$destination = Join-Path $env:LOCALAPPDATA 'Programs\Calculator'
$program = Join-Path $destination 'Calculator.exe'

if (Get-Process Calculator -ErrorAction SilentlyContinue | Where-Object Path -eq $program) {
    throw 'The calculator is open. Close it and run this again.'
}

# The original first, so as not to end up without any if it fails.
if (-not (Get-AppxPackage Microsoft.WindowsCalculator)) {
    Write-Host 'Installing the Windows calculator...'
    try { Add-AppxPackage -RegisterByFamilyName -MainPackage Microsoft.WindowsCalculator_8wekyb3d8bbwe }
    catch {
        # If Windows no longer keeps the files, it has to be downloaded from the Store.
        & winget install --id 9WZDNCRFHVN5 --source msstore --accept-package-agreements --accept-source-agreements
    }
    if (-not (Get-AppxPackage Microsoft.WindowsCalculator)) {
        throw 'It could not be reinstalled. Look for "Windows Calculator" in the Microsoft Store and run this again.'
    }
}

# The Windows one uses these keys too: only what install.ps1 added is removed.
foreach ($protocol in 'ms-calculator', 'calculator') {
    $key = "HKCU:\Software\Classes\$protocol"
    if (Test-Path "$key\shell") {
        Remove-Item "$key\shell" -Recurse
        Set-ItemProperty $key '(default)' "URL:$protocol"
    }
}
Remove-Item 'HKCU:\Software\Calculator' -Recurse -ErrorAction SilentlyContinue
Remove-Item (Join-Path ([Environment]::GetFolderPath('Programs')) 'Calculator.lnk') -ErrorAction SilentlyContinue
if (Test-Path $program) { Remove-Item $program }
if ((Test-Path $destination) -and -not (Get-ChildItem $destination)) { Remove-Item $destination }
Write-Host 'Done.'
