# A stand-in for window.ps1: the same calls and the same kind of answers, but everything in them is made up. It installs,
# downloads and changes nothing. For MKW100.exe --self-test, and for looking at the window by hand:
#   set MKW100_WINDOW_JOBS=<this file>   and then start MKW100.cmd
# Without anything else it plays a first start with missing tools; what gets "installed" is remembered in a small file.
#
#   MKW100_FAKE        words with spaces between them:
#       installed      the normal game and Retro Rewind are there, and an older Item Fever
#       crash  crash:<kind>   the last game had to close (the kinds of runtime/include/crash_text.h)
#       foreign-wii    a WiiCompiled that is chosen has the American game (a game file with "wrong" in its name is one as well)
#                      (and with "broken" in its name it can't unpack a game file)
#       no-wii  half-wii  newer-wii  wrong-disc  no-python  full-disk  saved-race  unknown-version  wrong-folder  no-folder
#       update         a newer version is out        offline   looking for one fails
#       fail:<action>  installing and updating fail with this action of the contract; game-broken: and the game with it
#       hang           installing never ends by itself, and has a child process that never ends either
#       hang-copy      installing never ends, and the normal game is half copied by then
#       broken         lines between the events that look like events but are not       late    events after the end
#       silent         ends with code 1 and no reason      called-wrongly   ends with code 2     flood   very much text
#       bad-state      the state can't be read
#   MKW100_FAKE_STATE  the file that remembers      MKW100_FAKE_DELAY  milliseconds between two events (250)
param([string]$Job = '', [string]$Options = '')
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object Text.UTF8Encoding $false
$words = @("$env:MKW100_FAKE".Split(' ') | Where-Object { $_ })
$delay = if ($env:MKW100_FAKE_DELAY) { [int]$env:MKW100_FAKE_DELAY } else { 250 }
$memory = if ($env:MKW100_FAKE_STATE) { $env:MKW100_FAKE_STATE } else { Join-Path ([IO.Path]::GetTempPath()) 'mkw100-fake-jobs.json' }
# Letters outside plain ASCII are written as numbers, so this file reads the same with every encoding.
$accents = "H$([char]0xF6)he, $([char]0x141)$([char]0xF3)d$([char]0x17A), $([char]0x65E5)$([char]0x672C)"

function Test-Word([string]$Word) { return $words -contains $Word }
function Send($What) { [Console]::Out.WriteLine('@mkw ' + ($What | ConvertTo-Json -Compress -Depth 8)) }
function Say([string]$Text) { [Console]::Out.WriteLine($Text) }
function Wait-Moment { if ($delay -gt 0) { Start-Sleep -Milliseconds $delay } }
function Stop-Job([string]$Id, [string]$Title, [string]$Hint, [string]$Action) {
    # Like window.ps1: without a game there is none that is all right.
    Send @{ event = 'failed'; id = $Id; title = $Title; hint = $Hint; action = $Action; game_ok = ($known.editions.Count -gt 0 -and !(Test-Word 'game-broken')) }
    exit 1
}

# What was "installed" so far: tools, and the version of each edition.
$known = @{ tools = @(); editions = @{}; previous = @{}; updated = $false; ownGame = $false }
if (Test-Path -LiteralPath $memory) {
    $read = Get-Content -LiteralPath $memory -Raw -Encoding UTF8 | ConvertFrom-Json
    $known.tools = @($read.tools); $known.updated = [bool]$read.updated; $known.ownGame = [bool]$read.ownGame
    foreach ($p in $read.editions.PSObject.Properties) { $known.editions[$p.Name] = $p.Value }
    foreach ($p in $read.previous.PSObject.Properties) { $known.previous[$p.Name] = $p.Value }
}
elseif (Test-Word 'installed') {
    $known.tools = @('git', 'dotnet', 'python'); $known.editions = @{ base = '1.3'; rr = '1.3'; if = '1.2.1' }; $known.previous = @{ base = '1.2.1' }
}
function Save-Known { [IO.File]::WriteAllText($memory, ($known | ConvertTo-Json -Depth 5), (New-Object Text.UTF8Encoding $false)) }
$version = if ($known.updated) { '1.3.1' } else { '1.3' }
$o = if ($Options) { Get-Content -LiteralPath $Options -Raw -Encoding UTF8 | ConvertFrom-Json } else { $null }

$editions = @(
    @('base', 'MKW100', 10240, 'play', 'WiiCompiled.exe'), @('rr', 'Retro Rewind', 160, 'play-rr', 'RetroRewind.exe'),
    @('if', 'Item Fever', 255, 'play-if', 'ItemFever.exe'), @('rrif', 'Retro Rewind + Item Fever', 160, 'play-rr-if', 'RetroRewindItemFever.exe'),
    @('ss8', '8 players on one screen', 255, 'play-ss8', 'SplitScreen8.exe'), @('gecko', 'Gecko codes', 160, 'play-gecko', 'GeckoCodes.exe'))

function Send-State {
    if (Test-Word 'bad-state') { Say '@mkw {"event":"state","version":'; return }
    $games = Join-Path (Split-Path -Parent $memory) 'mkw100-fake-games'
    $list = foreach ($e in $editions) {
        $has = $known.editions.ContainsKey($e[0])
        $stage = Join-Path $games $e[3]
        if ($has -and !(Test-Path -LiteralPath (Join-Path $stage $e[4]))) {
            [void](New-Item -ItemType Directory -Force $stage); [IO.File]::WriteAllText((Join-Path $stage $e[4]), 'not a game')
        }
        $source = @{ folder = $null; version = $null; known = $true; problem = $null }
        if ($e[0] -eq 'rr' -and !(Test-Word 'no-folder')) { $source.folder = "D:\Games\$accents\RetroRewind6"; $source.version = '6.14.3' }
        @{ id = $e[0]; title = $e[1]; racers = $e[2]; installed = $has; version = $known.editions[$e[0]]; current = ($has -and $known.editions[$e[0]] -eq $version)
            kept = ($has -and $e[0] -ne 'if')
            stage = $stage; exe = $e[4]; source = $source; first_start = ($has -and $known.editions[$e[0]] -eq $version -and !(Test-Word 'installed')) }
    }
    $wii = @{ found = $true; path = 'D:\Games\WiiCompiled'; problem = $null }
    if (Test-Word 'no-wii') { $wii = @{ found = $false; path = $null; problem = $null } }
    if (Test-Word 'half-wii') { $wii.problem = 'Your WiiCompiled is not complete.' }
    if (Test-Word 'newer-wii') { $wii.problem = 'Your WiiCompiled is newer than this MKW100.' }
    $disc = @{ ok = !(Test-Word 'no-wii') -and !(Test-Word 'half-wii'); problem = $null }
    if ($known.ownGame) { $disc = @{ ok = $true; problem = $null; own = $true } }
    elseif (Test-Word 'wrong-disc') { $disc = @{ ok = $false; problem = 'Your disc is the American version. MKW100 needs the European one (PAL, RMCP01).' } }
    $crash = $null
    foreach ($word in @($words | Where-Object { $_ -match '^crash(:|$)' })) {
        $said = switch (($word -split ':')[1]) {
            'graphics' { 'The graphics card stopped answering.', "Start the game again. If that does not help, install the newest driver of your graphics card, and don't overclock it." }
            'game-files' { "The game can't find the files of your Mario Kart Wii disc.", 'x' }
            'settings' { "There is a mistake in the game's settings file.", 'x' }
            'saves' { "The game can't open the folder with your saves.", 'x' }
            'save-settings' { 'A small file beside your saves is damaged: setting.txt.', 'x' }
            default { '', 'Start it again.' }
        }
        $crash = @{ id = 'base/run-1'; edition = 'base'; at = (Get-Date).ToString('yyyy-MM-ddTHH:mm:ss'); kind = "$(($word -split ':')[1])"; happened = $said[0]; advice = $said[1] }
    }
    Send @{
        crash = $crash
        event = 'state'; version = $version; repo = (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)); is_git = $true; branch = 'main'; wiicompiled = $wii; disc = $disc
        tools = @{ git = @{ ok = ($known.tools -contains 'git'); path = $null }; dotnet = @{ ok = ($known.tools -contains 'dotnet'); version = $null }
            python = @{ ok = (($known.tools -contains 'python') -and !(Test-Word 'no-python')) }; winget = @{ ok = $true } }
        disk = @{ free_gb = $(if (Test-Word 'full-disk') { 2.4 } else { 84.3 }); need_gb = 5; ok = !(Test-Word 'full-disk') }
        cpu_ok = $true; smart_app_control = $null; editions = @($list); saved_races = $(if (Test-Word 'saved-race') { 1 } else { 0 }); game_running = $false
        previous = @(foreach ($p in $known.previous.Keys) { @{ edition = $p; version = $known.previous[$p] } }); install_minutes = 20
    }
}

# The long jobs: steps, progress, text in between, and the trouble that was asked for.
function Invoke-LongJob([string[]]$Steps, [scriptblock]$End) {
    Send @{ event = 'steps'; steps = @($Steps | ForEach-Object { @{ id = $_.Split('|')[0]; title = $_.Split('|')[1] } }) }
    if (Test-Word 'broken') {
        Say '@mkw'; Say '@mkw {"event":"progress","fraction":'; Say '@mkw [1,2,3]'; Say '@mkw {"event":"nobody knows this one"}'; Say '@mkw {"event":"step","id":"not a step"}'
        Say '@mkw {"event":"progress","fraction":"a lot","text":null}'; Say '@mkw {"event":"progress","fraction":7}x'; Say ' @mkw {"event":"failed","title":"not at the start of the line"}'
    }
    $n = 0
    foreach ($step in $Steps) {
        Send @{ event = 'step'; id = $step.Split('|')[0] }
        Say "[fake] Starting $($step.Split('|')[0]) in $accents"
        [Console]::Error.WriteLine("[fake] a line of the error output: $accents")
        for ($i = 1; $i -le 4; $i++) {
            $part = ($n + $i / 4) / $Steps.Count
            Send @{ event = 'progress'; fraction = [Math]::Round($part, 3); text = "$($step.Split('|')[1]): file $($i * 460) of 1,840"; seconds_left = [int]((1 - $part) * 600) }
            Wait-Moment
        }
        $n++
        if ((Test-Word 'hang-copy') -and $n -eq $Steps.Count) {
            $known.editions['base'] = $null; Save-Known
            Send @{ event = 'progress'; fraction = $null; text = 'Copying to the play folder'; seconds_left = $null }
            Start-Sleep -Seconds 600
        }
        if ($n -eq 2) {
            if (Test-Word 'broken') { Send @{ event = 'progress'; fraction = 0.01; text = 'The bar must not go back'; seconds_left = $null } }
            if (Test-Word 'flood') { $many = New-Object Text.StringBuilder; foreach ($line in 1..20000) { [void]$many.Append("line $line of very many`n") }; [Console]::Out.Write($many.ToString()) }
            if (Test-Word 'silent') { Say 'Something is wrong here.'; exit 1 }
            if (Test-Word 'called-wrongly') { exit 2 }
            if (Test-Word 'hang') {
                # Ten minutes at most, so that nothing stays behind when a test itself fails.
                $child = Start-Process powershell.exe -ArgumentList '-NoProfile', '-Command', 'Start-Sleep -Seconds 600' -NoNewWindow -PassThru
                Say "[fake] hanging: $PID $($child.Id)"
                Start-Sleep -Seconds 600
            }
            $fail = @($words | Where-Object { $_ -like 'fail:*' } | ForEach-Object { $_.Substring(5) })
            if ($fail.Count -gt 0) { Stop-WithAction $fail[0] }
        }
    }
    & $End
    Send @{ event = 'done'; text = 'Done.'; note = $(if (Test-Word 'note') { 'It has your saves again.' } else { '' }) }
    if (Test-Word 'late') {
        Send @{ event = 'progress'; fraction = 0.2; text = 'too late' }
        Send @{ event = 'failed'; id = 'late'; title = 'Too late to fail'; hint = ''; action = 'retry'; game_ok = $false }
    }
    exit 0
}

function Stop-WithAction([string]$Action) {
    switch ($Action) {
        'retry' { Stop-Job 'file-held' 'Another program is holding a file, probably your virus scanner.' 'Wait a moment and try again. It does not start from zero.' $Action }
        'choose_wiicompiled' { Stop-Job 'wii-moved' 'WiiCompiled is not in its folder any more.' 'Show MKW100 where it is now.' $Action }
        'get_wiicompiled' { Stop-Job 'wii-old' 'Your WiiCompiled is too old or not complete.' 'Install it again with Wheel Wizard, then come back.' $Action }
        'install_tools' { Stop-Job 'dotnet' 'A free Microsoft program (.NET) is missing.' 'MKW100 can install it for you.' $Action }
        'close_game' { Stop-Job 'game-running' 'The game is still running.' 'Close the game, then try again.' $Action }
        'free_space' { Stop-Job 'disk-full' 'You need 5 GB free on drive D, you have 2.' 'Make room on it, then try again.' $Action }
        'choose_mod' { Stop-Job 'mod-folder' 'The Retro Rewind folder is not complete.' 'Choose the folder RetroRewind6 that has Binaries in it.' $Action }
        'choose_game' { Stop-Job 'wrong-disc' 'Your disc is the American version. MKW100 needs the European one (PAL, RMCP01).' 'Choose the file of your European game here.' $Action }
        'update' { Stop-Job 'wii-newer' 'Your WiiCompiled is newer than this MKW100.' 'Update MKW100.' $Action }
        'previous' { Stop-Job 'copy' 'The new game was built but not copied completely.' 'Go back to the version you had, or try again later.' $Action }
        'download_again' { Stop-Job 'zip' "This folder can't update itself." 'It came from a ZIP file. Download MKW100 again with this window.' $Action }
        default { Stop-Job 'nothing' 'This PC''s processor can''t run MKW100.' 'It needs AVX2. Intel Core processors have that since 2013 and AMD processors since 2015, but many newer Pentium and Celeron models do not.' 'none' }
    }
}

switch ($Job) {
    'state' { Send-State }
    'check-folder' {
        $answer = @{ event = 'state'; kind = $o.kind; ok = $true; folder = $o.folder; version = '6.14.3'; known = $true; problem = $null }
        if ($o.kind -eq 'if') { $answer.version = '1.1.2' }
        if (Test-Word 'wrong-folder') { $answer.ok = $false; $answer.problem = 'That is an Item Fever folder, not WiiCompiled.' }
        if ((Test-Word 'foreign-wii') -and $o.kind -eq 'wiicompiled') { $answer.ok = $false; $answer.problem = 'Your disc is the American version.'; $answer.wrong_disc = $true }
        if (Test-Word 'unknown-version') { $answer.known = $false; $answer.version = '9.9'; $answer.problem = 'This Retro Rewind is a version MKW100 does not know. Races stay at 12 racers.' }
        Send $answer
    }
    'game-file' {
        if ($o.PSObject.Properties['clean']) { Add-Content -LiteralPath (Join-Path (Split-Path -Parent $memory) 'cleaned.txt') 'x'; Send @{ event = 'state' }; exit 0 }
        Say "[fake] options: $($o | ConvertTo-Json -Compress -Depth 5)"
        if ($o.wiicompiled -like '*broken*') { Stop-Job 'wiicompiled-incomplete' 'Your WiiCompiled is not complete.' 'Install WiiCompiled again with Wheel Wizard.' 'get_wiicompiled' }
        if ($o.game -like '*wrong*') { Stop-Job 'wrong-game' 'This file is the American version. MKW100 needs the European one (PAL, RMCP01).' 'Choose the file of your European Mario Kart Wii.' 'choose_game' }
        Invoke-LongJob @('check|Check your game file', 'files|Unpack your game', 'finish|Check what was unpacked') { $known.ownGame = $true; Save-Known }
    }
    'tools' {
        Invoke-LongJob @($o.install | ForEach-Object { "$_|Install $(@{ git = 'Git'; dotnet = '.NET'; python = 'Python' }[$_])" }) { $known.tools = @($known.tools) + @($o.install); Save-Known }
    }
    'install' {
        $steps = @('check|Check your game files', 'get|Download MKW100', 'translate|Translate the game', 'prepare|Prepare the build')
        foreach ($id in $o.editions) { $steps += "build-$id|Build $(@($editions | Where-Object { $_[0] -eq $id })[0][1])" }
        Say "[fake] options: $($o | ConvertTo-Json -Compress -Depth 5)"
        Invoke-LongJob ($steps + 'copy|Copy to the play folder') { $known.editions['base'] = $version; foreach ($id in $o.editions) { $known.editions[$id] = $version }; Save-Known }
    }
    'check-update' {
        Wait-Moment
        if (Test-Word 'offline') { Send @{ event = 'state'; available = $false; current = $version; newest = $null; notes = @(); saved_race = $false; problem = 'GitHub could not be reached. Check that you are online.' } }
        else {
            Send @{ event = 'state'; available = ((Test-Word 'update') -and !$known.updated); current = $version; newest = '1.3.1'; saved_race = (Test-Word 'saved-race'); problem = $null
                notes = @('Big races are faster', "Shortcuts with $accents in their name work", 'The window remembers its size') }
        }
    }
    'update' {
        Say "[fake] options: $($o | ConvertTo-Json -Compress -Depth 5)"
        Invoke-LongJob (@('save|Copy settings and saves', 'get|Download the new version') + @($o.editions | ForEach-Object { "build-$_|Build $_" }) + 'copy|Copy to the play folder') {
            $known.updated = $known.updated -or (Test-Word 'update'); $new = if ($known.updated) { '1.3.1' } else { '1.3' }
            foreach ($id in $o.editions) { $known.previous[$id] = $known.editions[$id]; $known.editions[$id] = $new }; Save-Known
        }
    }
    'previous' {
        Invoke-LongJob @('check|Look at the version before', 'swap|Change the version') {
            $now = $known.editions[$o.edition]; $known.editions[$o.edition] = $known.previous[$o.edition]; $known.previous[$o.edition] = $now; Save-Known
        }
    }
    'report' { Send @{ event = 'state'; text = "MKW100 $version, made up`r`nA report with $accents"; file = $null } }
    'open' {
        $folder = Join-Path (Split-Path -Parent $memory) "mkw100-fake-games\$($o.what)"
        $none = Test-Word 'no-folder'
        if (!$none) { [void](New-Item -ItemType Directory -Force $folder) }
        Send @{ event = 'state'; what = $o.what; edition = $o.edition; path = $(if ($none) { $null } else { $folder }); problem = $(if ($none) { "There are no $($o.what) yet." } else { $null }) }
    }
    default { Say "Unknown job: $Job"; exit 2 }
}
exit 0      # a job that only answers ends with its state event
