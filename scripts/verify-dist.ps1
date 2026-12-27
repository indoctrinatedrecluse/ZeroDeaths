# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
#
# Automated verification for dist/ release artifacts:
#   - Validates SHA256SUMS.txt matches every artifact in dist/
#   - Checks ZDSETUP1 SFX footer magic & sizes
#   - Silently extracts Setup EXE into an isolated %TEMP% folder, verifies required assets,
#     runs a 2s standalone smoke launch from an unrelated cwd, and cleans up.

param(
    [string]$DistDir = "dist",
    [switch]$SkipSmokeLaunch,
    [switch]$RequireSignature,
    [string]$ExpectedSignerThumbprint = $env:EXPECTED_SIGNER_THUMBPRINT
)

$ErrorActionPreference = "Stop"
$absDist = [System.IO.Path]::GetFullPath($DistDir)
$sumsFile = Join-Path $absDist "SHA256SUMS.txt"
$setupExe = Join-Path $absDist "ZeroDeaths-Setup-win-x64.exe"

if (-not (Test-Path $sumsFile)) { throw "Missing $sumsFile" }
if (-not (Test-Path $setupExe)) { throw "Missing $setupExe" }

Write-Output "[verify-dist] Checking SHA256SUMS.txt ..."
$listedNames = New-Object System.Collections.Generic.HashSet[string]
Get-Content $sumsFile | Where-Object { $_.Trim() -ne "" } | ForEach-Object {
    $parts = $_ -split '\s+', 2
    $expected = $parts[0].Trim().ToLower()
    $name = $parts[1].Trim()
    if ($expected -notmatch '^[0-9a-f]{64}$') { throw "Malformed checksum entry for $name" }
    $fp = Join-Path $absDist $name
    if (-not (Test-Path $fp)) { throw "Checksum entry missing on disk: $name" }
    $actual = (Get-FileHash $fp -Algorithm SHA256).Hash.ToLower()
    if ($actual -ne $expected) { throw "SHA-256 mismatch for $name" }
    [void]$listedNames.Add($name)
    Write-Output "  OK: $name ($((Get-Item $fp).Length) bytes)"
}
Get-ChildItem $absDist -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } | ForEach-Object {
    if (-not $listedNames.Contains($_.Name)) { throw "Artifact not covered by SHA256SUMS.txt: $($_.Name)" }
}

Write-Output "[verify-dist] Checking Authenticode signature ..."
$setupSig = Get-AuthenticodeSignature $setupExe
$expectedTp = if ($ExpectedSignerThumbprint) { $ExpectedSignerThumbprint -replace '\s', '' } else { '' }
$expectedTp = $expectedTp.ToUpperInvariant()
$actualTp = if ($setupSig.SignerCertificate) { $setupSig.SignerCertificate.Thumbprint.ToUpperInvariant() } else { '' }
if ($setupSig.Status -eq 'NotSigned') {
    if ($RequireSignature) { throw "Setup EXE is not Authenticode-signed but -RequireSignature was set." }
    Write-Output "  WARN: Setup EXE is not signed (local unsigned build)."
} elseif ($setupSig.Status -eq 'Valid') {
    if ($expectedTp -and $actualTp -ne $expectedTp) {
        throw "Setup EXE signer thumbprint mismatch: expected $expectedTp, got $actualTp"
    }
    Write-Output "  OK: signed by $($setupSig.SignerCertificate.Subject)"
} elseif ($setupSig.Status -eq 'UnknownError' -and $actualTp) {
    # Self-signed development certificate: the signature digest is intact, but the chain terminates in an untrusted root.
    if (-not $expectedTp) {
        throw "Setup EXE signer chain is untrusted and no -ExpectedSignerThumbprint was provided."
    }
    if ($actualTp -ne $expectedTp) {
        throw "Setup EXE signer thumbprint mismatch: expected $expectedTp, got $actualTp"
    }
    $cert = $setupSig.SignerCertificate
    $now = Get-Date
    if ($cert.NotBefore -gt $now -or $cert.NotAfter -lt $now) {
        throw "Setup EXE signer certificate is outside its validity period."
    }
    Write-Output "  OK: self-signed signature verified by pinned signer thumbprint ($actualTp) by $($cert.Subject)"
} else {
    throw "Setup EXE Authenticode signature invalid: $($setupSig.Status) ($($setupSig.StatusMessage))"
}

Write-Output "[verify-dist] Probing ZDSETUP1 footer (Authenticode-aware) ..."
$bytes = [System.IO.File]::ReadAllBytes($setupExe)
$len = [uint64]$bytes.LongLength
function Try-ReadSfxFooter([uint64]$endOff) {
    if ($endOff -le 24 -or $endOff -gt $len) { return $null }
    $m = [System.Text.Encoding]::ASCII.GetString($bytes, [int]($endOff - 8), 8)
    if ($m -ne "ZDSETUP1") { return $null }
    $o = [BitConverter]::ToUInt64($bytes, [int]($endOff - 24))
    $s = [BitConverter]::ToUInt64($bytes, [int]($endOff - 16))
    if (($o + $s + 24) -ne $endOff) { return $null }
    return @{ offset = $o; size = $s; end = $endOff }
}
$sfx = Try-ReadSfxFooter $len
if (-not $sfx) {
    $peOff = [BitConverter]::ToUInt32($bytes, 0x3C)
    $peMagic = [BitConverter]::ToUInt16($bytes, $peOff + 24)
    $secDirOff = if ($peMagic -eq 0x020B) { $peOff + 24 + 144 } else { $peOff + 24 + 128 }
    $certOff = [uint64][BitConverter]::ToUInt32($bytes, $secDirOff)
    for ($pad = 0; $pad -le 16; $pad++) {
        if ($certOff -gt [uint64]$pad) {
            $sfx = Try-ReadSfxFooter ($certOff - [uint64]$pad)
            if ($sfx) { break }
        }
    }
}
if (-not $sfx) {
    throw "Invalid or missing ZDSETUP1 SFX footer (fileLen=$len)"
}
Write-Output "  OK: stub=$($sfx.offset) bytes, payload=$($sfx.size) bytes (footerEnd=$($sfx.end)/$len)"

$tmpDir = Join-Path $env:TEMP ("zd_verify_dist_" + [guid]::NewGuid().ToString("N"))
$hadInstallReg = (Test-Path "HKCU:\Software\ZeroDeaths")
$oldInstallDir = (Get-ItemProperty "HKCU:\Software\ZeroDeaths" -Name InstallDir -ErrorAction SilentlyContinue).InstallDir
$oldVer = (Get-ItemProperty "HKCU:\Software\ZeroDeaths" -Name Version -ErrorAction SilentlyContinue).Version
$hadUninstallKey = (Test-Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\ZeroDeaths")

try {
    $ip = Start-Process -FilePath $setupExe -ArgumentList "/SILENT", "/NOLAUNCH", "/DIR", $tmpDir -PassThru -Wait
    if ($ip.ExitCode -ne 0) { throw "Silent install exited with $($ip.ExitCode)" }
    foreach ($req in @(
        "ZeroDeaths.exe", "ZeroDeaths-Uninstall.exe", "zd-ai.exe", "zd-resolve.exe",
        "LICENSE", "resources\icons\zerodeaths.ico", "resources\icons\ned.png",
        "resources\config\lsp.json", "resources\fonts\SourceCodePro-Regular.ttf",
        "queries", "extensions", "plugins"
    )) {
        if (-not (Test-Path (Join-Path $tmpDir $req))) { throw "Missing extracted item: $req" }
    }
    if ($SkipSmokeLaunch) {
        Write-Output "  OK: skipping GUI smoke launch (-SkipSmokeLaunch)"
        foreach ($exe in @("ZeroDeaths.exe", "zd-ai.exe", "zd-resolve.exe", "ZeroDeaths-Uninstall.exe")) {
            $exePath = Join-Path $tmpDir $exe
            $hdr = [System.IO.File]::ReadAllBytes($exePath)[0..1]
            if ($hdr[0] -ne 0x4D -or $hdr[1] -ne 0x5A) { throw "Invalid PE header in $exe" }
            $sz = (Get-Item $exePath).Length
            Write-Output "  OK: PE valid: $exe ($sz bytes)"
        }
    } else {
        $app = Start-Process -FilePath (Join-Path $tmpDir "ZeroDeaths.exe") -WorkingDirectory $env:TEMP -PassThru
        Start-Sleep -Seconds 2
        if ($app.HasExited) { throw "Smoke launch exited prematurely with $($app.ExitCode)" }
        Stop-Process -Id $app.Id -Force
    }
    Write-Output "[verify-dist] ALL CHECKS PASSED!"
} finally {
    if (Test-Path $tmpDir) { Remove-Item $tmpDir -Recurse -Force -ErrorAction SilentlyContinue }
    if (-not $hadUninstallKey -and (Test-Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\ZeroDeaths")) {
        Remove-Item "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\ZeroDeaths" -Force -ErrorAction SilentlyContinue
    }
    if ($oldInstallDir) {
        Set-ItemProperty "HKCU:\Software\ZeroDeaths" -Name InstallDir -Value $oldInstallDir -ErrorAction SilentlyContinue
    } elseif ($hadInstallReg) {
        Remove-ItemProperty "HKCU:\Software\ZeroDeaths" -Name InstallDir -ErrorAction SilentlyContinue
    }
    if ($oldVer) {
        Set-ItemProperty "HKCU:\Software\ZeroDeaths" -Name Version -Value $oldVer -ErrorAction SilentlyContinue
    } elseif ($hadInstallReg) {
        Remove-ItemProperty "HKCU:\Software\ZeroDeaths" -Name Version -ErrorAction SilentlyContinue
    }
}
