# Fast shell-asset regression check for LightMusic:
#  - resources\shellext\Assets are the dark-blue music-note design (never the
#    light-blue LightCompressor arrow/box).
#  - build\LightMusic.identity.msix packs every asset byte-identically.
#  - resources\LightMusicSetup.rc embeds a payload for every asset file.
#  - LightCompressor's own assets remain distinct.
param([switch]$Quiet)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$assets = Join-Path $root 'resources\shellext\Assets'
$fail = 0
function Check([bool]$cond, [string]$name, [string]$detail = '') {
    if ($cond) { if (-not $Quiet) { Write-Host "PASS $name $detail" } }
    else { ++$script:fail; Write-Host "FAIL $name $detail" }
}
function Get-RgbaAverage([string]$path) {
    $bmp = [System.Drawing.Bitmap]::FromFile($path)
    try {
        $tr = 0; $tg = 0; $tb = 0; $n = 0
        for ($y = 0; $y -lt $bmp.Height; $y++) {
            for ($x = 0; $x -lt $bmp.Width; $x++) {
                $c = $bmp.GetPixel($x, $y)
                if ($c.A -gt 200) { $tr += $c.R; $tg += $c.G; $tb += $c.B; ++$n }
            }
        }
        if ($n -eq 0) { return @(0, 0, 0, 0) }
        return @([math]::Round($tr / $n), [math]::Round($tg / $n), [math]::Round($tb / $n), $n)
    } finally { $bmp.Dispose() }
}
$files = Get-ChildItem $assets -Filter *.png -File | Sort-Object Name
Check ($files.Count -eq 32) 'asset-count' "count=$($files.Count)"
$musicOk = $true; $bad = ''
foreach ($f in $files) {
    $a = Get-RgbaAverage $f.FullName
    # Music note tile: dark-blue average (~65,125,182); compressor is light (~86,158,213).
    $ok = ($a[0] -le 78 -and $a[1] -le 140 -and $a[2] -ge 150 -and $a[0] -lt $a[2])
    if (-not $ok) { $musicOk = $false; $bad += "$($f.Name)=$($a[0]),$($a[1]),$($a[2]) " }
}
Check $musicOk 'assets-are-music-note-not-compressor' $bad.Trim()
foreach ($need in @('Square44x44Logo.png', 'Square150x150Logo.png', 'StoreLogo.png', 'Wide310x150Logo.png')) {
    Check (Test-Path (Join-Path $assets $need)) "base-logo $need"
}
# Identity MSIX must contain all 32 assets byte-identical to resources.
$msix = Join-Path $root 'build\LightMusic.identity.msix'
Check (Test-Path $msix) 'msix-exists' $msix
if (Test-Path $msix) {
    $zip = [System.IO.Compression.ZipFile]::OpenRead($msix)
    try {
        $entries = @{}
        foreach ($e in $zip.Entries) { $entries[$e.FullName.Replace('/', '\')] = $e }
        $packedOk = $true; $missing = ''
        foreach ($f in $files) {
            $key = "Assets\$($f.Name)"
            if (-not $entries.ContainsKey($key)) { $packedOk = $false; $missing += "$($f.Name)(missing) "; continue }
            $entry = $entries[$key]
            $stream = $entry.Open()
            try {
                $sha = [System.Security.Cryptography.SHA256]::Create()
                try { $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '') } finally { $sha.Dispose() }
            } finally { $stream.Dispose() }
            $disk = (Get-FileHash $f.FullName -Algorithm SHA256).Hash
            if ($hash -ne $disk) { $packedOk = $false; $missing += "$($f.Name)(mismatch) " }
        }
        Check $packedOk 'msix-packs-all-assets-identical' $missing.Trim()
    } finally { $zip.Dispose() }
}
# Setup resource script must embed every asset as an RCDATA payload.
$rc = Get-Content (Join-Path $root 'resources\LightMusicSetup.rc') -Raw
$rcOk = $true; $rcMissing = ''
foreach ($f in $files) {
    if ($rc -notmatch [regex]::Escape("Assets/$($f.Name)")) { $rcOk = $false; $rcMissing += "$($f.Name) " }
}
Check $rcOk 'setup-rc-embeds-all-assets' $rcMissing.Trim()
# LightCompressor assets stay its own light-blue arrow/box design.
$lcAssets = Join-Path (Split-Path $root -Parent) 'LightCompressor\resources\shellext\Assets'
if (Test-Path $lcAssets) {
    $lcBase = Get-RgbaAverage (Join-Path $lcAssets 'Square44x44Logo.png')
    $lmBase = Get-RgbaAverage (Join-Path $assets 'Square44x44Logo.png')
    $distinct = ([math]::Abs($lcBase[0] - $lmBase[0]) + [math]::Abs($lcBase[1] - $lmBase[1]) +
                 [math]::Abs($lcBase[2] - $lmBase[2]))
    Check ($lcBase[0] -ge 78 -and $lcBase[1] -ge 145 -and $distinct -ge 30) 'compressor-assets-remain-distinct' `
        "lc=$($lcBase[0]),$($lcBase[1]),$($lcBase[2]) lm=$($lmBase[0]),$($lmBase[1]),$($lmBase[2]) dist=$distinct"
}
if ($fail -gt 0) { Write-Host "SHELL_ASSETS_FAIL $fail"; exit 1 }
Write-Host 'SHELL_ASSETS_OK'
