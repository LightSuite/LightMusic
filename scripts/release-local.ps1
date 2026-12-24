param(
    [string]$BackupDir = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$version = (Select-String -Path (Join-Path $root "src\app_version.h") -Pattern 'LIGHTMUSIC_VERSION_ANSI "([^"]+)"').Matches[0].Groups[1].Value

Push-Location $root
try {
    cmd /c scripts\build.bat
    if ($LASTEXITCODE -ne 0) { throw "build failed" }

    $dist = Join-Path $root "dist"
    New-Item -ItemType Directory -Force -Path $dist | Out-Null
    $stage = Join-Path $dist ("LightMusic-v{0}-win64" -f $version)
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force -Path $stage | Out-Null

    Copy-Item "build\LightMusic.exe" $stage
    Copy-Item "README.md" $stage -ErrorAction SilentlyContinue
    Copy-Item "LICENSE" $stage -ErrorAction SilentlyContinue
    Copy-Item "plan.md" $stage -ErrorAction SilentlyContinue

    $zip = Join-Path $dist ("LightMusic-v{0}-win64.zip" -f $version)
    if (Test-Path $zip) { Remove-Item -Force $zip }
    Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
    $hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $(Split-Path -Leaf $zip)" | Set-Content -Encoding ascii ($zip + ".sha256")
    Remove-Item -Recurse -Force $stage

    if ($BackupDir -ne "") {
        New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
        Copy-Item $zip $BackupDir -Force
        Copy-Item ($zip + ".sha256") $BackupDir -Force
    }
    Write-Host "PACK_OK $zip"
}
finally {
    Pop-Location
}
