#Requires -Version 5.1
# Mechanical checkpoint snapshots only. No grouping/publishing logic lives here.
# take      - snapshot worktree to refs/checkpoints/<timestamp>-<hash>, journaled
# list      - show checkpoints (restore with no Ref does exactly this)
# restore   - restore a Ref (pre-restore snapshot taken first)
# approve   - move refs/checkpoints/approved (explicit action only)
# Excluded from snapshots (warned, journaled): candidate files (modified vs
# HEAD + untracked non-ignored) whose name looks secret or that exceed 10 MiB.
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateSet('take', 'list', 'restore', 'approve')]
    [string]$Action,
    [string]$Ref,
    [string]$Problem
)

$ErrorActionPreference = 'Stop'
$KeepCount = 20
$MaxBytes = 10MB
$SecretPattern = '(?i)(\.env(\.|$)|(^|[/\\])id_(rsa|ed25519|dsa)(\.|$)|secret|credential|\.pem$|\.key$|\.pfx$|\.p12$|\.npmrc$)'

function Assert-Git([string[]]$GitArgs) {
    $out = & git @GitArgs
    if ($LASTEXITCODE -ne 0) { throw "git $($GitArgs -join ' ') failed (exit $LASTEXITCODE)" }
    $out
}

function Split-Z([string]$Text) {
    if (-not $Text) { return @() }
    @($Text -split "`0" | Where-Object { $_ -ne '' })
}

function Resolve-RefCommit([string]$Reference) {
    $sha = & git rev-parse --verify -q "$Reference^{commit}" 2>$null
    if ($LASTEXITCODE -ne 0 -or -not $sha) { throw "cannot resolve ref: $Reference" }
    ($sha | Select-Object -First 1).Trim()
}

$root = (& git rev-parse --show-toplevel 2>$null | Select-Object -First 1)
if (-not $root) { throw 'not inside a git worktree' }
$root = [IO.Path]::GetFullPath($root.Trim())
Set-Location $root
$commonDir = & git rev-parse --git-common-dir
if (-not [IO.Path]::IsPathRooted($commonDir)) { $commonDir = Join-Path $root $commonDir }
$ckptDir = Join-Path $commonDir 'checkpoints'
$journal = Join-Path $ckptDir 'journal.tsv'
New-Item -ItemType Directory -Path $ckptDir -Force | Out-Null
$lockPath = Join-Path $commonDir 'checkpoint.lock'

function Get-JournalProblem([string]$Refname) {
    if (-not (Test-Path $journal)) { return '' }
    $found = ''
    foreach ($line in (Get-Content $journal)) {
        $f = $line -split "`t"
        if ($f.Count -ge 5 -and $f[1] -eq 'TAKE' -and $f[2] -eq $Refname) { $found = $f[4] }
    }
    $found
}

function Add-Journal([string]$Kind, [string]$Refname, [string]$Commit, [string]$Text, [string]$Excluded) {
    $clean = ($Text -replace "[`t`r`n]+", ' ').Trim()
    if (-not $clean) { $clean = '(sin nota)' }
    $stamp = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    [IO.File]::AppendAllText($journal, "$stamp`t$Kind`t$Refname`t$Commit`t$clean`t$Excluded`n")
}

function Show-List {
    $approved = & git rev-parse --verify -q refs/checkpoints/approved 2>$null
    if ($LASTEXITCODE -eq 0) { $approved = ($approved | Select-Object -First 1).Trim() } else { $approved = '' }
    $refs = @(git for-each-ref refs/checkpoints --format='%(refname) %(objectname)' 2>$null |
        Where-Object { $_ -match '/\d{8}-\d{6}-' } | Sort-Object -Descending)
    if (-not $refs) { Write-Host 'no checkpoints'; return }
    foreach ($line in $refs) {
        $p = $line -split ' '
        $when = $p[0] -replace '^.*/', ''
        $when = $when.Substring(0, 15)
        $mark = if ($p[1] -eq $approved) { ' [approved]' } else { '' }
        $prob = Get-JournalProblem $p[0]
        Write-Host "$($p[0]) $($p[1].Substring(0,8)) $when$mark $prob"
    }
}

# Candidate changed/existing files that must stay out of a snapshot.
function Get-ExcludedCandidates {
    $hasHead = ($null -ne (& git rev-parse --verify -q HEAD 2>$null))
    $cands = @()
    if ($hasHead) { $cands += Split-Z (& git diff HEAD --name-only -z) }
    $cands += Split-Z (& git ls-files --others --exclude-standard -z)
    $seen = @{}
    $result = @()
    foreach ($rel in $cands) {
        if ($seen.ContainsKey($rel)) { continue }
        $seen[$rel] = $true
        $full = Join-Path $root $rel
        if (-not (Test-Path -LiteralPath $full -PathType Leaf)) { continue }
        $isSecret = $rel -match $SecretPattern
        $isBig = (Get-Item -LiteralPath $full).Length -gt $MaxBytes
        if ($isSecret -or $isBig) {
            $result += [pscustomobject]@{ Path = $rel; Why = $(if ($isSecret) { 'secret-name' } else { 'over-10MiB' }) }
        }
    }
    $result
}

function New-SnapshotTree([string]$Text) {
    $excluded = @(Get-ExcludedCandidates)
    foreach ($e in $excluded) { Write-Host "EXCLUDED $($e.Path) ($($e.Why))" }
    $exclList = (($excluded | ForEach-Object { $_.Path }) -join ';')
    if (-not $exclList) { $exclList = '-' }

    $tmp = Join-Path $ckptDir ("index-" + [guid]::NewGuid().ToString('N'))
    $indexFile = Join-Path $root '.git/index'
    # git-common-dir may differ from .git in linked worktrees; the real index
    # lives beside the worktree gitdir, which --git-common-dir does not give.
    # Fall back to the copied index of the main worktree in that case.
    $gitDir = & git rev-parse --git-dir
    if (-not [IO.Path]::IsPathRooted($gitDir)) { $gitDir = Join-Path $root $gitDir }
    $indexFile = Join-Path $gitDir 'index'
    if (Test-Path $indexFile) { Copy-Item $indexFile $tmp } else { [IO.File]::WriteAllText($tmp, '') }

    $prev = $env:GIT_INDEX_FILE
    $env:GIT_INDEX_FILE = (Resolve-Path $tmp).Path
    try {
        Assert-Git @('add', '-A') | Out-Null
        $headSha = & git rev-parse --verify -q HEAD 2>$null
        $hasHead = ($null -ne $headSha)
        foreach ($e in $excluded) {
            $done = $false
            if ($hasHead) {
                $entry = & git ls-tree HEAD -- $e.Path 2>$null
                if ($LASTEXITCODE -eq 0 -and $entry) {
                    $meta = ($entry -split '\s+')
                    $sha1 = ($meta[2] -split "`t")[0]
                    Assert-Git @('update-index', '--cacheinfo', "$($meta[0]),$sha1,$($e.Path)") | Out-Null
                    $done = $true
                }
            }
            if (-not $done) { Assert-Git @('update-index', '--force-remove', '--', $e.Path) | Out-Null }
        }
        $tree = (Assert-Git @('write-tree') | Select-Object -First 1).Trim()
        $cleanMsg = (($Text -replace "[`t`r`n]+", ' ').Trim())
        if (-not $cleanMsg) { $cleanMsg = 'checkpoint' }
        if ($hasHead) {
            $commit = (Assert-Git @('commit-tree', $tree, '-p', 'HEAD', '-m', $cleanMsg) | Select-Object -First 1).Trim()
        } else {
            $commit = (Assert-Git @('commit-tree', $tree, '-m', $cleanMsg) | Select-Object -First 1).Trim()
        }
    } finally {
        if ($null -eq $prev) { Remove-Item Env:GIT_INDEX_FILE -ErrorAction SilentlyContinue }
        else { $env:GIT_INDEX_FILE = $prev }
        Remove-Item $tmp -Force -ErrorAction SilentlyContinue
        Remove-Item "$tmp.lock" -Force -ErrorAction SilentlyContinue
    }

    $short = $commit.Substring(0, 8)
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $refname = "refs/checkpoints/$stamp-$short"
    Assert-Git @('update-ref', $refname, $commit) | Out-Null
    Add-Journal 'TAKE' $refname $commit.Substring(0, 8) $Text $exclList

    # Prune: newest $KeepCount timestamped refs; approved target always kept.
    $approved = & git rev-parse --verify -q refs/checkpoints/approved 2>$null
    if ($LASTEXITCODE -eq 0) { $approved = ($approved | Select-Object -First 1).Trim() } else { $approved = '' }
    $all = @(git for-each-ref refs/checkpoints --format='%(refname) %(objectname)' |
        Where-Object { $_ -match '/\d{8}-\d{6}-' } | Sort-Object)
    $extra = $all.Count - $KeepCount
    if ($extra -gt 0) {
        foreach ($line in ($all | Select-Object -First $extra)) {
            $p = $line -split ' '
            if ($p[1] -ne $approved) { git update-ref -d $p[0] }
        }
    }
    [pscustomobject]@{ Ref = $refname; Commit = $commit; Excluded = $excluded }
}

function Restore-Checkpoint([string]$Reference) {
    $target = Resolve-RefCommit $Reference
    $staged = Split-Z (& git diff --cached --name-only -z)
    if ($staged) { throw "staged changes present; refusing restore (unstage first): $($staged -join ', ')" }
    $excludedNow = @(Get-ExcludedCandidates)
    foreach ($e in $excludedNow) { Write-Host "EXCLUDED $($e.Path) ($($e.Why)) - current content preserved" }
    $pre = New-SnapshotTree "pre-restore to $Reference"

    $inPre = Split-Z (& git ls-tree -r --name-only -z $pre.Commit)
    $inTarget = Split-Z (& git ls-tree -r --name-only -z $target)
    $exclPaths = @($excludedNow | ForEach-Object { $_.Path })
    foreach ($rel in $inPre) {
        if ($inTarget -contains $rel) { continue }
        if ($exclPaths -contains $rel) { continue }
        $full = [IO.Path]::GetFullPath((Join-Path $root $rel))
        if (-not $full.StartsWith($root + [IO.Path]::DirectorySeparatorChar)) { throw "unsafe path: $rel" }
        if (Test-Path -LiteralPath $full -PathType Leaf) {
            if ((Get-Item -LiteralPath $full -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
                Write-Host "SKIP reparse point $rel"
                continue
            }
            Remove-Item -LiteralPath $full -Force
        }
        $dir = Split-Path $rel -Parent
        while ($dir -and (Test-Path -LiteralPath $dir) -and
               @(Get-ChildItem -LiteralPath $dir -Force).Count -eq 0) {
            Remove-Item -LiteralPath $dir -Force
            $dir = Split-Path $dir -Parent
        }
    }

    $tmp = Join-Path $ckptDir ("restore-" + [guid]::NewGuid().ToString('N'))
    [IO.File]::WriteAllText($tmp, '')
    $prev = $env:GIT_INDEX_FILE
    $env:GIT_INDEX_FILE = (Resolve-Path $tmp).Path
    try {
        Assert-Git @('read-tree', $target) | Out-Null
        foreach ($e in $excludedNow) {
            git update-index --force-remove -- $e.Path 2>$null | Out-Null
        }
        Assert-Git @('checkout-index', '-f', '-a') | Out-Null
    } finally {
        if ($null -eq $prev) { Remove-Item Env:GIT_INDEX_FILE -ErrorAction SilentlyContinue }
        else { $env:GIT_INDEX_FILE = $prev }
        Remove-Item $tmp -Force -ErrorAction SilentlyContinue
        Remove-Item "$tmp.lock" -Force -ErrorAction SilentlyContinue
    }
    Add-Journal 'RESTORE' $Reference $target.Substring(0, 8) "restored; pre-restore=$($pre.Ref)" '-'
    Write-Host "restored $Reference; pre-restore checkpoint $($pre.Ref)"
}

$lock = $null
try {
    if ($Action -eq 'list') { Show-List; return }
    if (($Action -eq 'restore' -or $Action -eq 'approve') -and -not $Ref) { Show-List; return }
    try {
        $lock = [IO.File]::Open($lockPath, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
    } catch {
        throw 'another checkpoint operation is running (lock present)'
    }
    switch ($Action) {
        'take' {
            $snap = New-SnapshotTree $Problem
            Write-Host "checkpoint $($snap.Ref) $($snap.Commit.Substring(0,8))"
        }
        'restore' { Restore-Checkpoint $Ref }
        'approve' {
            $commit = Resolve-RefCommit $Ref
            Assert-Git @('update-ref', 'refs/checkpoints/approved', $commit) | Out-Null
            $why = if ($Problem) { $Problem } else { 'approved' }
            Add-Journal 'APPROVE' $Ref $commit.Substring(0, 8) $why '-'
            Write-Host "approved $Ref $($commit.Substring(0,8))"
        }
    }
} catch {
    Write-Host "checkpoint.ps1 FAILED: $($_.Exception.Message)"
    exit 1
} finally {
    if ($lock) { $lock.Dispose(); Remove-Item $lockPath -Force -ErrorAction SilentlyContinue }
}
