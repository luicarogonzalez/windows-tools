<# Builds the calculator into out\ and runs the engine's tests. Needs Visual Studio with C++. #>
$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot 'out'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$visualStudio = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $visualStudio) { throw 'Visual Studio with the C++ tools is missing' }
$environment = Join-Path $visualStudio 'VC\Auxiliary\Build\vcvars64.bat'
New-Item -ItemType Directory -Force (Join-Path $out 'obj') | Out-Null

$options = '/nologo /std:c++20 /utf-8 /permissive- /W4 /WX /O1 /GL /Gy /MT /EHsc /DUNICODE /D_UNICODE /DNDEBUG /MP /c /Fo:obj\'
$link = 'link /nologo /LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO obj\number.obj obj\expression.obj'
$steps = @(
    "call `"$environment`" >nul 2>nul"
    "cl $options ..\number.cpp ..\expression.cpp ..\tests.cpp ..\window.cpp"
    'rc /nologo /fo obj\resources.res ..\resources.rc'
    "$link obj\tests.obj /OUT:obj\tests.exe"
    'obj\tests.exe'
    "$link obj\window.obj obj\resources.res /SUBSYSTEM:WINDOWS /OUT:Calculator.exe"
)
Push-Location $out
try {
    Set-Content obj\steps.cmd ('@' + ($steps -join ' && ')) -Encoding ascii
    & cmd.exe /d /c 'obj\steps.cmd'
    if ($LASTEXITCODE -ne 0) { throw 'The build or the tests failed' }
}
finally { Pop-Location }
