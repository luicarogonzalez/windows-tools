<#
Draws before.json and after.json for the README, one image for each GitHub theme:

    docs\memory-light.svg
    docs\memory-dark.svg

Both halves share one scale, so a bar twice as long is always twice the memory.
#>
$ErrorActionPreference = 'Stop'
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture

$labels = @{
    'Cooler control'             = "NZXT CAM $([char]0x2192) Flowrate"
    'Search'                     = "Windows Search $([char]0x2192) QuickSearch"
    'Taskbar, desktop and Start' = "Explorer and Start $([char]0x2192) Taskbar"
    'Touch keyboard'             = "Touch keyboard $([char]0x2192) blocked"
}
$themes = @{
    light = @{ Surface = '#ffffff'; Text = '#191919'; Quiet = '#666666'; Axis = '#c2c2c2'; Before = '#949494'; After = '#257de0' }
    dark  = @{ Surface = '#0d1117'; Text = '#efefef'; Quiet = '#9c9c9c'; Axis = '#474747'; Before = '#6f6f6f'; After = '#338ced' }
}

$before = Get-Content "$PSScriptRoot\before.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$after = Get-Content "$PSScriptRoot\after.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$rows = foreach ($tool in $before.Tools) {
    $match = $after.Tools | Where-Object Replaces -eq $tool.Replaces
    [pscustomobject]@{ Label = $labels[$tool.Replaces]; InRam = $tool.InRam.Median, $match.InRam.Median; Reserved = $tool.Reserved.Median, $match.Reserved.Median }
}

$width = 860; $scale = 0.5; $bar = 14; $rowHeight = 50; $top = 96
$height = $top + $rowHeight * @($rows).Count + 8
$panels = @{ Name = 'InRam'; Title = 'In RAM, MB'; X = 226 }, @{ Name = 'Reserved'; Title = 'Reserved, MB'; X = 412 }

function Format-Number([double]$value) { if ($value -eq 0) { '0' } elseif ($value -lt 10) { '{0:0.0}' -f $value } else { '{0:N0}' -f $value } }

function Format-Bar([double]$x, [double]$y, [double]$value, [string]$color, [string]$ink) {
    $length = $value * $scale
    $round = [math]::Min(4, $length) # the end that carries the value is rounded, the one on the axis is not
    if ($length -gt 0) {
        '<path fill="{0}" d="M{1:0.#} {2:0.#}h{3:0.##}a{4:0.##} {4:0.##} 0 0 1 {4:0.##} {4:0.##}v{5:0.##}a{4:0.##} {4:0.##} 0 0 1 -{4:0.##} {4:0.##}h-{3:0.##}z"/>' -f $color, $x, $y, ($length - $round), $round, ($bar - 2 * $round)
    }
    '<text x="{0:0.#}" y="{1:0.#}" fill="{2}" font-size="12">{3}</text>' -f ($x + $length + 6), ($y + $bar - 3), $ink, (Format-Number $value)
}

foreach ($theme in $themes.Keys) {
    $color = $themes[$theme]
    $description = ($rows | ForEach-Object { '{0}: {1} to {2} MB in RAM, {3} to {4} MB reserved.' -f $_.Label, (Format-Number $_.InRam[0]), (Format-Number $_.InRam[1]), (Format-Number $_.Reserved[0]), (Format-Number $_.Reserved[1]) }) -join ' '
    $lines = @(
        "<svg xmlns=`"http://www.w3.org/2000/svg`" viewBox=`"0 0 $width $height`" width=`"$width`" height=`"$height`" role=`"img`" aria-labelledby=`"title about`" font-family=`"system-ui, -apple-system, 'Segoe UI', sans-serif`">"
        '<title id="title">Memory before and after each replacement</title>'
        "<desc id=`"about`">$description</desc>"
        "<rect width=`"$width`" height=`"$height`" fill=`"$($color.Surface)`"/>"
        "<rect x=`"16`" y=`"19`" width=`"12`" height=`"12`" rx=`"3`" fill=`"$($color.Before)`"/><text x=`"34`" y=`"30`" fill=`"$($color.Text)`" font-size=`"13`">Before</text>"
        "<rect x=`"96`" y=`"19`" width=`"12`" height=`"12`" rx=`"3`" fill=`"$($color.After)`"/><text x=`"114`" y=`"30`" fill=`"$($color.Text)`" font-size=`"13`">After</text>"
    )
    foreach ($panel in $panels) {
        $lines += "<text x=`"$($panel.X)`" y=`"72`" fill=`"$($color.Quiet)`" font-size=`"13`">$($panel.Title)</text>"
        $lines += "<path stroke=`"$($color.Axis)`" d=`"M$($panel.X - 0.5) $($top - 10)V$($height - 14)`"/>"
    }
    $y = $top
    foreach ($row in $rows) {
        $lines += "<text x=`"16`" y=`"$($y + 19)`" fill=`"$($color.Text)`" font-size=`"13`">$($row.Label)</text>"
        foreach ($panel in $panels) {
            $values = $row.($panel.Name)
            $lines += Format-Bar $panel.X $y $values[0] $color.Before $color.Quiet
            $lines += Format-Bar $panel.X ($y + $bar + 2) $values[1] $color.After $color.Text
        }
        $y += $rowHeight
    }
    $path = Join-Path (Split-Path $PSScriptRoot) "docs\memory-$theme.svg"
    [IO.File]::WriteAllText($path, (($lines + '</svg>') -join "`n") + "`n")
    Write-Host "Saved in $path"
}
