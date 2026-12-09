# Builds the overlay with the MSVC toolchain from Visual Studio Build Tools.
# Usage:  .\build.ps1            (debug)
#         .\build.ps1 release
#         .\build.ps1 release -Clean
#         .\build.ps1 installer   (release, then dist\ideOverlay-setup-<version>.exe and the
#                                 portable dist\ideOverlay-<version>.zip; needs Inno Setup 6)
param(
    [ValidateSet('debug', 'release', 'installer')][string]$Config = 'debug',
    [switch]$Clean
)
$Installer = $Config -eq 'installer'
if ($Installer) { $Config = 'release' }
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

    if ($Installer) {
        # Inno Setup 6, installed for all users or just this one, or on PATH.
        $iscc = @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
                  "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") |
            Where-Object { Test-Path $_ } | Select-Object -First 1
        if (-not $iscc) { $iscc = (Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source }
        if (-not $iscc) { throw 'Inno Setup 6 not found (https://jrsoftware.org/isinfo.php).' }

        $exe = 'build\release\ideOverlay.exe'
        $version = (Get-Item $exe).VersionInfo.ProductVersion
        New-Item -ItemType Directory -Force dist | Out-Null
        & $iscc /Q installer\ideOverlay.iss
        if ($LASTEXITCODE) { throw "Inno Setup failed ($LASTEXITCODE)" }

        # The portable zip: the exe and the same license files the setup installs.
        $stage = Join-Path ([IO.Path]::GetTempPath()) "ideOverlay-zip-$PID"
        New-Item -ItemType Directory -Force "$stage\licenses" | Out-Null
        Copy-Item $exe $stage
        Copy-Item LICENSE "$stage\LICENSE.txt"
        Copy-Item THIRD-PARTY-NOTICES.md $stage
        Copy-Item third_party\pawnio-modules\COPYING "$stage\licenses\PawnIO.Modules-LGPL-2.1.txt"
        $zip = "dist\ideOverlay-$version.zip"
        # Entry by entry: Windows PowerShell's Compress-Archive and CreateFromDirectory write
        # `\` in paths, which other zip tools misread. Zip paths use `/`.
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        Remove-Item $zip -ErrorAction SilentlyContinue
        $archive = [IO.Compression.ZipFile]::Open((Join-Path $PSScriptRoot $zip), 'Create')
        try {
            Get-ChildItem $stage -Recurse -File | ForEach-Object {
                $name = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $name, 'Optimal')
            }
        }
        finally {
            $archive.Dispose()
        }
        Remove-Item -Recurse -Force $stage
        Write-Host "Built: $PSScriptRoot\dist\ideOverlay-setup-$version.exe"
        Write-Host "Built: $PSScriptRoot\$zip"
    }
}
finally {
    Pop-Location
}
