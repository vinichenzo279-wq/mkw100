[CmdletBinding()]
param(
    # Only say whether there is a newer version; change nothing.
    [switch]$CheckOnly,
    # Don't ask before updating.
    [switch]$Yes,
    # Get the new source but don't build it (Install-MKW100.cmd does that later).
    [switch]$NoBuild,
    # Passed on to Install-MKW100.ps1: how many things to compile at the same time (0: its default).
    [ValidateRange(0,16)][int]$Jobs = 0,
    # For the window (scripts\mkw100\window.ps1): says steps, reasons and the result in lines it reads, too.
    [switch]$Window
)
# Gets the newest MKW100 (the main branch on GitHub), then builds and installs it with the choices made
# before. It asks first. Settings and saves are copied to <play folder>\backups, and the game that was
# there stays as <play folder>\previous (Previous-Version.cmd). Folders on the old racers-10k branch move
# to main, which has everything racers-10k had. A folder on a beta (branch 1.2.0-beta) gets the newest beta,
# and moves to main once main has that version or a newer one. It never throws away changes: a folder with changed files
# or commits of its own is left alone, with the reason. When nothing of the game is new, only texts, pictures or the
# programs around it, it gets them and builds nothing.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$Repo = $PSScriptRoot
. (Join-Path $Repo 'scripts\mkw100\stage-files.ps1')

function Say-Window($What) { if ($Window) { Write-Host ('@@ ' + ($What | ConvertTo-Json -Compress -Depth 4)) } }
function Stop-Update([string]$Text, [string]$Reason = '') {
    Write-Host ''
    Write-Host $Text -ForegroundColor Yellow
    Say-Window @{ stop = $Reason; text = $Text }
    exit 1
}

$gitTool = Get-Command git.exe -ErrorAction SilentlyContinue
if (!$gitTool) { Stop-Update 'git.exe is needed for updates. Install it (winget install Git.Git), open a new window and try again.' 'no-git' }

# git's text and whether it worked. git writes progress to stderr, which must not stop this script.
$script:gitOk = $false
function Invoke-Git([string[]]$Arguments, [switch]$Show) {
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        if ($Show) {
            & $gitTool.Source -C $Repo @Arguments 2>&1 | ForEach-Object { Write-Host "  $_" }
            $script:gitOk = $LASTEXITCODE -eq 0
            return
        }
        $text = (& $gitTool.Source -C $Repo @Arguments 2>$null | Out-String).Trim()
        $script:gitOk = $LASTEXITCODE -eq 0
        return $text
    } finally { $ErrorActionPreference = $saved }
}
function Test-Ancestor([string]$Old, [string]$New) {
    Invoke-Git @('merge-base', '--is-ancestor', $Old, $New) | Out-Null
    return $script:gitOk
}
function Get-VersionName([string]$Commit) { return Invoke-Git @('log', '-1', '--abbrev=7', '--format=%cs-%h', $Commit) }
# As F10 has it: the number in that commit's VERSION.txt in front (1.2.0+2026-12-30-1a2b3c4). Older ones have none.
function Get-FullVersion([string]$Commit) {
    $number = Invoke-Git @('show', "${Commit}:VERSION.txt")
    $name = Get-VersionName $Commit
    if ($number -match '^\d+\.\d+\.\d+(-beta\d+)?$') { return "$number+$name" }
    return $name
}

# --- can this folder be updated at all? -------------------------------------------------------------

$top = Invoke-Git @('rev-parse', '--show-toplevel')
if (!$gitOk -and (Test-Path -LiteralPath (Join-Path $Repo '.git'))) {
    Stop-Update ("git can't read this folder. Nothing was changed. That happens when another Windows user made it, or when it is damaged.`n" +
        "Get MKW100 once more, in another folder:`n  git clone --recurse-submodules https://github.com/vinichenzo279-wq/mkw100`n" +
        'Install it there, then copy the folder play\UserData\NAND from here to the same place there to keep your saves.') 'unreadable'
}
if (!$gitOk -or !$top -or [IO.Path]::GetFullPath($top).TrimEnd('\') -ine [IO.Path]::GetFullPath($Repo).TrimEnd('\')) {
    Stop-Update ("This folder was not made with git (a ZIP download?), so it can't be updated. Nothing was changed.`n" +
        "Get MKW100 once more, in another folder:`n  git clone --recurse-submodules https://github.com/vinichenzo279-wq/mkw100`n" +
        'Install it there, then copy the folder play\UserData\NAND from here to the same place there to keep your saves.') 'zip'
}
$branch = Invoke-Git @('symbolic-ref', '--short', '-q', 'HEAD')
# A beta's branch is its version and -beta.
$beta = if ($branch -match '^(\d+\.\d+\.\d+)-beta$') { $Matches[1] } else { '' }
if ($branch -notin @('main', 'racers-10k') -and !$beta) {
    Stop-Update "This folder is on $(if ($branch) { "the branch '$branch'" } else { 'no branch' }). Only main, racers-10k and betas are updated. Nothing was changed." 'branch'
}
# An update that was stopped while git replaced the files (the window closed, the PC off) leaves some new ones, which look
# as if they were changed by hand. This note, made just before, says which two versions they are from.
$note = Join-Path (Invoke-Git @('rev-parse', '--absolute-git-dir')) 'mkw100-update.txt'
$cutShort = Test-Path -LiteralPath $note
function Repair-CutShort {
    $from, $to = @(([IO.File]::ReadAllText($note)).Trim() -split '\s+') + @('', '') | Select-Object -First 2
    if ($from -notmatch '^[0-9a-f]{40}$' -or $to -notmatch '^[0-9a-f]{40}$') { return }
    # Locks of the git that was stopped. A new one may belong to another git that is running now.
    foreach ($lock in @('index.lock', 'HEAD.lock', 'refs\heads\main.lock', 'modules\aurora-main\index.lock', 'modules\aurora-main\HEAD.lock')) {
        $file = Join-Path (Split-Path -Parent $note) $lock
        if (!(Test-Path -LiteralPath $file)) { continue }
        for ($i = 0; $i -lt 20 -and @(Get-Process git -ErrorAction SilentlyContinue).Count -gt 0; ++$i) { Start-Sleep -Milliseconds 250 }
        if ($i -lt 20 -or ([DateTime]::UtcNow - (Get-Item -LiteralPath $file -Force).LastWriteTimeUtc).TotalSeconds -gt 60) { Remove-Item -LiteralPath $file -Force }
    }
    $list = { param($Arguments) (Invoke-Git (@('-c', 'core.quotepath=false', 'diff', '--name-only') + $Arguments)) -split "`r?`n" | Where-Object { $_ } }
    $ours = @(& $list @('--ignore-submodules=all', $from, $to))
    $changed = @(& $list @('--ignore-submodules=all', 'HEAD'))
    # Anything else was changed by the player: then the next check stops and names it.
    if (@($changed | Where-Object { $ours -notcontains $_ }).Count -gt 0) { return }
    $inHead = @((Invoke-Git @('-c', 'core.quotepath=false', 'ls-tree', '-r', '--name-only', 'HEAD')) -split "`r?`n")
    $added = @(& $list @('--ignore-submodules=all', '--diff-filter=A', $from, $to) | Where-Object { $inHead -notcontains $_ })
    # Nothing is thrown away: what is replaced here is kept in build-logs.
    $keep = Join-Path $Repo 'build-logs\update-cut-short'
    foreach ($file in $changed + $added) {
        $path = Join-Path $Repo $file
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { continue }
        New-Item -ItemType Directory -Force (Split-Path -Parent (Join-Path $keep $file)) | Out-Null
        Copy-Item -LiteralPath $path -Destination (Join-Path $keep $file) -Force
    }
    Invoke-Git @('reset', '--hard', '--quiet', 'HEAD') | Out-Null
    if (!$gitOk) { return }
    foreach ($file in $added) { $path = Join-Path $Repo $file; if (Test-Path -LiteralPath $path -PathType Leaf) { Remove-Item -LiteralPath $path -Force } }
    Write-Host 'The last update was stopped in the middle. Its half-copied files were put back.'
}
if ($cutShort -and !$CheckOnly) { Repair-CutShort }
$changed = Invoke-Git @('status', '--porcelain', '--untracked-files=no', '--ignore-submodules=all')
if (!$gitOk) { Stop-Update "git can't read this folder. Nothing was changed." 'unreadable' }
if ($changed -and !($cutShort -and $CheckOnly)) {
    Stop-Update "These files of MKW100 were changed by hand, so nothing was updated. Undo the changes, then try again:`n$changed" 'changed'
}

Write-Host 'Looking for a newer version...'
Invoke-Git @('fetch', '--no-tags', 'origin', '+refs/heads/main:refs/remotes/origin/main') -Show
if (!$gitOk) { Stop-Update 'GitHub could not be reached. Nothing was changed. Check that you are online, then try again.' 'offline' }

# Commits of one's own would be left behind: stop. racers-10k's own commits are on GitHub too.
$new = Invoke-Git @('rev-parse', 'refs/remotes/origin/main')
$old = Invoke-Git @('rev-parse', 'HEAD')
$toMain = $branch -eq 'racers-10k'
if ($beta) {
    # The beta's branch may be gone from GitHub once the version is out: then what was last seen of it counts.
    $betaRef = "refs/remotes/origin/$branch"
    Invoke-Git @('fetch', '--no-tags', 'origin', "+refs/heads/${branch}:$betaRef") | Out-Null
    $betaTip = Invoke-Git @('rev-parse', '--verify', '-q', $betaRef)
    if (!(Test-Ancestor $old $new) -and !($betaTip -and (Test-Ancestor $old $betaTip))) { Stop-Update 'This folder has commits of its own. Nothing was changed.' 'commits' }
    $onMain = Invoke-Git @('show', "${new}:VERSION.txt")
    $toMain = $onMain -match '^\d+\.\d+\.\d+$' -and [version]$onMain -ge [version]$beta
    if (!$toMain) { $new = if ($betaTip) { $betaTip } else { $old } }
}
if ($toMain) {
    $kept = [bool]$beta -or (Test-Ancestor $old $new)
    if (!$kept) {
        Invoke-Git @('fetch', '--no-tags', 'origin', '+refs/heads/racers-10k:refs/remotes/origin/racers-10k') | Out-Null
        $kept = $gitOk -and (Test-Ancestor $old 'refs/remotes/origin/racers-10k')
    }
    if (!$kept) { Stop-Update 'This folder has commits of its own. Nothing was changed.' 'commits' }
    Invoke-Git @('rev-parse', '--verify', '-q', 'refs/heads/main') | Out-Null
    $hasMain = $gitOk
    if ($hasMain -and !(Test-Ancestor 'refs/heads/main' $new)) { Stop-Update 'The main branch in this folder has commits of its own. Nothing was changed.' 'commits' }
} elseif (!$beta -and !(Test-Ancestor $old $new)) {
    Stop-Update 'This folder has commits that are not on GitHub. Nothing was changed.' 'commits'
}

# --- what is new ------------------------------------------------------------------------------------

$oldName = Get-FullVersion $old
$newName = Get-FullVersion $new
$stages = @(Get-PlayStages $Repo | Where-Object { !(Test-Retired $_) })
$installed = @($stages | ForEach-Object { Get-StageVersion $_ })
$sourceNew = $old -ne $new
# The game here is the one the newest source makes: what else is new in it are texts, pictures or the programs around the game.
$sameGame = @($installed | Where-Object { Test-SameGame $Repo $gitTool.Source $_ $new $newName }).Count -gt 0
# Same source, but the game was not built from it (an update that was cut short, say).
$buildOld = !$sourceNew -and !$sameGame
$onlyTexts = $sourceNew -and $sameGame

Write-Host ''
Write-Host "Your version:   $oldName$(if ($branch -ne 'main') { " (branch $branch)" })"
Write-Host "Newest version: $newName"
$notes = New-Object 'Collections.Generic.List[string]'
$races = @($stages | Where-Object { @(Get-ChildItem -LiteralPath (Join-Path $_ 'UserData\SaveStates') -Filter '*.mkwstate' -File -ErrorAction SilentlyContinue).Count -gt 0 })
# For the window: what is offered, as numbers of versions. Two builds of one number are told apart by the date.
function Say-Result {
    $numbers = @(@((Get-StageVersion (Join-Path $Repo 'play')), $oldName, $newName) | ForEach-Object { if ($_ -match '^(\d+\.\d+\.\d+(-beta\d+)?)\+') { $Matches[1] } else { '' } })
    $haveNumber = if ($numbers[0]) { $numbers[0] } else { $numbers[1] }
    $newNumber = $numbers[2]
    $offered = $buildOld -or ($sourceNew -and !$onlyTexts)
    if ($offered -and $haveNumber -eq $newNumber -and $newName -match '(\d{4}-\d\d-\d\d)-') { $newNumber += " of $($Matches[1])" }
    Say-Window @{ result = @{ available = $offered; current = $haveNumber; newest = $newNumber; notes = @($notes); saved_race = $races.Count -gt 0 } }
}
if (!$sourceNew -and !$buildOld -and $branch -eq 'main') {
    Write-Host 'You have the newest version.'
    if (!$Window) { Get-OlderNotes $Repo $gitTool.Source $new $newName | ForEach-Object { Write-Host $_ -ForegroundColor Yellow } }
    Say-Result
    exit 0
}
if ($beta -and !$toMain) {
    Write-Host ''
    Write-Host "This folder has the beta of $beta. The finished $beta is not out yet."
    Write-Host 'When it is, start Update-MKW100.cmd here again: it gets the finished version, and your settings and saves stay.'
    if (!$sourceNew -and !$buildOld) { Write-Host 'You have the newest beta.'; Say-Result; exit 0 }
}
if ($beta -and $toMain) {
    Write-Host ''
    Write-Host "The beta of $beta is over: the finished version is out. The update gets it. Your settings and saves stay."
}
if ($branch -eq 'racers-10k') {
    Write-Host ''
    Write-Host 'racers-10k is finished: everything in it is now in main, and only main gets new things.'
    Write-Host 'The update moves this folder to main. Your settings and saves stay.'
}
if ($sourceNew) {
    # The title of each change; for a merge the title of its pull request.
    $log = Invoke-Git @('log', '--first-parent', '--format=%x1e%cs%x1f%s%x1f%b', "$old..$new")
    $entries = @($log -split [string][char]0x1E | Where-Object { $_.Trim() })
    Write-Host ''
    Write-Host "What is new ($($entries.Count)):"
    foreach ($entry in ($entries | Select-Object -First 25)) {
        $parts = $entry -split [string][char]0x1F
        $title = $parts[1]
        if ($title -like 'Merge pull request *' -and $parts.Count -gt 2) {
            $first = @($parts[2] -split "`n" | Where-Object { $_.Trim() })
            if ($first.Count -gt 0) { $title = $first[0].Trim() }
        }
        $title = $title -replace '[\x00-\x1f\x7f-\x9f]', ''
        $notes.Add($title)
        Write-Host ("  {0}  {1}" -f $parts[0].Trim(), $title)
    }
    if ($entries.Count -gt 25) { Write-Host "  ... and $($entries.Count - 25) more" }
} elseif ($buildOld) {
    Write-Host 'The newest source is here, but the game in the play folder was not built from it.'
}
if ($onlyTexts) {
    Write-Host ''
    Write-Host 'You have the newest version of the game. Only texts, pictures or the programs around it are new, so there is nothing to build.'
}
if ($races.Count -gt 0 -and !$onlyTexts) {
    Write-Host ''
    Write-Host 'You have a race saved to disk (F6). Only the version that saved it can go on with it: finish it before you update.' -ForegroundColor Yellow
}
Say-Result
if ($CheckOnly) { exit 0 }

if (!$Yes -and !$onlyTexts) {
    Write-Host ''
    Write-Host 'The update builds the game again on this PC. A big one takes as long as the first installation.'
    if ((Read-Host 'Update now? [y/N]') -notmatch '^(y|yes)$') { Write-Host 'Nothing was changed.'; exit 0 }
}

$running = @(Get-RunningGames $stages)
if ($running.Count -gt 0 -and !$onlyTexts) { Stop-Update "The game is still running ($($running[0].Path)). Close it, then try again. Nothing was changed." 'running' }

# --- save, then update ------------------------------------------------------------------------------

if (!$onlyTexts) {
    Say-Window @{ step = 'save' }
    foreach ($stage in $stages) {
        $copy = Backup-Stage $stage
        if ($copy) { Write-Host "Settings and saves copied to $copy" }
    }
}

Say-Window @{ step = 'download' }
[IO.File]::WriteAllText($note, "$old $new")
if ($toMain) {
    # git refuses by itself when a file of yours is in the way; then nothing has changed.
    if ($hasMain) { Invoke-Git @('switch', 'main') -Show }
    else { Invoke-Git @('switch', '--no-track', '-c', 'main', 'refs/remotes/origin/main') -Show }
    if (!$gitOk) { [IO.File]::Delete($note); Stop-Update 'Moving to main did not work; the reason is above. The game you have still works.' 'git' }
    # So that a plain "git pull" works on main too, also in a clone made of one branch only.
    Invoke-Git @('config', 'branch.main.remote', 'origin') | Out-Null
    Invoke-Git @('config', 'branch.main.merge', 'refs/heads/main') | Out-Null
}
if ((Invoke-Git @('rev-parse', 'HEAD')) -ne $new) {
    Invoke-Git @('merge', '--ff-only', $new) -Show
    if (!$gitOk) { [IO.File]::Delete($note); Stop-Update 'Getting the new version did not work; the reason is above. The game you have still works.' 'git' }
}
# After an update that was stopped in the middle the library can be half-copied too.
Invoke-Git (@('submodule', 'update', '--init') + @(if ($cutShort) { '--force' })) -Show
if (!$gitOk) { Stop-Update 'The graphics library could not be downloaded. The game you have still works. Start Update-MKW100.cmd again later.' 'library' }
[IO.File]::Delete($note)
if ($onlyTexts) { Add-MyStuff $Repo; Write-Host 'They are here now. The game stays as it is.'; exit 0 }
if ($NoBuild) { Write-Host 'The new source is here. Run Install-MKW100.cmd to build it.'; exit 0 }

# The new version's installer, in its own process: this script is still the old one.
$arguments = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $Repo 'Install-MKW100.ps1'))
if ($Jobs -gt 0) { $arguments += @('-Jobs', "$Jobs") }
$ErrorActionPreference = 'Continue'
& (Join-Path $PSHOME 'powershell.exe') @arguments
$status = $LASTEXITCODE
$ErrorActionPreference = 'Stop'
if ($status -ne 0) {
    $broken = @($stages | Where-Object { !(Test-Path -LiteralPath (Join-Path $_ 'version.txt')) -and (Test-Path -Path (Join-Path $_ 'previous\*.exe')) })
    if ($broken.Count -gt 0) {
        Stop-Update "The new game was built but not copied completely. Run Install-MKW100.cmd again, or Previous-Version.cmd for the version you had. Your saves are untouched."
    }
    Stop-Update 'The new version could not be built; the reason is above. The game you have still works, and so do your saves. Start Update-MKW100.cmd again to retry.'
}
Write-Host ''
Write-Host "Updated to $newName. Previous-Version.cmd brings back the version you had." -ForegroundColor Green
Get-OlderNotes $Repo $gitTool.Source $new $newName | ForEach-Object { Write-Host $_ -ForegroundColor Yellow }
