param(
    [string]$BackupDir = ""
)

$ErrorActionPreference = "Stop"

$Root = Split-Path $PSScriptRoot -Parent
$VersionHeader = Get-Content (Join-Path $Root "src\app_version.h") -Raw
if ($VersionHeader -notmatch 'LIGHTMUSIC_VERSION_ANSI\s+"([^"]+)"') {
    throw "Could not read LIGHTMUSIC_VERSION_ANSI from app_version.h"
}
$Version = $Matches[1]
Write-Output "LightMusic ${Version}: build + test + package"

function Log-Step([string]$Message) {
    Write-Host "[release $(Get-Date -Format HH:mm:ss)] $Message"
}

# app_version.h is the single source of truth; keep the manifest identity in
# sync at release time so it never drifts and blocks a tag build.
$ManifestPath = Join-Path $Root "src\app.manifest"
$Manifest = Get-Content $ManifestPath -Raw
# Replace only the top-level assemblyIdentity (count 1); dependency manifests
# such as Microsoft.Windows.Common-Controls 6.0.0.0 must keep their version.
$ManifestUpdated = ([regex]'(assemblyIdentity[^>]*?version=")[^"]+(")').Replace(
    $Manifest,
    '${1}' + $Version + '.0${2}',
    1)
if ($ManifestUpdated -ne $Manifest) {
    [System.IO.File]::WriteAllText($ManifestPath, $ManifestUpdated, (New-Object System.Text.UTF8Encoding($false)))
    Log-Step "Synced app.manifest version to $Version.0"
}
$SetupManifestPath = Join-Path $Root "src\setup\setup.manifest"
if (Test-Path $SetupManifestPath) {
    $SetupManifest = Get-Content $SetupManifestPath -Raw
    $SetupManifestUpdated = ([regex]'(assemblyIdentity[^>]*?version=")[^"]+(")').Replace(
        $SetupManifest,
        '${1}' + $Version + '.0${2}',
        1)
    if ($SetupManifestUpdated -ne $SetupManifest) {
        [System.IO.File]::WriteAllText($SetupManifestPath, $SetupManifestUpdated, (New-Object System.Text.UTF8Encoding($false)))
        Log-Step "Synced setup.manifest version to $Version.0"
    }
}
$AppxManifestPath = Join-Path $Root "resources\shellext\AppxManifest.xml"
if (Test-Path $AppxManifestPath) {
    $AppxManifest = Get-Content $AppxManifestPath -Raw
    $AppxManifestUpdated = ([regex]'(<Identity[^>]*?Version=")[^"]+(")').Replace(
        $AppxManifest,
        '${1}' + $Version + '.0${2}',
        1)
    if ($AppxManifestUpdated -ne $AppxManifest) {
        [System.IO.File]::WriteAllText($AppxManifestPath, $AppxManifestUpdated, (New-Object System.Text.UTF8Encoding($false)))
        Log-Step "Synced AppxManifest version to $Version.0"
    }
}

Log-Step "Stopping LightMusic if running"
Get-Process LightMusic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300

$BuildLog = Join-Path $env:TEMP "LightMusic-release-$Version-build.log"
Log-Step "Building (full log: $BuildLog)"
$PreviousEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& (Join-Path $Root 'scripts\build.bat') 2>&1 | Tee-Object -FilePath $BuildLog
$BuildExit = $LASTEXITCODE
$ErrorActionPreference = $PreviousEap
if ($BuildExit -ne 0) { throw "Build failed with exit code $BuildExit (see $BuildLog)" }
Log-Step "Build OK"

Log-Step "Staging portable package"
$Stage = Join-Path $env:TEMP "LightMusic-release-$Version"
if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
foreach ($Dir in @("scripts", "resources", "docs\screenshots", "src", "third_party")) {
    New-Item -ItemType Directory -Force -Path (Join-Path $Stage $Dir) | Out-Null
}
Copy-Item (Join-Path $Root "build\LightMusic.exe") $Stage
foreach ($ShellFile in @("build\lmshellext.dll", "build\LightMusic.identity.msix", "build\lm-sign.cer")) {
    $p = Join-Path $Root $ShellFile
    if (Test-Path $p) {
        Copy-Item $p $Stage
        if ($ShellFile.EndsWith(".dll", [StringComparison]::OrdinalIgnoreCase)) {
            Copy-Item $p (Join-Path $Stage "lmshellext.dll") -Force
        }
    }
}
$shellextRes = Join-Path $Root "resources\shellext"
if (Test-Path $shellextRes) {
    Copy-Item $shellextRes (Join-Path $Stage "shellext") -Recurse
    Copy-Item (Join-Path $shellextRes "AppxManifest.xml") $Stage -Force
    if (Test-Path (Join-Path $shellextRes "Assets")) {
        Copy-Item (Join-Path $shellextRes "Assets") $Stage -Recurse
    }
}
Copy-Item (Join-Path $Root "scripts\*") (Join-Path $Stage "scripts")
Copy-Item (Join-Path $Root "resources\*") (Join-Path $Stage "resources") -Recurse
if (Test-Path (Join-Path $Root "docs\screenshots")) {
    Copy-Item (Join-Path $Root "docs\screenshots\*") (Join-Path $Stage "docs\screenshots")
}
Copy-Item (Join-Path $Root "src\*") (Join-Path $Stage "src") -Recurse
Copy-Item (Join-Path $Root "third_party\*") (Join-Path $Stage "third_party") -Recurse
Get-ChildItem (Join-Path $Stage "third_party") -Filter "*.o" -Recurse -ErrorAction SilentlyContinue |
    Remove-Item -Force -ErrorAction SilentlyContinue
Copy-Item (Join-Path $Root "README.md"), (Join-Path $Root "LICENSE") $Stage

Log-Step "Creating zip"
$OutDir = if ($BackupDir) { $BackupDir } else { Join-Path $Root "dist" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$Zip = Join-Path $OutDir "LightMusic-v$Version-win64.zip"
if (Test-Path $Zip) { Remove-Item $Zip -Force }
$hasTar = Get-Command tar.exe -ErrorAction SilentlyContinue
if ($hasTar) {
    & tar.exe -a -cf $Zip -C $Stage .
    if ($LASTEXITCODE -ne 0) { throw "Zip packaging failed" }
} else {
    Compress-Archive -Path (Join-Path $Stage "*") -DestinationPath $Zip
}
Remove-Item $Stage -Recurse -Force
$ZipHash = (Get-FileHash $Zip -Algorithm SHA256).Hash.ToLower()
Set-Content -Path "$Zip.sha256" -Value "$ZipHash  $(Split-Path $Zip -Leaf)" -Encoding ASCII
Write-Output "Package: $Zip"

Log-Step "Packaging setup.exe (custom Win32 setup/uninstaller)"
$BuiltSetup = Join-Path $Root "build\LightMusicSetup.exe"
if (-not (Test-Path $BuiltSetup)) { throw "Setup output missing: $BuiltSetup" }
$Setup = Join-Path $OutDir "LightMusic-v$Version-win64-setup.exe"
Copy-Item $BuiltSetup $Setup -Force
$SetupHash = (Get-FileHash $Setup -Algorithm SHA256).Hash.ToLower()
Set-Content -Path "$Setup.sha256" -Value "$SetupHash  $(Split-Path $Setup -Leaf)" -Encoding ASCII
Write-Output "Setup: $Setup"

if ($BackupDir -and $BackupDir -ne $OutDir) {
    New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
    $backup = @($Zip, "$Zip.sha256")
    if ($Setup) { $backup += @($Setup, "$Setup.sha256") }
    Copy-Item $backup $BackupDir -Force
    Write-Output "Backup updated: $BackupDir"
}

Write-Output "DONE LightMusic $Version"
