# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
#
# Generates a self-signed Code Signing certificate for "indoctrinatedrecluse"
# valid through 2026-12-31, exports the public .cer (safe to share) and a
# gitignored local .pfx (NEVER commit .pfx files!).

param(
    [string]$Org = "indoctrinatedrecluse",
    [string]$PfxOut = "certs/indoctrinatedrecluse-codesign.pfx",
    [string]$CerOut = "resources/signing/indoctrinatedrecluse.cer",
    [string]$Password = ""
)

$ErrorActionPreference = "Stop"

# Ensure output directories exist
$pfxDir = Split-Path -Parent $PfxOut
$cerDir = Split-Path -Parent $CerOut
if ($pfxDir -and -not (Test-Path $pfxDir)) { New-Item -ItemType Directory -Force -Path $pfxDir | Out-Null }
if ($cerDir -and -not (Test-Path $cerDir)) { New-Item -ItemType Directory -Force -Path $cerDir | Out-Null }

# Generate strong password if not provided
if ([string]::IsNullOrWhiteSpace($Password)) {
    $rng = New-Object System.Security.Cryptography.RNGCryptoServiceProvider
    $buf = New-Object byte[] 24
    $rng.GetBytes($buf)
    $Password = [Convert]::ToBase64String($buf)
}
$secPwd = ConvertTo-SecureString -String $Password -Force -AsPlainText

# Validity through end of 2026 (at least +1 day if invoked on 2026-12-31)
$notBefore = (Get-Date).AddMinutes(-5)
$notAfter = [datetime]::new(2026, 12, 31, 23, 59, 59, [System.DateTimeKind]::Utc).ToLocalTime()
if ($notAfter -le $notBefore.AddHours(1)) {
    $notAfter = $notBefore.AddDays(365)
}

Write-Output "[setup-codesign] Creating self-signed Code Signing cert: CN=$Org, O=$Org (valid until $($notAfter.ToString('yyyy-MM-dd HH:mm')))..."
$cert = New-SelfSignedCertificate `
    -Type CodeSigningCert `
    -Subject "CN=$Org, O=$Org" `
    -FriendlyName "Zero Deaths Code Signing ($Org)" `
    -KeyAlgorithm RSA `
    -KeyLength 4096 `
    -HashAlgorithm SHA256 `
    -KeyExportPolicy Exportable `
    -NotBefore $notBefore `
    -NotAfter $notAfter `
    -CertStoreLocation "Cert:\CurrentUser\My"

Export-Certificate -Cert $cert -FilePath $CerOut -Force | Out-Null
Export-PfxCertificate -Cert $cert -FilePath $PfxOut -Password $secPwd -Force | Out-Null

# Save password ONLY in gitignored certs/ folder for local signing convenience
$pwdFile = Join-Path $pfxDir "codesign.pass"
Set-Content -Path $pwdFile -Value $Password -NoNewline -Encoding ASCII

Write-Output "[setup-codesign] OK!"
Write-Output "  Thumbprint : $($cert.Thumbprint)"
Write-Output "  Valid Thru : $($cert.NotAfter.ToString('yyyy-MM-dd HH:mm:ss'))"
Write-Output "  Public CER : $CerOut (safe to commit/distribute)"
Write-Output "  Private PFX: $PfxOut (GITIGNORED — do NOT commit)"
Write-Output "  Local Pass : $pwdFile (GITIGNORED — do NOT commit)"
Write-Output ""
Write-Output "To enable automatic signing in GitHub Actions release-package.yml:"
Write-Output "  `$b64 = [Convert]::ToBase64String([IO.File]::ReadAllBytes('$PfxOut'))"
Write-Output "  `$b64 | gh secret set WINDOWS_SIGN_PFX_BASE64"
Write-Output "  Get-Content '$pwdFile' -Raw | gh secret set WINDOWS_SIGN_PFX_PASSWORD"
