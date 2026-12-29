param(
    [string[]]$VideoIds = @(
        'dQw4w9WgXcQ', # Rick Astley - Never Gonna Give You Up
        'kJQP7kiw5Fk', # Luis Fonsi - Despacito
        'JGwWNGJdvx8', # Ed Sheeran - Shape of You
        'RgKAFK5djSk', # Wiz Khalifa - See You Again
        'OPf0YbXqDm0', # Mark Ronson - Uptown Funk
        'fJ9rUzIMcZQ', # Queen - Bohemian Rhapsody
        'CevxZvSJLk8', # Katy Perry - Roar
        'hT_nvWreIhg', # OneRepublic - Counting Stars
        '09R8_2nJtjg', # Maroon 5 - Sugar
        'YQHsXMglC9A'  # Adele - Hello
    ),
    [ValidateSet('normal', 'sabr', 'both')]
    [string]$Mode = 'normal',
    [double]$DelaySeconds = 1.0,
    [string]$Proxy = '',
    [string]$SourceAddress = '',
    [int]$TimeoutSeconds = 30
)

$ErrorActionPreference = 'Stop'

$tools = Join-Path $env:LOCALAPPDATA 'LightMusic\youtube\tools'
$sabrExe = Join-Path $tools 'yt-dlp-sabr.exe'
$plugins = Join-Path $tools 'bgptp\plugins'
$server = ($tools -replace '\\', '/') + '/bgptp-server'
$serverCli = Join-Path $tools 'bgptp-server\build\main\cli.js'

function Find-NormalExe {
    $bundled = Join-Path $tools 'yt-dlp.exe'
    if (Test-Path $bundled) { return $bundled }
    $cmd = Get-Command yt-dlp.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

function Quote-Arg([string]$value) {
    if ($value.Length -gt 0 -and $value -notmatch '[\s"]') { return $value }
    return '"' + ($value -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"'
}

function Run-Probe {
    param([string]$Exe, [string[]]$Arguments, [int]$TimeoutSec)
    $stdout = [System.IO.Path]::GetTempFileName()
    $stderr = [System.IO.Path]::GetTempFileName()
    try {
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $Exe
        $psi.Arguments = ($Arguments | ForEach-Object { Quote-Arg $_ }) -join ' '
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $true
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $p = New-Object System.Diagnostics.Process
        $p.StartInfo = $psi
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        [void]$p.Start()
        $outTask = $p.StandardOutput.ReadToEndAsync()
        $errTask = $p.StandardError.ReadToEndAsync()
        $finished = $p.WaitForExit($TimeoutSec * 1000)
        if (-not $finished) {
            try { $p.Kill() } catch {}
            return [pscustomobject]@{ Ok = $false; Seconds = [math]::Round($sw.Elapsed.TotalSeconds, 1); Text = "timeout ${TimeoutSec}s" }
        }
        $sw.Stop()
        $out = $outTask.Result.Trim()
        $err = $errTask.Result.Trim()
        if ($p.ExitCode -eq 0 -and $out.Length -gt 0) {
            $title = ($out -split "`r?`n" | Where-Object { $_.Trim() } | Select-Object -Last 1)
            return [pscustomobject]@{ Ok = $true; Seconds = [math]::Round($sw.Elapsed.TotalSeconds, 1); Text = $title }
        }
        $lines = $err -split "`r?`n" | Where-Object { $_.Trim() }
        $errorLine = $lines | Where-Object { $_ -match '^\s*ERROR:' } | Select-Object -First 1
        if (-not $errorLine) { $errorLine = $lines | Select-Object -First 1 }
        $detail = if ($errorLine) { $errorLine } else { 'exit ' + $p.ExitCode }
        if ($detail.Length -gt 140) { $detail = $detail.Substring(0, 140) }
        return [pscustomobject]@{ Ok = $false; Seconds = [math]::Round($sw.Elapsed.TotalSeconds, 1); Text = $detail }
    } finally {
        Remove-Item $stdout, $stderr -Force -ErrorAction SilentlyContinue
    }
}

$normalExe = Find-NormalExe
$modes = if ($Mode -eq 'both') { @('normal', 'sabr') } else { @($Mode) }
$rows = @()
$fail = 0

foreach ($id in $VideoIds) {
    $url = "https://www.youtube.com/watch?v=$id"
    foreach ($m in $modes) {
        if ($m -eq 'normal') {
            if (-not $normalExe) {
                Write-Host "normal $id SKIP (yt-dlp.exe not found)"
                continue
            }
            $args = @('--ignore-config', '--no-warnings', '--no-progress')
            if ($Proxy) { $args += @('--proxy', $Proxy) }
            elseif ($SourceAddress) { $args += @('--source-address', $SourceAddress) }
            $args += @('--simulate', '--print', '%(title)s', $url)
            $exe = $normalExe
        } else {
            if (-not (Test-Path $sabrExe)) {
                Write-Host "sabr $id SKIP (yt-dlp-sabr.exe not found in $tools)"
                continue
            }
            if (-not (Test-Path $plugins)) {
                Write-Host "sabr $id SKIP (bgptp plugins missing in $tools)"
                continue
            }
            if (-not (Test-Path $serverCli)) {
                Write-Host "sabr $id SKIP (POT server not built: $serverCli)"
                continue
            }
            $args = @('--ignore-config', '--no-warnings', '--no-progress', '--js-runtimes', 'node',
                '--plugin-dirs', $plugins,
                '--extractor-args', "youtubepot-bgscript:server_home=$server",
                '--extractor-args', 'youtube:player-client=mweb,web,web_creator;fetch_pot=always')
            if ($Proxy) { $args += @('--proxy', $Proxy) }
            elseif ($SourceAddress) { $args += @('--source-address', $SourceAddress) }
            $args += @('--simulate', '--print', '%(title)s', $url)
            $exe = $sabrExe
        }
        $r = Run-Probe -Exe $exe -Arguments $args -TimeoutSec $TimeoutSeconds
        if (-not $r.Ok) { $fail++ }
        $status = if ($r.Ok) { 'OK' } else { 'FAIL' }
        Write-Host ("{0,-6} {1,-11} {2,5:N1}s  {3}  {4}" -f $status, $m, $r.Seconds, $id, $r.Text)
        $rows += [pscustomobject]@{ Mode = $m; Id = $id; Ok = $r.Ok; Seconds = $r.Seconds; Text = $r.Text }
        if ($DelaySeconds -gt 0) { Start-Sleep -Milliseconds ([int]($DelaySeconds * 1000)) }
    }
}

$total = $rows.Count
Write-Host ("SUMMARY total={0} ok={1} fail={2} mode={3}" -f $total, ($total - $fail), $fail, $Mode)
if ($fail -gt 0) { exit 1 }
