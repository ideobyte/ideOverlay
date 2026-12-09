# Signs a draft release's setup and uploads the signature (M12). Run it on the PC that has
# the private key, after pushing the tag and waiting for the Build workflow's draft:
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\release.ps1 -Version 0.11.0 -Key <path-to-key>
#
# Needs the GitHub CLI (gh), signed in. It downloads the setup GitHub built, checks the key
# is the one the app trusts (src\sys\ReleaseKey.h), signs, verifies and uploads the .sig.
# Add -Publish to publish the release afterwards; without it, publish it on GitHub.
param(
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][string]$Key,
    [switch]$Publish
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$tool = Join-Path $PSScriptRoot 'signrelease\signrelease.exe'
if (-not (Test-Path $tool)) { & (Join-Path $PSScriptRoot 'build-tools.ps1') }
if (-not (Test-Path $Key)) { throw "No key file at $Key" }
if (-not (Get-Command gh -ErrorAction SilentlyContinue)) { throw 'The GitHub CLI (gh) is not installed.' }

$tag = "v$Version"
$name = "ideOverlay-setup-$Version.exe"
$work = Join-Path ([IO.Path]::GetTempPath()) "ideOverlay-release-$PID"
New-Item -ItemType Directory $work | Out-Null
Push-Location $root
try {
    # The key must be the one compiled into the app, or installed copies refuse the update.
    $header = Join-Path $work 'ReleaseKey.h'
    & $tool pubkey $Key $header | Out-Null
    if ($LASTEXITCODE) { throw "Can't read the key $Key" }
    $bytes = { param($file) ([regex]::Matches((Get-Content $file -Raw), '0x[0-9a-f]{2}') | ForEach-Object Value) -join ',' }
    if ((& $bytes $header) -ne (& $bytes 'src\sys\ReleaseKey.h')) {
        throw "$Key is not the key in src\sys\ReleaseKey.h"
    }

    gh release download $tag --pattern $name --dir $work
    if ($LASTEXITCODE) { throw "Can't download $name from the release $tag (is the Build workflow done?)" }
    $setup = Join-Path $work $name
    & $tool sign $Key $setup $Version
    if ($LASTEXITCODE) { throw 'Signing failed' }
    & $tool verify $Key $setup $Version
    if ($LASTEXITCODE) { throw 'The new signature does not verify' }

    gh release upload $tag "$setup.sig" --clobber
    if ($LASTEXITCODE) { throw 'Uploading the signature failed' }
    Write-Host "Signed and uploaded $name.sig to $tag."

    if ($Publish) {
        gh release edit $tag --draft=false --latest
        if ($LASTEXITCODE) { throw 'Publishing failed' }
        Write-Host "Published $tag."
    } else {
        Write-Host "The release is still a draft: publish it on GitHub, or run again with -Publish."
    }
}
finally {
    Pop-Location
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
