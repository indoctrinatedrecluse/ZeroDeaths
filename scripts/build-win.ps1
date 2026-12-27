# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.

param(
    [ValidateSet("debug", "release")]
    [string]$Config = "debug",
    [switch]$ConfigureOnly
)

$ErrorActionPreference = "Stop"

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Please install Visual Studio with the C++ desktop workload."
}

$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw "Visual Studio with MSVC x64 tools not found."
}

$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not $env:VCPKG_ROOT) {
    $bundledVcpkg = Join-Path $vsPath "VC\vcpkg"
    if (Test-Path (Join-Path $bundledVcpkg "scripts\buildsystems\vcpkg.cmake")) {
        $env:VCPKG_ROOT = $bundledVcpkg
    } else {
        throw "VCPKG_ROOT is not set and bundled vcpkg was not found at $bundledVcpkg."
    }
}

$preset = "win-x64-$Config"
$cmd = "call `"$vcvars`" && cmake --preset $preset"
if (-not $ConfigureOnly) {
    $cmd += " && cmake --build --preset $preset"
}

Write-Host "Using VS: $vsPath"
Write-Host "Using VCPKG_ROOT: $env:VCPKG_ROOT"
cmd.exe /c $cmd
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}
