param(
    [string]$Version = "2.53.1",
    [string]$DeployDir = "build2/deploy",
    [string]$OutFile = ""
)
$ErrorActionPreference = "Stop"
if (-not $OutFile) { $OutFile = "RAMFlux-$Version-portable.zip" }
if (!(Test-Path $DeployDir)) { throw "Deploy dir not found: $DeployDir" }
# Ensure Qt deps are present (windeployqt already run in CI)
if (!(Test-Path "$DeployDir/libbrotlidec.dll")) {
    Write-Host "Running windeployqt6..."
    $env:PATH = "C:\msys64\ucrt64\bin;" + $env:PATH
    windeployqt6.exe "$DeployDir/RAMFlux.exe" --release
}
Write-Host "Packing $DeployDir -> $OutFile"
if (Test-Path $OutFile) { Remove-Item $OutFile -Force }

# Stage only runtime artifacts: never ship logs, crash dumps or user config
# that a local run may have dropped into the deploy directory.
$staging = Join-Path $env:TEMP ("ramflux_portable_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $staging | Out-Null
try {
    Get-ChildItem $DeployDir -Recurse -File |
        Where-Object { $_.Extension -notin @(".log", ".dmp", ".ini", ".pdb") } |
        ForEach-Object {
            $rel = $_.FullName.Substring((Resolve-Path $DeployDir).Path.Length).TrimStart('\', '/')
            $dest = Join-Path $staging $rel
            $dir = Split-Path $dest -Parent
            if (!(Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
            Copy-Item $_.FullName $dest -Force
        }
    Compress-Archive -Path (Join-Path $staging "*") -DestinationPath $OutFile -CompressionLevel Optimal
} finally {
    Remove-Item $staging -Recurse -Force -ErrorAction SilentlyContinue
}
$size = (Get-Item $OutFile).Length
Write-Host "Portable ZIP created: $OutFile ($([math]::Round($size/1MB,1)) MB)"
