# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
<#
.SYNOPSIS
  Prepares a local release archive under dist/ using CMake + CPack.
  Does NOT create tags, push commits, or publish GitHub releases.
.EXAMPLE
  .\scripts\package-release.ps1 -Config release
  .\scripts\package-release.ps1 -Config debug -DryRun
#>
param(
    [ValidateSet("debug", "release")]
    [string]$Config = "release",
    [switch]$SkipTests,
    [switch]$DryRun
)

$ErrorActionPreference = "Stop"
$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
Set-Location $repoRoot

$preset = "win-x64-$Config"
$buildDir = Join-Path $repoRoot "build\$preset"

if ($DryRun) {
    Write-Host "[package-release] DRY RUN — would build preset '$preset', run CTest, and invoke cpack into dist/"
    exit 0
}

$buildArgs = @("-ExecutionPolicy", "Bypass", "-File", (Join-Path $PSScriptRoot "build.ps1"), "-Config", $Config)
if (-not $SkipTests) {
    $buildArgs += "-Test"
}
& powershell @buildArgs
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$cpackExe = Join-Path $vsPath "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cpack.exe"
if (-not (Test-Path $cpackExe)) {
    $cpackExe = "cpack"
}

$cpackConfig = Join-Path $buildDir "CPackConfig.cmake"
& $cpackExe --config $cpackConfig
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

$distDir = Join-Path $repoRoot "dist"
Write-Host "`n[package-release] Local archives created (NOT published):" -ForegroundColor Green
Get-ChildItem -Path $distDir -File | Sort-Object LastWriteTime -Descending | Select-Object -First 5 | ForEach-Object {
    $hash = (Get-FileHash -Algorithm SHA256 -Path $_.FullName).Hash
    Write-Host ("  {0} ({1:N1} MB) SHA256={2}" -f $_.Name, ($_.Length / 1MB), $hash)
}
