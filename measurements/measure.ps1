<#
Measures the memory used by the tools in this repository and by the parts of Windows they replace.

    .\measure.ps1                  # one reading, now
    .\measure.ps1 -Save after      # readings during three minutes, saved in after.json
    .\measure.ps1 -Compare         # before.json against after.json

Both sides are measured in the same way, so the same script works before and after installing a tool.
It does not need administrator rights, does not change anything, and saves no personal data.

    In RAM     Physical memory that only that program uses. It is the "Memory" column of Task Manager.
    Reserved   Memory the program has asked Windows for, in RAM or not. Task Manager calls it "Commit size".
#>
param(
    [ValidatePattern('^[\w-]*$')][string]$Save,
    [ValidateRange(1, 240)][int]$Minutes = 3,
    [switch]$Compare
)
$ErrorActionPreference = 'Stop'

# What each tool replaces, and the programs on each side. The order is the one used in the tables.
$tools = [ordered]@{
    'Cooler control'              = @{ Original = 'NZXT CAM', 'cam_helper'; Replacement = 'Flowrate' }
    'Search'                      = @{ Original = 'SearchApp'; Replacement = 'QuickSearch', 'QuickSearchEngine' }
    'Taskbar, desktop and Start'  = @{ Original = 'explorer', 'StartMenuExperienceHost', 'ShellExperienceHost'; Replacement = 'Taskbar', 'Guardian', 'ShellAppRuntime', 'shell32 server' }
    'Touch keyboard'              = @{ Original = 'TextInputHost'; Replacement = @() }
}

<# The programs that matter, one entry for each name, in MB. #>
function Get-Reading {
    $commands = @{}
    Get-CimInstance Win32_Process -Filter "Name='explorer.exe' OR Name='rundll32.exe'" | ForEach-Object { $commands[[int]$_.ProcessId] = "$($_.CommandLine)" }

    $programs = @{}
    foreach ($process in Get-CimInstance Win32_PerfRawData_PerfProc_Process) {
        $name = $process.Name -replace '#\d+$', ''
        $command = $commands[[int]$process.IDProcess]
        # Without Explorer as the desktop, each of these runs in a process of its own.
        if ($name -eq 'explorer' -and $command -match '/factory,') { $name = 'folder windows' }
        if ($name -eq 'rundll32') {
            if ($command -notmatch 'shell32\.dll,SHCreateLocalServerRunDll') { continue }
            $name = 'shell32 server'
        }
        if (-not $programs[$name]) { $programs[$name] = [pscustomobject]@{ InRam = 0.0; Reserved = 0.0 } }
        $programs[$name].InRam += $process.WorkingSetPrivate / 1MB
        $programs[$name].Reserved += $process.PrivateBytes / 1MB
    }
    $programs
}

<# The middle value of several readings, with the lowest and the highest. #>
function Get-Summary([double[]]$values) {
    $sorted = @($values | Sort-Object)
    $half = [math]::Floor($sorted.Count / 2)
    $middle = if ($sorted.Count % 2) { $sorted[$half] } else { ($sorted[$half - 1] + $sorted[$half]) / 2 }
    [ordered]@{ Median = [math]::Round($middle, 1); Low = [math]::Round($sorted[0], 1); High = [math]::Round($sorted[-1], 1) }
}

function Get-OpenFolders { @((New-Object -ComObject Shell.Application).Windows() | Where-Object { $_.FullName -match '\\explorer\.exe$' }).Count }

function Format-Range($summary) {
    if ($summary.Low -eq $summary.High) { return '{0:N1}' -f $summary.Median }
    '{0:N1} ({1:N1} to {2:N1})' -f $summary.Median, $summary.Low, $summary.High
}

function Read-Saved([string]$name) {
    $path = Join-Path $PSScriptRoot "$name.json"
    if (-not (Test-Path $path)) { throw "$path does not exist: create it with .\measure.ps1 -Save $name" }
    Get-Content $path -Raw -Encoding UTF8 | ConvertFrom-Json
}

if ($Compare) {
    $before = Read-Saved 'before'
    $after = Read-Saved 'after'
    $total = [ordered]@{ Replaces = 'Total'; 'In RAM before' = 0.0; 'In RAM after' = 0.0; 'Reserved before' = 0.0; 'Reserved after' = 0.0 }
    $rows = foreach ($tool in $before.Tools) {
        $match = $after.Tools | Where-Object Replaces -eq $tool.Replaces
        $row = [ordered]@{ Replaces = $tool.Replaces
            'In RAM before' = $tool.InRam.Median; 'In RAM after' = [double]$match.InRam.Median
            'Reserved before' = $tool.Reserved.Median; 'Reserved after' = [double]$match.Reserved.Median }
        foreach ($column in @($row.Keys | Select-Object -Skip 1)) { $total[$column] += $row[$column] }
        [pscustomobject]$row
    }
    @($rows) + [pscustomobject]$total | Format-Table -AutoSize
    return
}

$readings = @()
$folders = @()
$end = (Get-Date).AddMinutes($Minutes)
do {
    $readings += , (Get-Reading)
    $folders += Get-OpenFolders
    if (-not $Save) { break }
    Write-Progress 'Measuring. You can keep using the computer.' "$($readings.Count) readings" -SecondsRemaining (($end - (Get-Date)).TotalSeconds)
    Start-Sleep 5 # QuickSearch works in cycles of 30 seconds: this sees every part of them
} while ((Get-Date) -lt $end)

$system = Get-CimInstance Win32_OperatingSystem
$groups = foreach ($name in $tools.Keys) {
    $wanted = @($tools[$name].Original) + @($tools[$name].Replacement)
    $present = @($wanted | Where-Object { $program = $_; $readings | Where-Object { $_[$program] } })
    [ordered]@{
        Replaces = $name
        Programs = $present
        InRam    = Get-Summary @($readings | ForEach-Object { $reading = $_; [double]($present | ForEach-Object { $reading[$_].InRam } | Measure-Object -Sum).Sum })
        Reserved = Get-Summary @($readings | ForEach-Object { $reading = $_; [double]($present | ForEach-Object { $reading[$_].Reserved } | Measure-Object -Sum).Sum })
    }
}
$result = [ordered]@{
    Date              = (Get-Date).ToString('yyyy-MM-dd')
    Windows           = $system.Version
    RamGB             = [math]::Round($system.TotalVisibleMemorySize / 1MB)
    HoursSinceStartup = [math]::Round(((Get-Date) - $system.LastBootUpTime).TotalHours, 1)
    Readings          = $readings.Count
    OpenFolders       = ($folders | Measure-Object -Maximum).Maximum
    Tools             = @($groups)
}
$window = @($readings | Where-Object { $_['folder windows'] })
if ($window) {
    $result.FolderWindows = [ordered]@{ InRam = Get-Summary @($window | ForEach-Object { $_['folder windows'].InRam })
        Reserved = Get-Summary @($window | ForEach-Object { $_['folder windows'].Reserved }) }
}

$groups | ForEach-Object { [pscustomobject]@{ Replaces = $_.Replaces; Running = $_.Programs -join ', '; 'In RAM, MB' = Format-Range $_.InRam; 'Reserved, MB' = Format-Range $_.Reserved } } |
    Format-Table -AutoSize -Wrap
if ($result.OpenFolders) { Write-Warning 'There are folders open. If Explorer is your desktop, they count towards the taskbar: close them for a fair comparison.' }
if ($Save) {
    $path = Join-Path $PSScriptRoot "$Save.json"
    [IO.File]::WriteAllText($path, ($result | ConvertTo-Json -Depth 5) + "`n") # UTF-8 without a mark
    Write-Host "Saved in $path"
}
