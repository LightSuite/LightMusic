# Fast compile-only check for LightMusic: syntax-checks every app/test/setup
# translation unit with g++ -fsyntax-only. Writes no objects, deps or binaries.
# Flags/source sets must stay in sync with scripts\build-incremental.ps1.
param(
    [switch]$Fast,
    [switch]$Werror,
    [switch]$ShowWarnings
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

# Keep in sync with $cxxflags in scripts\build-incremental.ps1.
$cxxflags = @('-std=c++17','-O2','-Wall','-Wextra','-Wno-attributes','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00','-Isrc','-Isrc/core','-Isrc/platform','-Isrc/ui','-Ithird_party','-Ithird_party\ogg\include','-Ithird_party\opus\include','-Ithird_party\opusfile\include')
# Optional compiler wrapper (CI sets LIGHTMUSIC_CXX="ccache g++").
$cxxParts = @(if ($env:LIGHTMUSIC_CXX) { @($env:LIGHTMUSIC_CXX -split '\s+' | Where-Object { $_ }) } else { @('g++') })
if ($cxxParts.Count -eq 0) { $cxxParts = @('g++') }
$cxxPrefix = if ($cxxParts.Count -gt 1) { @($cxxParts[1..($cxxParts.Count - 1)]) } else { @() }

function Quote-Arg([string]$value) {
    if ($value -match '[\s"]') {
        return '"' + ($value -replace '"', '\"') + '"'
    }
    return $value
}

$sources = @(
    Get-ChildItem 'src\core\*.cpp' -File
    Get-ChildItem 'src\platform\*.cpp' -File
    Get-ChildItem 'src\*.cpp' -File
    Get-ChildItem 'src\ui\*.cpp' -File
    Get-ChildItem 'src\tests\*.cpp' -File
    Get-ChildItem 'src\setup\*.cpp' -File
    Get-ChildItem 'src\shell\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

if ($sources.Count -eq 0) {
    Write-Host 'error: no sources found'
    exit 1
}

$jobCount = [Math]::Min(16, [Math]::Max(1, [Environment]::ProcessorCount))
$failures = New-Object System.Collections.Generic.List[string]
$warnings = New-Object System.Collections.Generic.List[string]
# -fsyntax-only does not emit code; dropping -O2 cuts front-end work ~35% without changing diagnostics.
$flags = @($cxxflags | Where-Object { $_ -ne '-O2' })
if ($Werror) { $flags += '-Werror' }

function Start-CheckJob([string]$src) {
    $argList = @($flags) + @('-fsyntax-only', $src)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $cxxParts[0]
    $psi.Arguments = ((@($cxxPrefix) + $argList | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $psi.WorkingDirectory = $root
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $proc = [System.Diagnostics.Process]::Start($psi)
    $outTask = $proc.StandardOutput.ReadToEndAsync()
    $errTask = $proc.StandardError.ReadToEndAsync()
    return [PSCustomObject]@{ Process = $proc; Source = $src; Out = $outTask; Err = $errTask }
}

function Complete-CheckJob($job) {
    $job.Process.WaitForExit()
    $text = $job.Err.Result + "`n" + $job.Out.Result
    $all = @($text -split '\r?\n' | Where-Object { $_.Trim() })
    foreach ($line in $all) {
        if ($line -match 'warning:') {
            $warnings.Add($line.Trim()) | Out-Null
            if ($ShowWarnings) { Write-Host "WARN $($job.Source): $($line.Trim())" }
        }
    }
    if ($job.Process.ExitCode -eq 0) { return }
    $lines = @($all | Where-Object { $_ -match 'error:|fatal error:' } | Select-Object -First 2)
    if ($lines.Count -eq 0) {
        $lines = @($all | Select-Object -First 2)
    }
    foreach ($line in $lines) {
        Write-Host "$($job.Source): $($line.Trim())"
    }
    $failures.Add($job.Source) | Out-Null
}

$started = Get-Date
try {
    $running = @()
    foreach ($src in $sources) {
        while ($running.Count -ge $jobCount) {
            $finished = @($running | Where-Object { $_.Process.HasExited })
            foreach ($job in $finished) { Complete-CheckJob $job }
            $running = @($running | Where-Object { -not $_.Process.HasExited })
            if ($running.Count -ge $jobCount) { Start-Sleep -Milliseconds 20 }
        }
        $running += Start-CheckJob $src
    }
    foreach ($job in $running) { Complete-CheckJob $job }
} catch {
    Write-Host "error: $($_.Exception.Message)"
    exit 1
}

$elapsed = ((Get-Date) - $started).TotalSeconds
if ($failures.Count -gt 0) {
    Write-Host ("CHECK_FAIL {0}/{1} files failed {2:N1}s warnings={3}" -f $failures.Count, $sources.Count, $elapsed, $warnings.Count)
    exit 1
}
Write-Host ("CHECK_OK {0} files {1:N1}s warnings={2}" -f $sources.Count, $elapsed, $warnings.Count)
exit 0
