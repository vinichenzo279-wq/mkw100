# The jobs of the MKW100 window (MKW100.cmd): checking, installing, updating. The window starts this file once for each
# job, without a console, and reads what it prints:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\mkw100\window.ps1 -Job <name> [-Options <UTF-8 JSON file>]
# A line "@mkw {json}" is an event: state, steps, step, progress, done or failed. Every other line is text for "Show details".
# Exit code 0: done. 1: failed, and a failed event came before. 2: called wrongly. It never asks and never waits for a key.
# The work is done by the scripts the .cmd files use as well (Install-, Update-MKW100.ps1, previous-version.ps1), each in a
# process of its own. An update replaces this file while it runs, so everything it needs is loaded first.
# Tests: test-window-jobs.ps1. MKW100_WINDOW_TEST=<folders with ; between> makes it look for programs only there.
param([string]$Job = '', [string]$Options = '')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Written past PowerShell's own output, whose code page depends on the PC.
$Utf8 = New-Object Text.UTF8Encoding $false
$Out = New-Object IO.StreamWriter ([Console]::OpenStandardOutput()), $Utf8
$Out.AutoFlush = $true
try { [Console]::OutputEncoding = $Utf8 } catch { }   # no console: only git's and python's accents are at stake

function Write-Log([string]$Text) {
    foreach ($line in $Text -split "`r?`n") { $Out.WriteLine($(if ($line.StartsWith('@mkw ')) { ' ' + $line } else { $line })) }
}
function Send($What) { $Out.WriteLine('@mkw ' + (ConvertTo-Json $What -Compress -Depth 6)) }
function Stop-Called([string]$Text) { Write-Log "window.ps1 was called wrongly: $Text"; exit 2 }

$Repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$Logs = Join-Path $Repo 'build-logs'
$FailureFile = Join-Path $Logs 'window_failure.txt'
$English = [Globalization.CultureInfo]::InvariantCulture

# --- failures ---------------------------------------------------------------------------------------

function New-Problem([string]$Id, [string]$Title, [string]$Hint, [string]$Action) { return @{ id = $Id; title = $Title; hint = $Hint; action = $Action } }

# An installed game is there, and none was left half-copied (version.txt is missing while files are replaced).
function Test-GameOk {
    $stages = @(Get-PlayStages $Repo | Where-Object { !(Test-Retired $_) })
    if ($stages.Count -eq 0) { return $false }
    foreach ($stage in $stages) {
        $games = @(Get-ChildItem -LiteralPath $stage -Filter '*.exe' -File)
        $previous = @(Get-ChildItem -LiteralPath (Join-Path $stage 'previous') -Filter '*.exe' -File -ErrorAction SilentlyContinue)
        if ($games.Count -eq 0 -or ($previous.Count -gt 0 -and !(Test-Path -LiteralPath (Join-Path $stage 'version.txt')))) { return $false }
    }
    return $true
}
function Stop-Job($Problem, [string]$Reason = '') {
    $ok = $false
    try { $ok = Test-GameOk } catch { }
    # For the report: build_failure.txt knows nothing of what stops before or after the build.
    try {
        New-Item -ItemType Directory -Force -Path $Logs | Out-Null
        $text = @("$(Get-Date -Format 'yyyy-MM-dd HH:mm') $Job", $Problem.title, $Problem.hint) + @(if ($Reason) { "Reason: $Reason" })
        [IO.File]::WriteAllText($FailureFile, (Hide-UserFolder ($text -join "`r`n")), $Utf8)
    } catch { }
    Send ([ordered]@{ event = 'failed'; id = $Problem.id; title = $Problem.title; hint = $Problem.hint; action = $Problem.action; game_ok = $ok })
    exit 1
}

$GetWiiCompiled = 'In Wheel Wizard open Settings, WiiCompiled: uninstall it there, install it again from the first page, then come back.'
$KnownFolder = @{
    wiicompiled = 'Choose the folder that has Base, Toolkit, BuildWorkspace and GameAssets in it.'
    rr = 'Choose the folder RetroRewind6 of your Retro Rewind.'
    if = 'Choose the unzipped Item Fever download, the folder that has ItemFever and riivolution in it.'
    ss8 = 'Choose the unzipped folder mkwii-8p-splitscreen-1.2.0.'
    gecko = 'Pick your codes again on the page Gecko codes.'
}
$DownloadPages = [ordered]@{
    git = @('Git', 'https://git-scm.com/download/win')
    dotnet = @('the .NET SDK', 'https://dotnet.microsoft.com/download')
    python = @('Python', 'https://www.python.org/downloads')
}
function Join-Words([string[]]$Words) {
    if ($Words.Count -lt 2) { return [string]($Words -join '') }
    return ($Words[0..($Words.Count - 2)] -join ', ') + ' and ' + $Words[-1]
}
function New-ToolProblem([string[]]$Missing) {
    $names = Join-Words @($Missing | ForEach-Object { $DownloadPages[$_][0] })
    $one = $Missing.Count -eq 1
    return New-Problem 'tools-missing' "$($names.Substring(0, 1).ToUpperInvariant() + $names.Substring(1)) $(if ($one) { 'is' } else { 'are' }) missing on this PC." `
        "MKW100 needs $(if ($one) { 'this free program' } else { 'these free programs' }). Press the button to install $(if ($one) { 'it' } else { 'them' })." 'install_tools'
}
# The messages of Get-MkwGameFilesProblem and of the installer's region check in one sentence.
function New-DiscProblem([string]$Text) {
    $title = 'The game files are not the ones MKW100 needs.'
    if ($Text -match 'Two versions are mixed') { $title = 'The game files are from two different versions of Mario Kart Wii.' }
    elseif ($Text -match 'Another disc|not an original Mario Kart Wii disc') { $title = 'This is not an original Mario Kart Wii disc. MKW100 needs the European one (PAL, RMCP01).' }
    elseif ($Text -match '(American|Japanese|Korean) \([^)]*\) version') { $title = "Your disc is the $($Matches[1]) version. MKW100 needs the European one (PAL, RMCP01)." }
    elseif ($Text -match 'another revision') { $title = 'Your disc is another revision of the European version. MKW100 needs the first one.' }
    elseif ($Text -cmatch 'Damaged: ') { $title = 'The game files are damaged: a part of them is missing.' }
    elseif ($Text -match 'Changed or damaged') { $title = 'The game files were changed by a mod, or the copy is damaged.' }
    return New-Problem 'wrong-disc' $title 'Choose the file of your European game here. MKW100 unpacks it into its own folder, and your WiiCompiled stays as it is.' 'choose_game'
}
$FileInUse = New-Problem 'file-in-use' 'Another program is holding a file, probably your virus scanner.' 'Wait a moment and try again. It does not start from zero.' 'retry'
$NoSpace = New-Problem 'no-space' 'There is not enough free space on the drive.' 'Delete something you no longer need, then try again.' 'free_space'
$NotOnline = New-Problem 'offline' 'Some parts could not be downloaded.' 'Check that you are online, then try again. It does not start from zero.' 'retry'
$Broken = New-Problem 'folder-damaged' 'Some of MKW100''s own files are missing or do not fit together.' 'Set up MKW100 again in a new folder. Your saves are in play\UserData\NAND of the old one.' 'download_again'
$CloseGame = New-Problem 'game-running' 'The game is still running.' 'Close the game, then try again.' 'close_game'

# What the installer, the build and the other scripts say when they stop: only their own English sentences are looked for.
# The first line that fits counts.
$Known = @(
    @('WiiCompiled is not in the folder|There is no folder .* WiiCompiled is installed|needs the folder where WiiCompiled', (New-Problem 'wiicompiled-moved' 'WiiCompiled is not where it was.' 'Choose the folder it is in now.' 'choose_wiicompiled')),
    @('The game in this WiiCompiled folder is|The game files are not the ones needed', 'disc'),
    @('Missing game data|Missing WiiCompiled|Missing (user-owned|original cached|bundled native|shared dependency|disc menu)', (New-Problem 'wiicompiled-incomplete' 'Your WiiCompiled is not complete.' $GetWiiCompiled 'get_wiicompiled')),
    @('newer than this MKW100 knows', (New-Problem 'wiicompiled-newer' 'Your WiiCompiled is newer than this MKW100.' 'Update MKW100. If there is no newer one yet, one will follow.' 'update')),
    @('does not fit this MKW100: it has SDL', (New-Problem 'wiicompiled-old' 'Your WiiCompiled is too old for this MKW100.' 'Update WiiCompiled in Wheel Wizard, then come back.' 'get_wiicompiled')),
    @('Not a Retro Rewind folder|No Retro Rewind folder recorded|Missing Retro Rewind', (New-Problem 'mod-folder' 'That is not a Retro Rewind folder.' $KnownFolder.rr 'choose_mod')),
    @('Not an Item Fever download|Missing Item Fever', (New-Problem 'mod-folder' 'That is not an Item Fever download.' $KnownFolder.if 'choose_mod')),
    @('Not an MKWii 8P Splitscreen release|Missing MKWii 8P Splitscreen', (New-Problem 'mod-folder' 'That is not an MKWii 8P Splitscreen download.' $KnownFolder.ss8 'choose_mod')),
    @('No such code list|Missing Gecko code list|gecko_to_kamek\.py failed', (New-Problem 'code-list' 'The list of Gecko codes is missing or can''t be read.' $KnownFolder.gecko 'choose_mod')),
    @('None of the Gecko codes can be used', (New-Problem 'code-list' 'None of the Gecko codes you picked works in MKW100.' 'Pick others on the page Gecko codes. It says for each one whether MKW100 can use it.' 'choose_mod')),
    @('cannot be combined|combine_pul\.py failed', (New-Problem 'mod-versions' 'These versions of Retro Rewind and Item Fever do not go together.' 'Choose another Retro Rewind or Item Fever folder.' 'choose_mod')),
    @('ss8_stage_pack\.py failed', (New-Problem 'mod-folder' 'This MKWii 8P Splitscreen can''t be used.' $KnownFolder.ss8 'choose_mod')),
    @('Python is needed', 'python'),
    @('dotnet\.exe not on PATH|no SDK installed|\.NET SDK on this PC is too old', 'dotnet'),
    @('git\.exe is needed', 'git'),
    @('^Close .+, then rerun|still running', $CloseGame),
    @('GB of free space|not enough space|No space left|disk is full', $NoSpace),
    @('processor of this PC can''t run', (New-Problem 'old-processor' 'The processor of this PC can''t run MKW100.' 'It needs AVX2. Intel Core processors have that since 2013 and AMD processors since 2015, but many newer Pentium and Celeron models do not.' 'none')),
    @('Could not download the aurora', $NotOnline),
    @('Missing Aurora source|Aurora patch did not apply|Missing mkw100 |VERSION\.txt must hold', $Broken),
    # It was built a moment ago.
    @('Missing new (fork|mkw100) ', (New-Problem 'blocked' 'A new part of the game disappeared right after it was built, probably taken by your virus scanner.' 'Look at its list of blocked files and allow it, then try again.' 'retry')),
    @('Refusing to replace nonempty directory: (.+)', (New-Problem 'folder-in-the-way' 'A folder is in the way.' 'Move the folder Dependencies (or aurora-main, if it is not empty) out of the MKW100 folder, then try again.' 'retry')),
    @('Another program is using|being used by another process|Access to the path .* is denied|user-mapped section', $FileInUse)
)
# The same for what a step of the build printed last.
$KnownOutput = @(
    @('Application Control policy|\b4551\b|blocked by group policy|contains a virus|potentially unwanted', 'blocked'),
    @('NU1100|NU1101|NU1301|NU1801|Unable to load the service index|No such host is known|could not be resolved', $NotOnline),
    @('There is not enough space|No space left|disk is full', $NoSpace),
    @('Not enough memory|out of memory|OutOfMemory|bad_alloc|paging file is too small', 'memory'),
    @('being used by another process|permission denied|Access is denied|Access to the path .* is denied', $FileInUse)
)
$NoMemory = New-Problem 'no-memory' 'The PC ran out of memory.' 'Close other programs, then try again. It does not start from zero.' 'retry'

# The first line that looks like the reason, for the sentence under a general title.
function Get-RealReason([string]$Message, [string[]]$Lines) {
    $line = @($Lines | Where-Object { $_ -match '\berror\b|\bfatal\b|\bFAILED\b|Exception' -and $_ -notmatch '^\s*0 Error' } | Select-Object -First 1)
    $text = Hide-UserFolder ([string]$(if ($line.Count -gt 0) { $line[0] } else { $Message -split "`r?`n" | Where-Object { $_ } | Select-Object -First 1 }))
    $text = ($text -replace '\s+', ' ').Trim()
    if ($text.Length -gt 220) { $text = $text.Substring(0, 217) + '...' }
    return $text
}
function Get-Problem([string]$Message, [string[]]$Lines = @()) {
    foreach ($rule in $Known) {
        if ($Message -notmatch $rule[0]) { continue }
        switch ($rule[1]) {
            'disc' { return New-DiscProblem $Message }
            { $_ -in 'python', 'dotnet', 'git' } { return New-ToolProblem @($_) }
        }
        $problem = $rule[1].Clone()
        if ($problem.id -eq 'mod-versions') {
            # combine_pul.py --check names the pack and the version it needs.
            $say = @($Lines | ForEach-Object { if ($_ -match '(This (?:Retro Rewind|Item Fever) is a version MKW100 does not know\. It needs .+)$') { $Matches[1] } } | Select-Object -Unique)
            if ($say.Count -gt 0) { $problem.hint = $say -join ' ' }
        }
        if ($problem.id -eq 'no-space' -and $Message -match '(MKW100 needs [\d.]+ GB of free space on drive .+?, and there are [\d.]+ GB\.)') { $problem.title = $Matches[1] }
        return $problem
    }
    $all = $Lines -join "`n"
    if ($Message -match '02a?_translate\w* failed with exit 14\b') { return $NoMemory }
    foreach ($rule in $KnownOutput) {
        if ($all -notmatch $rule[0] -and $Message -notmatch $rule[0]) { continue }
        switch ($rule[1]) {
            'memory' { return $NoMemory }
            'blocked' {
                if (Test-SmartAppControl) { return New-Problem 'blocked' 'Windows blocked a part of the build: Smart App Control is on.' 'It blocks programs that are built on your own PC, and MKW100 is one. Windows Security, App & browser control, shows it.' 'none' }
                return New-Problem 'blocked' 'Windows or your virus scanner blocked a part of the build.' 'Windows Security, Protection history, says what was blocked and can allow it. Then try again.' 'retry'
            }
        }
        return $rule[1]
    }
    $title = if ($Message -match '0[1-4]\w* failed with exit') { 'The game could not be translated.' } elseif ($Message -match '0[5-7]_\w+ failed with exit') { 'The game could not be built.' } `
        elseif ($Job -eq 'previous') { 'The versions could not be swapped.' } elseif ($Job -eq 'update') { 'The update stopped.' } else { 'The installation stopped.' }
    $hint = 'Try again. If it stops here once more, press Copy report and send it to us.'
    $reason = Get-RealReason $Message $Lines
    if ($reason) { $hint += " The reason given: $reason" }
    return New-Problem 'unknown' $title $hint 'retry'
}

# --- progress ---------------------------------------------------------------------------------------

$Bar = @{ fraction = 0.0; text = ''; sent = [DateTime]::MinValue; steps = @(); step = -1 }
function Start-Steps($Steps) {
    $Bar.steps = @($Steps | ForEach-Object { $_.id })
    Send ([ordered]@{ event = 'steps'; steps = @($Steps) })
}
function Start-Step([string]$Id) {
    $at = [Array]::IndexOf([object[]]$Bar.steps, $Id)
    if ($at -le $Bar.step) { return }
    $Bar.step = $at
    Send ([ordered]@{ event = 'step'; id = $Id })
}
function Show-Progress([double]$Fraction, [string]$Text, $Seconds = $null) {
    $Fraction = [Math]::Round([Math]::Max($Bar.fraction, [Math]::Min(1.0, $Fraction)), 4)
    $now = [DateTime]::UtcNow
    if ($Text -eq $Bar.text -and $Fraction -eq $Bar.fraction -and ($now - $Bar.sent).TotalSeconds -lt 5) { return }
    $Bar.fraction = $Fraction; $Bar.text = $Text; $Bar.sent = $now
    Send ([ordered]@{ event = 'progress'; fraction = $Fraction; text = $Text; seconds_left = $(if ($null -eq $Seconds) { $null } else { [int][Math]::Round($Seconds) }) })
}
# $Note: what the player has to know beside that.
function Complete-Job([string]$Text, [string]$Note = '') {
    if (Test-Path -LiteralPath $FailureFile) { Remove-Item -LiteralPath $FailureFile -Force -ErrorAction SilentlyContinue }
    Send ([ordered]@{ event = 'done'; text = $Text; note = $Note })
    exit 0
}

# --- running programs -------------------------------------------------------------------------------

# Runs a program without a window and with an empty standard input. Each line goes to $OnLine as it comes, $OnTick is
# called about twice a second. Returns the exit code. It does not wait for the end of the output: a helper the program left
# running may hold that open for minutes.
function Invoke-Program([string]$File, [string]$Arguments, [scriptblock]$OnLine, [scriptblock]$OnTick = $null) {
    $info = New-Object Diagnostics.ProcessStartInfo $File, $Arguments
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.WorkingDirectory = $Repo
    $info.RedirectStandardInput = $info.RedirectStandardOutput = $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = $info.StandardErrorEncoding = $Utf8
    $process = [Diagnostics.Process]::Start($info)
    try {
        $process.StandardInput.Close()
        $pipes = @(@{ from = $process.StandardOutput; task = $null; open = $true }, @{ from = $process.StandardError; task = $null; open = $true })
        $quiet = [Diagnostics.Stopwatch]::StartNew()
        $tick = [Diagnostics.Stopwatch]::StartNew()
        while ($true) {
            $ended = $process.HasExited
            $got = $false
            foreach ($pipe in $pipes) {
                while ($pipe.open) {
                    if (!$pipe.task) { $pipe.task = $pipe.from.ReadLineAsync() }
                    if (!$pipe.task.IsCompleted) { break }
                    $line = $pipe.task.Result
                    $pipe.task = $null
                    if ($null -eq $line) { $pipe.open = $false; break }
                    $got = $true
                    & $OnLine $line
                }
            }
            if ($OnTick -and $tick.ElapsedMilliseconds -ge 500) { & $OnTick; $tick.Restart() }
            if ($got) { $quiet.Restart() }
            elseif ($ended -and ($quiet.ElapsedMilliseconds -gt 1000 -or !($pipes[0].open -or $pipes[1].open))) { break }
            else { Start-Sleep -Milliseconds 60 }
        }
        if ($OnTick) { & $OnTick }
        return $process.ExitCode
    } finally { $process.Dispose() }
}

# Starts a script of this folder in its own PowerShell: UTF-8 output, .NET's messages in English, and a script that stops
# with an error says it in one "@@ " line instead of PowerShell's broken-up text.
$Starter = '$ErrorActionPreference=''Stop'';try{[Console]::OutputEncoding=New-Object Text.UTF8Encoding $false}catch{};' +
    '[Threading.Thread]::CurrentThread.CurrentUICulture=''en-US'';$call=$env:MKW100_WINDOW_CALL|ConvertFrom-Json;$with=@{};' +
    'foreach($one in $call.with.PSObject.Properties){$with[$one.Name]=$one.Value};$global:LASTEXITCODE=0;' +
    'try{& $call.script @with}catch{Write-Host (''@@ ''+(ConvertTo-Json -Compress @{error=[string]$_.Exception.Message}));exit 1};exit $LASTEXITCODE'
function Invoke-Script([string]$Script, [hashtable]$With, [scriptblock]$OnText = { }, [scriptblock]$OnNote = { }, [scriptblock]$OnTick = $null) {
    # Not called OnLine: the block below would then find itself under that name.
    $env:MKW100_WINDOW_CALL = ConvertTo-Json -Compress -Depth 4 @{ script = (Join-Path $Repo $Script); with = $With }
    $result = @{ code = 0; error = ''; lines = (New-Object 'Collections.Generic.List[string]') }
    $result.code = Invoke-Program (Join-Path $PSHOME 'powershell.exe') "-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command `"$Starter`"" {
        param($Line)
        if ($Line.StartsWith('@@ {')) {
            $note = $Line.Substring(3) | ConvertFrom-Json
            if ($note.PSObject.Properties['error']) { $result.error = [string]$note.error; Write-Log $result.error } else { & $OnNote $note }
            return
        }
        Write-Log $Line
        $result.lines.Add($Line)
        if ($result.lines.Count -gt 400) { $result.lines.RemoveRange(0, 200) }
        & $OnText $Line
    } $OnTick
    return $result
}

# --- the PC -----------------------------------------------------------------------------------------

# A program installed while the window was open is not in the window's PATH: read the PATH of now, and the usual folders.
function Update-ToolPath {
    # Without the Windows folder itself: Python's py.exe is there when it was installed for everybody, as on GitHub's machines.
    if ($env:MKW100_WINDOW_TEST) { $env:PATH = "$env:MKW100_WINDOW_TEST;$env:SystemRoot\System32"; return }
    $folders = @($env:PATH -split ';')
    foreach ($scope in @('Machine', 'User')) { $folders += @([string][Environment]::GetEnvironmentVariable('Path', $scope) -split ';') }
    $folders += @("$env:ProgramFiles\Git\cmd", "$env:LOCALAPPDATA\Programs\Git\cmd", "$env:ProgramFiles\dotnet", "$env:LOCALAPPDATA\Microsoft\dotnet", "$env:LOCALAPPDATA\Programs\Python\Launcher")
    $folders += @(@("$env:LOCALAPPDATA\Programs\Python", $env:ProgramFiles) | ForEach-Object {
        Get-ChildItem -LiteralPath $_ -Directory -Filter 'Python3*' -ErrorAction SilentlyContinue | Sort-Object Name -Descending | ForEach-Object { $_.FullName } })
    $seen = @{}
    $env:PATH = @($folders | ForEach-Object { $_.Trim().Trim('"') } | Where-Object { $_ -and !$seen.ContainsKey($_.TrimEnd('\')) -and ($seen[$_.TrimEnd('\')] = $true) }) -join ';'
}
function Get-Tools {
    Update-ToolPath
    $tools = @{ git = $null; dotnet = $null; sdk = $null; python = $null; winget = $null }
    $git = Get-Command git.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($git) { $tools.git = $git.Source }
    # A 32-bit dotnet or one with only a runtime may come first in PATH; the build takes the first one.
    foreach ($dotnet in @(Get-Command dotnet.exe -CommandType Application -All -ErrorAction SilentlyContinue)) {
        $ErrorActionPreference = 'Continue'
        $sdks = @(& $dotnet.Source --list-sdks 2>$null)
        $ErrorActionPreference = 'Stop'
        $newest = @($sdks | Where-Object { $_ -match '^\d+\.\d' } | ForEach-Object { ($_ -split ' ')[0] } | Sort-Object { [int]($_ -split '\.')[0] } -Descending)
        if ($newest.Count -gt 0 -and !$tools.sdk) { $tools.sdk = [string]$newest[0] }
        if (!(Get-SdkProblem $sdks)) {
            $tools.dotnet = $dotnet.Source; $tools.sdk = [string]$newest[0]
            $env:PATH = (Split-Path -Parent $dotnet.Source) + ';' + $env:PATH
            break
        }
    }
    $tools.python = Find-Python
    $winget = Get-Command winget.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($winget) { $tools.winget = $winget.Source }
    elseif (!$env:MKW100_WINDOW_TEST -and (Test-Path -LiteralPath "$env:LOCALAPPDATA\Microsoft\WindowsApps\winget.exe")) { $tools.winget = "$env:LOCALAPPDATA\Microsoft\WindowsApps\winget.exe" }
    return $tools
}

# --- what is installed and chosen -------------------------------------------------------------------

$Editions = @(
    @{ id = 'base'; title = 'MKW100'; racers = 10240; stage = 'play'; exes = @('WiiCompiled.exe') },
    @{ id = 'rr'; title = 'Retro Rewind'; racers = 160; stage = 'play-rr'; exes = @('RetroRewind.exe') },
    @{ id = 'if'; title = 'Item Fever'; racers = 255; stage = 'play-if'; exes = @('ItemFever.exe', 'RetroRewind.exe') },
    @{ id = 'rrif'; title = 'Retro Rewind + Item Fever'; racers = 160; stage = 'play-rr-if'; exes = @('RetroRewindItemFever.exe', 'RetroRewind.exe') },
    @{ id = 'ss8'; title = '8 players on one screen'; racers = 255; stage = 'play-ss8'; exes = @('SplitScreen8.exe', 'RetroRewind.exe') },
    @{ id = 'gecko'; title = 'Gecko codes'; racers = 160; stage = 'play-gecko'; exes = @('GeckoCodes.exe') }
)
function Get-Edition([string]$Id) { return $Editions | Where-Object { $_.id -eq $Id } }
# The folders a version is built from.
function Get-Kinds([string]$Id) { switch ($Id) { 'base' { @() } 'rrif' { @('rr', 'if') } default { @($Id) } } }
function Get-Value($From, [string]$Name) { if ($null -ne $From -and $From.PSObject.Properties[$Name]) { return $From.$Name } }
function Get-StagePath([string]$Id) { return Join-Path $Repo (Get-Edition $Id).stage }
function Get-GameExe([string]$Id) {
    foreach ($exe in (Get-Edition $Id).exes) { if (Test-Path -LiteralPath (Join-Path (Get-StagePath $Id) $exe)) { return $exe } }
}
function Get-Number([string]$Version) { return ($Version -split '\+')[0] }

$OptionsFile = Join-Path $Repo 'install-options.json'
# install-options.json: the installer's choices, and the window's (Editions, Folders, Built), which the installer leaves alone.
function Get-Saved {
    if (!(Test-Path -LiteralPath $OptionsFile)) { return $null }
    try { return [IO.File]::ReadAllText($OptionsFile) | ConvertFrom-Json } catch { return $null }
}
function Save-Choices([hashtable]$New) {
    $all = [ordered]@{}
    $saved = Get-Saved
    if ($null -ne $saved) { foreach ($one in $saved.PSObject.Properties) { $all[$one.Name] = $one.Value } }
    foreach ($name in $New.Keys) { $all[$name] = $New[$name] }
    # With a mark at the start, as the installer's own: Windows PowerShell would read the accents wrongly without it.
    $part = $OptionsFile + '.new'
    [IO.File]::WriteAllText($part, (ConvertTo-Json ([pscustomobject]$all) -Depth 4), (New-Object Text.UTF8Encoding $true))
    if (Test-Path -LiteralPath $OptionsFile) { [IO.File]::Replace($part, $OptionsFile, [NullString]::Value) } else { [IO.File]::Move($part, $OptionsFile) }
}
# The version an install from before the window builds: the normal game and the one mod it remembers.
function Get-KeptEditions($Saved) {
    $ids = @($Editions | ForEach-Object { $_.id })
    $kept = @(Get-Value $Saved 'Editions' | Where-Object { $_ -in $ids })
    if ($kept.Count -eq 0) {
        $kept = @('base')
        if (Get-Value $Saved 'RetroRewind') { $kept += $(if (Get-Value $Saved 'ItemFeverItems') { 'rrif' } else { 'rr' }) }
        foreach ($mod in @(@('ItemFever', 'if'), @('SplitScreen8', 'ss8'), @('GeckoCodes', 'gecko'))) { if (Get-Value $Saved $mod[0]) { $kept += $mod[1] } }
    }
    return $kept
}
# The folder a mod was built from last, or the one found on this PC.
function Get-RememberedFolder([string]$Kind, $Saved, [string]$WiiCompiled) {
    $folder = Get-Value (Get-Value $Saved 'Folders') $Kind
    if ($folder) { return [string]$folder }
    foreach ($name in @{ rr = @('RetroRewind'); if = @('ItemFever', 'ItemFeverItems'); ss8 = @('SplitScreen8'); gecko = @('GeckoCodes') }[$Kind]) {
        $folder = Get-Value $Saved $name
        if ($folder -and $folder -ne 'auto') { return [string]$folder }
    }
    if ($Kind -eq 'rr' -and $WiiCompiled) { try { return Get-RecordedRetroRewind $WiiCompiled } catch { } }
    if ($Kind -eq 'gecko') { $list = Join-Path $Repo 'GeckoCodes\picked\my-codes.txt'; if (Test-Path -LiteralPath $list) { return $list } }
}

# The versions MKW100's fixes were measured on (mod-builds.txt): "retro-rewind <sha1>  # Retro Rewind 6.14.3 (Code.pul SHA-256 3a0549dd...)".
$ModKinds = @{
    rr = @{ name = 'Retro Rewind'; a = 'a Retro Rewind folder'; profile = 'retro-rewind'; pul = 'Binaries\Code.pul' }
    if = @{ name = 'Item Fever'; a = 'an Item Fever folder'; profile = 'item-fever'; pul = 'Binaries\Code.pul' }
    ss8 = @{ name = 'MKWii 8P Splitscreen'; a = 'an MKWii 8P Splitscreen folder'; profile = 'splitscreen8'; pul = 'payload\mkw\Code.pul' }
}
$KnownBuilds = @()
function Get-KnownBuilds {
    if ($script:KnownBuilds.Count -eq 0) {
        $file = Join-Path $Repo 'projects\mkwii\mkw100\mod-builds.txt'
        if (Test-Path -LiteralPath $file) {
            $script:KnownBuilds = @([IO.File]::ReadAllLines($file) | ForEach-Object {
                if ($_ -match '^(\S+)\s+[0-9a-fA-F]{40}\s+#\s*(.+?)\s+(\d[\d.]*)\b.*SHA-256 ([0-9a-fA-F]{8,64})') { @{ profile = $Matches[1]; version = $Matches[3]; sha = $Matches[4].ToLowerInvariant() } } })
        }
    }
    return $script:KnownBuilds
}
# Get-FileHash needs a quarter of a second to start, and the state has to be there at once.
function Get-Sha256([string]$File) {
    $sum = [Security.Cryptography.SHA256]::Create()
    $stream = New-Object IO.FileStream $File, 'Open', 'Read', 'ReadWrite'
    try { return -join ($sum.ComputeHash($stream) | ForEach-Object { $_.ToString('x2') }) } finally { $stream.Dispose(); $sum.Dispose() }
}
function Get-Hash([string]$File) { try { return Get-Sha256 $File } catch { return '' } }
# Looks at a mod's folder: @{ folder; version; known; problem; sha }. Without a folder it can't be used; a problem beside a
# folder is only a warning.
function Read-ModFolder([string]$Kind, [string]$Folder) {
    $found = @{ folder = $null; version = $null; known = $false; problem = $null; sha = '' }
    if (!$Folder) { return $found }
    if ($Kind -eq 'gecko') {
        if (Test-Path -LiteralPath $Folder) {
            $found.folder = Get-TypedPath $Folder; $found.known = $true
            if (Test-Path -LiteralPath $Folder -PathType Leaf) { $found.sha = Get-Hash $Folder }
        } else { $found.problem = 'The list of Gecko codes is not there any more. ' + $KnownFolder.gecko }
        return $found
    }
    $mod = $ModKinds[$Kind]
    try {
        $path = switch ($Kind) { 'rr' { Resolve-RetroRewindPack $Folder } 'if' { Resolve-ItemFeverPack $Folder } 'ss8' { Resolve-SplitScreen8Release $Folder } }
        # Item Fever's own folder has the same file inside.
        if ($Kind -eq 'rr' -and (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $path) 'riivolution\ItemFever.xml')) -and (Split-Path -Leaf $path) -ne 'RetroRewind6') { throw 'Item Fever' }
    } catch {
        $found.problem = if (Test-Path -LiteralPath $Folder) { "That is not $($mod.a). $($KnownFolder[$Kind])" } else { "The folder of $($mod.name) is not there any more. $($KnownFolder[$Kind])" }
        return $found
    }
    $found.folder = $path
    $found.sha = Get-Hash (Join-Path $path $mod.pul)
    $builds = @(Get-KnownBuilds | Where-Object { $_.profile -eq $mod.profile })
    $match = @($builds | Where-Object { $found.sha -and $found.sha.StartsWith($_.sha) })
    if ($match.Count -gt 0) { $found.known = $true; $found.version = $match[0].version; return $found }
    $note = Join-Path $path 'version.txt'
    if (Test-Path -LiteralPath $note) { $text = ([IO.File]::ReadAllText($note)).Trim(); if ($text -match '^\d+(\.\d+){1,3}$') { $found.version = $text } }
    $found.problem = "MKW100 does not know this version of $($mod.name)$(if ($builds.Count -gt 0) { '. It knows ' + (Join-Words @($builds | ForEach-Object { $_.version })) }). It can be built, but its races stay at 12 racers."
    return $found
}
# What a version is built from, in one answer: for Retro Rewind + Item Fever both folders have to be right.
function Get-Source([string]$Id, [hashtable]$Mods) {
    $parts = @(Get-Kinds $Id | ForEach-Object { $Mods[$_] })
    if ($parts.Count -eq 0) { return @{ folder = $null; version = $null; known = $true; problem = $null } }
    $bad = @($parts | Where-Object { !$_.folder })
    $source = @{ folder = $parts[0].folder; version = $null; known = $bad.Count -eq 0 -and @($parts | Where-Object { !$_.known }).Count -eq 0; problem = $null }
    if ($bad.Count -gt 0) { $source.folder = $null }
    elseif (@($parts | Where-Object { $_.version }).Count -eq $parts.Count) { $source.version = @($parts | ForEach-Object { $_.version }) -join ' + ' }
    $source.problem = [string](@($(if ($bad.Count -gt 0) { $bad } else { $parts }) | ForEach-Object { $_.problem } | Where-Object { $_ }) | Select-Object -First 1)
    if ($Id -eq 'rrif' -and $bad.Count -eq 0 -and !$source.known) {
        $wrong = @('rr', 'if' | Where-Object { !$Mods[$_].known })[0]
        $needs = @(Get-KnownBuilds | Where-Object { $_.profile -eq $ModKinds[$wrong].profile } | ForEach-Object { $_.version })
        $source.folder = $null
        $source.problem = "This $($ModKinds[$wrong].name) is a version MKW100 does not know. It needs $($needs -join ' or ')."
    }
    if (!$source.problem) { $source.problem = $null }
    return $source
}

# --- WiiCompiled and the disc -----------------------------------------------------------------------

function Get-AuroraFolder([string]$WiiCompiled) {
    $own = Join-Path $Repo 'aurora-main'
    if (Test-Path -LiteralPath (Join-Path $own 'CMakeLists.txt')) { return $own }
    return Join-Path $WiiCompiled 'BuildWorkspace\aurora-main'
}
function Get-WiiProblem([string]$Folder) {
    if (!(Test-Path -LiteralPath $Folder -PathType Container)) { return New-Problem 'wiicompiled-moved' 'WiiCompiled is not where it was.' 'Choose the folder it is in now.' 'choose_wiicompiled' }
    $there = { param($Part) Test-Path -LiteralPath (Join-Path $Folder $Part) }
    if (!(& $there 'GameAssets') -and !(& $there 'BuildWorkspace') -and !(& $there 'Toolkit')) { return New-Problem 'not-wiicompiled' 'That is not a WiiCompiled folder.' $KnownFolder.wiicompiled 'choose_wiicompiled' }
    $parts = @('Base', 'GameAssets\DATA', 'BuildWorkspace\Dependencies', 'Toolkit\CMake\bin\cmake.exe', 'Toolkit\Ninja\ninja.exe') +
        @('clang', 'clang++', 'windres' | ForEach-Object { "Toolkit\llvm-mingw\bin\x86_64-w64-mingw32-$_.exe" })
    foreach ($file in @('main.dol', 'StaticR.rel')) { if (!(Test-Path -LiteralPath (Join-Path $Repo "Assets\$file"))) { $parts += "BuildWorkspace\Assets\$file" } }
    $missing = @($parts | Where-Object { !(& $there $_) })
    if ($missing.Count -gt 0) {
        Write-Log "Missing in $Folder : $($missing -join ', ')"
        return New-Problem 'wiicompiled-incomplete' 'Your WiiCompiled is not complete.' $GetWiiCompiled 'get_wiicompiled'
    }
    $sdl = Get-SdlProblem (Join-Path $Folder 'BuildWorkspace\Dependencies') (Get-AuroraFolder $Folder)
    if ($sdl) { return Get-Problem $sdl }
    return $null
}
function Find-WiiCompiled($Saved, [string]$Chosen = '') {
    $own = if ($Chosen) { $Chosen } else { [string](Get-Value $Saved 'InstallRoot') }
    $places = @($own)
    if (!$Chosen) {
        $places += @("$env:APPDATA\CT-MKWII\Recomp\Install", "$env:LOCALAPPDATA\Programs\WiiCompiled")
        if (!$env:MKW100_WINDOW_TEST) {
            foreach ($hive in @('HKCU:', 'HKLM:')) {
                $key = Get-ItemProperty -LiteralPath "$hive\Software\Microsoft\Windows\CurrentVersion\Uninstall\WiiCompiled" -ErrorAction SilentlyContinue
                if ($key -and $key.PSObject.Properties['InstallLocation']) { $places += [string]$key.InstallLocation }
            }
        }
    }
    $first = $null
    foreach ($place in @($places | Where-Object { $_ } | ForEach-Object { try { Get-TypedPath $_ } catch { } } | Select-Object -Unique)) {
        if (!(Test-Path -LiteralPath $place -PathType Container)) { continue }
        $problem = Get-WiiProblem $place
        if (!$problem) { return @{ found = $true; path = $place; problem = $null } }
        if (!$first -and ($problem.id -ne 'not-wiicompiled' -or $Chosen)) { $first = @{ found = $problem.id -ne 'not-wiicompiled'; path = $place; problem = $problem } }
    }
    # The folder used until now is gone (moved, or its drive is not there): that counts first, not what is left of another installation.
    $gone = $own -and !(Test-Path -LiteralPath $own -PathType Container)
    if ($first -and !$gone) {
        # Found by itself, for example the rest of an installation that never ended, while the right one is somewhere else.
        if (!$Chosen -and $first.problem.id -eq 'wiicompiled-incomplete') {
            $first.problem = New-Problem 'wiicompiled-incomplete' "The WiiCompiled in $($first.path) is not complete. Install it again with Wheel Wizard, or choose the folder of another one." 'Then come back here.' 'get_wiicompiled'
        }
        return $first
    }
    if ($own) { return @{ found = $false; path = $own; problem = (New-Problem 'wiicompiled-moved' 'WiiCompiled is not where it was.' 'Choose the folder it is in now.' 'choose_wiicompiled') } }
    return @{ found = $false; path = $null; problem = (New-Problem 'wiicompiled-missing' 'WiiCompiled was not found on this PC.' 'MKW100 is built from it and from your own disc. Install WiiCompiled first, with Wheel Wizard, or choose its folder if you have it.' 'get_wiicompiled') }
}
function Get-DiscState([string]$WiiCompiled) {
    $data = Get-GameData $Repo $WiiCompiled
    try { Copy-OwnPrograms $Repo } catch { Write-Log "Assets: $($_.Exception.Message)" }
    $header = Get-MkwDiscHeader $data
    if ($header -and $header.GameId -cmatch '^RMC[A-Z]' -and $header.GameId -cnotmatch '^RMCP') { return @{ ok = $false; problem = (New-DiscProblem "Another version: the disc is $(Get-MkwVersionName $header.GameId).") } }
    # The build needs only the two program files, but the game stops at its start without these.
    $lost = @(@('files', 'sys\fst.bin') | Where-Object { !(Test-Path -LiteralPath (Join-Path $data $_)) })
    if ($lost.Count -gt 0) { Write-Log "Missing in $data : $($lost -join ', ')"; return @{ ok = $false; problem = (New-DiscProblem "Damaged: $($lost -join ', ') is missing.") } }
    # As the build does it: its own copies count, or else the ones of WiiCompiled.
    $text = $null
    foreach ($assets in @((Join-Path $Repo 'Assets'), (Join-Path $WiiCompiled 'BuildWorkspace\Assets'))) {
        if (!(Test-Path -LiteralPath (Join-Path $assets 'main.dol')) -or !(Test-Path -LiteralPath (Join-Path $assets 'StaticR.rel'))) { continue }
        $text = Get-MkwGameFilesProblem $Repo $assets $data 'RMCP01'
        if (!$text) { return @{ ok = $true; problem = $null } }
    }
    if ($text) { Write-Log $text; return @{ ok = $false; problem = (New-DiscProblem $text) } }
    return @{ ok = $null -ne $header -and $header.GameId -cmatch '^RMCP'; problem = $null }
}

# --- state ------------------------------------------------------------------------------------------

function Invoke-GitLine([string]$Git, [string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    $text = (& $Git -C $Repo @Arguments 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -eq 0) { return $text }
}
# Whether this folder can be asked by git, its branch, and the full name of its version (as version.txt has it).
function Get-SourceState([string]$Git) {
    $state = @{ git = $false; branch = $null; head = ''; name = Get-SourceNumber }
    if (!$Git -or !(Test-Path -LiteralPath (Join-Path $Repo '.git'))) { return $state }
    $line = Invoke-GitLine $Git @('log', '-1', '--abbrev=7', '--format=%H %cs-%h')
    if (!$line) { return $state }
    $state.git = $true
    $state.head, $name = $line -split ' '
    $state.name += "+$name"
    $branch = Invoke-GitLine $Git @('symbolic-ref', '--short', '-q', 'HEAD')
    if ($branch) { $state.branch = $branch }
    return $state
}
function Get-SourceNumber {
    $file = Join-Path $Repo 'VERSION.txt'
    if (Test-Path -LiteralPath $file) { return ([IO.File]::ReadAllText($file)).Trim() }
    return ''
}
# Whether an installed game is the one that this folder would build now.
function Test-Current([string]$Id, $Source, [string]$Git, $Saved, [hashtable]$Mods) {
    $version = Get-StageVersion (Get-StagePath $Id)
    if ((Get-Number $version) -ne (Get-Number $Source.name)) { return $false }
    if ($Source.git) { if (!(Test-SameGame $Repo $Git $version $Source.head $Source.name)) { return $false } }
    # A mod that got another version since: the game here was made for the old one.
    foreach ($kind in @(Get-Kinds $Id)) {
        $built = Get-Value (Get-Value (Get-Value $Saved 'Built') $Id) $kind
        if ($built -and $Mods[$kind].sha -and $built -ne $Mods[$kind].sha) { return $false }
    }
    return $true
}
function Get-Mods($Saved, [string]$WiiCompiled, $Chosen = $null) {
    $mods = @{}
    foreach ($kind in @('rr', 'if', 'ss8', 'gecko')) {
        $folder = [string](Get-Value $Chosen $kind)
        if (!$folder) { $folder = [string](Get-RememberedFolder $kind $Saved $WiiCompiled) }
        $mods[$kind] = Read-ModFolder $kind $folder
    }
    return $mods
}
# A text in the settings of a play folder: @{ value; raw; at; length }, or $null. raw is what really stands between the quotes: a path
# with single \ in it is a mistake that makes the whole file unreadable, and then it is the right one.
function Find-Setting([string]$Stage, [string]$Section, [string]$Name) {
    $config = Join-Path $Stage 'UserData\Config.toml'
    if (!(Test-Path -LiteralPath $config)) { return $null }
    # A section ends with the next line that begins with [.
    $own = [regex]::Match([IO.File]::ReadAllText($config), ('(?m)^[ \t]*\[[ \t]*' + $Section + '[ \t]*\][^\n]*\n(?:(?![ \t]*\[)[^\n]*\n)*?[ \t]*' + $Name +
        '[ \t]*=[ \t]*(?<all>"(?<a>(?:[^"\\\r\n]|\\.)*)"|''(?<b>[^''\r\n]*)''|"(?<c>[^"\r\n]*)")'))
    if (!$own.Success) { return $null }
    $raw = $own.Groups['a'].Value + $own.Groups['b'].Value + $own.Groups['c'].Value
    $value = if ($own.Groups['a'].Success) { $raw -replace '\\(.)', '$1' } else { $raw }
    return @{ value = $value; raw = $raw; at = $own.Groups['all'].Index; length = $own.Groups['all'].Length }
}
function Get-Setting([string]$Stage, [string]$Section, [string]$Name) { $one = Find-Setting $Stage $Section $Name; if ($one) { $one.value } else { '' } }
# A folder from the settings, as the game understands it, or '' when Windows can't make anything of it.
function Get-SettingFolder([string]$Stage, [string]$Written) {
    if (!$Written) { return '' }
    try { return [IO.Path]::GetFullPath([IO.Path]::Combine((Join-Path $Stage 'UserData'), $Written)) } catch { return '' }
}
function Set-SettingFolder([string]$Stage, $One, [string]$Folder) {
    $config = Join-Path $Stage 'UserData\Config.toml'
    $text = [IO.File]::ReadAllText($config)
    [IO.File]::WriteAllText($config, $text.Substring(0, $One.at) + '"' + $Folder.Replace('\', '/') + '"' + $text.Substring($One.at + $One.length), $Utf8)
}
# Where the game looks for the player's own tracks, textures and music (runtime/src/hle/my_stuff.cpp).
function Get-MyStuff([string]$Stage) {
    $named = Get-SettingFolder $Stage (Get-Setting $Stage 'paths' 'my_stuff')
    if ($named) { return $named }
    return Join-Path $Stage 'MyStuff'
}
# The folder a stage keeps its races in that were saved to disk.
function Get-SavedRaces([string]$Stage) {
    $folder = Get-Setting $Stage 'save_states' 'folder'
    if (!$folder) { $folder = Join-Path $Stage 'UserData\SaveStates' }
    # On a drive that is not connected Get-ChildItem does not know -File, and ends everything.
    if (!(Test-Path -LiteralPath $folder -PathType Container)) { return @() }
    return @(Get-ChildItem -LiteralPath $folder -Filter '*.mkwstate' -File -ErrorAction SilentlyContinue)
}
# The logs of the last game that ran, of all versions: @{ id; folder }, or $null. -Crashed: of the last one that had to close.
function Get-LastRun([switch]$Crashed) {
    $newest = $null
    foreach ($edition in $Editions) {
        foreach ($folder in Get-ChildItem -LiteralPath (Join-Path (Get-StagePath $edition.id) 'UserData\Logs') -Directory -ErrorAction SilentlyContinue) {
            if ($newest -and $folder.LastWriteTime -le $newest.folder.LastWriteTime) { continue }
            if ($Crashed -and !(Test-Path -LiteralPath (Join-Path $folder.FullName 'crash_summary.json'))) { continue }
            $newest = @{ id = $edition.id; folder = $folder }
        }
    }
    return $newest
}
# What the last game said when it had to close (runtime/include/crash_text.h). Old news after a week, or once that version was
# installed anew.
function Get-LastCrash {
    $run = Get-LastRun
    if (!$run) { return $null }
    $file = Get-Item -LiteralPath (Join-Path $run.folder.FullName 'crash_summary.json') -ErrorAction SilentlyContinue
    $exe = Get-GameExe $run.id
    if (!$file -or !$exe -or $file.LastWriteTime -lt (Get-Date).AddDays(-7)) { return $null }
    if ($file.LastWriteTime -lt (Get-Item -LiteralPath (Join-Path (Get-StagePath $run.id) $exe)).LastWriteTime) { return $null }
    # The games of 1.2 and before have no such words in it.
    $said = $null
    try { $said = [IO.File]::ReadAllText($file.FullName) | ConvertFrom-Json } catch { }
    return [ordered]@{
        id = "$($run.id)/$($run.folder.Name)"; edition = $run.id; at = $file.LastWriteTime.ToString('yyyy-MM-ddTHH:mm:ss', $English)
        kind = "$(Get-Value $said 'kind')"; happened = "$(Get-Value $said 'happened')"; advice = "$(Get-Value $said 'advice')"
    }
}
# Like Get-RunningGames, which asks every program on the PC where it is from and takes longer.
function Test-GameRunning([string[]]$Ids) {
    $stages = @($Ids | Select-Object -Unique | ForEach-Object { Get-StagePath $_ } | Where-Object { Test-Path -LiteralPath $_ })
    $names = @($stages | ForEach-Object { Get-ChildItem -LiteralPath $_ -Filter '*.exe' -File } | ForEach-Object { $_.BaseName } | Select-Object -Unique)
    foreach ($process in @($names | ForEach-Object { [Diagnostics.Process]::GetProcessesByName($_) })) {
        $from = try { Split-Path -Parent $process.MainModule.FileName } catch { '' }
        if ($from -in $stages) { return $true }
    }
    return $false
}
function Get-State {
    $saved = Get-Saved
    $tools = Get-Tools
    $source = Get-SourceState $tools.git
    $wii = Find-WiiCompiled $saved
    $disc = if ($wii.found) { Get-DiscState $wii.path } else { @{ ok = $false; problem = $null } }
    $mods = Get-Mods $saved $(if ($wii.found) { $wii.path } else { '' })
    $kept = @(Get-KeptEditions $saved)
    $list = @(); $previous = @()
    foreach ($edition in $Editions) {
        $stage = Get-StagePath $edition.id
        $exe = Get-GameExe $edition.id
        $version = Get-Number (Get-StageVersion $stage)
        $from = Get-Source $edition.id $mods
        $list += [ordered]@{
            id = $edition.id; title = $edition.title
            racers = $(if ($from.folder -and !$from.known) { 12 } else { $edition.racers })
            installed = [bool]$exe; version = $(if ($exe -and $version) { $version } else { $null })
            current = [bool]$exe -and (Test-Current $edition.id $source $tools.git $saved $mods)
            kept = $edition.id -in $kept
            stage = $stage; exe = $(if ($exe) { $exe } else { $edition.exes[0] })
            source = [ordered]@{ folder = $from.folder; version = $from.version; known = $from.known; problem = $from.problem }
            # The game keeps the shaders it prepared at its first start there.
            first_start = [bool]$exe -and !(Test-Path -LiteralPath (Join-Path $stage 'UserData\Cache\pipeline_cache.db'))
        }
        if (@(Get-ChildItem -LiteralPath (Join-Path $stage 'previous') -Filter '*.exe' -File -ErrorAction SilentlyContinue).Count -gt 0) {
            $before = Get-Number (Get-StageVersion (Join-Path $stage 'previous'))
            $previous += [ordered]@{ edition = $edition.id; version = $(if ($before) { $before } else { $null }) }
        }
    }
    $need = Get-NeededSpace $Repo
    $free = Get-FreeSpace $Repo
    return [ordered]@{
        event = 'state'; version = (Get-SourceNumber); repo = $Repo; is_git = $source.git; branch = $source.branch
        wiicompiled = [ordered]@{ found = $wii.found; path = $wii.path; problem = $(if ($wii.problem) { $wii.problem.title } else { $null }) }
        disc = [ordered]@{ ok = [bool]$disc.ok; problem = $(if ($disc.problem) { $disc.problem.title } else { $null }); own = [bool](Get-OwnGame $Repo) }
        tools = [ordered]@{
            git = [ordered]@{ ok = [bool]$tools.git; path = $tools.git }; dotnet = [ordered]@{ ok = [bool]$tools.dotnet; version = $tools.sdk }
            python = [ordered]@{ ok = [bool]$tools.python }; winget = [ordered]@{ ok = [bool]$tools.winget }
        }
        disk = [ordered]@{ free_gb = $free; need_gb = $need; ok = $null -eq $free -or $free -ge $need }
        cpu_ok = !(Get-CpuProblem); smart_app_control = [bool](Test-SmartAppControl)
        editions = @($list); saved_races = @(Get-SavedRaces (Get-StagePath 'base')).Count
        game_running = Test-GameRunning @($Editions | ForEach-Object { $_.id }); crash = Get-LastCrash
        previous = @($previous); install_minutes = $(if ([Environment]::ProcessorCount -lt 8) { 40 } elseif ([Environment]::ProcessorCount -lt 16) { 20 } else { 12 })
    }
}

# --- installing -------------------------------------------------------------------------------------

# Everything that can be known before the build, which takes long. Returns what the build needs.
function Test-Ready([string[]]$Ids, $Saved, [string]$WiiCompiled, $Folders, [bool]$Updating) {
    $cpu = Get-CpuProblem
    if ($cpu) { Stop-Job (Get-Problem $cpu) }
    if (Test-GameRunning (@('base') + $Ids)) { Stop-Job $CloseGame }
    Remove-HalfGame
    $space = Get-SpaceProblem $Repo (Get-NeededSpace $Repo)
    if ($space) { Stop-Job (Get-Problem $space) }
    $wii = Find-WiiCompiled $Saved $WiiCompiled
    # A newer MKW100 may be the very one that fits this WiiCompiled: after an update the build looks again.
    if ($wii.problem -and !($Updating -and $wii.problem.id -in 'wiicompiled-newer', 'wiicompiled-old')) { Stop-Job $wii.problem }
    $disc = Get-DiscState $wii.path
    if ($disc.problem) { Stop-Job $disc.problem }
    $tools = Get-Tools
    $missing = @(@('git', 'dotnet') | Where-Object { !$tools[$_] })
    if (!$tools.python -and @($Ids | Where-Object { $_ -in 'rrif', 'ss8', 'gecko' }).Count -gt 0) { $missing += 'python' }
    if ($missing.Count -gt 0) {
        $problem = New-ToolProblem $missing
        if ($missing.Count -eq 1 -and $missing[0] -eq 'dotnet' -and $tools.sdk) { $problem.title = "The .NET SDK on this PC is too old: it is $($tools.sdk), and MKW100 needs 8 or newer." }
        Stop-Job $problem
    }
    $mods = Get-Mods $Saved $wii.path $Folders
    foreach ($id in $Ids) {
        $from = Get-Source $id $mods
        if ($id -eq 'base' -or $from.folder) { continue }
        $title = (Get-Edition $id).title
        $bad = @(Get-Kinds $id | Where-Object { !$mods[$_].folder })
        if ($from.problem -and $bad.Count -eq 0) { Stop-Job (New-Problem 'mod-versions' $from.problem 'Choose another folder.' 'choose_mod') }
        $hint = if ($bad.Count -gt 0) { $KnownFolder[$bad[0]] } else { 'Choose its folder.' }
        $name = if ($bad.Count -gt 0 -and $ModKinds.ContainsKey($bad[0])) { $ModKinds[$bad[0]].name } else { $title }
        Stop-Job (New-Problem $(if ($id -eq 'gecko') { 'code-list' } else { 'mod-folder' }) "MKW100 can't find your $name$(if ($bad.Count -gt 0 -and $mods[$bad[0]].problem) { ' any more' })." $hint 'choose_mod')
    }
    return @{ wii = $wii.path; mods = $mods; tools = $tools }
}

# One start of the installer builds the normal game and at most one mod.
function Get-Runs([string[]]$Ids) {
    $mods = @($Editions | ForEach-Object { $_.id } | Where-Object { $_ -ne 'base' -and $_ -in $Ids })
    if ($mods.Count -eq 0) { return @('base') }
    return $mods
}
function Get-BuildSteps([string[]]$Runs) {
    $first = (Get-Edition $Runs[0]).title
    @{ id = 'translate'; title = 'Translate the game' }
    @{ id = 'prepare'; title = 'Prepare the build' }
    @{ id = 'build'; title = $(if ($Runs[0] -eq 'base') { 'Build MKW100' } else { "Build MKW100 and $first" }) }
    @{ id = 'copy'; title = 'Copy to the play folder' }
    foreach ($id in @($Runs | Select-Object -Skip 1)) { @{ id = "build-$id"; title = "Build $((Get-Edition $id).title)" } }
}
# The long steps of Build-MKW100.ps1: where the bar is when one begins (by the time each took in a first installation with
# Retro Rewind on a laptop with 16 threads, 706 s, 01.01.2027), the step of the window it belongs to, and the text.
$BuildSteps = @{
    '01_translator' = @(0.01, 'translate', 'Preparing the translator'); '01b_translator_hostcheck' = @(0.03, 'translate', 'Preparing the translator')
    '02a_translate_first' = @(0.03, 'translate', 'Translating the game'); '03a_manifest_first' = @(0.03, 'translate', 'Translating the game')
    '02_translate' = @(0.03, 'translate', 'Translating the game'); '03_manifest' = @(0.08, 'translate', 'Translating the game')
    '03b_translate_mod' = @(0.08, 'translate', 'Translating {0}'); '04_data_init' = @(0.11, 'translate', 'Preparing the game data')
    '05_shards' = @(0.11, 'prepare', 'Preparing the build'); '06_configure' = @(0.13, 'prepare', 'Preparing the build')
    '07_compile' = @(0.25, 'build', 'Building {1}')
}
$CompileFrom = 0.25; $CompileTo = 0.99
# The small files of the libraries come first and the large ones of the game last: half of the files take a sixth of the
# time. Files built -> time gone, from four whole builds. A build of only what has changed has no such order.
$BuildCurve = @(@(0.0, 0.0), @(0.25, 0.09), @(0.5, 0.16), @(0.7, 0.28), @(0.75, 0.37), @(0.8, 0.5), @(0.85, 0.68), @(0.9, 0.77), @(0.95, 0.91), @(1.0, 1.0))
$WholeBuild = 800
function Get-TimeShare([double]$Part, [int]$Total) {
    if ($Total -lt $WholeBuild) { return $Part }
    for ($i = 1; $i -lt $BuildCurve.Count; ++$i) {
        $x0, $y0 = $BuildCurve[$i - 1]; $x1, $y1 = $BuildCurve[$i]
        if ($Part -le $x1) { return $y0 + ($y1 - $y0) * ($Part - $x0) / ($x1 - $x0) }
    }
    return 1.0
}

# Ninja's counter "[1140/1840] Building CXX object ...": the lines are only in the step's own file until the step is over.
function Read-Counter($Run) {
    try { $file = New-Object IO.FileStream $Run.file, 'Open', 'Read', ([IO.FileShare]'ReadWrite, Delete') } catch { return }
    try {
        if ($file.Length -lt $Run.offset) { $Run.offset = 0; $Run.rest = '' }
        [void]$file.Seek($Run.offset, 'Begin')
        $bytes = New-Object byte[] ([Math]::Min(4MB, $file.Length - $Run.offset))
        $count = $file.Read($bytes, 0, $bytes.Length)
    } finally { $file.Dispose() }
    $Run.offset += $count
    $lines = ($Run.rest + $Utf8.GetString($bytes, 0, $count)) -split "`r?`n"
    $Run.rest = $lines[-1]
    $newest = ''
    foreach ($line in @($lines | Select-Object -SkipLast 1)) {
        if ($line -notmatch '^\[(\d+)/(\d+)\] (?!Re-(?:running|checking))') { continue }
        $done = [int]$Matches[1]; $total = [int]$Matches[2]
        # A library that is built inside the build counts its own few files.
        if ($total -lt 1 -or $done -gt $total -or $total * 2 -lt $Run.total) { continue }
        $Run.done = $done; $Run.total = $total; $newest = $line
    }
    if ($newest) { Write-Log $newest }
}
function Show-Compile($Run) {
    Read-Counter $Run
    if ($Run.total -eq 0) { return }
    $part = Get-TimeShare ($Run.done / $Run.total) $Run.total
    $left = $null
    $seconds = $Run.compile.Elapsed.TotalSeconds
    if ($Run.start -lt 0 -or $Run.start -gt $Run.done) { $Run.start = $Run.done; $Run.startAt = $seconds }
    $built = $Run.done - $Run.start; $took = $seconds - $Run.startAt
    # A speed from the first few files says little, least of all in a whole build.
    if ($took -ge $(if ($Run.total -lt $WholeBuild) { 15 } else { 45 }) -and $built -ge [Math]::Min(20, 0.02 * $Run.total)) {
        $left = (1 - $part) * $took / ($part - (Get-TimeShare ($Run.start / $Run.total) $Run.total)) + 10
        # Each further version translates and builds again, but not the libraries.
        $left += $Run.later * $LaterShare * ($Run.all.Elapsed.TotalSeconds + $left)
    }
    $text = "Building $($Run.what): file $($Run.done.ToString('N0', $English)) of $($Run.total.ToString('N0', $English))"
    Show-Progress ($Run.from + ($Run.to - $Run.from) * ($CompileFrom + ($CompileTo - $CompileFrom) * $part)) $text $left
}
$LaterShare = 0.8

# What a folder is given to the installer as. The answers to all its questions, so that it asks none.
function Get-InstallerChoices([string]$Id, $Ready) {
    $with = @{ InstallRoot = $Ready.wii }
    $names = @{ rr = 'RetroRewind'; if = 'ItemFever'; ss8 = 'SplitScreen8'; gecko = 'GeckoCodes' }
    if ($Id -eq 'rrif') { $with.RetroRewind = $Ready.mods.rr.folder; $with.ItemFeverItems = $Ready.mods.if.folder }
    elseif ($Id -ne 'base') { $with[$names[$Id]] = $Ready.mods[$Id].folder }
    foreach ($name in @('RetroRewind', 'ItemFever', 'ItemFeverItems', 'SplitScreen8', 'GeckoCodes')) { if (!$with.ContainsKey($name)) { $with["No$name"] = $true } }
    return $with
}
function Invoke-Runs([string[]]$Runs, $Ready, [double]$From) {
    $shares = @(for ($i = 0; $i -lt $Runs.Count; ++$i) { if ($i -eq 0) { 1.0 } else { $LaterShare } })
    $part = (1 - $From) / ($shares | Measure-Object -Sum).Sum
    for ($i = 0; $i -lt $Runs.Count; ++$i) {
        $id = $Runs[$i]
        $title = (Get-Edition $id).title
        $compileLog = Join-Path $Logs '07_compile.stdout.txt'
        # The counter of the last build must not be taken for this one's.
        if (Test-Path -LiteralPath $compileLog) { Remove-Item -LiteralPath $compileLog -Force -ErrorAction SilentlyContinue }
        $run = @{ id = $id; from = $From; to = $From + $part * $shares[$i]; first = $i -eq 0; what = $(if ($i -eq 0) { 'the game' } else { $title }); later = $Runs.Count - 1 - $i
            file = $compileLog; offset = 0; rest = ''; done = 0; total = 0; start = -1; startAt = 0.0; compiling = $false; reason = ''; compile = [Diagnostics.Stopwatch]::StartNew(); all = [Diagnostics.Stopwatch]::StartNew() }
        $began = [DateTime]::UtcNow
        Write-Log ''
        Write-Log "--- $(if ($id -eq 'base') { 'MKW100' } else { "MKW100 and $title" }) ---"
        if ($i -gt 0) { Start-Step "build-$id" }
        $sums = @{}
        foreach ($kind in @(Get-Kinds $id)) { $sums[$kind] = $Ready.mods[$kind].sha }
        $choices = Get-InstallerChoices $id $Ready
        # The same mod as the last time: with the same version of MKW100 it is no new game, and the version before stays.
        $last = Get-Value (Get-Value (Get-Saved) 'Built') $id
        if ($last -and $sums.Count -gt 0 -and @($sums.Keys | Where-Object { !$sums[$_] -or (Get-Value $last $_) -ne $sums[$_] }).Count -eq 0) { $choices.SameMod = $true }
        $result = Invoke-Script 'Install-MKW100.ps1' $choices {
            param($Line)
            if ($Line -match '^\[mkw100\] Starting (\S+)') {
                if (!$BuildSteps.ContainsKey($Matches[1])) { return }
                $share, $step, $text = $BuildSteps[$Matches[1]]
                if ($run.first) { Start-Step $step }
                $run.compiling = $Matches[1] -eq '07_compile'
                if ($run.compiling) { $run.compile.Restart() }
                Show-Progress ($run.from + ($run.to - $run.from) * $share) ($text -f $title, $run.what)
            } elseif ($Line -match '^\[mkw100\] BUILD/PREFLIGHT FAILED: (.*)$') {
                $run.reason = $Matches[1]
            } elseif ($Line -match '^\[mkw100\] (Completed 07_compile|BUILD SUCCESS)') {
                $run.compiling = $false
                if ($run.first) { Start-Step 'copy' }
                Show-Progress ($run.from + ($run.to - $run.from) * $CompileTo) 'Copying to the play folder'
            }
        } { } { if ($run.compiling) { Show-Compile $run } }
        if ($result.code -ne 0) {
            # The failure file has the whole reason, also when it has several lines.
            $lines = @($result.lines)
            $file = Join-Path $Logs 'build_failure.txt'
            if ((Test-Path -LiteralPath $file) -and (Get-Item -LiteralPath $file).LastWriteTimeUtc -ge $began.AddSeconds(-2)) {
                $text = [IO.File]::ReadAllText($file)
                if ($text -match '(?s)BUILD_FAILED: (.*?)\r?\nMKW100 ') { $run.reason = $Matches[1] }
                $lines = @(($text -split "`r?`n") | Select-Object -Skip 1)
            }
            $reason = if ($run.reason) { $run.reason } else { $result.error }
            Stop-Job (Get-Problem $reason $lines) $reason
        }
        $From = $run.to
        # Noted after each version, so that a stop in the next one doesn't build this one again.
        $built = @{}
        $before = Get-Value (Get-Saved) 'Built'
        if ($before) { foreach ($one in $before.PSObject.Properties) { $built[$one.Name] = $one.Value } }
        $built[$id] = $sums
        Save-Choices @{ Built = $built }
        Show-Progress $From $(if ($i -lt $Runs.Count - 1) { "$title is done" } else { 'Done' })
    }
}
# git's download of the graphics library, for a folder that was made without it.
function Get-Library($Tools) {
    if (Test-Path -LiteralPath (Join-Path $Repo 'aurora-main\CMakeLists.txt')) { return }
    $with = '-C "' + $Repo + '" submodule update --init --force'
    $code = Invoke-Program $Tools.git $with { param($Line) Write-Log "  $Line" }
    $half = Join-Path $Repo '.git\modules\aurora-main'
    if ($code -ne 0 -and (Test-Path -LiteralPath $half)) {
        # A download that was stopped in the middle leaves a folder git can't go on with.
        Remove-Item -LiteralPath $half -Recurse -Force -ErrorAction SilentlyContinue
        $code = Invoke-Program $Tools.git $with { param($Line) Write-Log "  $Line" }
    }
    if ($code -ne 0) { Stop-Job (New-Problem 'offline' 'The graphics library could not be downloaded.' 'Check that you are online, then try again.' 'retry') }
}
function Save-Folders($Ready, [string[]]$Ids, [string[]]$Kept) {
    $folders = @{}
    $before = Get-Value (Get-Saved) 'Folders'
    if ($before) { foreach ($one in $before.PSObject.Properties) { $folders[$one.Name] = $one.Value } }
    foreach ($kind in @($Ids | ForEach-Object { Get-Kinds $_ } | Select-Object -Unique)) { $folders[$kind] = $Ready.mods[$kind].folder }
    Save-Choices @{ InstallRoot = $Ready.wii; Folders = $folders; Editions = [string[]]$Kept }
}
# The versions of $Ids that still have to be built.
function Get-Unbuilt([string[]]$Ids, [string]$Git, [hashtable]$Mods) {
    $source = Get-SourceState $Git
    $saved = Get-Saved
    return @($Ids | Where-Object { !(Get-GameExe $_) -or !(Test-Current $_ $source $Git $saved $Mods) })
}
function Get-AskedEditions($Asked, [string[]]$Default) {
    $ids = @(Get-Value $Asked 'editions' | Where-Object { $_ } | ForEach-Object { [string]$_ } | Select-Object -Unique)
    foreach ($id in $ids) { if (!(Get-Edition $id)) { Stop-Called "there is no edition '$id'." } }
    if ($ids.Count -eq 0) { return $Default }
    return $ids
}
function Get-InstalledEditions { return @($Editions | ForEach-Object { $_.id } | Where-Object { Get-GameExe $_ }) }

# Puts a file aside that the game can't read, and says how it is called now. One from an earlier time stays as it is.
function Move-Aside([IO.FileInfo]$Damaged) {
    for ($i = 1; ; ++$i) {
        $name = "$($Damaged.BaseName).damaged$(if ($i -gt 1) { "-$i" })$($Damaged.Extension)"
        if (!(Test-Path -LiteralPath (Join-Path $Damaged.DirectoryName $name))) { break }
    }
    Move-Item -LiteralPath $Damaged.FullName -Destination (Join-Path $Damaged.DirectoryName $name)
    return $name
}
# What the game itself asks of its files at the start (runtime/src/hle/storage/dvd.cpp).
function Test-GameData([string]$Folder) {
    # First the folder itself: Join-Path ends with an error when there is no such drive.
    if (!$Folder -or !(Test-Path -LiteralPath $Folder) -or !(Test-Path -LiteralPath (Join-Path $Folder 'files') -PathType Container) -or !(Test-Path -LiteralPath (Join-Path $Folder 'sys\fst.bin') -PathType Leaf)) { return $false }
    $header = Get-MkwDiscHeader $Folder
    return $null -ne $header -and $header.GameId -cmatch '^RMCP'
}
# "Repair", after the game could not read its settings or find its files or saves ($Kind, as the window was told it by Get-LastCrash):
# a damaged file goes aside, and the installer or the game makes a new one. Places that are wrong are put right. What was changed since
# then is left alone. Gives what the player has to know about it, or ''.
function Start-Afresh([string[]]$Ids, [string]$Kind, [string]$WiiCompiled) {
    $crash = if ($Kind) { Get-LastCrash } else { $null }
    if (!$crash -or $crash.kind -ne $Kind -or $crash.edition -notin $Ids) { return '' }
    $stage = Get-StagePath $crash.edition
    $play = Split-Path -Leaf $stage
    $userData = Join-Path $stage 'UserData'
    $ownNand = Join-Path $userData 'NAND'
    $before = { param($File) $item = Get-Item -LiteralPath $File -ErrorAction SilentlyContinue; if ($item -and $item.LastWriteTime -le [DateTime]$crash.at) { $item } }
    if ($crash.kind -in 'settings', 'saves') {
        $saves = Find-Setting $stage 'paths' 'nand_root'
        $places = @($(if ($saves) { $saves.value, $saves.raw }) | Where-Object { Get-SettingFolder $stage $_ } | Select-Object -Unique)
        $found = @($places | ForEach-Object { Get-SettingFolder $stage $_ } | Where-Object { Test-Path -LiteralPath $_ -PathType Container }) | Select-Object -First 1
        # The place this very folder had before MKW100 was moved or renamed.
        $moved = @($places | Where-Object { ($_.Replace('\', '/').TrimEnd('/')) -like "*/$play/UserData/NAND" }).Count -gt 0
    }
    switch ($crash.kind) {
        'settings' {
            $file = & $before (Join-Path $userData 'Config.toml')
            if (!$file) { return '' }
            $name = Move-Aside $file
            Write-Log "The game could not read its settings: they are in $name now, and new ones are made."
            # The one thing in them that must not get lost is where the saves are. The installer adds the rest to these.
            if ($found -and $found -ne $ownNand) {
                [IO.File]::WriteAllText($file.FullName, "[paths]`r`nnand_root = `"$($found.Replace('\', '/'))`"`r`n`r`n[network]`r`nenabled = false`r`n`r`n[discord]`r`nenabled = false`r`n", $Utf8)
            } elseif (!$found -and $places.Count -gt 0 -and !$moved) {
                return "Your saves were in $(if ($saves.raw.Contains('\\')) { $saves.value } else { $saves.raw }), which is not there now. To use them again, write that folder as nand_root into $play\UserData\Config.toml."
            }
        }
        'saves' {
            if ($found -or $places.Count -eq 0) { return '' }
            $folder = Get-SettingFolder $stage $places[0]
            $drive = [IO.Path]::GetPathRoot($folder)
            $hasSaves = @(Get-ChildItem -LiteralPath (Join-Path $ownNand 'title\00010004') -Recurse -Filter 'rksys.dat' -File -ErrorAction SilentlyContinue).Count -gt 0
            if ($moved -and ($hasSaves -or (Test-Path -LiteralPath $drive))) {
                Set-SettingFolder $stage $saves $ownNand
                Write-Log "MKW100 was in another folder before. The settings name its saves in $ownNand now."
                if ($hasSaves) { return 'It has your saves again.' }
            } elseif (!(Test-Path -LiteralPath $drive)) {
                Stop-Job (New-Problem 'saves-drive' "The drive with your saves is not connected: $drive" "Connect it, then start the game. If you don't have it any more, delete the line nand_root in $play\UserData\Config.toml: then the game starts with new, empty saves." 'none')
            } else {
                New-Item -ItemType Directory -Force -Path $folder -ErrorAction SilentlyContinue | Out-Null
                return "The folder of your saves was gone: it is a new, empty one now ($folder)."
            }
        }
        'save-settings' {
            $file = & $before (Join-Path (Get-StageNand $stage) 'title\00000001\00000002\data\setting.txt')
            if ($file) { Write-Log "The game could not read setting.txt beside the saves: it is in $(Move-Aside $file) now, and the game makes a new one." }
        }
        'game-files' {
            $from = Find-Setting $stage 'paths' 'dvd_root'
            $data = Get-GameData $Repo $WiiCompiled
            # None at all: the installer adds it.
            if (!$from -or (Test-GameData (Get-SettingFolder $stage $from.value)) -or (Get-SettingFolder $stage $from.value) -eq $data) { return '' }
            Set-SettingFolder $stage $from $data
            Write-Log "The settings named $($from.value) for the game files, and it is not complete or not the European version. Now it is $data."
        }
    }
    return ''
}
function Start-Install($Asked) {
    $saved = Get-Saved
    $ids = @(Get-AskedEditions $Asked @(Get-KeptEditions $saved))
    $library = !(Test-Path -LiteralPath (Join-Path $Repo 'aurora-main\CMakeLists.txt')) -and (Test-Path -LiteralPath (Join-Path $Repo '.git'))
    $steps = @(@{ id = 'check'; title = 'Check your game files' }) + @(if ($library) { @{ id = 'download'; title = 'Download the graphics library' } })
    # Known only after the checks, but the steps are shown before them: what a stopped installation finished is not built again.
    $runs = @(Get-Runs $ids)
    if ($runs.Count -gt 1) {
        $git = Get-Command git.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        $open = @(Get-Unbuilt $runs $(if ($git) { $git.Source } else { '' }) (Get-Mods $saved '' (Get-Value $Asked 'folders')))
        # Nothing noted about its folder: it was not built by the window, and maybe from another one.
        $open = @($runs | Where-Object { $_ -in $open -or !(Get-Value (Get-Value $saved 'Built') $_) })
        if ($open.Count -gt 0) { $runs = $open }
    }
    Start-Steps ($steps + @(Get-BuildSteps $runs))
    Start-Step 'check'
    Show-Progress 0 'Checking your game files'
    $ready = Test-Ready $ids $saved ([string](Get-Value $Asked 'wiicompiled')) (Get-Value $Asked 'folders') $false
    if ($library) {
        Start-Step 'download'
        Show-Progress 0.01 'Downloading the graphics library'
        Get-Library $ready.tools
    }
    Save-Folders $ready $ids @($Editions | ForEach-Object { $_.id } | Where-Object { $_ -in $ids -or ($_ -in @(Get-KeptEditions $saved) -and (Get-GameExe $_)) })
    $note = [string](Start-Afresh $ids ([string](Get-Value $Asked 'repair')) $ready.wii)
    Invoke-Runs $runs $ready 0.02
    $names = Join-Words @($Editions | Where-Object { $_.id -in $ids } | ForEach-Object { $_.title })
    Complete-Job "$names $(Get-SourceNumber) $(if ($ids.Count -gt 1) { 'are' } else { 'is' }) ready." $note
}

# --- updating ---------------------------------------------------------------------------------------

# Update-MKW100.ps1 says why it stopped with these words (-Window).
function Get-UpdateProblem([string]$Reason, [string]$Text) {
    switch ($Reason) {
        'no-git' { return New-ToolProblem @('git') }
        'zip' { return New-Problem 'zip' 'This folder can''t update itself, because it was downloaded as a ZIP.' 'Set up MKW100 once more in a new folder, then copy play\UserData\NAND from here to the same place there to keep your saves.' 'download_again' }
        'unreadable' { return New-Problem 'git-unreadable' 'This folder can''t be updated: Git can''t read it.' 'That happens when another Windows user made it, or when it is damaged. Set up MKW100 in a new folder and copy play\UserData\NAND there.' 'download_again' }
        'branch' { return New-Problem 'branch' 'This folder has a test version of MKW100, which is not updated from here.' 'Only the normal version and the betas can update themselves.' 'none' }
        'changed' {
            $files = @(($Text -split "`r?`n") | Select-Object -Skip 1 | ForEach-Object { ($_ -replace '^\s*\S+\s+', '').Trim() } | Where-Object { $_ })
            return New-Problem 'files-changed' 'Files of MKW100 were changed by hand, so it was not updated.' "Undo the changes, then try again: $(Join-Words @($files | Select-Object -First 3))$(if ($files.Count -gt 3) { " and $($files.Count - 3) more" })." 'none'
        }
        'commits' { return New-Problem 'own-commits' 'This folder has changes of its own that are not on GitHub, so it was not updated.' 'Nothing was changed. Set up MKW100 in a new folder to get the newest version.' 'none' }
        'offline' { return New-Problem 'offline' 'GitHub could not be reached.' 'Check that you are online, then try again. Nothing was changed.' 'retry' }
        'library' { return New-Problem 'offline' 'The graphics library could not be downloaded.' 'Check that you are online, then try again.' 'retry' }
        'running' { return $CloseGame }
        'git' { return New-Problem 'download-failed' 'Getting the new version did not work.' 'Try again. If it stops here once more, press Copy report and send it to us.' 'retry' }
    }
    return Get-Problem $Text
}
function Start-CheckUpdate {
    Get-Tools | Out-Null
    $seen = @{ result = $null; stop = ''; text = '' }
    $result = Invoke-Script 'Update-MKW100.ps1' @{ CheckOnly = $true; Window = $true } { } {
        param($Note)
        if ($Note.PSObject.Properties['result']) { $seen.result = $Note.result }
        if ($Note.PSObject.Properties['stop']) { $seen.stop = $Note.stop; $seen.text = $Note.text }
    }
    $state = [ordered]@{ event = 'state'; available = $false; current = $null; newest = $null; notes = @(); saved_race = $false; problem = $null }
    if ($seen.result) {
        $state.available = [bool]$seen.result.available
        foreach ($name in @('current', 'newest')) { if ($seen.result.$name) { $state[$name] = [string]$seen.result.$name } }
        $state.notes = @($seen.result.notes | Where-Object { $_ } | ForEach-Object { [string]$_ })
        $state.saved_race = [bool]$seen.result.saved_race
    } else {
        $state.problem = $(if ($seen.stop) { (Get-UpdateProblem $seen.stop $seen.text).title } else { 'It could not be found out whether there is a newer version.' })
        if ($result.error) { Write-Log $result.error }
    }
    Send $state
    exit 0
}
function Start-Update($Asked) {
    $saved = Get-Saved
    $installed = @(Get-InstalledEditions)
    $wanted = @(Get-AskedEditions $Asked @(Get-KeptEditions $saved))
    $ids = @($wanted | Where-Object { $_ -in $installed })
    # Nothing installed yet: an installation that needed a newer MKW100 goes on here.
    if ($installed.Count -eq 0) { $ids = $wanted }
    if ($ids.Count -eq 0) { $ids = @('base') }
    Start-Steps (@(@{ id = 'check'; title = 'Look for the new version' }, @{ id = 'save'; title = 'Copy your settings and saves' }, @{ id = 'download'; title = 'Get the new version' }) + @(Get-BuildSteps @(Get-Runs $ids)))
    Start-Step 'check'
    Show-Progress 0 'Checking your PC'
    $ready = Test-Ready $ids $saved ([string](Get-Value $Asked 'wiicompiled')) (Get-Value $Asked 'folders') $true
    Show-Progress 0.01 'Looking for the new version'
    $seen = @{ stop = ''; text = '' }
    $result = Invoke-Script 'Update-MKW100.ps1' @{ Yes = $true; NoBuild = $true; Window = $true } { } {
        param($Note)
        if ($Note.PSObject.Properties['step']) {
            Start-Step $Note.step
            if ($Note.step -eq 'save') { Show-Progress 0.02 'Copying your settings and saves' } else { Show-Progress 0.03 'Getting the new version' }
        }
        if ($Note.PSObject.Properties['stop']) { $seen.stop = $Note.stop; $seen.text = $Note.text }
    }
    if ($result.code -ne 0) {
        $reason = if ($seen.stop) { $seen.text } else { $result.error }
        Stop-Job $(if ($seen.stop) { Get-UpdateProblem $seen.stop $seen.text } else { Get-Problem $reason @($result.lines) }) $reason
    }
    $number = Get-SourceNumber
    $runs = @(Get-Unbuilt $ids $ready.tools.git $ready.mods)
    if ($runs.Count -eq 0) { Complete-Job "You have the newest version of the game, $number. There was nothing to build." }
    # The new version may want another WiiCompiled; better said now than in the middle of the build.
    $wii = Get-WiiProblem $ready.wii
    if ($wii) { Stop-Job $wii }
    # One that the player updates by hand is kept up to date from now on, like one that was just installed.
    Save-Folders $ready $ids @($Editions | ForEach-Object { $_.id } | Where-Object { $_ -in $ids -or $_ -in @(Get-KeptEditions $saved) })
    Invoke-Runs @(Get-Runs $runs) $ready 0.05
    Complete-Job "MKW100 $number is ready. Previous version brings back the one you had."
}

# --- the other jobs ---------------------------------------------------------------------------------

function Start-CheckFolder($Asked) {
    $kind = [string](Get-Value $Asked 'kind'); $folder = [string](Get-Value $Asked 'folder')
    if ($kind -notin 'wiicompiled', 'rr', 'if', 'ss8') { Stop-Called "there is no kind '$kind'." }
    if (!$folder) { Stop-Called 'folder is missing.' }
    $state = [ordered]@{ event = 'state'; kind = $kind; ok = $false; folder = $folder; version = $null; known = $false; problem = $null; wrong_disc = $false }
    try { $folder = Get-TypedPath $folder } catch { $state.problem = 'There is no such folder.'; Send $state; exit 0 }
    $state.folder = $folder
    if (!(Test-Path -LiteralPath $folder -PathType Container)) { $state.problem = 'There is no such folder.'; Send $state; exit 0 }
    if ($kind -eq 'wiicompiled') {
        $problem = Get-WiiProblem $folder
        if (!$problem) { $problem = (Get-DiscState $folder).problem }
        $state.ok = $state.known = !$problem
        if ($problem) { $state.problem = $problem.title; $state.wrong_disc = $problem.id -eq 'wrong-disc' }
        $wrong = $problem -and $problem.id -eq 'not-wiicompiled'
    } else {
        $found = Read-ModFolder $kind $folder
        $wrong = !$found.folder
        $state.ok = !$wrong; $state.version = $found.version; $state.known = $found.known; $state.problem = $found.problem
        if (!$wrong) { $state.folder = $found.folder }
    }
    if ($wrong) {
        # Another folder than the one asked for is the usual mistake: then say which one it is.
        $name = if ($kind -eq 'wiicompiled') { 'WiiCompiled' } else { $ModKinds[$kind].name }
        $other = @(@('if', 'ss8', 'rr') | Where-Object { $_ -ne $kind -and (Read-ModFolder $_ $folder).folder } | Select-Object -First 1)
        if ($other.Count -gt 0) { $state.problem = "That is $($ModKinds[$other[0]].a), not $name." }
        elseif ($kind -ne 'wiicompiled' -and (Test-Path -LiteralPath (Join-Path $folder 'GameAssets')) -and (Test-Path -LiteralPath (Join-Path $folder 'BuildWorkspace'))) { $state.problem = "That is a WiiCompiled folder, not $name." }
        elseif ($kind -eq 'wiicompiled') { $state.problem = "That is not a WiiCompiled folder. $($KnownFolder.wiicompiled)" }
    }
    Send $state
    exit 0
}

# For a WiiCompiled that was installed with another version of the game: unpacks the player's own European file into this
# folder, with the tool that WiiCompiled brings for it. WiiCompiled stays as it is. The files get their place only when they
# are whole and the right ones, so nothing changes when it is stopped; clean = true then removes what it left.
$GameSize = 2.5GB
function Remove-HalfGame {
    $own = Get-OwnGameFolder $Repo
    $old = Join-Path $own 'old'
    if ((Test-Path -LiteralPath $old) -and !(Test-Path -LiteralPath (Join-Path $own 'GameAssets'))) { Wait-FolderFree { [IO.Directory]::Move($old, (Join-Path $own 'GameAssets')) } }
    foreach ($half in @($old, (Join-Path $own 'new'))) { if (Test-Path -LiteralPath $half) { Wait-FolderFree { Remove-Item -LiteralPath $half -Recurse -Force -ErrorAction Stop } } }
}
function Start-GameFile($Asked) {
    if (Get-Value $Asked 'clean') { Remove-HalfGame; Send ([ordered]@{ event = 'state' }); exit 0 }
    $game = [string](Get-Value $Asked 'game')
    if (!$game) { Stop-Called 'game is missing.' }
    Start-Steps @(@{ id = 'check'; title = 'Check your game file' }, @{ id = 'files'; title = 'Unpack your game' }, @{ id = 'finish'; title = 'Check what was unpacked' })
    Start-Step 'check'
    Show-Progress 0 'Checking your game file'
    if (Test-GameRunning @($Editions | ForEach-Object { $_.id })) { Stop-Job $CloseGame }
    $wii = Find-WiiCompiled (Get-Saved) ([string](Get-Value $Asked 'wiicompiled'))
    # Only its tool is needed here. One that is too new or too old for this MKW100 has it as well, and the update that would help
    # with that asks for the right game first.
    if ($wii.problem -and $wii.problem.id -notin 'wiicompiled-newer', 'wiicompiled-old') { Stop-Job $wii.problem }
    $tool = Join-Path $wii.path 'Toolkit\nodtool.exe'
    if (!(Test-Path -LiteralPath $tool)) { Write-Log "Missing: $tool"; Stop-Job (New-Problem 'wiicompiled-incomplete' 'Your WiiCompiled is not complete.' $GetWiiCompiled 'get_wiicompiled') }

    $choose = 'Choose the file of your European Mario Kart Wii (PAL, RMCP01). Its name ends in .iso, .wbfs, .rvz, .wia, .ciso, .gcm or .gcz.'
    try { $game = [IO.Path]::GetFullPath($game) } catch { }
    if (!(Test-Path -LiteralPath $game -PathType Leaf)) { Stop-Job (New-Problem 'wrong-game' 'Your game file is not there any more.' $choose 'choose_game') }
    $said = New-Object 'Collections.Generic.List[string]'
    # It colours its lines, and names the whole path. (Not called $file: inside Invoke-Program that would be the tool.)
    $plain = { param($Line) ($Line -replace "$([char]27)\[[0-9;]*m", '').Replace($game, (Split-Path -Leaf $game)).Trim() }
    $code = Invoke-Program $tool "info `"$game`"" { param($Line) $said.Add((& $plain $Line)) }
    foreach ($line in $said) { if ($line -match '^(Format|Game ID|Disc \d+, Revision|Failed|Caused by)\b') { Write-Log "  $line" } }
    $id = @($said | ForEach-Object { if ($_ -match '^Game ID: (\S+)') { $Matches[1] } }) | Select-Object -First 1
    $revision = @($said | ForEach-Object { if ($_ -match '^Disc \d+, Revision (\d+)') { $Matches[1] } }) | Select-Object -First 1
    if ($code -ne 0 -or !$id) { Stop-Job (New-Problem 'wrong-game' 'This file can''t be read. It is not a game file, or a part of it is missing.' $choose 'choose_game') }
    if ($id -cne 'RMCP01' -or $revision -ne '0') {
        $problem = New-DiscProblem $(if ($id -ceq 'RMCP01') { 'Perhaps another revision' } else { "Another version: the disc is $(Get-MkwVersionName $id)." })
        Stop-Job (New-Problem 'wrong-game' ($problem.title -replace '^Your disc', 'This file') $choose 'choose_game')
    }
    Remove-HalfGame
    $space = Get-SpaceProblem $Repo 3
    if ($space) { Stop-Job (Get-Problem $space) }

    Start-Step 'files'
    $own = Get-OwnGameFolder $Repo
    $new = Join-Path $own 'new'
    $data = Join-Path $new 'DATA'
    [IO.Directory]::CreateDirectory($new) | Out-Null
    $look = @{ at = [DateTime]::MinValue; clock = [Diagnostics.Stopwatch]::StartNew() }
    $code = Invoke-Program $tool "extract `"$game`" `"$data`" -q" { param($Line) Write-Log "  $(& $plain $Line)" } {
        if (([DateTime]::UtcNow - $look.at).TotalSeconds -lt 1) { return }
        $look.at = [DateTime]::UtcNow
        $there = 0L
        # Files come and go under its hands here.
        try { foreach ($one in (New-Object IO.DirectoryInfo $data).EnumerateFiles('*', [IO.SearchOption]::AllDirectories)) { $there += $one.Length } } catch { }
        $part = [Math]::Min(0.99, $there / $GameSize)
        $left = if ($part -gt 0.05) { $look.clock.Elapsed.TotalSeconds * (1 - $part) / $part + 5 } else { $null }
        Show-Progress (0.02 + 0.92 * $part) "Unpacking your game: $(($there / 1GB).ToString('0.0', $English)) of $(($GameSize / 1GB).ToString('0.0', $English)) GB" $left
    }
    if ($code -ne 0) {
        Write-Log "nodtool ended with $code."
        $free = Get-FreeSpace $Repo
        Remove-HalfGame
        if ($null -ne $free -and $free -lt 0.2) { Stop-Job $NoSpace }
        Stop-Job (New-Problem 'game-damaged' 'Your game file could not be unpacked. It is probably damaged or not complete.' 'Make the file from your disc again, or choose another one.' 'choose_game')
    }

    Start-Step 'finish'
    Show-Progress 0.95 'Checking what was unpacked'
    $lost = @(@('files', 'sys\boot.bin', 'sys\fst.bin', 'sys\main.dol', 'files\rel\StaticR.rel') | Where-Object { !(Test-Path -LiteralPath (Join-Path $data $_)) })
    $text = ''
    if ($lost.Count -gt 0) { $text = "Damaged: $($lost -join ', ') is missing." }
    else {
        $programs = Join-Path $new 'programs'
        [IO.Directory]::CreateDirectory($programs) | Out-Null
        foreach ($one in @('sys\main.dol', 'files\rel\StaticR.rel')) { Copy-Item -LiteralPath (Join-Path $data $one) -Destination $programs }
        $text = Get-MkwGameFilesProblem $Repo $programs $data 'RMCP01'
    }
    if ($text) {
        Write-Log $text
        Remove-HalfGame
        Stop-Job (New-Problem 'wrong-game' (New-DiscProblem $text).title 'MKW100 needs an unchanged copy of your disc. Make the file from your disc again, or choose another one.' 'choose_game')
    }
    # The build's own copies of the two program files, then all files at once.
    $assets = Join-Path $Repo 'Assets'
    $place = Join-Path $own 'GameAssets'
    try {
        [IO.Directory]::CreateDirectory($assets) | Out-Null
        foreach ($one in @('main.dol', 'StaticR.rel')) { Copy-Item -LiteralPath (Join-Path $programs $one) -Destination $assets -Force }
        Wait-FolderFree { Remove-Item -LiteralPath $programs -Recurse -Force -ErrorAction Stop }
        if (Test-Path -LiteralPath $place) { Wait-FolderFree { [IO.Directory]::Move($place, (Join-Path $own 'old')) } }
        Wait-FolderFree { [IO.Directory]::Move($new, $place) }
    } catch {
        # Another program holds a file, or the drive is full. The files of before get their place back.
        $reason = $_
        try { Remove-HalfGame } catch { Write-Log "Left in $own : $($_.Exception.Message)" }
        throw $reason
    }
    Remove-HalfGame
    # An installed game that still looks for its files in the other version's.
    $data = Get-OwnGame $Repo
    foreach ($edition in $Editions) {
        $stage = Get-StagePath $edition.id
        $from = Find-Setting $stage 'paths' 'dvd_root'
        if (!$from -or (Test-GameData (Get-SettingFolder $stage $from.value))) { continue }
        Set-SettingFolder $stage $from $data
        Write-Log "The settings in $($edition.stage) named $($from.value) for the game files. Now it is $data."
    }
    Save-Choices @{ InstallRoot = $wii.path }
    Show-Progress 1 'Done'
    Complete-Job 'Your European game is unpacked.'
}

$Packages = @{ git = 'Git.Git'; dotnet = 'Microsoft.DotNet.SDK.10'; python = 'Python.Python.3.13' }
function Start-Tools($Asked) {
    $names = @(Get-Value $Asked 'install' | Where-Object { $_ } | ForEach-Object { [string]$_ } | Select-Object -Unique)
    if ($names.Count -eq 0) { Stop-Called 'install is missing.' }
    foreach ($name in $names) { if (!$Packages.ContainsKey($name)) { Stop-Called "there is no program '$name'." } }
    $titles = @{ git = 'Git'; dotnet = '.NET SDK'; python = 'Python' }
    Start-Steps @($names | ForEach-Object { @{ id = $_; title = "Install $($titles[$_])" } })
    $tools = Get-Tools
    $missing = @($names | Where-Object { !$tools[$_] })
    if ($missing.Count -gt 0 -and !$tools.winget) {
        Stop-Job (New-Problem 'no-winget' 'This PC has no winget, the Windows program that installs others.' ("Get $(Join-Words @($missing | ForEach-Object { $DownloadPages[$_][0] + ' from ' + $DownloadPages[$_][1] })), install $(if ($missing.Count -eq 1) { 'it' } else { 'them' }), then come back." +
            $(if ('dotnet' -in $missing) { ' For .NET take the SDK, not the runtime.' })) 'none')
    }
    for ($i = 0; $i -lt $names.Count; ++$i) {
        $name = $names[$i]
        Start-Step $name
        Show-Progress (($i + 0.05) / $names.Count) "Installing $($titles[$name]). Windows may ask for your permission."
        if ($tools[$name]) { continue }
        $with = "install --id $($Packages[$name]) --exact --source winget --silent --accept-package-agreements --accept-source-agreements --disable-interactivity" + $(if ($name -eq 'python') { ' --scope user' })
        # winget draws a bar out of these signs.
        $code = Invoke-Program $tools.winget $with { param($Line) if ($Line -match '[A-Za-z]{2}') { Write-Log "  $($Line.Trim())" } }
        $tools = Get-Tools
        if (!$tools[$name]) {
            Write-Log "winget ended with $code, and $($titles[$name]) is not there."
            Stop-Job (New-Problem "tool-$name" "$($DownloadPages[$name][0].Substring(0, 1).ToUpperInvariant() + $DownloadPages[$name][0].Substring(1)) could not be installed." "Try again, and say yes if Windows asks for permission. Or get it yourself from $($DownloadPages[$name][1])." 'retry') "winget ended with $code"
        }
    }
    Show-Progress 1 'Done'
    Complete-Job "$(Join-Words @($names | ForEach-Object { $titles[$_] })) $(if ($names.Count -eq 1) { 'is' } else { 'are' }) installed."
}

function Get-OneEdition($Asked) {
    $id = [string](Get-Value $Asked 'edition')
    if (!$id) { $id = 'base' }
    if (!(Get-Edition $id)) { Stop-Called "there is no edition '$id'." }
    return $id
}
function Start-Previous($Asked) {
    $edition = Get-Edition (Get-OneEdition $Asked)
    $stage = Get-StagePath $edition.id
    if (Test-GameRunning @($edition.id)) { Stop-Job $CloseGame }
    $result = Invoke-Script 'scripts\mkw100\previous-version.ps1' @{ Stage = $edition.stage; Yes = $true }
    if ($result.code -ne 0) {
        $all = @($result.lines) -join "`n"
        if ($all -match 'There is no earlier version') { Stop-Job (New-Problem 'no-previous' "There is no earlier version of $($edition.title) here." 'One is kept from the next update on.' 'none') }
        $reason = if ($result.error) { $result.error } else { $all }
        Stop-Job (Get-Problem $reason @($result.lines)) $reason
    }
    $version = Get-Number (Get-StageVersion $stage)
    Complete-Job "$($edition.title) is now $(if ($version) { "version $version" } else { 'the version from before' }). Do the same again to go back."
}

function Start-Open($Asked) {
    $what = [string](Get-Value $Asked 'what')
    if ($what -notin 'saves', 'recordings', 'logs', 'folder', 'mystuff') { Stop-Called "there is nothing called '$what' to open." }
    $id = Get-OneEdition $Asked
    $stage = Get-StagePath $id
    $path = switch ($what) {
        'saves' { Get-StageNand $stage }
        'recordings' { Join-Path $stage 'UserData\Recordings' }
        'logs' { $game = Join-Path $stage 'UserData\Logs'; if ((Test-Path -LiteralPath $game) -or !(Test-Path -LiteralPath $Logs)) { $game } else { $Logs } }
        'folder' { $stage }
        'mystuff' { Add-MyStuff $Repo; Get-MyStuff $stage }     # also one that the player has deleted
    }
    $problem = $null
    if (!(Test-Path -LiteralPath $path -PathType Container)) {
        $mine = if (!(Get-GameExe $id)) { "$((Get-Edition $id).title) is not installed." } elseif ($path -eq (Join-Path $stage 'MyStuff')) { "The folder could not be made: $path" }
            else { "The settings of the game name another folder for My Stuff, and it is not there: $path" }
        $path = $null
        $problem = @{ mystuff = $mine; saves = 'There are no saves yet. Start the game once first.'; recordings = 'There are no recordings yet. F10 in the game can turn them on.'; logs = 'There are no logs yet.'; folder = "$((Get-Edition $id).title) is not installed." }[$what]
    }
    Send ([ordered]@{ event = 'state'; what = $what; edition = $id; path = $path; problem = $problem })
    exit 0
}

# --- the report -------------------------------------------------------------------------------------

# Lines that are the same but for their numbers, one after the other: the first, how many were left out, and the last. A game that says the
# same thing hundreds of times would otherwise leave no room for anything else.
function Join-Repeats([string]$Text) {
    $kept = New-Object 'Collections.Generic.List[string]'; $shape = ''; $more = 0; $last = ''
    foreach ($line in @($Text.Trim() -split "`r?`n") + '') {
        $now = $line -replace '\d+', '0'
        if ($now -and $now -ceq $shape) { $more++; $last = $line; continue }
        if ($more -gt 1) { $kept.Add("    [$($more - 1) more like these]") }
        if ($more -gt 0) { $kept.Add($last) }
        $kept.Add($line); $shape = $now; $more = 0
    }
    return ($kept -join "`n").Trim()
}
# The first and the last bytes of a text file that may still be written to; all of it when that is shorter.
function Get-Ends([string]$File, [int]$First, [int]$Last) {
    $most = 400KB
    try { $stream = New-Object IO.FileStream $File, 'Open', 'Read', ([IO.FileShare]'ReadWrite, Delete') } catch { return '' }
    try {
        $texts = @(foreach ($from in $(if ($stream.Length -le 2 * $most) { , 0 } else { 0, ($stream.Length - $most) })) {
            [void]$stream.Seek($from, 'Begin')
            $buffer = New-Object byte[] ([int][Math]::Min($stream.Length - $from, $(if ($stream.Length -le 2 * $most) { 2 * $most } else { $most })))
            $count = 0
            while ($count -lt $buffer.Length -and ($got = $stream.Read($buffer, $count, $buffer.Length - $count)) -gt 0) { $count += $got }
            Join-Repeats $Utf8.GetString($buffer, 0, $count).TrimStart([char]0xFEFF)
        })
    } finally { $stream.Dispose() }
    if ($texts.Count -eq 1 -and $texts[0].Length -le $First + $Last) { return $texts[0] -replace "`n", "`r`n" }
    $begin = $texts[0].Substring(0, [Math]::Min($First, $texts[0].Length))
    if ($First -gt 0) {
        $begin = $begin.Substring(0, [Math]::Max(0, $begin.LastIndexOf("`n")))
        # Which mod folders and files of one's own the game found comes after the start, and explains most of what is wrong in the menus.
        $cut = @($texts[0].Substring($begin.Length) -split "`n")
        # Without the folders they lie in, which can have somebody's name.
        $kinds = @('^\[my-stuff\] .*file\(s\) loaded', 1), @('^\[riivolution\] ', 10), @('^\[dvd\] (ERROR|WARNING|disc index)', 5), @('^\[my-stuff\] .*(UI|Menu|Assets)', 10),
            @('^\[archive\] .*NOT LOADED', 10), @('^\[archive\] .*Assets', 5)
        $mods = @(foreach ($kind in $kinds) { $cut | Where-Object { $_ -match $kind[0] } | Select-Object -Last $kind[1] }) | Select-Object -Unique |
            ForEach-Object { ([string]$_).Substring(0, [Math]::Min(300, ([string]$_).Length)).TrimEnd() -replace '(?i)(?:\b[a-z]:[\\/]|\\\\)(?:[^\\/:*?"<>|]+[\\/])+', '(folder)\' }
        $begin += "`n[...]`n" + $(if ($mods) { ($mods -join "`n") + "`n[...]`n" } else { '' })
    }
    $end = $texts[-1].Substring([Math]::Max(0, $texts[-1].Length - $Last))
    return ($begin + $end.Substring($end.IndexOf("`n") + 1)) -replace "`n", "`r`n"
}
# What the player chose in F10: the game's settings file holds only that. Without the folders, and without the name and the address for
# playing online.
function Get-Settings([string]$Stage) {
    try { $all = [IO.File]::ReadAllLines((Join-Path $Stage 'UserData\Config.toml')) } catch { return '' }
    $group = ''; $groups = [ordered]@{}
    foreach ($line in $all) {
        if ($line -match '^\s*\[\s*(\w+)\s*\]') { $group = $Matches[1]; continue }
        if ($group -cnotin 'local_vs', 'chaos', 'video', 'audio', 'controller', 'save_states' -or $line -notmatch '^\s*(\w+)\s*=\s*(.+?)\s*$') { continue }
        if ($Matches[1] -cin 'impossible_boost', 'impossible_catch_up') { continue }  # no settings since 1.3.3, and the file of an earlier version still has them
        $one = "$($Matches[1]) = $(if ($Matches[2] -match '[\\/]') { '(a folder)' } else { $Matches[2] })"
        $groups[$group] = $(if ($groups.Contains($group)) { $groups[$group] + ', ' } else { '' }) + $one
    }
    $text = @($groups.Keys | ForEach-Object { "$_`: $($groups[$_])" }) -join "`r`n"
    return $text.Substring(0, [Math]::Min($text.Length, 4000))
}
# What the game said last about a race (race_note.cpp): "1000 racers, Luigi Circuit, VS race, offline". A crash also says how far it was.
function Get-RaceLine($Run, [bool]$Crash) {
    if ($Crash) {
        try { $race = [string](Get-Value ([IO.File]::ReadAllText((Join-Path $Run.folder.FullName 'crash_summary.json')) | ConvertFrom-Json) 'race') } catch { $race = '' }
        if ($race) { return "The game had to close in: $race" }
    }
    $log = Join-Path $Run.folder.FullName 'console.log'
    $race = ''
    try {
        if ((New-Object IO.FileInfo $log).Length -gt 50MB) { return '' }
        $reader = New-Object IO.StreamReader (New-Object IO.FileStream $log, 'Open', 'Read', ([IO.FileShare]'ReadWrite, Delete'))
        try { while ($null -ne ($line = $reader.ReadLine())) { if ($line.StartsWith('[race] ', 'Ordinal')) { $race = $line.Substring(7) } } } finally { $reader.Dispose() }
    } catch { return '' }
    return $(if ($race) { "Last race: $race" } else { '' })
}
function Get-PcLine {
    $windows = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
    $build = [Environment]::OSVersion.Version.Build
    # Windows 11 still calls itself "Windows 10 Pro" in there.
    $name = [string](Get-Value $windows 'ProductName')
    if ($build -ge 22000) { $name = $name -replace 'Windows 10', 'Windows 11' }
    $cpu = ([string](Get-Value (Get-ItemProperty -LiteralPath 'HKLM:\HARDWARE\DESCRIPTION\System\CentralProcessor\0') 'ProcessorNameString')).Trim()
    Add-Type -AssemblyName Microsoft.VisualBasic
    $memory = [Math]::Round((New-Object Microsoft.VisualBasic.Devices.ComputerInfo).TotalPhysicalMemory / 1GB)
    return "$name $(Get-Value $windows 'DisplayVersion') (build $build.$(Get-Value $windows 'UBR')), $cpu with $([Environment]::ProcessorCount) threads, $memory GB of memory"
}
function Start-Report {
    $state = Get-State
    # What somebody typed in to play online is an address too.
    $private = @($Editions | ForEach-Object { Join-Path (Get-StagePath $_.id) 'UserData\online-server.txt' } | Where-Object { Test-Path -LiteralPath $_ } |
        ForEach-Object { ([IO.File]::ReadAllText($_)).Trim() -replace ':\d+$', '' } | Where-Object { $_ -and $_ -notmatch '^(localhost|127\.0\.0\.1)$' })
    $lines = @("MKW100 report of $(Get-Date -Format 'yyyy-MM-dd HH:mm')",
        "Version: $(Get-SourceNumber)$(if ($state.branch) { ", branch $($state.branch)" })$(if (!$state.is_git) { ', folder without git' })")
    $lines += 'Installed: ' + $(if (@($state.editions | Where-Object { $_.installed }).Count -eq 0) { 'nothing yet' } else {
        @($state.editions | Where-Object { $_.installed } | ForEach-Object { $full = Get-StageVersion $_.stage; "$($_.title) $(if ($full) { $full } else { '(version unknown)' })$(if (!$_.current) { ', older' })" }) -join '; ' })
    $mods = @($state.editions | Where-Object { $_.id -in 'rr', 'if', 'ss8' -and $_.source.folder } | ForEach-Object { "$($_.title) $(if ($_.source.version) { $_.source.version } else { 'of unknown version' })$(if (!$_.source.known) { ' (not known to MKW100)' })" })
    if ($mods.Count -gt 0) { $lines += "Mods on this PC: $($mods -join '; ')" }
    try { $lines += "PC: $(Get-PcLine)" } catch { $lines += 'PC: unknown' }
    $lines += "Free space: $($state.disk.free_gb) GB; processor $(if ($state.cpu_ok) { 'good enough' } else { 'without AVX2' }); Smart App Control $(if ($state.smart_app_control) { 'on' } else { 'off' })"
    $lines += "WiiCompiled: $(if ($state.wiicompiled.found) { 'found' } else { 'not found' })$(if ($state.wiicompiled.problem) { ". $($state.wiicompiled.problem)" }); disc: $(if ($state.disc.own) { 'unpacked by MKW100, ' })$(if ($state.disc.ok) { 'right' } elseif ($state.disc.problem) { $state.disc.problem } else { 'not checked' })"
    $lines += "Programs: git $(if ($state.tools.git.ok) { 'yes' } else { 'no' }), .NET SDK $(if ($state.tools.dotnet.version) { $state.tools.dotnet.version } else { 'no' }), Python $(if ($state.tools.python.ok) { 'yes' } else { 'no' }), winget $(if ($state.tools.winget.ok) { 'yes' } else { 'no' })"
    $parts = New-Object 'Collections.Generic.List[string]'
    $run = Get-LastRun; $crashed = Get-LastRun -Crashed
    $played = if ($crashed) { $crashed } else { $run }
    # The race of the newest start, and of a crash before that with its day.
    $races = @(if ($crashed -and (!$run -or $crashed.folder.FullName -eq $run.folder.FullName)) { Get-RaceLine $crashed $true } else {
        if ($run) { Get-RaceLine $run $false }
        if ($crashed -and ($race = Get-RaceLine $crashed $true)) { "Crash of $($crashed.folder.LastWriteTime.ToString('yyyy-MM-dd HH:mm')): $race" }
    }) | Where-Object { $_ }
    $lines = @($lines[0]) + @($races) + @($lines | Select-Object -Skip 1)
    $parts.Add($lines -join "`r`n")
    # A name, a file, and how much of its beginning and of its end.
    $files = @(@('What went wrong last', $FailureFile, 0, 3KB), @('build_failure.txt', (Join-Path $Logs 'build_failure.txt'), 0, 14KB), @('End of build_steps.txt', (Join-Path $Logs 'build_steps.txt'), 0, 8KB))
    if ($played) {
        $settings = Get-Settings (Get-StagePath $played.id)
        if ($settings) { $parts.Add("--- Settings of $(Split-Path -Leaf (Get-StagePath $played.id)) now ---`r`n$settings") }
    }
    $named = { param($Of) "$(Split-Path -Leaf (Get-StagePath $Of.id)) of $($Of.folder.LastWriteTime.ToString('yyyy-MM-dd HH:mm'))" }
    # Somebody may play on after a crash and report it later: then the newest log knows nothing of it.
    $since = $crashed -and $crashed.folder.FullName -ne $run.folder.FullName
    if ($crashed) {
        $files += , @("Crash of the game, $(& $named $crashed)", (Join-Path $crashed.folder.FullName 'crash_summary.json'), 0, 8KB)
        if ($since) { $files += , @("Log of that crash, $(& $named $crashed)", (Join-Path $crashed.folder.FullName 'console.log'), 5KB, 12KB) }
    }
    if ($run) { $files += , @("The game's newest log, $(& $named $run)", (Join-Path $run.folder.FullName 'console.log'), $(if ($since) { 2KB } else { 6KB }), $(if ($since) { 3KB } else { 15KB })) }
    foreach ($file in $files) {
        if (!(Test-Path -LiteralPath $file[1])) { continue }
        $text = Get-Ends $file[1] $file[2] $file[3]
        if ($text) { $parts.Add("--- $($file[0]) ---`r`n$text") }
    }
    $report = Hide-Private ($parts -join "`r`n`r`n") $private
    while ($Utf8.GetByteCount($report) -gt 60KB) { $report = $report.Substring(0, $report.Length - [Math]::Max(200, ($Utf8.GetByteCount($report) - 60KB) / 4)) }
    $file = Join-Path $Logs 'report.txt'
    New-Item -ItemType Directory -Force -Path $Logs | Out-Null
    [IO.File]::WriteAllText($file, $report, (New-Object Text.UTF8Encoding $true))
    Send ([ordered]@{ event = 'state'; text = $report; file = $file })
    exit 0
}

# --- start ------------------------------------------------------------------------------------------

$Jobs = @('state', 'check-folder', 'game-file', 'tools', 'install', 'check-update', 'update', 'previous', 'report', 'open')
if ($Job -cnotin $Jobs -or $args.Count -gt 0) { Stop-Called "-Job is one of $($Jobs -join ', ')." }
$Asked = $null
if ($Options) {
    try { $Asked = [IO.File]::ReadAllText([IO.Path]::GetFullPath($Options)) | ConvertFrom-Json } catch { Stop-Called "the options file can't be read: $($_.Exception.Message)" }
}
try {
    try {
        . (Join-Path $PSScriptRoot 'stage-files.ps1')
        . (Join-Path $Repo 'Launcher\NativeBuildFlags.ps1')
        Set-Item function:Get-MkwFileSha256 { param([string]$Path) Get-Sha256 $Path }
    } catch {
        Write-Log $_.Exception.Message
        Send ([ordered]@{ event = 'failed'; id = $Broken.id; title = $Broken.title; hint = $Broken.hint; action = $Broken.action; game_ok = $false })
        exit 1
    }
    # For everything started from here: git must not open a window for a password or wait for ever on a dead connection,
    # and no compiler server may stay behind.
    $env:GIT_TERMINAL_PROMPT = '0'; $env:GCM_INTERACTIVE = 'never'
    $env:GIT_HTTP_LOW_SPEED_LIMIT = '500'; $env:GIT_HTTP_LOW_SPEED_TIME = '60'
    $env:MSBUILDDISABLENODEREUSE = '1'; $env:UseSharedCompilation = 'false'; $env:DOTNET_CLI_UI_LANGUAGE = 'en'
    switch ($Job) {
        'state' { Send (Get-State); exit 0 }
        'check-folder' { Start-CheckFolder $Asked }
        'game-file' { Start-GameFile $Asked }
        'tools' { Start-Tools $Asked }
        'install' { Start-Install $Asked }
        'check-update' { Start-CheckUpdate }
        'update' { Start-Update $Asked }
        'previous' { Start-Previous $Asked }
        'report' { Start-Report }
        'open' { Start-Open $Asked }
    }
} catch {
    Write-Log "$($_.Exception.Message)`n$($_.ScriptStackTrace)"
    Stop-Job (Get-Problem $_.Exception.Message) $_.Exception.Message
}
