# Code Signing — RAMFlux

Authenticode signatures are **load-bearing** in RAMFlux, not cosmetic:

| Gate | Unsigned behavior | Signed behavior |
|------|-------------------|-----------------|
| Helper `verifyClient` cert pin | hash-only (repin possible with helper restart) | same-signer required (repin defeated) |
| `PluginManager` signature gate | n/a — unsigned plugins **rejected** | valid signature required to load |
| SmartScreen / AV reputation | warnings | clean after reputation builds |

## 1. Get a certificate

- **Production:** OV or EV code-signing cert (DigiCert, Sectigo, SSL.com).
  EV gives instant SmartScreen reputation; OV builds it over time/downloads.
- **Dev/test only:** self-signed via the script (never ship):
  `pwsh -File scripts/sign_release.ps1 -MakeTestCert`

## 2. Sign a release locally

```powershell
# By thumbprint (cert in CurrentUser\My):
pwsh -File scripts/sign_release.ps1 `
  -Files build2/deploy/RAMFlux.exe,build2/deploy/RAMFluxHelper.exe,RAMFlux-2.52.0.msi `
  -CertThumbprint <THUMBPRINT>

# Or PFX file:
pwsh -File scripts/sign_release.ps1 -Files RAMFlux.exe `
  -PfxPath C:\certs\ramflux.pfx -PfxPassword (Read-Host -AsSecureString)
```

The script signs with SHA-256 + RFC3161 timestamp (DigiCert default) and
**verifies** every signature afterwards. Timestamping keeps signatures valid
after the cert expires.

## 3. CI signing (GitHub Actions)

1. Base64 the PFX: `[Convert]::ToBase64String([IO.File]::ReadAllBytes("ramflux.pfx"))`
2. Repo → Settings → Secrets → Actions, add:
   - `WINDOWS_CERT_PFX_B64` — the base64 PFX
   - `WINDOWS_CERT_PASSWORD` — PFX password
3. The `Sign artifacts` step in `.github/workflows/ci.yml` runs automatically
   when the secret exists; otherwise it is skipped and artifacts stay unsigned.

## 4. Verify a release

```powershell
signtool verify /pa /v RAMFlux.exe
Get-AuthenticodeSignature RAMFlux.exe | Format-List Status, SignerCertificate
```

## 5. Rotation

- Certs expire — timestamps preserve old signatures, but **new** releases need
  a valid cert. Renew 30+ days before expiry.
- Helper pinning is by **signer thumbprint**: renewing with the *same* key keeps
  the pin; a new key changes the thumbprint. Old helper + new-signer client
  will fail closed until both are updated together — always ship helper+app
  from the same signing event (the MSI does this).
