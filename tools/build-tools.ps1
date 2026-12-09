# Builds the tools: pacer\pacer.exe (test game), grouptest\grouptest.exe (M8 unit test) and
# signrelease\signrelease.exe (release signing, M11).
# Run from any PowerShell: powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-tools.ps1
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path (Split-Path -Parent $here) 'src'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = "$vs\VC\Auxiliary\Build\vcvars64.bat"
$env:PATH = "$(Split-Path $vswhere);$env:PATH"  # vcvars looks for vswhere on PATH

cmd /c "`"$vcvars`" >nul && cd /d `"$here\pacer`" && cl /nologo /O2 /EHsc /std:c++17 pacer.cpp /Fe:pacer.exe advapi32.lib user32.lib"
if ($LASTEXITCODE) { throw 'pacer build failed' }
cmd /c "`"$vcvars`" >nul && cd /d `"$here\grouptest`" && cl /nologo /O2 /EHsc /std:c++20 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /I`"$src`" grouptest.cpp `"$src\frames\FrameHistory.cpp`" `"$src\frames\Session.cpp`" /Fe:grouptest.exe"
if ($LASTEXITCODE) { throw 'grouptest build failed' }
cmd /c "`"$vcvars`" >nul && cd /d `"$here\signrelease`" && cl /nologo /O2 /EHsc /std:c++20 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /I`"$src`" signrelease.cpp /Fe:signrelease.exe bcrypt.lib"
if ($LASTEXITCODE) { throw 'signrelease build failed' }
"Built: $here\pacer\pacer.exe, $here\grouptest\grouptest.exe, $here\signrelease\signrelease.exe"
