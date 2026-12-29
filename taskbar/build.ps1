<# Builds the taskbar into out\ and runs the tests. Needs Visual Studio with C++. #>
$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot 'out'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$visualStudio = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $visualStudio) { throw 'Visual Studio with the C++ tools is missing' }
$environment = Join-Path $visualStudio 'VC\Auxiliary\Build\vcvars64.bat'
New-Item -ItemType Directory -Force (Join-Path $out 'obj') | Out-Null

$options = '/nologo /c /std:c++20 /utf-8 /permissive- /W4 /WX /O1 /GL /Gy /MT /MP /EHsc /DUNICODE /D_UNICODE /DNDEBUG /Fo:obj\'
$link = 'link /nologo /LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO'
$shared = 'obj\common.obj obj\image.obj obj\identity.obj obj\tasks.obj obj\startup.obj obj\arrange.obj obj\month.obj obj\watchdog.obj obj\store.obj'
$steps = @(
    "call `"$environment`" >nul 2>nul"
    "cl $options ..\*.cpp"
    "$link /OUT:obj\tests.exe obj\tests.obj $shared"
    'obj\tests.exe'
    'rc /nologo /fo obj\resources.res ..\resources.rc'
    'rc /nologo /dGUARDIAN /fo obj\guardian.res ..\resources.rc'
    "$link /SUBSYSTEM:WINDOWS /OUT:Guardian.exe obj\guardian.obj obj\watchdog.obj obj\common.obj obj\guardian.res"
    "$link /SUBSYSTEM:WINDOWS /OUT:Taskbar.exe obj\shell.obj obj\bar.obj obj\popup.obj obj\helper.obj obj\tray.obj obj\hidden_icons.obj obj\panel.obj obj\calendar.obj obj\shortcuts.obj obj\status.obj obj\volume.obj obj\notices.obj obj\desktop.obj obj\change_server.obj $shared obj\resources.res"
)
Push-Location $out
try {
    Set-Content obj\steps.cmd ('@' + ($steps -join ' && ')) -Encoding ascii
    & cmd.exe /d /c 'obj\steps.cmd'
    if ($LASTEXITCODE -ne 0) { throw 'The build or the tests failed' }
}
finally { Pop-Location }
