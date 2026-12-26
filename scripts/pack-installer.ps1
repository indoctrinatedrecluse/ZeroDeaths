# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
#
# Builds the flat portable ZIP and packs it into the standalone self-extracting
# ZeroDeaths-Setup-win-x64.exe (stub + ZIP payload + 24-byte "ZDSETUP1" footer).

param(
    [string]$BuildDir = "build/win-x64-release",
    [string]$OutDir   = "dist",
    [string]$Version  = "0.1.0"
)

$ErrorActionPreference = "Stop"

$repoRoot = (Get-Location).Path
$absBuild = [System.IO.Path]::GetFullPath((Join-Path $repoRoot $BuildDir))
$absOut   = [System.IO.Path]::GetFullPath((Join-Path $repoRoot $OutDir))
$stageDir = Join-Path $absBuild "_zd_stage"
$stubExe  = Join-Path $absBuild "ZeroDeaths-Setup-win-x64.exe"
$zipPath  = Join-Path $absOut "ZeroDeaths-$Version-win-x64.zip"
$setupOut = Join-Path $absOut "ZeroDeaths-Setup-win-x64.exe"

if (-not (Test-Path $stubExe)) {
    throw "Installer stub not found at $stubExe"
}

if (Test-Path $stageDir) { Remove-Item $stageDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stageDir | Out-Null
New-Item -ItemType Directory -Force -Path $absOut | Out-Null

# Clean stale outputs
if (Test-Path $zipPath)  { Remove-Item $zipPath -Force }
if (Test-Path $setupOut) { Remove-Item $setupOut -Force }

$cmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
$cmakeExe = if ($cmakeCmd) { $cmakeCmd.Source } else { $null }
if (-not $cmakeExe) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsRoot = & $vswhere -latest -products * -property installationPath
        $cand = Join-Path $vsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
        if (Test-Path $cand) { $cmakeExe = $cand }
    }
}
if (-not $cmakeExe) { throw "cmake.exe not found on PATH or via vswhere" }

Write-Output "[pack-installer] Staging release files into $stageDir ..."
& $cmakeExe --install $absBuild --prefix $stageDir
if ($LASTEXITCODE -ne 0) { throw "cmake --install failed" }

# Strip upstream libgit2 SDK headers/static libs emitted by third_party/ned/lib/libgit2 install rules
foreach ($devDir in @("include", "lib")) {
    $dp = Join-Path $stageDir $devDir
    if (Test-Path $dp) { Remove-Item $dp -Recurse -Force }
}

# Match POST_BUILD icon alias for Ned's window/resource loader
$zdPng = Join-Path $stageDir "resources/icons/zerodeaths.png"
$nedPng = Join-Path $stageDir "resources/icons/ned.png"
if ((Test-Path $zdPng) -and -not (Test-Path $nedPng)) {
    Copy-Item $zdPng $nedPng -Force
}

# Sanity-check mandatory files
foreach ($req in @("ZeroDeaths.exe", "LICENSE", "resources/icons/zerodeaths.ico", "queries", "extensions")) {
    if (-not (Test-Path (Join-Path $stageDir $req))) {
        throw "Required staged item missing: $req"
    }
}

Write-Output "[pack-installer] Creating portable ZIP: $zipPath ..."
$tarExe = Join-Path $env:SystemRoot "System32\tar.exe"
if (Test-Path $tarExe) {
    Push-Location $stageDir
    try {
        & $tarExe -a -cf $zipPath *
        if ($LASTEXITCODE -ne 0) { throw "tar.exe failed creating ZIP" }
    } finally {
        Pop-Location
    }
} else {
    Compress-Archive -Path (Join-Path $stageDir "*") -DestinationPath $zipPath -Force
}

Write-Output "[pack-installer] Packing standalone SFX installer: $setupOut ..."
$stubBytes    = [System.IO.File]::ReadAllBytes($stubExe)
$payloadBytes = [System.IO.File]::ReadAllBytes($zipPath)
$offset       = [System.BitConverter]::GetBytes([uint64]$stubBytes.LongLength)
$size         = [System.BitConverter]::GetBytes([uint64]$payloadBytes.LongLength)
$magic        = [System.Text.Encoding]::ASCII.GetBytes("ZDSETUP1")

$fs = [System.IO.File]::Create($setupOut)
try {
    $fs.Write($stubBytes, 0, $stubBytes.Length)
    $fs.Write($payloadBytes, 0, $payloadBytes.Length)
    $fs.Write($offset, 0, 8)
    $fs.Write($size, 0, 8)
    $fs.Write($magic, 0, 8)
} finally {
    $fs.Dispose()
}

# Remove temp stage dir
Remove-Item $stageDir -Recurse -Force

# Regenerate SHA256SUMS.txt
Get-ChildItem $absOut -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } | Sort-Object Name | ForEach-Object {
    $h = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower()
    "$h  $($_.Name)"
} | Set-Content (Join-Path $absOut "SHA256SUMS.txt") -Encoding ASCII

$zipLen   = (Get-Item $zipPath).Length
$setupLen = (Get-Item $setupOut).Length
Write-Output "[pack-installer] OK! Portable ZIP: $zipLen bytes | Standalone Setup EXE: $setupLen bytes"
