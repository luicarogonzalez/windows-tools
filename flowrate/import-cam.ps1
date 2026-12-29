<#
Brings into Flowrate what is set up in NZXT CAM: curves, lights, screen, mini mode and your images.
It only reads CAM's files. It does nothing if Flowrate already has settings, unless -Overwrite is given.
#>
param([switch]$Overwrite, [string]$Data = (Join-Path $env:APPDATA 'Flowrate'))
$ErrorActionPreference = 'Stop'
$ini = Join-Path $Data 'flowrate.ini'
if ((Test-Path $ini) -and -not $Overwrite) { Write-Host 'Flowrate already has settings; nothing is imported.'; return }

$cam = Join-Path $env:APPDATA 'NZXT CAM'
$folder = Get-ChildItem (Join-Path $cam 'DataStorage') -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -match '^\d+(\.\d+)+$' } | Sort-Object { [version]$_.Name } | Select-Object -Last 1
if (-not $folder) { Write-Host 'There are no NZXT CAM settings to import.'; return }

function Read-Store($name) {
    $path = Join-Path $folder.FullName "user\$name.json"
    if ((Test-Path $path) -and (Get-Item $path).Length) { Get-Content $path -Raw -Encoding UTF8 | ConvertFrom-Json }
}
$cooling = Read-Store coolingController
$lights = Read-Store lightingController
$options = Read-Store settings
$mini = Read-Store miniModeSettings
$images = Join-Path $Data 'images'
New-Item -ItemType Directory -Force $images | Out-Null

function Convert-Cooling($prefix, $names) {
    $camProfile = $cooling.profiles | Where-Object id -eq $cooling.activeProfileId | Select-Object -First 1
    $mode = foreach ($name in $names) { $camProfile.channelSettings | Where-Object { $_.channelName -eq $name -and $_.deviceIdentifier.uniqueId -like 'kraken*' } }
    $mode = ($mode | Select-Object -First 1).mode
    if (-not $mode) { return }
    $types = @{ Silent = 0; Performance = 1; Fixed = 2; Custom = 3 }
    $sources = @{ Liquid = 0; CPU = 1; GPU = 2 }
    "${prefix}Mode=$([int]$types[$mode.type])"
    "${prefix}Source=$([int]$sources[$mode.temperatureOption])"
    "${prefix}Fixed=$($mode.fixedFanPercentage)"
    # CAM stores 20 to 95 degrees C; the 100 degree point goes to the maximum.
    if (@($mode.customThresholds).Count -eq 16) { "${prefix}Curve=" + ((@($mode.customThresholds.fanPercentage) + 100) -join ',') }
}

$lines = @('[general]', 'profile=0')
$rotation = ($lights.channelSettings | Where-Object channelName -eq 'LCD Display' | Select-Object -First 1).rotation
$lines += "orientation=$(((([int]$rotation % 360) + 360) % 360) / 90)"
$lines += "fahrenheit=$([int]($options.temperature -eq 'fahrenheit'))"

if ($mini) {
    $bits = @{ liquidTemp = 0; cpuFan = 2; cpuTemp = 3; cpuLoad = 4; cpuClock = 5; gpuTemp = 6; gpuLoad = 7; gpuClock = 8; gpuFan = 9; ramLoad = 11; network = 12 }
    $metrics = 0
    foreach ($metric in $mini.panels | Where-Object enabled) { if ($bits.ContainsKey($metric.id)) { $metrics = $metrics -bor (1 -shl $bits[$metric.id]) } }
    $lines += '', '[mini]', "visible=$([int]$mini.enableMiniMode)", "vertical=$([int]($mini.layout -eq 'vertical'))", "onTop=$([int]$mini.alwaysOnTop)",
        "opacity=$($mini.opacity)", "metrics=$metrics"
}

$lines += '', '[profile 0]', 'name=Main'
if ($cooling) {
    $lines += Convert-Cooling 'pump' @('cooler_pump', 'pump')
    $lines += Convert-Cooling 'fan' @('cooler_fan', 'fan')
}
$lightProfile = $lights.profiles | Where-Object id -eq $lights.activeProfileId | Select-Object -First 1
$led = $lightProfile.channelSettings | Where-Object { $_.channelName -ne 'LCD Display' -and $_.mode.ledRgbs } | Select-Object -First 1
if ($led) {
    $effects = @{ Fixed = 0; Fading = 1; Pulse = 2; Breathing = 3; Candle = 4; StarryNight = 5; Marquee = 6; CoveringMarquee = 7; Alternating = 8; SpectrumWave = 12 }
    $lines += "effect=$([int]$effects[($led.mode.modeName -replace '\s')])", "colors=$($led.mode.ledRgbs -join ',')"
}
$lcd = $lightProfile.channelSettings | Where-Object channelName -eq 'LCD Display' | Select-Object -First 1
if ($lcd) {
    $lines += "brightness=$([int]($lcd.brightness * 100))"
    $file = if ($lcd.mode.mediaPath) { Join-Path $cam "media\KrakenZ3\$($lcd.mode.mediaPath)" }
    if ($file -and (Test-Path $file)) { $lines += 'screen=3', "image=$($lcd.mode.mediaPath)" }
    else { $lines += 'screen=0' }
}
# The original images, without the rotated copies CAM made: this way they are not lost when it is uninstalled.
Get-ChildItem (Join-Path $cam 'media\KrakenZ3') -File -ErrorAction SilentlyContinue | Where-Object Name -notlike 'rotated*' |
    Where-Object { -not (Test-Path (Join-Path $images $_.Name)) } | Copy-Item -Destination $images

[IO.File]::WriteAllText($ini, ($lines -join "`n") + "`n", (New-Object Text.UTF8Encoding $false))
Write-Host 'CAM settings imported.'
