<#
Creates or deletes "TaskbarTest", a separate Windows account to try the taskbar in place of Explorer without risking your own.

    .\account.ps1 -Create
    .\account.ps1 -Delete

It is a local account without a password or administrator rights. When you sign in to it, report.ps1 measures and tests
everything by itself, and leaves the results in C:\Users\Public\Taskbar.
#>
param(
    [switch]$Create,
    [switch]$Delete,
    [switch]$AdminPart # internal use
)
$ErrorActionPreference = 'Stop'
if ($Create -eq $Delete) { throw 'Specify -Create or -Delete' }

$name = 'TaskbarTest'
$destination = Join-Path $env:ProgramFiles 'Taskbar'
$reports = Join-Path $env:PUBLIC 'Taskbar'
$log = Join-Path $env:TEMP 'taskbar-account.txt'

if (-not $AdminPart) {
    $action = if ($Create) { '-Create' } else { '-Delete' }
    $arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" $action -AdminPart"
    $process = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "It could not be completed. Details in $log" }
    if ($Create) { Write-Host "Done: the account $name now appears on the sign-in screen." }
    else { Write-Host "Done: the account $name and its files are gone." }
    return
}

function Invoke-Reg {
    & reg.exe @args | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Failed: reg $args" }
}

try {
    $account = Get-LocalUser $name -ErrorAction SilentlyContinue
    if ($Delete) {
        if ($account) {
            $userProfile = Get-CimInstance Win32_UserProfile -Filter "SID='$($account.SID)'"
            if ($userProfile.Loaded) { throw "The account $name is signed in: sign it out first" }
            if ($userProfile) { $userProfile | Remove-CimInstance }
            Remove-LocalUser $name
        }
        foreach ($rest in $reports, "$destination\report.ps1", "$env:ProgramData\Taskbar\guardian-$name.txt") { if (Test-Path $rest) { Remove-Item $rest -Recurse -Force } }
        exit 0
    }

    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot '..\install.ps1') -AdminPart
    if ($LASTEXITCODE -ne 0) { throw 'The taskbar could not be copied' }
    Copy-Item (Join-Path $PSScriptRoot 'report.ps1') $destination -Force
    New-Item -ItemType Directory -Force $reports | Out-Null

    if (-not $account) {
        $account = New-LocalUser $name -NoPassword -Description 'To test the taskbar. Deleted with account.ps1'
        Set-LocalUser $name -PasswordNeverExpires $true
        Add-LocalGroupMember -SID S-1-5-32-545 -Member $name # the Users group, whose name is different in each language
    }
    $userProfile = Get-CimInstance Win32_UserProfile -Filter "SID='$($account.SID)'"
    if (-not $userProfile) {
        # The account's folder is created now, and not at sign-in, so that the report can be scheduled in it.
        $native = Add-Type -Namespace TaskbarTest -Name Native -PassThru -MemberDefinition '[DllImport("userenv.dll", CharSet = CharSet.Unicode)] public static extern int CreateProfile(string sid, string name, System.Text.StringBuilder path, uint length);'
        $path = New-Object Text.StringBuilder 260
        $code = $native::CreateProfile($account.SID.Value, $name, $path, 260)
        if ($code -ne 0) { throw ('The account folder could not be created: 0x{0:X8}' -f $code) }
        $folder = $path.ToString()
    }
    elseif ($userProfile.Loaded) { throw "The account $name is signed in: sign it out first" }
    else { $folder = $userProfile.LocalPath }

    Invoke-Reg load HKU\TaskbarTest "$folder\NTUSER.DAT"
    try {
        $command = "powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \`"$destination\report.ps1\`""
        Invoke-Reg add HKU\TaskbarTest\Software\Microsoft\Windows\CurrentVersion\Run /v TaskbarReport /d $command /f
    }
    finally { Invoke-Reg unload HKU\TaskbarTest }
    exit 0
}
catch {
    $_ | Out-String | Set-Content $log -Encoding utf8
    exit 1
}
