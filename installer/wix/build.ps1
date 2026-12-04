# SPDX-License-Identifier: Apache-2.0
<#
    Builds the LibreSpatial installer package (work package WP5).

    The package is compiled with the WiX Toolset the repository pins in
    .config/dotnet-tools.json, through that pin and nothing else:

        dotnet tool restore                       # once per clone
        powershell -NoProfile -ExecutionPolicy Bypass -File installer\wix\build.ps1 -Version 0.2.1

    -Version is the MSI ProductVersion, MAJOR.MINOR.BUILD with MAJOR and MINOR <= 255 and
    BUILD <= 65535. docs/DISTRIBUTION.md section 2 derives it from the release tag for WP6.

    WiX extensions used by this package: NONE. The purge script below is passed to the
    package as base64 because the custom action that runs it has to be a single command
    line; it is plain PowerShell over %ProgramData%\LibreSpatial (D7).

    This script only builds. It never installs, never writes HKLM and never restarts a
    service. Product code must already be built: build-apo\Release\LibreSpatialApo.dll and
    app\LibreSpatial.Tray\bin\Release\net10.0-windows\.
#>
[CmdletBinding()]
param(
    [string]$Version = '0.1.0',
    [string]$OutDir,
    [switch]$Validate,
    [switch]$AcceptEula
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $OutDir) { $OutDir = Join-Path $repoRoot 'build-msi' }

$parts = $Version.Split('.')
if ($parts.Count -ne 3) { throw "Version must be MAJOR.MINOR.BUILD, got '$Version'" }
$major = [int]$parts[0]; $minor = [int]$parts[1]; $build = [int]$parts[2]
if ($major -gt 255 -or $minor -gt 255) { throw "MAJOR and MINOR must be <= 255, got '$Version'" }
if ($build -gt 65535) { throw "BUILD must be <= 65535, got '$Version'" }

$productDll = Join-Path $repoRoot 'build-apo\Release\LibreSpatialApo.dll'
$trayExe = Join-Path $repoRoot 'app\LibreSpatial.Tray\bin\Release\net10.0-windows\LibreSpatialTray.exe'
$trayDll = Join-Path $repoRoot 'app\LibreSpatial.Tray\bin\Release\net10.0-windows\LibreSpatialTray.dll'
$updaterExe = Join-Path $repoRoot 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.exe'
$updaterDll = Join-Path $repoRoot 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.dll'
$updaterDeps = Join-Path $repoRoot 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.deps.json'
$updaterRuntime = Join-Path $repoRoot 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.runtimeconfig.json'
$updaterLib = Join-Path $repoRoot 'app\LibreSpatial.Updater\bin\Release\net10.0\LibreSpatial.Updater.dll'
foreach ($required in @($productDll, $trayExe, $trayDll, $updaterExe, $updaterDll, $updaterDeps, $updaterRuntime, $updaterLib)) {
    if (-not (Test-Path -LiteralPath $required)) {
        throw "Missing build output: $required (build the APO and the tray app first)"
    }
}

if (-not (Test-Path -LiteralPath $OutDir)) { New-Item -ItemType Directory -Path $OutDir -Force | Out-Null }
$msi = Join-Path $OutDir ("LibreSpatial-{0}-x64.msi" -f $Version)

$wixArgs = @(
    'tool', 'run', 'wix', 'build',
    (Join-Path $repoRoot 'installer\wix\Product.wxs'),
    (Join-Path $repoRoot 'installer\wix\Dialogs.wxs'),
    '-arch', 'x64',
    '-d', "Version=$Version",
    '-o', $msi
)
if ($AcceptEula) { $wixArgs += @('-acceptEula', 'wix7') }

Write-Host ("wix build {0}" -f $Version)
Push-Location $repoRoot
try {
    & dotnet @wixArgs
    $exit = $LASTEXITCODE
} finally {
    Pop-Location
}
if ($exit -ne 0) { throw "wix build failed with exit code $exit" }
Write-Host ("built {0} ({1} bytes)" -f $msi, (Get-Item -LiteralPath $msi).Length)

if ($Validate) {
    & dotnet tool run wix msi validate $msi -acceptEula wix7
    $vExit = $LASTEXITCODE
    Write-Host "validate exit code: $vExit"
    if ($vExit -ne 0) { exit $vExit }
}
exit 0