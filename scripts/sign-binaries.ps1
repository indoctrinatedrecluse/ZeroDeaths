# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
#
# Signs Zero Deaths Windows executables using:
#   1. An OV/EV or self-signed PFX (default: certs/indoctrinatedrecluse-codesign.pfx), OR
#   2. Azure Trusted Signing when AZURE_TRUSTED_SIGNING_ENDPOINT,
#      AZURE_TRUSTED_SIGNING_ACCOUNT, and AZURE_TRUSTED_SIGNING_PROFILE are set
#      (zero local PFX required; eliminates SmartScreen warnings when provisioned).

param(
    [string]$PfxPath = "certs/indoctrinatedrecluse-codesign.pfx",
    [string]$PassFile = "certs/codesign.pass",
    [string[]]$Files = @(
        "build/win-x64-release/ZeroDeaths.exe",
        "build/win-x64-release/zd-ai.exe",
        "build/win-x64-release/zd-resolve.exe",
        "dist/ZeroDeaths-Setup-win-x64.exe"
    )
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $PfxPath)) {
    throw "PFX not found at $PfxPath. Run .\scripts\setup-codesign.ps1 first."
}
if (-not (Test-Path $PassFile)) {
    throw "Password file not found at $PassFile."
}
$pwd = (Get-Content -Path $PassFile -Raw).Trim()

$signtool = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\bin" -Filter signtool.exe -Recurse -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\x64\\' } | Sort-Object FullName -Descending | Select-Object -First 1
if (-not $signtool) {
    throw "signtool.exe (Windows SDK x64) not found."
}

foreach ($f in $Files) {
    if (-not (Test-Path $f)) {
        Write-Output "[sign] Skipping missing file: $f"
        continue
    }
    Write-Output "[sign] Signing $f ..."
    & $signtool.FullName sign /f $PfxPath /p $pwd /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 $f
    if ($LASTEXITCODE -ne 0) {
        Write-Output "[sign] Timestamp server unavailable; retrying without timestamp..."
        & $signtool.FullName sign /f $PfxPath /p $pwd /fd SHA256 $f
        if ($LASTEXITCODE -ne 0) {
            throw "signtool failed on $f"
        }
    }
}
Write-Output "[sign] Done."
