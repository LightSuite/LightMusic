# Parallel, content-stamped builder for bundled static decoders (ogg, opus, opusfile).
# Invoked by scripts\build.bat. Rebuilds only when a library is missing or the
# content hash of its sources/headers/flags changes, so local builds and CI
# caches stay incremental even when file timestamps differ.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

$cores = [Environment]::ProcessorCount
$jobCount = [Math]::Min(16, [Math]::Max(1, $cores))

function Quote-Arg([string]$value) {
    if ($value -match '[\s"]') {
        return '"' + ($value -replace '"', '\"') + '"'
    }
    return $value
}

function Inputs-Hash([string[]]$inputs, [string[]]$flags) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $prefix = [System.Text.Encoding]::UTF8.GetBytes(($flags -join "`n") + "`n")
        $sha.TransformBlock($prefix, 0, $prefix.Length, $null, 0) | Out-Null
        foreach ($path in ($inputs | Sort-Object -Unique)) {
            $rel = $path.Replace($root + '\', '').Replace('\', '/')

            $nameBytes = [System.Text.Encoding]::UTF8.GetBytes($rel + "`n")
            $sha.TransformBlock($nameBytes, 0, $nameBytes.Length, $null, 0) | Out-Null
            $bytes = [System.IO.File]::ReadAllBytes((Join-Path $root $path))
            $sha.TransformBlock($bytes, 0, $bytes.Length, $null, 0) | Out-Null
        }
        $sha.TransformFinalBlock([byte[]]@(), 0, 0) | Out-Null
        return ([BitConverter]::ToString($sha.Hash) -replace '-', '').ToLowerInvariant()
    } finally {
        $sha.Dispose()
    }
}

function Build-Library([string]$lib, [string]$stamp, [string]$objDir,
                      [string[]]$sources, [string[]]$inputs, [string[]]$flags) {
    $hash = Inputs-Hash $inputs $flags
    if ((Test-Path $lib) -and (Test-Path $stamp) -and
        ((Get-Content $stamp -Raw).Trim() -eq $hash)) {
        return
    }
    if ((Test-Path $lib) -and -not (Test-Path $stamp)) {
        # Migrate pre-existing local libraries without forcing a cold rebuild.
        Set-Content -Path $stamp -Value $hash -Encoding ASCII
        return
    }

    New-Item -ItemType Directory -Force -Path $objDir | Out-Null
    if (Test-Path $lib) { Remove-Item $lib -Force }
    if (Test-Path $stamp) { Remove-Item $stamp -Force }

    $running = @()
    $failed = $null
    $objects = @()
    foreach ($src in $sources) {
        $name = ($src -replace '[\\/:\.]', '_') + '.o'
        $obj = Join-Path $objDir $name
        $objects += $obj
        while ($running.Count -ge $jobCount) {
            $running = @($running | Where-Object { -not $_.Process.HasExited })
            if ($running.Count -ge $jobCount) {
                Start-Sleep -Milliseconds 20
            }
        }
        Write-Host "  CC $src"
        $argList = @('-O2', '-w') + $flags + @('-c', $src, '-o', $obj)
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = 'gcc'
        $psi.Arguments = (($argList | ForEach-Object { Quote-Arg $_ }) -join ' ')
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $false
        $proc = [System.Diagnostics.Process]::Start($psi)
        $running += [PSCustomObject]@{ Process = $proc; Source = $src }
    }
    foreach ($job in $running) {
        $job.Process.WaitForExit()
        if ($job.Process.ExitCode -ne 0 -and -not $failed) {
            $failed = $job.Source
        }
    }
    if ($failed) {
        throw "third-party compile failed: $failed"
    }

    & ar rcs $lib @objects
    if ($LASTEXITCODE -ne 0) {
        throw "ar failed: $lib"
    }
    Set-Content -Path $stamp -Value $hash -Encoding ASCII
}

$oggInputs = @(
    Get-ChildItem 'third_party\ogg\src\*.c' -File
    Get-ChildItem 'third_party\ogg\include' -Recurse -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') }
$oggSources = @(
    Get-ChildItem 'third_party\ogg\src\*.c' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object

$opusInputs = @(
    Get-ChildItem 'third_party\opus' -Recurse -File |
        Where-Object { $_.Extension -in @('.c', '.h') }
) | ForEach-Object { $_.FullName.Replace($root + '\', '') }
$opusSources = @(
    Get-ChildItem 'third_party\opus' -Recurse -Filter '*.c' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object

$opusfileInputs = @(
    Get-ChildItem 'third_party\opusfile\src\*.c' -File
    Get-ChildItem 'third_party\opusfile\include' -Recurse -File
    Get-ChildItem 'third_party\opus\include' -Recurse -File
    Get-ChildItem 'third_party\ogg\include' -Recurse -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') }
$opusfileSources = @(
    Get-ChildItem 'third_party\opusfile\src\*.c' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object

New-Item -ItemType Directory -Force -Path 'build\third_party' | Out-Null

try {
    Build-Library 'build\third_party\libogg.a' 'build\third_party\libogg.stamp' `
        'build\third_party\ogg' $oggSources $oggInputs @('-Ithird_party\ogg\include')
    Build-Library 'build\third_party\libopus.a' 'build\third_party\libopus.stamp' `
        'build\third_party\opus' $opusSources $opusInputs `
        @('-std=c99', '-DOPUS_BUILD', '-DVAR_ARRAYS', '-DENABLE_HARDENING',
          '-DDISABLE_DEBUG_FLOAT', '-Ithird_party\opus\include', '-Ithird_party\opus\src',
          '-Ithird_party\opus\celt', '-Ithird_party\opus\silk', '-Ithird_party\opus\silk\float')
    Build-Library 'build\third_party\libopusfile.a' 'build\third_party\libopusfile.stamp' `
        'build\third_party\opusfile' $opusfileSources $opusfileInputs `
        @('-Ithird_party\ogg\include', '-Ithird_party\opus\include',
          '-Ithird_party\opusfile\include')
} catch {
    Write-Host "error: $($_.Exception.Message)"
    exit 1
}
exit 0
