# Builds the overlay with the MSVC toolchain from Visual Studio Build Tools.
# Usage:  .\build.ps1            (debug)
#         .\build.ps1 release
#         .\build.ps1 release -Clean
param(
    [ValidateSet('debug', 'release')][string]$Config = 'debug',
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'

# Load the VS developer environment (cl, cmake, ninja) if this shell doesn't have it yet.
if (-not $env:VCToolsInstallDir) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'MSVC build tools not found (install the "Desktop development with C++" workload).' }
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    # vcvars calls vswhere by name, so its folder must be on PATH.
    $env:PATH = "$(Split-Path $vswhere);$env:PATH"
    cmd /c "`"$vcvars`" >nul 2>nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
}

Push-Location $PSScriptRoot
try {
    if ($Clean) { Remove-Item -Recurse -Force "build\$Config" -ErrorAction SilentlyContinue }
    cmake --preset $Config
    if ($LASTEXITCODE) { throw "CMake configure failed ($LASTEXITCODE)" }
    cmake --build --preset $Config
    if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)" }
    Write-Host "Built: $PSScriptRoot\build\$Config\ideOverlay.exe"
}
finally {
    Pop-Location
}
