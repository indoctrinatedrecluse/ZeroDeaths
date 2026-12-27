# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
#
# Zero Deaths C/C++ IDE — Windows One-Command Installer
#
# PowerShell:
#   irm https://raw.githubusercontent.com/indoctrinatedrecluse/ZeroDeaths/master/scripts/install.ps1 | iex
#
# CMD / curl.exe:
#   curl -fsSL https://raw.githubusercontent.com/indoctrinatedrecluse/ZeroDeaths/master/scripts/install.ps1 -o "%TEMP%\zd-install.ps1" && powershell -NoProfile -ExecutionPolicy Bypass -File "%TEMP%\zd-install.ps1"
#
# Optional parameters (when executed via -File):
#   -Version <tag>     Install a specific release tag (e.g. v0.1.0); defaults to latest
#   -Portable          Download and extract the portable ZIP instead of running Setup EXE
#   -InstallDir <path> Custom destination folder (auto-detected on update if omitted)
#   -NoLaunch          Do not launch Zero Deaths after install
#   -SkipVerify        Skip SHA-256 checksum verification (not recommended)

param(
    [string]$Version = "latest",
    [switch]$Portable,
    [string]$InstallDir = "",
    [switch]$NoLaunch,
    [switch]$SkipVerify
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Repo = "indoctrinatedrecluse/ZeroDeaths"
$Headers = @{ "User-Agent" = "ZeroDeaths-Installer/1.0" }

Write-Host ""
Write-Host "  =============================================" -ForegroundColor DarkRed
Write-Host "   ZERO DEATHS  -  C/C++ IDE Windows Installer " -ForegroundColor White
Write-Host "  =============================================" -ForegroundColor DarkRed
Write-Host ""

# 1. Resolve target GitHub Release metadata
$apiUrl = if ($Version -eq "latest") {
    "https://api.github.com/repos/$Repo/releases/latest"
} else {
    $normTag = if ($Version.StartsWith("v")) { $Version } else { "v$Version" }
    "https://api.github.com/repos/$Repo/releases/tags/$normTag"
}

Write-Host "[1/4] Fetching release metadata ($Version)..." -ForegroundColor Cyan
$release = Invoke-RestMethod -Uri $apiUrl -Headers $Headers -TimeoutSec 30
$tagName = [string]$release.tag_name
Write-Host "      Found release: $tagName" -ForegroundColor Gray

# 2. Select installer or portable asset + SHA256SUMS.txt
$asset = $null
$sumsAsset = $null
foreach ($a in $release.assets) {
    if ($a.name -eq "SHA256SUMS.txt") { $sumsAsset = $a }
    if ($Portable) {
        if ($a.name -like "ZeroDeaths-*-win-x64.zip") { $asset = $a }
    } else {
        if ($a.name -eq "ZeroDeaths-Setup-win-x64.exe") { $asset = $a }
    }
}

if (-not $asset) {
    throw "Could not find required asset for mode ($(if ($Portable) { 'portable ZIP' } else { 'Setup EXE' })) in release $tagName."
}

$tmpRoot = Join-Path $env:TEMP ("zerodeaths-install-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $tmpRoot | Out-Null
$dlPath = Join-Path $tmpRoot $asset.name

try {
    # 3. Download asset & verify SHA-256
    Write-Host "[2/4] Downloading $($asset.name) ($([math]::Round($asset.size / 1MB, 2)) MB)..." -ForegroundColor Cyan
    Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $dlPath -Headers $Headers -UseBasicParsing

    if (-not $SkipVerify) {
        if (-not $sumsAsset) {
            throw "Release $tagName does not include SHA256SUMS.txt; refusing to install unverified artifacts."
        }
        Write-Host "[3/4] Verifying SHA-256 checksum..." -ForegroundColor Cyan
        $sumsPath = Join-Path $tmpRoot "SHA256SUMS.txt"
        Invoke-WebRequest -Uri $sumsAsset.browser_download_url -OutFile $sumsPath -Headers $Headers -UseBasicParsing
        $expectedLine = Get-Content $sumsPath | Where-Object { $_ -match "\s$([regex]::Escape($asset.name))$" } | Select-Object -First 1
        if (-not $expectedLine) {
            throw "Checksum entry for $($asset.name) not found in SHA256SUMS.txt; refusing to install unverified artifact."
        }
        $expectedHash = ($expectedLine -split '\s+')[0].Trim().ToLower()
        if ($expectedHash -notmatch '^[0-9a-f]{64}$') {
            throw "Malformed SHA-256 entry for $($asset.name)."
        }
        $actualHash = (Get-FileHash -Path $dlPath -Algorithm SHA256).Hash.ToLower()
        if ($expectedHash -ne $actualHash) {
            throw "SHA-256 mismatch for $($asset.name)! Expected: $expectedHash, Actual: $actualHash"
        }
        Write-Host "      Checksum verified OK." -ForegroundColor Green
    } else {
        Write-Host "[3/4] Skipping checksum verification (-SkipVerify)." -ForegroundColor Yellow
    }

    # 4. Install (Update-aware Setup EXE or Portable ZIP extraction)
    if ($Portable) {
        $dest = if ($InstallDir) { $InstallDir } else { Join-Path $env:LOCALAPPDATA "Programs\ZeroDeaths-Portable" }
        Write-Host "[4/4] Extracting portable build to $dest ..." -ForegroundColor Cyan
        New-Item -ItemType Directory -Force -Path $dest | Out-Null
        $tarExe = Join-Path $env:SystemRoot "System32\tar.exe"
        if (Test-Path $tarExe) {
            & $tarExe -xf $dlPath -C $dest
            if ($LASTEXITCODE -ne 0) { throw "tar.exe extraction failed" }
        } else {
            Expand-Archive -LiteralPath $dlPath -DestinationPath $dest -Force
        }
        $exePath = Join-Path $dest "ZeroDeaths.exe"
        Write-Host ""
        Write-Host "  Zero Deaths $tagName (Portable) extracted to: $dest" -ForegroundColor Green
        if (-not $NoLaunch -and (Test-Path $exePath)) {
            Start-Process -FilePath $exePath -WorkingDirectory $dest
        }
    } else {
        $existingDir = (Get-ItemProperty -Path "HKCU:\Software\ZeroDeaths" -Name "InstallDir" -ErrorAction SilentlyContinue).InstallDir
        $isUpdate = -not [string]::IsNullOrWhiteSpace($existingDir)
        $argsList = @()
        if ($isUpdate) {
            Write-Host "[4/4] Updating existing installation at $existingDir ..." -ForegroundColor Cyan
            $argsList += "/UPDATE"
        } else {
            Write-Host "[4/4] Running standalone installer..." -ForegroundColor Cyan
            $argsList += "/SILENT"
        }
        $q = {
            param([string]$p)
            $clean = $p -replace '"', ''
            return [regex]::Replace($clean, '(\\*)$', '$1$1')
        }
        if ($InstallDir) {
            $argsList += "/DIR"
            $argsList += ('"' + (& $q $InstallDir) + '"')
        }
        if ($NoLaunch) {
            $argsList += "/NOLAUNCH"
        }
        $argsList += "/CLEANUP"
        $argsList += ('"' + (& $q $dlPath) + '"')

        $proc = Start-Process -FilePath $dlPath -ArgumentList ($argsList -join ' ') -PassThru -Wait
        if ($proc.ExitCode -ne 0) {
            throw "Installer exited with code $($proc.ExitCode)"
        }
        Write-Host ""
        Write-Host "  Zero Deaths $tagName installed successfully! (License & API vault preserved.)" -ForegroundColor Green
    }
} finally {
    # Note: Setup EXE /CLEANUP deletes itself asynchronously; remove temp folder best-effort.
    Start-Sleep -Milliseconds 300
    Remove-Item -Path $tmpRoot -Recurse -Force -ErrorAction SilentlyContinue
}
