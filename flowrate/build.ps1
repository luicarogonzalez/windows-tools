<# Builds Flowrate into out\ and runs the tests. Needs Visual Studio with C++. #>
$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot 'out'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$visualStudio = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $visualStudio) { throw 'Visual Studio with the C++ tools is missing' }
$environment = Join-Path $visualStudio 'VC\Auxiliary\Build\vcvars64.bat'
New-Item -ItemType Directory -Force (Join-Path $out 'obj') | Out-Null

$options = '/nologo /std:c++20 /utf-8 /permissive- /W4 /WX /O1 /GL /Gy /MT /EHsc /DUNICODE /D_UNICODE /DNDEBUG /MP /c /Fo:obj\'
# These libraries are only loaded when they are used, and almost all of them only in the helper processes.
$onDemand = 'winusb', 'gdiplus', 'ole32', 'oleaut32', 'comdlg32', 'iphlpapi', 'dwmapi' | ForEach-Object { "/DELAYLOAD:$_.dll" }
$shared = 'settings', 'common', 'curve', 'metrics', 'kraken', 'canvas', 'engine', 'screen', 'prepare', 'sensors', 'service', 'theme' | ForEach-Object { "obj\$_.obj" }
$link = "link /nologo /LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO /IGNORE:4199 $shared delayimp.lib $onDemand"
$steps = @(
    "call `"$environment`" >nul 2>nul"
    "cl $options ..\*.cpp"
    'rc /nologo /fo obj\resources.res ..\resources.rc'
    "$link obj\tests.obj /OUT:obj\tests.exe"
    "$link obj\main.obj obj\app.obj obj\window.obj obj\mini.obj obj\resources.res /SUBSYSTEM:WINDOWS /OUT:Flowrate.exe"
    'copy /y ..\pawnio\AMDFamily17.bin . >nul'
)
Push-Location $out
try {
    Set-Content obj\steps.cmd ('@' + ($steps -join ' && ')) -Encoding ascii
    & cmd.exe /d /c '.\obj\steps.cmd'
    if ($LASTEXITCODE -ne 0) { throw 'The build failed' }
    # The tests use their own data folder, not the user's.
    $env:FLOWRATE_DATA = Join-Path $out 'obj\test-data'
    try { & .\obj\tests.exe }
    finally { Remove-Item Env:FLOWRATE_DATA }
    if ($LASTEXITCODE -ne 0) { throw 'The tests failed' }
}
finally { Pop-Location }
