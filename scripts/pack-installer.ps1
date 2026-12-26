# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
#
# Builds the flat portable ZIP and packs it into the standalone self-extracting
# ZeroDeaths-Setup-win-x64.exe (stub + ZIP payload + 24-byte "ZDSETUP1" footer).

param(
    [string]$BuildDir = "build/win-x64-release",
    [string]$OutDir   = "dist",
    [string]$Version  = "0.2.0"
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

# Bundle required Ned runtime assets (config + fonts + file-type SVGs) so portable/installed
# builds pass Settings::looksLikeResourceRoot() and render crisp TTF fonts, LSP configs, and icons.
$nedRes = Join-Path $repoRoot "third_party/ned/resources"
if (Test-Path $nedRes) {
    $cfgDst = Join-Path $stageDir "resources/config"
    New-Item -ItemType Directory -Force -Path $cfgDst | Out-Null
    Copy-Item (Join-Path $nedRes "config/*") $cfgDst -Recurse -Force

    # Copy fonts while skipping redundant 24 MB emoji fallbacks (Windows seguiemj.ttf is used first)
    $fontDst = Join-Path $stageDir "resources/fonts"
    New-Item -ItemType Directory -Force -Path $fontDst | Out-Null
    Get-ChildItem (Join-Path $nedRes "fonts") -File | Where-Object {
        $_.Name -notin @("Emoji.ttf", "NotoColorEmoji-Regular.ttf")
    } | ForEach-Object {
        Copy-Item $_.FullName (Join-Path $fontDst $_.Name) -Force
    }

    # Copy file-type & UI SVG icons without overwriting Zero Deaths skull branding
    $icoDst = Join-Path $stageDir "resources/icons"
    New-Item -ItemType Directory -Force -Path $icoDst | Out-Null
    Get-ChildItem (Join-Path $nedRes "icons") -Filter "*.svg" -File | ForEach-Object {
        $dstFile = Join-Path $icoDst $_.Name
        if (-not (Test-Path $dstFile)) {
            Copy-Item $_.FullName $dstFile -Force
        }
    }
}

# Match POST_BUILD icon alias for Ned's window/resource loader
$zdPng = Join-Path $stageDir "resources/icons/zerodeaths.png"
$nedPng = Join-Path $stageDir "resources/icons/ned.png"
if (Test-Path $zdPng) {
    Copy-Item $zdPng $nedPng -Force
}

# Sanity-check mandatory files
foreach ($req in @(
    "ZeroDeaths.exe",
    "LICENSE",
    "resources/icons/zerodeaths.ico",
    "resources/icons/ned.png",
    "resources/icons/cpp.svg",
    "resources/config/lsp.json",
    "resources/config/ned.json",
    "resources/fonts/SourceCodePro-Regular.ttf",
    "resources/fonts/DejaVuSans.ttf",
    "queries",
    "extensions",
    "plugins"
)) {
    if (-not (Test-Path (Join-Path $stageDir $req))) {
        throw "Required staged item missing: $req"
    }
}

# Bundle public code-signing certificate (safe to distribute; private .pfx stays gitignored)
$pubCer = Join-Path $repoRoot "resources/signing/indoctrinatedrecluse.cer"
if (Test-Path $pubCer) {
    $sigDst = Join-Path $stageDir "resources/signing"
    New-Item -ItemType Directory -Force -Path $sigDst | Out-Null
    Copy-Item $pubCer (Join-Path $sigDst "indoctrinatedrecluse.cer") -Force
}

# Optional Authenticode signing of staged binaries BEFORE zipping (covers BOTH portable ZIP & Setup payload)
$localPfx = Join-Path $repoRoot "certs/indoctrinatedrecluse-codesign.pfx"
$localPass = Join-Path $repoRoot "certs/codesign.pass"
$signScript = Join-Path $repoRoot "scripts/sign-binaries.ps1"
if ((Test-Path $localPfx) -and (Test-Path $localPass) -and (Test-Path $signScript)) {
    $toSign = @("ZeroDeaths.exe", "zd-ai.exe", "zd-resolve.exe") |
              ForEach-Object { Join-Path $stageDir $_ } |
              Where-Object { Test-Path $_ }
    if ($toSign.Count -gt 0) {
        & $signScript -PfxPath $localPfx -PassFile $localPass -Files $toSign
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

# Stage one-command Windows bootstrap script alongside release archives
$bootstrapSrc = Join-Path $repoRoot "scripts/install.ps1"
if (Test-Path $bootstrapSrc) {
    Copy-Item $bootstrapSrc (Join-Path $absOut "install.ps1") -Force
}

# Remove temp stage dir
Remove-Item $stageDir -Recurse -Force

# Optional Authenticode signing of final SFX Setup EXE (MUST happen after appending ZDSETUP1 footer!)
$localPfx = Join-Path $repoRoot "certs/indoctrinatedrecluse-codesign.pfx"
$localPass = Join-Path $repoRoot "certs/codesign.pass"
$signScript = Join-Path $repoRoot "scripts/sign-binaries.ps1"
if ((Test-Path $localPfx) -and (Test-Path $localPass) -and (Test-Path $signScript)) {
    & $signScript -PfxPath $localPfx -PassFile $localPass -Files @($setupOut)
}

# Regenerate SHA256SUMS.txt
Get-ChildItem $absOut -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } | Sort-Object Name | ForEach-Object {
    $h = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower()
    "$h  $($_.Name)"
} | Set-Content (Join-Path $absOut "SHA256SUMS.txt") -Encoding ASCII

$zipLen   = (Get-Item $zipPath).Length
$setupLen = (Get-Item $setupOut).Length
Write-Output "[pack-installer] OK! Portable ZIP: $zipLen bytes | Standalone Setup EXE: $setupLen bytes"
