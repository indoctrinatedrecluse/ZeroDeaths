# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
<#
.SYNOPSIS
  Configures, builds, optionally tests, and runs the Zero Deaths C/C++ IDE on Windows.
.EXAMPLE
  .\scripts\build.ps1 -Run
  .\scripts\build.ps1 -Config release -Test -Run
  .\scripts\build.ps1 -Clean -Test
#>
param(
    [ValidateSet("debug", "release")]
    [string]$Config = "debug",
    [switch]$Run,
    [switch]$Test,
    [switch]$Clean,
    [switch]$ConfigureOnly
)

$ErrorActionPreference = "Stop"

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
Set-Location $repoRoot

$preset = "win-x64-$Config"
$buildDir = Join-Path $repoRoot "build\$preset"

if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "[build.ps1] Cleaning $buildDir ..."
    Remove-Item $buildDir -Recurse -Force
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Please install Visual Studio with the Desktop development with C++ workload."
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

# Refresh Machine + User PATH so newly installed CLIs (LLVM, jj, difft, sg, tracy, diffm, semgrep) are visible
$machinePath = [Environment]::GetEnvironmentVariable("Path", "Machine")
$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
$localBin = Join-Path $env:USERPROFILE ".local\bin"
$llvmBin = "C:\Program Files\LLVM\bin"
$pyCoreDir = ""
$pyRoot = Join-Path $env:LOCALAPPDATA "Python"
if (Test-Path $pyRoot) {
    $pyCore = Get-ChildItem -Path $pyRoot -Directory -Filter "pythoncore-*" -ErrorAction SilentlyContinue |
              Sort-Object Name -Descending |
              Where-Object { Test-Path (Join-Path $_.FullName "python3.dll") } |
              Select-Object -First 1
    if ($pyCore) { $pyCoreDir = $pyCore.FullName }
}
$env:PATH = (@($pyCoreDir, $llvmBin, $localBin, $machinePath, $userPath) | Where-Object { $_ }) -join ";"

$configureArgs = "cmake --preset $preset -DZD_ENABLE_TERMINAL=OFF" +
                 " -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON" +
                 " -DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON" +
                 " -DCMAKE_DISABLE_FIND_PACKAGE_PCRE=ON" +
                 " -DCMAKE_DISABLE_FIND_PACKAGE_GSSAPI=ON"
$vcpkgInstalled = Join-Path $buildDir "vcpkg_installed"
$vcpkgStampFile = Join-Path $vcpkgInstalled ".zd_vcpkg_json.sha256"
$vcpkgJsonHash = (Get-FileHash (Join-Path $repoRoot "vcpkg.json") -Algorithm SHA256).Hash
$prevStamp = if (Test-Path $vcpkgStampFile) { (Get-Content $vcpkgStampFile -Raw).Trim() } else { "" }
if ((Test-Path $vcpkgInstalled) -and ($prevStamp -eq $vcpkgJsonHash)) {
    $configureArgs += " -DVCPKG_MANIFEST_INSTALL=OFF"
}

$cmd = "call `"$vcvars`" && $configureArgs"
if (-not $ConfigureOnly) {
    $cmd += " && cmake --build --preset $preset"
}
if ($Test -and -not $ConfigureOnly) {
    $cmd += " && ctest --test-dir `"$buildDir`" --output-on-failure"
}

Write-Host "[build.ps1] VS: $vsPath"
Write-Host "[build.ps1] VCPKG_ROOT: $env:VCPKG_ROOT"
Write-Host "[build.ps1] Preset: $preset"
cmd.exe /c $cmd
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}
if (Test-Path $vcpkgInstalled) {
    Set-Content -Path $vcpkgStampFile -Value $vcpkgJsonHash -NoNewline -Encoding ASCII
}

if ($ConfigureOnly) {
    Write-Host "[build.ps1] Configure complete."
    exit 0
}

$exe = Join-Path $buildDir "ZeroDeaths.exe"
if (-not (Test-Path $exe)) {
    throw "Expected executable not found at $exe"
}

# Verify skull icon assets are staged alongside the exe
$iconsDir = Join-Path $buildDir "resources\icons"
foreach ($icon in @("zerodeaths.ico", "zerodeaths.png", "zerodeaths-32.png", "zerodeaths-16.png")) {
    $iconPath = Join-Path $iconsDir $icon
    if (-not (Test-Path $iconPath)) {
        Write-Warning "[build.ps1] Missing staged icon asset: $iconPath"
    }
}

$verInfo = (Get-Item $exe).VersionInfo
Write-Host "[build.ps1] Built: $exe ($($verInfo.ProductName) v$($verInfo.ProductVersion))"

if ($Run) {
    Write-Host "[build.ps1] Launching Zero Deaths ..."
    Start-Process -FilePath $exe -WorkingDirectory $repoRoot
}
