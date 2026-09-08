<#
.SYNOPSIS
  Signs RAMFlux release artifacts (exe, msi, zip contents) with Authenticode.

.DESCRIPTION
  Without this, the helper cert-pinning and the plugin signature gate have
  no effect in production: unsigned releases fall back to hash-only checks.

  Usage (production, cert in CurrentUser\My by thumbprint):
    pwsh -File scripts/sign_release.ps1 -Files RAMFlux.exe,RAMFluxHelper.exe,RAMFlux-2.52.0.msi `
      -CertThumbprint ABC123... -TimestampUrl http://timestamp.digicert.com

  Usage (PFX file):
    pwsh -File scripts/sign_release.ps1 -Files RAMFlux.exe `
      -PfxPath C:\certs\ramflux.pfx -PfxPassword (Read-Host -AsSecureString)

  Usage (self-signed TEST cert, dev only — do NOT ship):
    pwsh -File scripts/sign_release.ps1 -MakeTestCert -TestCertName "RAMFlux Test"

  The script locates signtool.exe from installed Windows SDKs / VS, signs
  with SHA-256 + RFC3161 timestamp, then verifies each signature.

.PARAMETER Files
  Files to sign. DLLs/plugins can be included too.

.PARAMETER CertThumbprint
  SHA-1 thumbprint of a code-signing cert in Cert:\CurrentUser\My (or LocalMachine with -CertStore).

.PARAMETER PfxPath / PfxPassword
  Alternative: sign directly with a PFX file.

.PARAMETER TimestampUrl
  RFC3161 timestamp server. Default: DigiCert.

.PARAMETER MakeTestCert
  Creates a self-signed code-signing cert in CurrentUser\My for local testing.
  Prints its thumbprint. Test-signed binaries will FAIL pinning on other
  machines (different signer) — that is the point.
#>
param(
    [string[]]$Files = @(),
    [string]$CertThumbprint = "",
    [string]$CertStore = "CurrentUser",
    [string]$PfxPath = "",
    [System.Security.SecureString]$PfxPassword = $null,
    [string]$TimestampUrl = "http://timestamp.digicert.com",
    [switch]$MakeTestCert,
    [string]$TestCertName = "RAMFlux Test"
)
$ErrorActionPreference = "Stop"

function Find-Signtool {
    $candidates = @()
    $kits = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
    if (Test-Path $kits) {
        $candidates += Get-ChildItem $kits -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match 'x64' } | Select-Object -ExpandProperty FullName
    }
    $vsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vsWhere) {
        $sdk = & $vsWhere -latest -products * -requires Microsoft.VisualStudio.Component.Windows10SDK -property installationPath 2>$null
        if ($sdk) {
            $candidates += Get-ChildItem "$sdk\SDK" -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
                Select-Object -ExpandProperty FullName
        }
    }
    $candidates += @("signtool.exe")
    foreach ($c in $candidates) {
        try { & $c /? 2>$null | Out-Null; return $c } catch { continue }
    }
    throw "signtool.exe not found. Install Windows SDK or VS Build Tools."
}

function New-TestCert {
    param([string]$Name)
    $cert = New-SelfSignedCertificate -Type CodeSigningCert `
        -Subject "CN=$Name" -CertStoreLocation "Cert:\CurrentUser\My" `
        -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 `
        -KeyUsage DigitalSignature -TextExtension @("2.5.29.37={text}1.3.6.1.5.5.7.3.3") `
        -NotAfter (Get-Date).AddYears(3)
    Write-Host "Test cert created: $($cert.Thumbprint)"
    Write-Host "NOTE: test-signed binaries only validate on machines trusting this cert."
    return $cert.Thumbprint
}

if ($MakeTestCert) {
    $tp = New-TestCert -Name $TestCertName
    if ($Files.Count -eq 0) {
        Write-Host "Thumbprint: $tp — pass it via -CertThumbprint to sign files."
        exit 0
    }
    $CertThumbprint = $tp
}

if ($Files.Count -eq 0) { throw "No files given. Use -Files <list> or -MakeTestCert." }
if (-not $CertThumbprint -and -not $PfxPath) {
    throw "Provide -CertThumbprint or -PfxPath (or -MakeTestCert for dev)."
}

$signtool = Find-Signtool
Write-Host "Using signtool: $signtool"

foreach ($f in $Files) {
    if (!(Test-Path $f)) { throw "File not found: $f" }
    $args = @("sign", "/fd", "SHA256", "/td", "SHA256", "/tr", $TimestampUrl)
    if ($PfxPath) {
        $plain = [Runtime.InteropServices.Marshal]::PtrToStringAuto(
            [Runtime.InteropServices.Marshal]::SecureStringToBSTR($PfxPassword))
        $args += @("/f", $PfxPath, "/p", $plain)
    } else {
        $args += @("/sha1", $CertThumbprint, "/s", "My")
        if ($CertStore -eq "LocalMachine") { $args += @("/sm") }
    }
    $args += @($f)
    Write-Host "Signing $f ..."
    & $signtool @args
    if ($LASTEXITCODE -ne 0) { throw "signtool failed for $f (exit $LASTEXITCODE)" }

    Write-Host "Verifying $f ..."
    & $signtool verify /pa /v $f
    if ($LASTEXITCODE -ne 0) { throw "signature verification FAILED for $f" }
}
Write-Host "All signatures OK."
