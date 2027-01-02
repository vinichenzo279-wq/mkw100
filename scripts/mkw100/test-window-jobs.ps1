# Tests window.ps1, the jobs of the MKW100 window, with made-up folders, small git repositories and stand-in programs:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\mkw100\test-window-jobs.ps1 -Work G:\tmp\window-jobs-test
# No game, no build, no network, no window; about three minutes. The folder must not exist yet; delete it afterwards.
# -Only "update" runs the parts with that word in their name.
param([Parameter(Mandatory)][string]$Work, [string]$Only = '')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if (Test-Path -LiteralPath $Work) { throw "Choose a folder that does not exist yet: $Work" }
$Work = (New-Item -ItemType Directory $Work).FullName
$script:failed = 0
function Check([bool]$Good, [string]$What, [string]$Seen = '') {
    if ($Good) { Write-Host "ok    $What" } else { Write-Host "FAIL  $What$(if ($Seen) { "`n      $Seen" })" -ForegroundColor Red; $script:failed++ }
}
. (Join-Path $PSScriptRoot 'window-test-folders.ps1')

# --- calling the jobs, as the window does it --------------------------------------------------------

$OptionsFile = Join-Path $Work "options $Accent.json"
function Start-Job-Process([string]$Repo, [string]$Job, $Asked = $null, [string[]]$Path = @($Tools, $GitFolder), [string]$AppData = $NoTools) {
    $info = New-Object Diagnostics.ProcessStartInfo (Join-Path $PSHOME 'powershell.exe')
    $info.Arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$Repo\scripts\mkw100\window.ps1`" -Job $Job"
    if ($null -ne $Asked) { [IO.File]::WriteAllText($OptionsFile, $(if ($Asked -is [string]) { $Asked } else { ConvertTo-Json $Asked -Depth 5 }), $Utf8); $info.Arguments += " -Options `"$OptionsFile`"" }
    $info.UseShellExecute = $false; $info.CreateNoWindow = $true; $info.RedirectStandardInput = $info.RedirectStandardOutput = $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = $info.StandardErrorEncoding = $Utf8
    $info.EnvironmentVariables['MKW100_WINDOW_TEST'] = $Path -join ';'
    $info.EnvironmentVariables['APPDATA'] = $info.EnvironmentVariables['LOCALAPPDATA'] = $AppData
    $process = [Diagnostics.Process]::Start($info)
    $process.StandardInput.Close()
    return $process
}
# Gives @{ code; events; log; errors; seconds }, and checks what has to be right for every job.
function Invoke-Job([string]$Repo, [string]$Job, $Asked = $null, [string[]]$Path = @($Tools, $GitFolder), [string]$AppData = $NoTools) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $process = Start-Job-Process $Repo $Job $Asked $Path $AppData
    $errors = $process.StandardError.ReadToEndAsync()
    $text = $process.StandardOutput.ReadToEndAsync()
    $process.WaitForExit()
    $seconds = $clock.Elapsed.TotalSeconds
    $ended = [DateTime]::UtcNow     # not later: a helper left behind holds the output open, and the next line waits for its end
    $lines = $text.Result -split "`r?`n"
    $ran = @{ code = $process.ExitCode; errors = $errors.Result; seconds = $seconds; ended = $ended; log = @($lines | Where-Object { !$_.StartsWith('@mkw ') }) -join "`n"; events = @() }
    $process.Dispose()
    try { $ran.events = @($lines | Where-Object { $_.StartsWith('@mkw ') } | ForEach-Object { $_.Substring(5) | ConvertFrom-Json }) } catch { Check $false "$Job prints events that can be read" $_ }
    $bar = @($ran.events | Where-Object { $_.event -eq 'progress' } | ForEach-Object { [double]$_.fraction })
    for ($i = 1; $i -lt $bar.Count; ++$i) { if ($bar[$i] -lt $bar[$i - 1]) { Check $false "$Job`: the bar never goes back" "$($bar[$i - 1]) then $($bar[$i])"; break } }
    $ids = @($ran.events | Where-Object { $_.event -eq 'steps' } | ForEach-Object { $_.steps } | ForEach-Object { $_.id })
    $seen = @($ran.events | Where-Object { $_.event -eq 'step' } | ForEach-Object { $_.id })
    $order = @($seen | ForEach-Object { [Array]::IndexOf($ids, $_) })
    if ($order.Count -gt 0 -and ($order -contains -1 -or ($order -join ' ') -ne (($order | Sort-Object -Unique) -join ' '))) { Check $false "$Job`: steps are announced and in order" "$($ids -join ',') / $($seen -join ',')" }
    $failures = @($ran.events | Where-Object { $_.event -eq 'failed' })
    if (($ran.code -eq 1) -ne ($failures.Count -eq 1)) { Check $false "$Job`: code 1 and a failed event belong together" "code $($ran.code)`n$($ran.log)`n$($ran.errors)" }
    return $ran
}
function Get-Event($Ran, [string]$Name) { return @($Ran.events | Where-Object { $_.event -eq $Name }) | Select-Object -Last 1 }
function Show-Ran($Ran) { return "code $($Ran.code); $(@($Ran.events | Select-Object -Last 2 | ForEach-Object { ConvertTo-Json $_ -Compress -Depth 5 }) -join ' ')`n$($Ran.log)`n$($Ran.errors)" }
function Check-Failed($Ran, [string]$Id, [string]$Action, [string]$Title, [string]$What) {
    $failure = Get-Event $Ran 'failed'
    Check ($Ran.code -eq 1 -and $failure -and $failure.id -eq $Id -and $failure.action -eq $Action -and $failure.title -match $Title -and $failure.hint) $What (Show-Ran $Ran)
}
function Get-Calls([string]$Repo) { $file = Join-Path $Repo 'build-logs\calls.txt'; if (Test-Path -LiteralPath $file) { $text = (Get-Text $file).Trim() -split "`n"; [IO.File]::Delete($file); return $text } }
# The play folders, and what is in the MyStuff of each: "-" nothing, "none" there is no such folder.
function Get-MyFiles([string]$Repo) {
    return @(Get-ChildItem -LiteralPath $Repo -Directory -Filter 'play*' | Sort-Object Name | ForEach-Object {
        $mine = Join-Path $_.FullName 'MyStuff'
        $has = if (!(Test-Path -LiteralPath $mine -PathType Container)) { 'none' } else { @(Get-ChildItem -LiteralPath $mine -Recurse -File | Sort-Object Name | ForEach-Object { "$($_.Name)=$(Get-Text $_.FullName)" }) -join ' ' }
        "$($_.Name): $(if ($has) { $has } else { '-' })" }) -join ', '
}
function Get-Options([string]$Repo) { return Get-Text (Join-Path $Repo 'install-options.json') | ConvertFrom-Json }
function Part([string]$Name, [scriptblock]$Do) { if (!$Only -or $Name -match $Only) { Write-Host "`n$Name"; $clock = [Diagnostics.Stopwatch]::StartNew(); & $Do; Write-Host "      ($([int]$clock.Elapsed.TotalSeconds) s)" } }

$Home1 = Join-Path $Work "MKW [1] J${Accent}rg"
New-Repo $Home1
$Wii = Join-Path $Work "Wii [2] ${Accent}"
New-Wii $Wii
$Roaming = Join-Path $Work 'roaming'
$InRoaming = Join-Path $Roaming 'CT-MKWII\Recomp\Install'

Part 'calls and the state of a new folder' {
    foreach ($wrong in @(@('nothing', $null), @('State', $null), @('install', '{ "editions": '), @('install', '{ "editions": ["mario"] }'), @('check-folder', '{ "kind": "x", "folder": "C:\\" }'), @('open', '{}'), @('tools', '{}'))) {
        $ran = Invoke-Job $Home1 $wrong[0] $wrong[1]
        Check ($ran.code -eq 2 -and $ran.events.Count -eq 0) "called wrongly: $($wrong[0]) $($wrong[1])" (Show-Ran $ran)
    }
    $ran = Invoke-Job $Home1 'state' $null @($NoTools)
    $state = Get-Event $ran 'state'
    Check ($ran.code -eq 0 -and $ran.errors -eq '' -and $state.version -eq '1.3.0' -and $state.repo -eq $Home1 -and !$state.is_git -and $null -eq $state.branch) 'state: version and folder, with accents and brackets' (Show-Ran $ran)
    Check (!$state.wiicompiled.found -and $null -eq $state.wiicompiled.path -and $state.wiicompiled.problem -and !$state.disc.ok) 'state: no WiiCompiled'
    Check (!$state.tools.git.ok -and !$state.tools.dotnet.ok -and !$state.tools.python.ok -and !$state.tools.winget.ok) 'state: no programs'
    Check (($state.editions | ForEach-Object { $_.id }) -join ' ' -eq 'base rr if rrif ss8 gecko' -and @($state.editions | Where-Object { $_.installed -or $_.current -or $_.first_start }).Count -eq 0) 'state: six versions, none installed'
    Check ($state.disk.need_gb -eq 3 -and $state.disk.free_gb -gt 0 -and $state.saved_races -eq 0 -and !$state.game_running -and @($state.previous).Count -eq 0 -and $state.install_minutes -gt 0) 'state: the rest'
    Check (@(Get-ChildItem -LiteralPath $Home1 -Force | Where-Object { $_.Name -in 'build-logs', 'install-options.json', 'play' }).Count -eq 0) 'state changes nothing'
    $ran = Invoke-Job $Home1 'report' $null @($NoTools)
    Check ($ran.code -eq 0 -and (Get-Event $ran 'state').text -match 'Installed: nothing yet') 'report before anything is installed' (Show-Ran $ran)
}

Part 'check-folder' {
    $look = { param($Kind, $Folder) Get-Event (Invoke-Job $Home1 'check-folder' @{ kind = $Kind; folder = $Folder }) 'state' }
    $found = & $look 'wiicompiled' "$Wii\"
    Check ($found.ok -and $found.known -and $found.folder -eq $Wii -and $null -eq $found.problem) 'WiiCompiled, with a \ at the end' ($found | ConvertTo-Json)
    $found = & $look 'wiicompiled' (Join-Path $Mods 'IF')
    Check (!$found.ok -and $found.problem -eq 'That is an Item Fever folder, not WiiCompiled.') 'Item Fever instead of WiiCompiled' $found.problem
    $found = & $look 'rr' $Wii
    Check (!$found.ok -and $found.problem -eq 'That is a WiiCompiled folder, not Retro Rewind.') 'WiiCompiled instead of Retro Rewind' $found.problem
    $found = & $look 'rr' $Mods
    Check ($found.ok -and $found.known -and $found.version -eq '6.14.3' -and $found.folder -eq (Join-Path $Mods 'RetroRewind6')) 'Retro Rewind, from the folder above it' ($found | ConvertTo-Json)
    $found = & $look 'rr' (Join-Path $Mods 'new')
    Check ($found.ok -and !$found.known -and $found.version -eq '6.99.0' -and $found.problem -match '12 racers') 'an unknown Retro Rewind' ($found | ConvertTo-Json)
    $found = & $look 'rr' (Join-Path $Mods 'IF\ItemFever')
    Check (!$found.ok -and $found.problem -eq 'That is an Item Fever folder, not Retro Rewind.') 'Item Fever instead of Retro Rewind' $found.problem
    $found = & $look 'if' (Join-Path $Mods 'IF\ItemFever')
    Check ($found.ok -and $found.known -and $found.version -eq '1.1.2') 'Item Fever, its inner folder' ($found | ConvertTo-Json)
    $found = & $look 'ss8' (Join-Path $Mods 'mkwii-8p-splitscreen-1.2.0')
    Check ($found.ok -and $found.version -eq '1.2.0') '8P Splitscreen' ($found | ConvertTo-Json)
    $found = & $look 'if' (Join-Path $Work 'nowhere')
    Check (!$found.ok -and $found.problem -eq 'There is no such folder.') 'no such folder' $found.problem
    New-Wii (Join-Path $Work 'usa') 'RMCE01'; New-Wii (Join-Path $Work 'newer') 'RMCP01' '3.5.1'; New-Wii (Join-Path $Work 'older') 'RMCP01' '3.2.0'; New-Wii (Join-Path $Work 'changed') 'RMCP01' '3.4.0' ([string][char]0 * 300)
    foreach ($one in @(@('usa', 'American.*European'), @('newer', 'newer than this MKW100'), @('older', 'too old'), @('changed', 'changed by a mod'))) {
        $found = & $look 'wiicompiled' (Join-Path $Work $one[0])
        Check (!$found.ok -and $found.problem -match $one[1]) "WiiCompiled, $($one[0])" $found.problem
    }
}

Part 'install' {
    $rr = Join-Path $Mods 'RetroRewind6'; $if = Join-Path $Mods 'IF\ItemFever'
    $wish = @{ wiicompiled = $Wii; editions = @('if', 'base', 'rr'); folders = @{ rr = $rr; if = (Join-Path $Mods 'IF'); ss8 = $null; gecko = $null } }
    # Item Fever, the second one, stops.
    Put (Join-Path $Home1 'plan.json') '{ "throw": "made up", "at": "ItemFever" }'
    $ran = Invoke-Job $Home1 'install' $wish
    Check-Failed $ran 'unknown' 'retry' 'installation stopped' 'the second version stops'
    Check ((Get-Event $ran 'failed').hint -match 'made up' -and (Get-Event $ran 'failed').game_ok) '... with the last reason, and the first one can be played'
    Check ((@(Get-Event $ran 'steps').steps | ForEach-Object { $_.id }) -join ' ' -eq 'check translate prepare build copy build-if') 'steps of an installation'
    $calls = @(Get-Calls $Home1)
    Check ($calls.Count -eq 2 -and $calls[0] -eq "InstallRoot=$Wii; NoGeckoCodes; NoItemFever; NoItemFeverItems; NoSplitScreen8; RetroRewind=$rr" -and $calls[1] -eq "InstallRoot=$Wii; ItemFever=$if; NoGeckoCodes; NoItemFeverItems; NoRetroRewind; NoSplitScreen8") 'the installer is asked once for each mod' ($calls -join "`n")
    $texts = @($ran.events | Where-Object { $_.event -eq 'progress' } | ForEach-Object { $_.text })
    Check (@($texts | Where-Object { $_ -match '^Building the game: file (460|920|1,380|1,840) of 1,840$' }).Count -ge 2) 'progress names the files that are built' ($texts -join '; ')
    Check (@($texts | Where-Object { $_ -match 'of (17|1,?900)$' -and $_ -notmatch 'of 1,900' }).Count -eq 0) '... not the ones of a library inside'
    # Again: only what is missing.
    [IO.File]::Delete((Join-Path $Home1 'plan.json'))
    $ran = Invoke-Job $Home1 'install' $wish
    Check ($ran.code -eq 0 -and (Get-Event $ran 'done').text -eq 'MKW100, Retro Rewind and Item Fever 1.3.0 are ready.' -and @($ran.events | Where-Object { $_.event -eq 'progress' })[-1].fraction -eq 1) 'again: done' (Show-Ran $ran)
    $calls = @(Get-Calls $Home1)
    Check ($calls.Count -eq 1 -and $calls[0] -match '; ItemFever=') '... and only Item Fever was built' ($calls -join "`n")
    Check ((Get-MyFiles $Home1) -eq 'play: -, play-if: -, play-rr: -') '... and each version has an empty MyStuff' (Get-MyFiles $Home1)
    $options = Get-Options $Home1
    Check ((@($options.Editions) -join ' ') -eq 'base rr if' -and $options.Folders.rr -eq $rr -and $options.InstallRoot -eq $Wii -and $options.Built.if.if -eq (Get-Sha 'if') -and $options.Built.rr.rr -eq (Get-Sha 'rr')) 'the choice is remembered' ($options | ConvertTo-Json -Depth 5)
    $bytes = [IO.File]::ReadAllBytes((Join-Path $Home1 'install-options.json'))
    Check ($bytes[0] -eq 0xEF) '... in a file Windows PowerShell reads with accents'
    # What a build that was stopped has filled is not asked for again.
    $big = Join-Path $Home1 'native-build-win\a b\x.obj'
    Put $big ''; $file = [IO.File]::OpenWrite($big); $file.SetLength(400MB); $file.Close()
    Check ((Get-Event (Invoke-Job $Home1 'state') 'state').disk.need_gb -eq 2.6) 'state: less room is needed after a stopped build'
    [IO.Directory]::Delete((Join-Path $Home1 'native-build-win'), $true)

    Put (Join-Path $Home1 'play\UserData\SaveStates\race.mkwstate') 'race'
    Put (Join-Path $Home1 'play-rr\UserData\Cache\pipeline_cache.db') 'x'
    $ran = Invoke-Job $Home1 'state'
    $state = Get-Event $ran 'state'
    $base, $retro, $fever = $state.editions[0..2]
    Check ($state.wiicompiled.found -and $state.wiicompiled.path -eq $Wii -and $null -eq $state.wiicompiled.problem -and $state.disc.ok) 'state: WiiCompiled from the saved choice' (Show-Ran $ran)
    Check ($base.installed -and $base.current -and $base.version -eq '1.3.0' -and $base.first_start -and !$retro.first_start -and $fever.current -and $fever.exe -eq 'ItemFever.exe' -and $fever.stage -eq (Join-Path $Home1 'play-if')) 'state: installed versions' ($state.editions | ConvertTo-Json)
    Check ($retro.source.folder -eq $rr -and $retro.source.version -eq '6.14.3' -and $retro.source.known -and $state.editions[3].source.version -eq '6.14.3 + 1.1.2') 'state: the mods they come from' ($state.editions | ConvertTo-Json)
    Check ($state.saved_races -eq 1 -and $state.tools.git.ok -and $state.tools.dotnet.version -eq '10.0.400' -and $state.tools.python.ok) 'state: saved race and programs' (Show-Ran $ran)
    Write-Host "      state took $($ran.seconds.ToString("0.00")) s"

    # One that is there is built again when it is the only one asked for, and the kept set stays.
    $ran = Invoke-Job $Home1 'install' @{ wiicompiled = $Wii; editions = @('base'); folders = @{} }
    $calls = @(Get-Calls $Home1)
    Check ($ran.code -eq 0 -and $calls.Count -eq 1 -and $calls[0] -eq "InstallRoot=$Wii; NoGeckoCodes; NoItemFever; NoItemFeverItems; NoRetroRewind; NoSplitScreen8" -and (@((Get-Options $Home1).Editions) -join ' ') -eq 'base rr if') 'only the normal game' (Show-Ran $ran)
    Check (!(Test-Path -LiteralPath (Join-Path $Home1 'play\previous'))) 'the same version built again is not "the version before"'
}

Part 'install with the rest of the mods' {
    $repo = Join-Path $Work 'rest'
    New-Repo $repo
    New-Wii $InRoaming
    Put (Join-Path $InRoaming 'install-state.json') (ConvertTo-Json @{ RetroRewindRoot = (Join-Path $Mods 'RetroRewind6') })
    $state = Get-Event (Invoke-Job $repo 'state' $null @($Tools, $GitFolder) $Roaming) 'state'
    Check ($state.wiicompiled.path -eq $InRoaming -and $state.editions[1].source.folder -eq (Join-Path $Mods 'RetroRewind6')) 'WiiCompiled and its Retro Rewind are found in the usual place' ($state.wiicompiled | ConvertTo-Json)
    $codes = Join-Path $repo 'GeckoCodes\picked\my-codes.txt'
    Put $codes 'codes'
    Put (Join-Path $repo 'plan.json') '{ "helper": true }'
    $ran = Invoke-Job $repo 'install' @{ wiicompiled = $null; editions = @('rrif', 'ss8', 'gecko'); folders = @{ if = (Join-Path $Mods 'IF'); ss8 = $Mods } } @($Tools, $GitFolder) $Roaming
    $calls = @(Get-Calls $repo)
    Check ($ran.code -eq 0 -and $calls.Count -eq 3 -and $calls[0] -match "ItemFeverItems=.*RetroRewind=" -and $calls[1] -match 'SplitScreen8=.*mkwii-8p-splitscreen-1\.2\.0$' -and $calls[2] -match 'GeckoCodes=.*my-codes\.txt') 'Retro Rewind + Item Fever, 8 players, Gecko codes' ((Show-Ran $ran) + ($calls -join "`n"))
    Check (@(Get-ChildItem -LiteralPath $repo -Directory -Filter 'play*').Count -eq 4) '... each in its own folder'
    # From the start of the last one on: how long the builds before it take says more about the PC.
    $after = ($ran.ended - (Get-Item -LiteralPath (Join-Path $repo 'build-logs\helper.txt')).LastWriteTimeUtc).TotalSeconds
    Check ($after -lt 20) 'a helper that stays behind is not waited for' "$after s of its 25; $($ran.seconds) s in all"
    $ran = Invoke-Job $repo 'install' @{ wiicompiled = $null; editions = @('rrif'); folders = @{ rr = (Join-Path $Mods 'new\RetroRewind6') } } @($Tools, $GitFolder) $Roaming
    Check-Failed $ran 'mod-versions' 'choose_mod' 'This Retro Rewind is a version MKW100 does not know' 'a Retro Rewind that does not go with Item Fever'
    # The mod got a new version since: what was built from the old one is not current.
    Put $codes 'other codes'
    $state = Get-Event (Invoke-Job $repo 'state' $null @($Tools, $GitFolder) $Roaming) 'state'
    Check ($state.editions[5].installed -and !$state.editions[5].current -and $state.editions[4].current) 'other Gecko codes than the built ones' ($state.editions | ConvertTo-Json)
}

Part 'the European game from a file' {
    $repo = Join-Path $Work "own [3] it's $Accent"
    New-Repo $repo
    $us = Join-Path $Work "us wii [8] $Accent"
    New-Wii $us 'RMCE01' '3.4.0' 'american'
    $tool = Join-Path $us 'Toolkit'
    New-Program $tool 'nodtool'
    $info = Join-Path $tool 'nodtool.info.out'
    $says = { param($Id, $Revision = 0) "$([char]27)[32m INFO$([char]27)[0m Loading x`nFormat: WBFS`n`nTitle: MarioKartWii`nGame ID: $Id`nDisc 1, Revision $Revision`n`nPartition 1`n`tGame ID: _INSZZ (0001000000494E53)`n" }
    $disc = Join-Path $Work 'a disc'
    foreach ($one in @(@('sys\boot.bin', ('RMCP01' + [char]0 + [char]0)), @('sys\fst.bin', 'list'), @('sys\main.dol', 'dol'), @('files\rel\StaticR.rel', 'rel'), @('files\a.szs', 'file'))) { Put (Join-Path $disc $one[0]) $one[1] }
    Put (Join-Path $tool 'nodtool.extract.tree') $disc
    $game = Join-Path $Work "My games\it's [PAL] $Accent.wbfs"
    Put $game 'a disc'
    $take = { param($Of = $game) Invoke-Job $repo 'game-file' @{ game = $Of; wiicompiled = $us } }
    $own = Join-Path $repo 'game-files'
    $data = Join-Path $own 'GameAssets\DATA'

    $found = Get-Event (Invoke-Job $repo 'check-folder' @{ kind = 'wiicompiled'; folder = $us }) 'state'
    Check (!$found.ok -and $found.wrong_disc -and $found.problem -match 'American') 'the folder is a good WiiCompiled with the wrong disc' ($found | ConvertTo-Json)
    Check ((Invoke-Job $repo 'game-file' @{ wiicompiled = $us }).code -eq 2) 'without a file it was called wrongly'
    Check-Failed (& $take (Join-Path $Work 'gone.iso')) 'wrong-game' 'choose_game' 'not there any more' 'the file is gone'
    foreach ($one in @(@('RMCE01', 0, 'This file is the American version'), @('RMCJ01', 0, 'This file is the Japanese version'), @('RMCK01', 0, 'This file is the Korean version'), @('RMCP02', 0, 'not the ones|needs the European|other'), @('SMNP01', 0, 'not an original Mario Kart Wii disc'), @('RMCP01', 1, 'another revision'))) {
        Put $info (& $says $one[0] $one[1])
        Check-Failed (& $take) 'wrong-game' 'choose_game' $one[2] "a file that is $($one[0]), revision $($one[1])"
    }
    Put $info "INFO Loading x`nFailed: disc format error: Unknown disc format`n"; Put (Join-Path $tool 'nodtool.info.code') '1'
    $ran = & $take
    Check-Failed $ran 'wrong-game' 'choose_game' 'can''t be read' 'no game at all'
    Check ($ran.log -match 'Unknown disc format' -and !(Test-Path -LiteralPath $own)) '... the log says why, and nothing was unpacked' (Show-Ran $ran)
    [IO.File]::Delete((Join-Path $tool 'nodtool.info.code')); Put $info (& $says 'RMCP01')
    Put (Join-Path $tool 'nodtool.extract.code') '1'
    Check-Failed (& $take) 'game-damaged' 'choose_game' 'could not be unpacked' 'a file that is damaged further in'
    [IO.File]::Delete((Join-Path $tool 'nodtool.extract.code'))
    Put (Join-Path $disc 'files\rel\StaticR.rel') 'rel of a mod'
    Check-Failed (& $take) 'wrong-game' 'choose_game' 'changed by a mod' 'a copy that a mod changed'
    Put (Join-Path $disc 'files\rel\StaticR.rel') 'rel'
    [IO.File]::Delete((Join-Path $disc 'sys\fst.bin'))
    Check-Failed (& $take) 'wrong-game' 'choose_game' 'damaged' 'a copy without its list of files'
    Put (Join-Path $disc 'sys\fst.bin') 'list'
    Check (@(Get-ChildItem -LiteralPath $own -Force).Count -eq 0 -and !(Test-Path -LiteralPath (Join-Path $repo 'Assets'))) 'nothing stays behind of what went wrong' "$(Get-ChildItem -LiteralPath $own -Recurse | Out-String)"

    # An installed game that still names the American files, one that names good ones of its own, and one on a drive that is gone.
    $drive = @('Q', 'X', 'Y', 'B' | Where-Object { !(Test-Path -LiteralPath "${_}:\") })[0]
    Put (Join-Path $repo 'play-if\UserData\Config.toml') "[paths]`r`ndvd_root = `"${drive}:/mkw100/game-files/GameAssets/DATA`"`r`n"
    $good = Join-Path $Work 'good disc'
    foreach ($one in @(@('sys\boot.bin', ('RMCP01' + [char]0 + [char]0)), @('sys\fst.bin', 'list'), @('files\a.szs', 'file'))) { Put (Join-Path $good $one[0]) $one[1] }
    Put (Join-Path $repo 'play\UserData\Config.toml') "[paths]`r`ndvd_root = `"$($us.Replace('\', '/'))/GameAssets/DATA`"`r`n[x]`r`n"
    Put (Join-Path $repo 'play-rr\UserData\Config.toml') "[paths]`r`ndvd_root = '$good'`r`n"
    $ran = & $take
    Check ($ran.code -eq 0 -and (Get-Event $ran 'done') -and (Get-Text (Join-Path $data 'files\a.szs')) -eq 'file') 'a good file is unpacked' (Show-Ran $ran)
    Check ((@(Get-ChildItem -LiteralPath $own -Force) -join ' ') -eq 'GameAssets' -and (@(Get-ChildItem -LiteralPath (Join-Path $own 'GameAssets')) -join ' ') -eq 'DATA') '... and nothing else is there'
    Check ((Get-Text (Join-Path $repo 'Assets\main.dol')) -eq 'dol' -and (Get-Text (Join-Path $repo 'Assets\StaticR.rel')) -eq 'rel') '... the build gets its two files'
    Check ((Get-Text (Join-Path $us 'GameAssets\DATA\sys\boot.bin')).StartsWith('RMCE01') -and (Get-Text (Join-Path $us 'BuildWorkspace\Assets\main.dol')) -eq 'american') '... and WiiCompiled stays as it is'
    Check ((Get-Text (Join-Path $repo 'play\UserData\Config.toml')) -eq "[paths]`r`ndvd_root = `"$($data.Replace('\', '/'))`"`r`n[x]`r`n") 'the installed game finds them' (Get-Text (Join-Path $repo 'play\UserData\Config.toml'))
    Check ((Get-Text (Join-Path $repo 'play-rr\UserData\Config.toml')) -match 'good disc') '... and one with good files of its own keeps those'
    Check ((Get-Text (Join-Path $repo 'play-if\UserData\Config.toml')) -eq "[paths]`r`ndvd_root = `"$($data.Replace('\', '/'))`"`r`n") '... also one that names a drive that is not there' (Get-Text (Join-Path $repo 'play-if\UserData\Config.toml'))
    Check ($ran.log -notmatch [regex]::Escape('My games')) 'the log does not say in which folder the file is' $ran.log
    $calls = Get-Text (Join-Path $tool 'nodtool.calls')
    Check ($calls -match [regex]::Escape("extract $game $own\new\DATA -q")) 'the tool gets both paths whole' $calls
    $state = Get-Event (Invoke-Job $repo 'state') 'state'
    Check ($state.disc.ok -and $state.disc.own -and $state.wiicompiled.path -eq $us) 'state: the right game, and the WiiCompiled it was for' ($state.disc | ConvertTo-Json)
    $found = Get-Event (Invoke-Job $repo 'check-folder' @{ kind = 'wiicompiled'; folder = $us }) 'state'
    Check ($found.ok -and !$found.wrong_disc) 'this WiiCompiled is all right now' ($found | ConvertTo-Json)
    $ran = Invoke-Job $repo 'install' @{ wiicompiled = $us; editions = @('base') }
    Check ($ran.code -eq 0) 'and the installation goes on' (Show-Ran $ran)
    [IO.File]::Delete((Join-Path $repo 'Assets\main.dol'))
    $state = Get-Event (Invoke-Job $repo 'state') 'state'
    Check ($state.disc.ok -and (Get-Text (Join-Path $repo 'Assets\main.dol')) -eq 'dol') 'a folder that came here without Assets is still the right game' ($state.disc | ConvertTo-Json)

    # Once more, with what an earlier try left; then one that is stopped in the middle.
    Put (Join-Path $own 'new\DATA\half') 'x'; Put (Join-Path $disc 'files\a.szs') 'file two'
    $ran = & $take
    Check ($ran.code -eq 0 -and (Get-Text (Join-Path $data 'files\a.szs')) -eq 'file two' -and (@(Get-ChildItem -LiteralPath $own -Force) -join ' ') -eq 'GameAssets') 'choosing again takes the place of the first' (Show-Ran $ran)
    [IO.Directory]::Move((Join-Path $own 'GameAssets'), (Join-Path $own 'old')); Put (Join-Path $own 'new\DATA\half') 'x'
    $ran = Invoke-Job $repo 'game-file' @{ clean = $true }
    Check ($ran.code -eq 0 -and (Get-Text (Join-Path $data 'files\a.szs')) -eq 'file two' -and (@(Get-ChildItem -LiteralPath $own -Force) -join ' ') -eq 'GameAssets') 'cleaning up: the earlier files are back, the half ones are gone' (Show-Ran $ran)
    # One that is newer than this MKW100 as well: the update that helps with that stops at the American game, so this must go first.
    $newer = Join-Path $Work 'us wii, newer'
    New-Wii $newer 'RMCE01' '3.6.0' 'american'
    Get-ChildItem -LiteralPath $tool -Filter 'nodtool*' | Copy-Item -Destination (Join-Path $newer 'Toolkit')
    Check ((Get-Event (Invoke-Job $repo 'check-folder' @{ kind = 'wiicompiled'; folder = $newer }) 'state').problem -match 'newer') 'a WiiCompiled that is newer than this MKW100 ...'
    $ran = Invoke-Job $repo 'game-file' @{ game = $game; wiicompiled = $newer }
    Check ($ran.code -eq 0) '... unpacks the game all the same' (Show-Ran $ran)
    [IO.File]::Delete((Join-Path $tool 'nodtool.exe'))
    Check-Failed (& $take) 'wiicompiled-incomplete' 'get_wiicompiled' 'not complete' 'a WiiCompiled without the tool'
}

Part 'install stops before the build' {
    $repo = Join-Path $Work 'stops'
    New-Repo $repo
    $try = { param($Wish, $Path) Invoke-Job $repo 'install' $Wish $(if ($Path) { $Path } else { @($Tools, $GitFolder) }) }
    Check-Failed (& $try @{ wiicompiled = $null; editions = @('base') }) 'wiicompiled-missing' 'get_wiicompiled' 'not found' 'no WiiCompiled'
    Check-Failed (& $try @{ wiicompiled = (Join-Path $Work 'gone'); editions = @('base') }) 'wiicompiled-moved' 'choose_wiicompiled' 'not where it was' 'WiiCompiled was moved'
    New-Wii (Join-Path $Work 'us') 'RMCE01'
    Check-Failed (& $try @{ wiicompiled = (Join-Path $Work 'us'); editions = @('base') }) 'wrong-disc' 'choose_game' 'American.*European' 'the American disc'
    New-Wii (Join-Path $Work 'half'); [IO.File]::Delete((Join-Path $Work 'half\Toolkit\Ninja\ninja.exe'))
    Check-Failed (& $try @{ wiicompiled = (Join-Path $Work 'half'); editions = @('base') }) 'wiicompiled-incomplete' 'get_wiicompiled' 'not complete' 'WiiCompiled without its build kit'
    $left = Join-Path $Work 'left'      # the same one, but found by itself: the text has to say where it is
    New-Wii (Join-Path $left 'CT-MKWII\Recomp\Install'); [IO.File]::Delete((Join-Path $left 'CT-MKWII\Recomp\Install\Toolkit\Ninja\ninja.exe'))
    $problem = (Get-Event (Invoke-Job $repo 'state' $null @($Tools, $GitFolder) $left) 'state').wiicompiled.problem
    Check ($problem -match 'left\\CT-MKWII\\Recomp\\Install is not complete.*another one') 'an unfinished WiiCompiled that was found by itself is named' $problem
    Put (Join-Path $repo 'install-options.json') (ConvertTo-Json @{ InstallRoot = (Join-Path $Work 'gone') })
    $problem = (Get-Event (Invoke-Job $repo 'state' $null @($Tools, $GitFolder) $left) 'state').wiicompiled.problem
    Check ($problem -match 'not where it was') 'but not when the one used until now was moved' $problem
    [IO.File]::Delete((Join-Path $repo 'install-options.json'))
    New-Wii (Join-Path $Work 'next') 'RMCP01' '3.9.0'
    Check-Failed (& $try @{ wiicompiled = (Join-Path $Work 'next'); editions = @('base') }) 'wiicompiled-newer' 'update' 'newer' 'a WiiCompiled newer than MKW100 knows'
    Check-Failed (& $try @{ wiicompiled = $Wii; editions = @('base') } @($NoTools)) 'tools-missing' 'install_tools' 'Git and the \.NET SDK are missing' 'no Git, no .NET'
    $oldTools = Join-Path $Work 'old tools'
    New-Program $oldTools 'dotnet' "6.0.100 [C:\made up\sdk]`r`n"
    Check-Failed (& $try @{ wiicompiled = $Wii; editions = @('base') } @($oldTools, $GitFolder)) 'tools-missing' 'install_tools' 'too old: it is 6\.0\.100' 'a .NET that is too old'
    New-Program $oldTools 'dotnet2'; Copy-Item -LiteralPath (Join-Path $Tools 'dotnet.out') -Destination (Join-Path $oldTools 'dotnet.out') -Force
    Check-Failed (& $try @{ wiicompiled = $Wii; editions = @('gecko'); folders = @{ gecko = $OptionsFile } } @($oldTools, $GitFolder)) 'tools-missing' 'install_tools' 'Python is missing' 'no Python for the Gecko codes'
    Check-Failed (& $try @{ wiicompiled = $Wii; editions = @('rr'); folders = @{ rr = $Wii } }) 'mod-folder' 'choose_mod' 'Retro Rewind' 'a wrong mod folder'
    Check (@(Get-Calls $repo).Count -eq 0 -and !(Test-Path -LiteralPath (Join-Path $repo 'install-options.json'))) 'none of them started a build or changed the choice'
    New-Program (Join-Path $repo 'play') 'WiiCompiled'
    Put (Join-Path $repo 'play\WiiCompiled.wait') ''
    $info = New-Object Diagnostics.ProcessStartInfo (Join-Path $repo 'play\WiiCompiled.exe')
    $info.UseShellExecute = $false; $info.CreateNoWindow = $true
    $game = [Diagnostics.Process]::Start($info)
    try {
        Check-Failed (& $try @{ wiicompiled = $Wii; editions = @('base') }) 'game-running' 'close_game' 'still running' 'the game is running'
        Check ((Get-Event (Invoke-Job $repo 'state') 'state').game_running) 'state: the game is running'
    } finally { [IO.File]::Delete((Join-Path $repo 'play\WiiCompiled.wait')); [void]$game.WaitForExit(5000) }
}

Part 'install stops in the build' {
    $repo = Join-Path $Work 'build'
    New-Repo $repo
    $try = { param($Plan) Put (Join-Path $repo 'plan.json') (ConvertTo-Json $Plan); Invoke-Job $repo 'install' @{ wiicompiled = $Wii; editions = @('base') } }
    $ran = & $try @{ step = '07_compile'; output = @("C:\Users\$env:USERNAME\x\a.cpp:12: error: made-up mistake in $Accent", 'FAILED: a.obj', '@mkw {"event":"done","text":"a trick"}') }
    Check-Failed $ran 'unknown' 'retry' '^The game could not be built\.$' 'an unknown mistake in the build'
    $failure = Get-Event $ran 'failed'
    Check ($failure.hint -match "made-up mistake in $Accent" -and $failure.hint -notmatch "Users\\$([regex]::Escape($env:USERNAME))" -and !$failure.game_ok) '... with the real reason, without the user''s name' $failure.hint
    Check (!(Get-Event $ran 'done') -and $ran.log -match ' @mkw .*a trick') '... and a line of the build is never taken for an event'
    Check-Failed (& $try @{ step = '07_compile'; output = 'LLVM ERROR: out of memory' }) 'no-memory' 'retry' 'out of memory' 'not enough memory'
    Check-Failed (& $try @{ step = '01_translator'; output = 'error NU1301: Unable to load the service index for source https://api.nuget.org/v3/index.json.' }) 'offline' 'retry' 'could not be downloaded' 'offline while the translator is built'
    Check-Failed (& $try @{ step = '05_shards'; reason = "The game files are not the ones needed. Two versions are mixed: a from b.`nNeeded: c." }) 'wrong-disc' 'choose_game' 'two different versions' 'a reason of several lines'
    $ran = Invoke-Job $repo 'report'
    Check ((Get-Event $ran 'state').text -match 'What went wrong last' -and (Get-Event $ran 'state').text -match 'Two versions are mixed') 'the report has the last failure' (Show-Ran $ran)
    # Cancelled in the middle, as the window does it: the whole tree is ended at once.
    Put (Join-Path $repo 'plan.json') '{ "hang": true }'
    $process = Start-Job-Process $repo 'install' @{ wiicompiled = $Wii; editions = @('base') }
    $drain = $process.StandardOutput.ReadToEndAsync(); $drainErrors = $process.StandardError.ReadToEndAsync()
    $mark = Join-Path $repo 'build-logs\hanging.txt'
    for ($i = 0; $i -lt 200 -and !(Test-Path -LiteralPath $mark); ++$i) { Start-Sleep -Milliseconds 100 }
    Start-Sleep -Milliseconds 300
    $there = @((Get-Text $mark) -split ' ' | ForEach-Object { [int]$_ })
    & "$env:SystemRoot\System32\taskkill.exe" /T /F /PID $process.Id | Out-Null
    [void]$process.WaitForExit(5000)
    Start-Sleep -Milliseconds 300
    Check (@(Get-Process -Id $there -ErrorAction SilentlyContinue).Count -eq 0) 'cancelled: everything has ended'
    [IO.File]::Delete((Join-Path $repo 'plan.json'))
    $ran = Invoke-Job $repo 'install' @{ wiicompiled = $null; editions = @('base') }
    Check ($ran.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $repo 'play\version.txt'))) 'the next run after that works, with the folder it remembers' (Show-Ran $ran)
    Check (!(Test-Path -LiteralPath (Join-Path $repo 'build-logs\window_failure.txt'))) 'and the old failure is forgotten'
}

Part 'tools' {
    $fresh = Join-Path $Work 'fresh'
    New-Program $fresh 'winget' "Found Git [Git.Git]`r`n"
    Put (Join-Path $fresh 'winget.copies') ((@('dotnet.exe', 'dotnet.out', 'python.exe', 'python.out') | ForEach-Object { "$(Join-Path $Tools $_)|$(Join-Path $fresh $_)" }) -join "`r`n")
    $ran = Invoke-Job $Home1 'tools' @{ install = @('git', 'dotnet', 'python') } @($fresh, $GitFolder)
    $calls = @((Get-Text (Join-Path $fresh 'winget.calls')).Trim() -split "`n")
    Check ($ran.code -eq 0 -and (Get-Event $ran 'done').text -eq 'Git, .NET SDK and Python are installed.') 'programs are installed and found without a new start' (Show-Ran $ran)
    Check ($calls.Count -eq 1 -and $calls[0] -match '--id Microsoft\.DotNet\.SDK\.10 .*--source winget .*--accept-package-agreements') '... what is there already is left alone' ($calls -join "`n")
    $broken = Join-Path $Work 'broken'
    New-Program $broken 'winget'; Put (Join-Path $broken 'winget.code') '5'
    Check-Failed (Invoke-Job $Home1 'tools' @{ install = @('python') } @($broken)) 'tool-python' 'retry' 'Python could not be installed' 'winget does not manage it'
    $ran = Invoke-Job $Home1 'tools' @{ install = @('git', 'python') } @($NoTools)
    Check-Failed $ran 'no-winget' 'none' 'winget' 'no winget'
    Check ((Get-Event $ran 'failed').hint -match 'git-scm\.com.*python\.org') '... then the hint has the pages'
}

# --- updates, with git ------------------------------------------------------------------------------

Part 'update' {
    $seed = Join-Path $Work 'seed'; $remote = Join-Path $Work 'remote.git'; $player = Join-Path $Work "player [3] $Accent"
    New-Repo $seed
    Git-In $seed @('init', '-q', '-b', 'main') | Out-Null
    Git-In $seed @('add', '-A') | Out-Null; Git-In $seed @('commit', '-q', '-m', 'one') | Out-Null
    Git-In $Work @('clone', '-q', '--bare', $seed, $remote) | Out-Null
    Git-In $seed @('remote', 'add', 'origin', $remote) | Out-Null
    Git-In $Work @('clone', '-q', '-c', 'core.autocrlf=false', $remote, $player) | Out-Null
    $push = { param($Text) Git-In $seed @('add', '-A') | Out-Null; Git-In $seed @('commit', '-q', '-m', $Text) | Out-Null; Git-In $seed @('push', '-q', 'origin', 'main') | Out-Null }
    $ran = Invoke-Job $player 'install' @{ wiicompiled = $Wii; editions = @('base', 'rr'); folders = @{ rr = $Mods } }
    Check ($ran.code -eq 0) 'installed from git' (Show-Ran $ran)
    Get-Calls $player | Out-Null
    Check ((Git-In $player @('status', '--porcelain')) -eq '') 'the window leaves no changed files in the folder'
    $state = Get-Event (Invoke-Job $player 'state') 'state'
    Check ($state.is_git -and $state.branch -eq 'main' -and $state.editions[0].current -and $state.editions[1].current) 'state: newest' ($state | ConvertTo-Json -Depth 5)
    $news = Get-Event (Invoke-Job $player 'check-update') 'state'
    Check (!$news.available -and $news.current -eq '1.3.0' -and $null -eq $news.problem) 'check-update: nothing new' ($news | ConvertTo-Json)
    $ran = Invoke-Job $player 'update' @{ editions = @('base', 'rr') }
    Check ($ran.code -eq 0 -and (Get-Event $ran 'done').text -match 'nothing to build' -and @(Get-Calls $player).Count -eq 0) 'update: nothing new, nothing built' (Show-Ran $ran)

    Put (Join-Path $seed 'README.md') 'better text'; & $push 'Words'
    $news = Get-Event (Invoke-Job $player 'check-update') 'state'
    Check (!$news.available) 'check-update: new texts are no update' ($news | ConvertTo-Json)
    # A folder from before 1.3.3 has no MyStuff yet. The player has one in play-rr already, with files in it.
    [IO.Directory]::Delete((Join-Path $player 'play\MyStuff'))
    Put (Join-Path $player 'play-rr\MyStuff\castle_course.szs') 'my track'; Put (Join-Path $player "play-rr\MyStuff\J${Accent}rg's [1]\strm\x.brstm") 'my song'
    $mine = "play: -, play-rr: castle_course.szs=my track x.brstm=my song"
    $ran = Invoke-Job $player 'check-update'
    Check ((Get-MyFiles $player) -match '^play: none') 'only looking for an update makes no MyStuff'
    $ran = Invoke-Job $player 'update' @{ editions = @('base', 'rr') }
    Check ($ran.code -eq 0 -and @(Get-Calls $player).Count -eq 0 -and (Get-Text (Join-Path $player 'README.md')) -eq 'better text') 'update: only new texts, nothing built' (Show-Ran $ran)
    Check ((Get-MyFiles $player) -eq $mine) '... the missing MyStuff is made, and the one with files in it stays as it is' (Get-MyFiles $player)
    [IO.Directory]::Delete((Join-Path $player 'play\MyStuff'))

    # A new version, whose own window.ps1 is another one: the one that is running ends its work all the same.
    Put (Join-Path $seed 'VERSION.txt') "1.3.1`n"; Put (Join-Path $seed 'runtime\game.txt') 'two'
    Put (Join-Path $seed 'scripts\mkw100\window.ps1') "'new'`n"
    & $push "Faster J${Accent}rg"
    Put (Join-Path $player 'play\UserData\SaveStates\a.mkwstate') 'race'; Put (Join-Path $player 'play\UserData\NAND\save.bin') 'save'
    $newJob = Get-Text (Join-Path $player 'scripts\mkw100\window.ps1')
    $news = Get-Event (Invoke-Job $player 'check-update') 'state'
    Check ($news.available -and $news.newest -eq '1.3.1' -and $news.current -eq '1.3.0' -and $news.saved_race -and @($news.notes) -contains "Faster J${Accent}rg") 'check-update: a new version' ($news | ConvertTo-Json)
    $ran = Invoke-Job $player 'update' @{ editions = @('base', 'rr') }
    $calls = @(Get-Calls $player)
    Check ($ran.code -eq 0 -and $calls.Count -eq 1 -and $calls[0] -match 'RetroRewind=' -and (Get-Text (Join-Path $player 'play\WiiCompiled.exe')) -eq 'playtwo' -and (Get-Text (Join-Path $player 'play-rr\RetroRewind.exe')) -eq 'play-rrtwo') 'update: both versions are new' (Show-Ran $ran)
    Check ((@(Get-Event $ran 'steps').steps | ForEach-Object { $_.id }) -join ' ' -eq 'check save download translate prepare build copy' -and @($ran.events | Where-Object { $_.event -eq 'step' }).Count -eq 7) '... all steps' (Show-Ran $ran)
    Check ((Get-Text (Join-Path $player 'play\UserData\NAND\save.bin')) -eq 'save' -and @(Get-ChildItem -LiteralPath (Join-Path $player 'play\backups') -Directory -ErrorAction SilentlyContinue).Count -eq 1) '... and the saves were copied'
    Check ((Get-Text (Join-Path $player 'scripts\mkw100\window.ps1')) -eq "'new'`n") '... and window.ps1 was replaced while it ran'
    Check ((Get-MyFiles $player) -eq $mine) '... and MyStuff as well: made where it was missing, and no file of the player is touched' (Get-MyFiles $player)
    Put (Join-Path $player 'play\MyStuff\new.szs') 'put there after the update'
    $mine = "play: new.szs=put there after the update, play-rr: castle_course.szs=my track x.brstm=my song"
    Put (Join-Path $seed 'scripts\mkw100\window.ps1') $newJob; & $push 'The window again'
    Git-In $player @('pull', '-q') | Out-Null

    $state = Get-Event (Invoke-Job $player 'state') 'state'
    Check ((@($state.previous) | ForEach-Object { "$($_.edition) $($_.version)" }) -join ', ' -eq 'base 1.3.0, rr 1.3.0') 'state: the versions before' ($state.previous | ConvertTo-Json)
    $ran = Invoke-Job $player 'previous' @{ edition = 'base' }
    Check ($ran.code -eq 0 -and (Get-Text (Join-Path $player 'play\WiiCompiled.exe')) -eq 'playone' -and (Get-Event $ran 'done').text -match '1\.3\.0') 'previous: back to the one before' (Show-Ran $ran)
    $kept = !(Test-Path -LiteralPath (Join-Path $player 'play\previous\MyStuff'))
    Check ($kept -and (Get-MyFiles $player) -eq $mine) '... and MyStuff stays where it is, with what is in it' (Get-MyFiles $player)
    $state = Get-Event (Invoke-Job $player 'state') 'state'
    Check (!$state.editions[0].current -and $state.editions[0].version -eq '1.3.0' -and $state.editions[1].current) 'state: that one is not the newest'
    $ran = Invoke-Job $player 'previous' @{ edition = 'base' }
    Check ($ran.code -eq 0 -and (Get-Text (Join-Path $player 'play\WiiCompiled.exe')) -eq 'playtwo' -and (Get-MyFiles $player) -eq $mine) 'previous: and forward again' (Show-Ran $ran)
    Check-Failed (Invoke-Job $player 'previous' @{ edition = 'gecko' }) 'no-previous' 'none' 'no earlier version' 'previous: there is none'

    Put (Join-Path $player 'README.md') 'my own words'
    Put (Join-Path $seed 'runtime\game.txt') 'three'; & $push 'Three'
    $ran = Invoke-Job $player 'update' @{ editions = @('base') }
    Check-Failed $ran 'files-changed' 'none' 'changed by hand' 'update: changed files'
    Check ((Get-Event $ran 'failed').hint -match 'README\.md' -and (Get-Event $ran 'failed').game_ok) '... they are named' (Get-Event $ran 'failed').hint
    Git-In $player @('checkout', '-q', '--', 'README.md') | Out-Null
    # The same number, but the game is another one.
    $news = Get-Event (Invoke-Job $player 'check-update') 'state'
    Check ($news.available -and $news.newest -match '^1\.3\.1 of \d{4}-\d\d-\d\d$') 'check-update: other game files under the same number' ($news | ConvertTo-Json)
    Put (Join-Path $player 'plan.json') '{ "step": "07_compile", "output": ["x"] }'
    $ran = Invoke-Job $player 'update' @{ editions = @('base', 'rr') }
    Check ($ran.code -eq 1 -and (Get-Event $ran 'failed').game_ok -and (Get-Text (Join-Path $player 'play\WiiCompiled.exe')) -eq 'playtwo') 'update: the build stops, the game of before is there' (Show-Ran $ran)
    [IO.File]::Delete((Join-Path $player 'plan.json'))
    $ran = Invoke-Job $player 'update' @{ editions = @('base', 'rr') }
    Check ($ran.code -eq 0 -and (Get-Text (Join-Path $player 'play\WiiCompiled.exe')) -eq 'playthree') 'update: the next try builds it' (Show-Ran $ran)

    Rename-Item -LiteralPath $remote 'away.git'
    $news = Get-Event (Invoke-Job $player 'check-update') 'state'
    Check (!$news.available -and $news.problem -match 'could not be reached') 'check-update: offline' ($news | ConvertTo-Json)
    Check-Failed (Invoke-Job $player 'update' @{ editions = @('base') }) 'offline' 'retry' 'could not be reached' 'update: offline'
    Rename-Item -LiteralPath (Join-Path $Work 'away.git') 'remote.git'
    Git-In $player @('switch', '-q', '-c', 'my-test') | Out-Null
    Check-Failed (Invoke-Job $player 'update' @{ editions = @('base') }) 'branch' 'none' 'test version' 'update: another branch'
    Git-In $player @('switch', '-q', 'main') | Out-Null

    $ran = Invoke-Job $player 'update' @{ editions = @('rr'); wiicompiled = $Wii; folders = @{ rr = (Join-Path $Mods 'new') } }
    $calls = @(Get-Calls $player)
    Check ($ran.code -eq 0 -and @($calls | Where-Object { $_ -match 'RetroRewind=.*new\\RetroRewind6$' }).Count -eq 1 -and (Get-Options $player).Folders.rr -eq (Join-Path $Mods 'new\RetroRewind6')) 'update: with another Retro Rewind' ((Show-Ran $ran) + ($calls -join "`n"))

    # An edition that is not kept up to date is from now on, when the player updates it.
    $saved = Get-Options $player
    $saved.Editions = @('base')
    Put (Join-Path $player 'install-options.json') (ConvertTo-Json $saved -Depth 5)
    $before = (Get-Event (Invoke-Job $player 'state') 'state').editions[1].kept
    $ran = Invoke-Job $player 'update' @{ editions = @('rr') }
    Check ($ran.code -eq 0 -and !$before) 'update: one edition by hand' (Show-Ran $ran)
    Put (Join-Path $seed 'runtime\game.txt') 'three and a half'; & $push 'Half'
    $ran = Invoke-Job $player 'update' @{ editions = @('rr') }
    Check ($ran.code -eq 0 -and (Get-Event (Invoke-Job $player 'state') 'state').editions[1].kept) '... is kept up to date from then on' (Show-Ran $ran)
    # Nothing installed yet, because WiiCompiled was too new for the MKW100 that was there.
    $first = Join-Path $Work 'first'
    Git-In $Work @('clone', '-q', '-c', 'core.autocrlf=false', $remote, $first) | Out-Null
    $ran = Invoke-Job $first 'update' @{ editions = @('base', 'rr'); wiicompiled = $Wii; folders = @{ rr = $Mods } }
    Check ($ran.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $first 'play\WiiCompiled.exe')) -and (Test-Path -LiteralPath (Join-Path $first 'play-rr\RetroRewind.exe'))) 'update: with nothing installed, all that was chosen is built' (Show-Ran $ran)

    # Stopped while git replaced the files: half of them are new, and git's lock is still there.
    Put (Join-Path $seed 'runtime\game.txt') 'four'; Put (Join-Path $seed 'runtime\added.txt') 'added'; & $push 'Four'
    Git-In $player @('fetch', '-q') | Out-Null
    $two = "$(Git-In $player @('rev-parse', 'HEAD')) $(Git-In $player @('rev-parse', 'origin/main'))"
    Put (Join-Path $player '.git\mkw100-update.txt') $two
    Put (Join-Path $player 'runtime\game.txt') 'four'; Put (Join-Path $player 'runtime\added.txt') 'added'
    Put (Join-Path $player '.git\index.lock') ''; (Get-Item -LiteralPath (Join-Path $player '.git\index.lock')).LastWriteTimeUtc = [DateTime]::UtcNow.AddMinutes(-5)
    $ran = Invoke-Job $player 'update' @{ editions = @('base') }
    Check ($ran.code -eq 0 -and $ran.log -match 'stopped in the middle' -and (Get-Text (Join-Path $player 'play\WiiCompiled.exe')) -eq 'playfour' -and !(Test-Path -LiteralPath (Join-Path $player '.git\mkw100-update.txt'))) 'update: one that was cut short is put right' (Show-Ran $ran)
    Check ((Git-In $player @('status', '--porcelain')) -eq '') '... with no changed files left'

    # Stopped while the new game was copied: no version.txt, and half an exe. The whole game that is kept stays the kept one.
    Put (Join-Path $player 'play\previous\WiiCompiled.exe') 'playfour'; Put (Join-Path $player 'play\previous\version.txt') '1.3.1+2027-01-01-0000000'
    Put (Join-Path $player 'play\WiiCompiled.exe') 'playfi'; [IO.File]::Delete((Join-Path $player 'play\version.txt'))
    Put (Join-Path $seed 'runtime\game.txt') 'five'; & $push 'Five'
    # And the folder of a mod is gone: that stops the mod, but the normal game can be updated without it.
    $saved = Get-Options $player
    $saved.Folders.rr = Join-Path $Work 'gone'
    Put (Join-Path $player 'install-options.json') (ConvertTo-Json $saved -Depth 5)
    Check-Failed (Invoke-Job $player 'update' @{ editions = @('base', 'rr') }) 'mod-folder' 'choose_mod' 'find your Retro Rewind any more' 'update: the folder of a mod is gone'
    $ran = Invoke-Job $player 'update' @{ editions = @('base') }
    Check ($ran.code -eq 0 -and (Get-Text (Join-Path $player 'play\WiiCompiled.exe')) -eq 'playfive' -and (Get-Event (Invoke-Job $player 'state') 'state').editions[1].kept) '... the normal game is updated without it, and the mod is not forgotten' (Show-Ran $ran)
    Check ((Get-Text (Join-Path $player 'play\previous\WiiCompiled.exe')) -eq 'playfour') 'a half-copied game never replaces the version that is kept'

    $ran = Invoke-Job $Home1 'update' @{ editions = @('base') }
    if ($Only) { Check ($ran.code -eq 1) 'update in a folder without git stops' (Show-Ran $ran) }
    else { Check-Failed $ran 'zip' 'download_again' 'ZIP' 'update: a folder without git' }
}

Part 'report and open' {
    $repo = Join-Path $Work 'report'
    New-Repo $repo
    Put (Join-Path $repo 'play\WiiCompiled.exe') 'game'; Put (Join-Path $repo 'play\version.txt') '1.3.0'
    $log = Join-Path $repo 'play\UserData\Logs\2027-01-01_12-00-00'
    Put (Join-Path $repo 'play\UserData\online-server.txt') 'my.secret-host.example:7777'
    $words = @(1..4000 | ForEach-Object { 'the game says ' + ([string]$_ -replace '0', 'a' -replace '1', 'b' -replace '2', 'c' -replace '3', 'd' -replace '4', 'e' -replace '5', 'f' -replace '6', 'g' -replace '7', 'h' -replace '8', 'i' -replace '9', 'j') })
    Put (Join-Path $log 'console.log') ((@('the first line') + $words[0..1999] + '[riivolution] overlay root (test): D:\Jane Doe\games\the mod' + '[archive] /UI/one.szs: 9 bytes' + '[archive] /UI/two.szs: NOT LOADED (state 0): there is no such file, or no room for it' + $words[2000..3999] + @(1..900 | ForEach-Object { "left out ${_}000 so far" }) -join "`n") + "`n[race] 12 racers, Moo Moo Meadows, VS race, offline`n[race] 1000 racers, Luigi Circuit, VS race, offline`nC:\Users\$env:USERNAME\Games and somebody@mail.example`nconnect to my.secret-host.example and 203.0.113.7:7777`nmain.cpp:120: std::vector at 12:30:15`nthe last line $Accent")
    Put (Join-Path $log 'crash_summary.json') '{ "reason": "made up" }'
    Put (Join-Path $repo 'build-logs\build_failure.txt') 'BUILD_FAILED: an old one'
    # Its folders are on a drive that is not connected: that stopped the whole window in 1.3.0.
    $gone = @('Q', 'R', 'X', 'Y', 'Z', 'W' | Where-Object { !(Test-Path "${_}:\") })[0]
    Put (Join-Path $repo 'play\UserData\Config.toml') "[paths]`ndvd_root = `"${gone}:/my secret folder/disc`"`n[local_vs]`nplayers = 10000`ncpu_miis = `"all`"`n[netplay]`nname = `"secret me`"`n[save_states]`nfolder = `"${gone}:/my secret folder/saves`"`nautosave_minutes = 5`n"
    $ran = Invoke-Job $repo 'report'
    $report = Get-Event $ran 'state'
    Check ($ran.code -eq 0 -and $Utf8.GetByteCount($report.text) -le 60KB -and $report.text -match "the last line $Accent" -and $report.text -match 'made up' -and $report.text -match 'an old one' -and $report.text -match 'PC: .*GB of memory') 'the report has everything' (Show-Ran $ran)
    Check ($report.text -notmatch 'somebody|secret-host|203\.0\.113' -and $report.text -notmatch "\\$([regex]::Escape($env:USERNAME))\b") '... without names and addresses'
    Check ($report.text -match 'main\.cpp:120: std::vector at 12:30:15') '... and code and times are left alone'
    Check ($report.text -match '--- Settings of play now ---\s+local_vs: players = 10000, cpu_miis = "all"\s+save_states: folder = \(a folder\), autosave_minutes = 5' -and $report.text -notmatch 'secret') '... and the settings, without folders and names'
    Check ($report.text -match 'the first line\s' -and $report.text -match 'left out 1000 so far\s+\[898 more like these\]\s+left out 900000 so far') '... and how the log begins; lines that repeat are counted'
    Check ($report.text -match '\[\.\.\.\]\s+\[riivolution\] overlay root \(test\): \(folder\)\\the mod\s+\[archive\] /UI/two\.szs: NOT LOADED[^\r\n]*\s+\[\.\.\.\]') '... and which mod folders the game found, without where they are, and which file it did not load'
    Check ((Get-Text $report.file) -eq $report.text) '... and is in the file'
    Check ($report.text -match '^.*MKW100 report of .*\r\nLast race: 1000 racers, Luigi Circuit, VS race, offline\r\nVersion: ') '... and the race is in its second line'
    Put (Join-Path $log 'crash_summary.json') '{ "reason": "made up", "race": "10000 racers, Coconut Mall, VS race, offline; 12 seconds into the race" }'
    Check ((Get-Event (Invoke-Job $repo 'report') 'state').text -match '\r\nThe game had to close in: 10000 racers, Coconut Mall, VS race, offline; 12 seconds into the race\r\n') '... with a crash: how far it was'
    Put (Join-Path $log 'crash_summary.json') '{ "reason": "made up" }'
    # Played on after the crash: a newer run of another version, in which all was well.
    (Get-Item -LiteralPath $log).LastWriteTime = (Get-Date).AddHours(-5)
    Put (Join-Path $repo 'play-rr\UserData\Logs\2027-01-01_18-00-00\console.log') "a good evening`n[race] 24 racers, Moo Moo Meadows, VS race, offline"
    $later = (Get-Event (Invoke-Job $repo 'report') 'state').text
    Check ($later -match '--- Crash of the game, play of .* ---\s+\{ "reason": "made up" \}' -and $later -match '--- Log of that crash, play of ' -and $later -match "the last line $Accent" -and $later -match "newest log, play-rr of .* ---\s+a good evening") 'the report still has a crash from before the newest start'
    Check ($later -match '^.*MKW100 report of .*\r\nLast race: 24 racers, Moo Moo Meadows, VS race, offline\r\nCrash of \d{4}-\d\d-\d\d \d\d:\d\d: Last race: 1000 racers, Luigi Circuit, VS race, offline\r\nVersion: ') '... and the newest race comes first'
    $open = { param($What, $Edition) Get-Event (Invoke-Job $repo 'open' @{ what = $What; edition = $Edition }) 'state' }
    Check ((& $open 'folder' 'base').path -eq (Join-Path $repo 'play') -and (& $open 'logs' 'base').path -eq (Join-Path $repo 'play\UserData\Logs')) 'open: folder and logs'
    $none = & $open 'recordings' 'base'
    Check ($null -eq $none.path -and $none.problem -match '^There are no recordings yet\.') 'open: nothing there yet'
    Put (Join-Path $repo 'play\UserData\NAND\a') ''
    Check ((& $open 'saves' 'base').path -eq (Join-Path $repo 'play\UserData\NAND')) 'open: saves'
    Put (Join-Path $repo 'play\portable.txt') ''
    $stuff = Join-Path $repo 'play\MyStuff'
    Check ((& $open 'mystuff' 'base').path -eq $stuff -and (Test-Path -LiteralPath $stuff)) 'open: My Stuff, which is made when it is missing'
    Put (Join-Path $stuff 'a.szs') 'mine'
    Check ((& $open 'mystuff' 'base').path -eq $stuff -and (Get-Text (Join-Path $stuff 'a.szs')) -eq 'mine') '... and stays when it is there'
    Check ((& $open 'mystuff' 'if').problem -eq 'Item Fever is not installed.') '... and not of a version that is not there'
    $own = Join-Path $Work "my stuff [9] $Accent"
    Put (Join-Path $repo 'play\UserData\Config.toml') "[paths]`nmy_stuff = `"$($own.Replace('\', '/'))`"`n"
    Check ((& $open 'mystuff' 'base').problem -match 'name another folder for My Stuff, and it is not there: .*my stuff \[9\]') 'open: the settings name another folder for it, which is gone'
    [IO.Directory]::CreateDirectory($own) | Out-Null
    Check ((& $open 'mystuff' 'base').path -eq $own) '... and when it is there, that one opens'
    Put (Join-Path $repo 'play\UserData\Config.toml') "[paths]`nmy_stuff = `"${gone}:/my stuff`"`n"
    Check ($null -ne (& $open 'mystuff' 'base').problem) '... also on a drive that is not connected, there is an answer'
}

Part 'the last crash' {
    $repo = Join-Path $Work 'crash'
    New-Repo $repo
    Put (Join-Path $repo 'play\WiiCompiled.exe') 'game'; Put (Join-Path $repo 'play\version.txt') '1.3.0'
    Put (Join-Path $repo 'play-rr\RetroRewind.exe') 'game'; Put (Join-Path $repo 'play-rr\version.txt') '1.3.0'
    foreach ($exe in 'play\WiiCompiled.exe', 'play-rr\RetroRewind.exe') { (Get-Item -LiteralPath (Join-Path $repo $exe)).LastWriteTime = (Get-Date).AddDays(-20) }
    # One run of the game: its folder, how long ago it was, and its crash, if it had one.
    $run = { param($Name, $Hours, $Said)
        $folder = Join-Path $repo $Name
        Put (Join-Path $folder 'console.log') 'a line'
        $when = (Get-Date).AddHours(-$Hours)
        if ($Said) { $file = Join-Path $folder 'crash_summary.json'; Put $file $Said; (Get-Item -LiteralPath $file).LastWriteTime = $when }
        (Get-Item -LiteralPath $folder).LastWriteTime = $when }
    $crash = { (Get-Event (Invoke-Job $repo 'state') 'state').crash }
    Check ($null -eq (& $crash)) 'no game has run yet'
    & $run 'play\UserData\Logs\base_1' 200 '{ "schema": 1, "category": "x" }'
    Check ($null -eq (& $crash)) 'eight days ago is no news'
    & $run 'play-rr\UserData\Logs\rr_1' 30 '{ "schema": 1, "category": "a native crash occurred", "kind": "drive", "happened": "The drive.", "advice": "Check it." }'
    $seen = & $crash
    Check ($seen -and $seen.id -eq 'rr/rr_1' -and $seen.edition -eq 'rr' -and $seen.kind -eq 'drive' -and $seen.happened -eq 'The drive.' -and $seen.advice -eq 'Check it.' -and [Math]::Abs(((Get-Date).AddHours(-30) - [DateTime]$seen.at).TotalMinutes) -lt 5) 'a crash yesterday, with its words' ($seen | ConvertTo-Json)
    & $run 'play\UserData\Logs\base_2' 3 '{ "schema": 1, "category": "from before 1.3" }'
    $seen = & $crash
    Check ($seen -and $seen.id -eq 'base/base_2' -and $seen.kind -eq '' -and $seen.happened -eq '') 'a crash of an older game has no words' ($seen | ConvertTo-Json)
    & $run 'play\UserData\Logs\base_3' 2 '{ "schema": 1, "categ'
    Check ((& $crash).id -eq 'base/base_3') 'a summary that is cut off'
    & $run 'play-rr\UserData\Logs\rr_2' 1 $null
    Check ($null -eq (& $crash)) 'the newest game was all right'
    & $run 'play\UserData\Logs\base_4' 0.5 '{ "kind": "graphics" }'
    Check ((& $crash).kind -eq 'graphics') 'and the next one was not'
    (Get-Item -LiteralPath (Join-Path $repo 'play\WiiCompiled.exe')).LastWriteTime = Get-Date
    Check ($null -eq (& $crash)) 'installed anew since'
}

# --- the sentences ----------------------------------------------------------------------------------

Part 'every stop of the scripts is known' {
    # The functions of window.ps1 without its start.
    $text = Get-Text (Join-Path $Source 'scripts\mkw100\window.ps1')
    $functions = Join-Path $Work 'functions.ps1'
    Put $functions ($text.Substring(0, $text.IndexOf('# --- start ---')).Replace('$PSScriptRoot', "'$($PSScriptRoot.Replace("'", "''"))'") +
        ". '$($PSScriptRoot.Replace("'", "''"))\stage-files.ps1'`n" + {
            $general = 'Pass only one of|goes with -RetroRewind|Unsupported quote|robocopy of shared|One run builds one mod|Refusing surprise|Build failed;|Staging Item Fever|is there already|Not a version folder|is a link; not touching|No earlier version in'
            foreach ($file in @('Build-MKW100.ps1', 'Install-MKW100.ps1', 'scripts\mkw100\stage-files.ps1')) {
                $tree = [Management.Automation.Language.Parser]::ParseFile((Join-Path $Repo $file), [ref]$null, [ref]$null)
                foreach ($stop in $tree.FindAll({ param($n) $n -is [Management.Automation.Language.ThrowStatementAst] }, $true)) {
                    $said = ($stop.Extent.Text -replace '^throw\s*', '').Trim('(', ')', '"', "'") -replace "''", "'"
                    if (!$said -or $said -match '^\$(sdlProblem|sdkProblem|reason|problem)\b|^"?\$problem' -or $said -match '^\$(Name) \+|^Missing '' \+') { continue }
                    $problem = Get-Problem $said
                    if ($problem.id -eq 'unknown' -and $said -notmatch $general) { "UNKNOWN ${file}: $said" }
                }
            }
            # What has to be there: Require <file> '<name>'.
            $tree = [Management.Automation.Language.Parser]::ParseFile((Join-Path $Repo 'Build-MKW100.ps1'), [ref]$null, [ref]$null)
            $names = @($tree.FindAll({ param($n) $n -is [Management.Automation.Language.CommandAst] -and $n.GetCommandName() -eq 'Require' }, $true) | ForEach-Object { $_.CommandElements[-1] } |
                ForEach-Object { if ($_ -is [Management.Automation.Language.StringConstantExpressionAst]) { $_.Value } }) + @('Retro Rewind Code.pul', 'Item Fever Code.pul', 'MKWii 8P Splitscreen Code.pul')
            if ($names.Count -lt 15) { "ONLY $($names.Count) names" }
            foreach ($name in $names) { if ((Get-Problem "Missing ${name}: C:\x").id -eq 'unknown' -and $name -notmatch 'Windows cmd') { "UNKNOWN Missing $name" } }
            # Put together while the script runs.
            foreach ($one in @(@('7_compile failed with exit 1 (see C:\x)', 'unknown', 'retry'), @('02_translate failed with exit 14 (see C:\x)', 'no-memory', 'retry'), @((Get-SdkProblem @('6.0.1 [C:\x]')), 'tools-missing', 'install_tools'),
                @((Get-SpaceProblem $env:SystemRoot 1e9), 'no-space', 'free_space'), @('These versions of Retro Rewind and Item Fever cannot be combined.', 'mod-versions', 'choose_mod'), @('The process cannot access the file ''a'' because it is being used by another process.', 'file-in-use', 'retry'),
                @('There is not enough space on the disk.', 'no-space', 'free_space'))) {
                $problem = Get-Problem $one[0]
                if ($problem.id -ne $one[1] -or $problem.action -ne $one[2]) { "WRONG $($one[0]): $($problem.id) $($problem.action)" }
            }
            $blocked = Get-Problem '07_compile failed with exit 1' @('a', 'error: An Application Control policy has blocked this file. (4551)')
            if ($blocked.id -ne 'blocked') { "WRONG 4551: $($blocked.id)" }
            # Seconds and files built of the first real installation, 527 s for 1,092 files: the time left that would be said.
            foreach ($one in @(@(46, 0.24), @(137, 0.67), @(228, 0.77), @(328, 0.84), @(422, 0.9), @(513, 0.97))) {
                $share = Get-TimeShare $one[1] 1092
                $off = (1 - $share) * $one[0] / $share - (527 - $one[0])
                if ([Math]::Abs($off) -gt 75) { "WRONG time left after $($one[0]) s: $([int]$off) s off" }
            }
            if ((Get-TimeShare 0 1092) -ne 0 -or (Get-TimeShare 1 1092) -ne 1 -or (Get-TimeShare 0.5 300) -ne 0.5) { 'WRONG time shares' }
            'LOOKED'
        }.ToString())
    $said = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $functions -Job install 2>&1 | Out-String
    Check ($said.Trim() -eq 'LOOKED') 'each has a plain sentence of its own' $said
    # A function that is called sees the variables of its caller, so a local one must not have the name of one for all.
    $tree = [Management.Automation.Language.Parser]::ParseInput($text, [ref]$null, [ref]$null)
    $set = { param($In) @($In.FindAll({ param($n) $n -is [Management.Automation.Language.AssignmentStatementAst] }, $true) | ForEach-Object { $_.Left } |
        ForEach-Object { if ($_ -is [Management.Automation.Language.ArrayLiteralAst]) { $_.Elements } else { $_ } } |
        Where-Object { $_ -is [Management.Automation.Language.VariableExpressionAst] } | ForEach-Object { $_.VariablePath.UserPath }) }
    $forAll = @($tree.EndBlock.Statements | Where-Object { $_ -is [Management.Automation.Language.AssignmentStatementAst] } | ForEach-Object { $_.Left.Extent.Text.TrimStart('$') })
    $hidden = @($tree.FindAll({ param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] }, $true) | ForEach-Object {
        $names = @(& $set $_.Body) + @($_.Parameters | Where-Object { $_ } | ForEach-Object { $_.Name.VariablePath.UserPath })
        foreach ($name in $names) { if ($name -in $forAll) { "$($_.Name): $name" } } })
    Check ($forAll.Count -gt 20 -and @($hidden | Where-Object { $_ -notmatch ': (Asked|ErrorActionPreference)$' }).Count -eq 0) 'no function hides a variable of the whole script' ($hidden -join ', ')
    $build = Get-Text (Join-Path $Source 'Build-MKW100.ps1')
    foreach ($line in @("Record ('Starting ' + `$Name)", "Record ('Completed ' + `$Name)", '[mkw100] BUILD/PREFLIGHT FAILED: ', "'07_compile'", 'BUILD SUCCESS')) { if (!$build.Contains($line)) { Check $false 'Build-MKW100.ps1 prints what window.ps1 reads' $line } }
    $steps = @([regex]::Matches($build, "'(\d\d[ab]?_\w+)'") | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    $unknown = @($steps | Where-Object { $text -notmatch "'$_' = " })
    Check ($steps.Count -ge 9 -and $unknown.Count -eq 0) 'every step of the build has its share of the bar' ($unknown -join ', ')
}

# The real installer and the checks of the real build, with all the made-up files around them; only the build itself is a stand-in.
Part 'the real installer' {
    $repo = Join-Path $Work "real [6] $Accent"; $moved = Join-Path $Work "moved [7] $Accent"
    New-Repo $repo
    foreach ($file in @('Install-MKW100.ps1', 'Build-MKW100.ps1', 'projects\mkwii\mkw100\player-slot-sites.txt', 'runtime\src\hle\boot_race.cpp')) { Put (Join-Path $repo $file) (Get-Text (Join-Path $Source $file)) }
    $real = Join-Path $Work "real wii [8]"
    New-Wii $real
    $install = {
        $ErrorActionPreference = 'Continue'
        $before = $env:PATH
        $env:PATH = "$Tools;$GitFolder;$env:SystemRoot\System32"
        try { $script:said = & (Join-Path $PSHOME 'powershell.exe') -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $repo 'Install-MKW100.ps1') @args 2>&1 | Out-String; $script:code = $LASTEXITCODE } finally { $env:PATH = $before }
    }
    & $install -RetroRewind $Mods -PreflightOnly -InstallRoot "$real\"
    $link = Join-Path $repo 'Dependencies'
    Check ($script:code -eq 0 -and $script:said -match 'PREFLIGHT PASSED' -and (Get-Item -LiteralPath $link).LinkType -eq 'Junction') 'the checks pass in folders with brackets and accents' $script:said
    Move-Item -LiteralPath $real -Destination $moved
    & $install -InstallRoot $moved -PreflightOnly
    Check ($script:code -eq 0 -and $script:said -match 'made anew' -and (Test-Path -LiteralPath (Join-Path $link 'SDL\include\SDL3\SDL_version.h')) -and (Test-Path -LiteralPath (Join-Path $moved 'BuildWorkspace\Dependencies\SDL'))) 'WiiCompiled was moved: the link is made anew, nothing is deleted' $script:said
    & $install -PreflightOnly
    Check ($script:code -eq 0 -and (Get-Options $repo).InstallRoot -eq $moved -and (Get-Options $repo).RetroRewind -eq (Join-Path $Mods 'RetroRewind6')) 'the next start remembers the new folder' $script:said
    [IO.Directory]::Delete($link, $false)
    Put (Join-Path $link 'mine.txt') 'mine'
    & $install -PreflightOnly
    Check ($script:code -ne 0 -and $script:said -match 'Refusing to replace nonempty directory' -and (Get-Text (Join-Path $link 'mine.txt')) -eq 'mine') 'a real folder in its place is left alone' $script:said
    [IO.File]::Delete((Join-Path $link 'mine.txt')); [IO.Directory]::Delete($link)
    Check-Failed (Invoke-Job $repo 'install' @{ wiicompiled = (Join-Path $Work 'gone'); editions = @('base') }) 'wiicompiled-moved' 'choose_wiicompiled' 'not where it was' 'the window asks for the folder'

    # From here on the build is a stand-in; what it makes is staged by the real installer, started by the window.
    Put (Join-Path $repo 'Build-MKW100.ps1') @'
param([string]$InstallRoot, [int]$Jobs, [switch]$PreflightOnly, [switch]$AllowSourceDependencies, [string]$RetroRewind, [string]$ItemFever, [string]$ItemFeverItems, [string]$SplitScreen8, [string]$GeckoCodes)
foreach ($step in @('02_translate', '07_compile')) { Write-Host "[mkw100] Starting $step"; Write-Host "[mkw100] Completed $step" }
$out = Join-Path $PSScriptRoot 'native-build-win'
New-Item -ItemType Directory -Force $out | Out-Null
foreach ($file in @('WiiCompiled.exe', 'RetroRewind.exe', 'sdl.dll', 'initial_pipeline_cache.db')) { [IO.File]::WriteAllText((Join-Path $out $file), $file) }
[IO.File]::WriteAllText((Join-Path $out 'version.txt'), '1.3.0')
exit 0
'@
    Put (Join-Path $repo 'play\UserData\Config.toml') "# mine`r`n[paths]`r`ndvd_root = `"$($real.Replace('\', '/'))/GameAssets/DATA`"`r`nnand_root = `"x`"`r`n"
    Put (Join-Path $repo 'play-rr\MyStuff\Race\Course\castle_course.szs') 'my track'        # put there before there was a button for it
    Put (Join-Path $repo 'play-old\portable.txt') ''; Put (Join-Path $repo 'play-old\OldMod.exe') 'x'
    $tracks = 'play: -, play-if: -, play-old: none, play-rr: castle_course.szs=my track'
    $ran = Invoke-Job $repo 'install' @{ wiicompiled = $moved; editions = @('rr', 'if'); folders = @{ rr = $Mods; if = (Join-Path $Mods 'IF') } }
    $options = Get-Options $repo
    Check ($ran.code -eq 0 -and (Get-Text (Join-Path $repo 'play-rr\RetroRewind.exe')) -eq 'RetroRewind.exe' -and (Get-Text (Join-Path $repo 'play-if\ItemFever.exe')) -eq 'RetroRewind.exe') 'the window and the real installer' (Show-Ran $ran)
    Check ((Get-MyFiles $repo) -eq $tracks) '... each version it builds has a MyStuff, and the player''s own files in one are left alone' (Get-MyFiles $repo)
    Check ((Get-Text (Join-Path $repo 'play-rr\RetroRewind6\Binaries\Code.pul')) -eq 'rr' -and (Get-Item -LiteralPath (Join-Path $repo 'play-rr\RetroRewind6\Binaries')).LinkType -eq 'Junction') '... the mod''s folders are links'
    Check (@($options.Editions).Count -eq 2 -and $options.Folders.rr -eq (Join-Path $Mods 'RetroRewind6') -and $options.Built.if.if -eq (Get-Sha 'if') -and $options.Built.rr.rr -eq (Get-Sha 'rr')) '... and the window''s choices stay in install-options.json' ($options | ConvertTo-Json -Depth 5)
    Check ((Get-Text (Join-Path $repo 'play\UserData\Config.toml')) -eq "# mine`r`n[paths]`r`ndvd_root = `"$($moved.Replace('\', '/'))/GameAssets/DATA`"`r`nnand_root = `"x`"`r`n") 'the settings name the new place of the game files, and nothing else is new' (Get-Text (Join-Path $repo 'play\UserData\Config.toml'))
    # "Repair", with what the game says about its own settings and saves. What is in the files afterwards, and the text beside it.
    $config = Join-Path $repo 'play\UserData\Config.toml'
    $names = "dvd_root = `"$($moved.Replace('\', '/'))/GameAssets/DATA`"`r`nnand_root = `"$($repo.Replace('\', '/'))/play/UserData/NAND`""
    $ended = { param($Kind) $file = Join-Path $repo "play\UserData\Logs\$Kind\crash_summary.json"; Put $file "{ `"kind`": `"$Kind`" }"; foreach ($one in @($file, (Split-Path -Parent $file))) { (Get-Item -LiteralPath $one).LastWriteTime = (Get-Date).AddSeconds(2) } }
    $repair = { param($Kind) Invoke-Job $repo 'install' @{ wiicompiled = $moved; editions = @('base'); repair = $Kind } }
    Put $config "# WiiCompiled user configuration`n[video]`nvsync = false`n`n[paths]`n# dvd_root = `"D:\\MarioKartWii\\DATA`"`n# nand_root = `"D:\\WiiNand`"`n"
    $ran = & $repair
    Check ($ran.code -eq 0 -and (Get-Text $config) -eq "# WiiCompiled user configuration`n[video]`nvsync = false`n`n[paths]`r`n$names`n# dvd_root = `"D:\\MarioKartWii\\DATA`"`n# nand_root = `"D:\\WiiNand`"`r`n`r`n[local_vs]`r`nplayers = 100`r`nunlock_all = true`r`ninstant_boxes = true`r`n") 'repair: settings that the game made itself get the place of the game files' (Get-Text $config)
    Put $config "[video]`r`nvsync = false`r`n[local_vs]`r`nplayers = 7`r`n"
    $ran = & $repair
    Check ($ran.code -eq 0 -and (Get-Text $config) -eq "[video]`r`nvsync = false`r`n[local_vs]`r`nplayers = 7`r`n`r`n[paths]`r`n$names`r`n") '... also without that section, and the rest stays' (Get-Text $config)
    foreach ($other in @("paths.dvd_root = `"somewhere`"`r`n", "[`"paths`"]`r`n'dvd_root' = `"somewhere`"`r`n", "paths = { dvd_root = `"somewhere`" }`r`n", "'paths'.nand_root = `"x`"`r`n", "[video]`r`nvsync = true`r`n[`"local_vs`"]`r`nplayers = 7`r`n")) {
        Put $config $other
        $ran = & $repair
        Check ($ran.code -eq 0 -and (Get-Text $config) -eq $other -and ($ran.log -match 'names no place for your game files') -eq ($other -notmatch 'somewhere')) "... and settings written in another way are left alone: $(($other -split "`r`n")[0])" "$(Get-Text $config)`n$(Show-Ran $ran)"
    }
    Put $config ([string][char]0 * 40); & $ended 'settings'
    $ran = & $repair ''
    Check ($ran.code -eq 0 -and (Get-Text $config).StartsWith([string][char]0 * 40) -and !(Test-Path -LiteralPath (Join-Path $repo 'play\UserData\Config.damaged.toml'))) 'without the question for new settings, none are put aside' (Show-Ran $ran)
    Put $config ([string][char]0 * 40); & $ended 'settings'
    $ran = & $repair 'settings'
    Check ($ran.code -eq 0 -and (Get-Text $config) -match 'players = 100' -and (Get-Text (Join-Path $repo 'play\UserData\Config.damaged.toml')) -eq [string][char]0 * 40) 'repair: settings that can''t be read go aside, and there are new ones' (Show-Ran $ran)
    Put $config "[paths]`r`ndvd_root = `"x`"`r`nnand_root = `"$($Work.Replace('\', '\\'))\\my saves [6]\\NAND`"`r`n"; & $ended 'saves'
    $ran = & $repair 'saves'
    Check ($ran.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $Work 'my saves [6]\NAND')) -and (Get-Text $config) -match 'my saves' -and (Get-Event $ran 'done').note -match 'a new, empty one now') 'repair: a folder for the saves that is gone is made again' (Show-Ran $ran)
    # MKW100 was moved, and its saves came along.
    $nand = Join-Path $repo 'play\UserData\NAND'
    $old = "$env:SystemDrive/not there/mkw100/play/UserData/NAND"
    Put (Join-Path $nand 'title\00010004\524d4350\data\rksys.dat') 'records'
    Put $config "[paths]`r`ndvd_root = `"x`"`r`nnand_root = `"$old`" # mine`r`n[video]`r`nvsync = false`r`n"; & $ended 'saves'
    $ran = & $repair 'saves'
    Check ($ran.code -eq 0 -and (Get-Text $config) -eq "[paths]`r`ndvd_root = `"x`"`r`nnand_root = `"$($nand.Replace('\', '/'))`" # mine`r`n[video]`r`nvsync = false`r`n" -and !(Test-Path -LiteralPath "$env:SystemDrive/not there") -and (Get-Event $ran 'done').note -eq 'It has your saves again.') 'repair: MKW100 was moved, and its settings find the saves again' "$(Get-Text $config)`n$(Show-Ran $ran)"
    $drive = @('Q', 'X', 'Y', 'B' | Where-Object { !(Test-Path -LiteralPath "${_}:\") })[0]
    Put $config "[paths]`r`ndvd_root = `"${drive}:/game-files/GameAssets/DATA`"`r`nnand_root = `"$($nand.Replace('\', '/'))`"`r`n"; & $ended 'game-files'
    $ran = & $repair 'game-files'
    Check ($ran.code -eq 0 -and (Get-Text $config).Contains("dvd_root = `"$($moved.Replace('\', '/'))/GameAssets/DATA`"")) 'repair: the game files were on a drive that is not there now' "$(Get-Text $config)`n$(Show-Ran $ran)"
    Put $config "[paths]`r`ndvd_root = `"x`"`r`nnand_root = `"${drive}:/NAND`"`r`n"; & $ended 'saves'
    Check-Failed (& $repair 'saves') 'saves-drive' 'none' 'drive with your saves is not connected' 'repair: the drive with the saves is not connected'
    Check ((Get-Text $config) -match "${drive}:/NAND") '... and the settings keep it'
    # Settings that can't be read, but say where the saves are: a path with single \ is such a mistake.
    $mine = Join-Path $Work 'my saves [6]\NAND'
    Put $config "[paths]`r`ndvd_root = `"x`"`r`nnand_root = `"$mine`"`r`n"; & $ended 'settings'
    $ran = & $repair 'settings'
    $text = Get-Text $config
    Check ($ran.code -eq 0 -and $text.Contains("nand_root = `"$($mine.Replace('\', '/'))`"") -and $text.Contains("dvd_root = `"$($moved.Replace('\', '/'))/GameAssets/DATA`"") -and $text -match 'players = 100' -and $text -match '(?s)\[network\].*\[discord\]' -and !(Get-Event $ran 'done').note) 'repair: new settings keep the place of the saves' "$text`n$(Show-Ran $ran)"
    Check ((Get-Text (Join-Path $repo 'play\UserData\Config.damaged.toml')) -eq [string][char]0 * 40 -and (Get-Text (Join-Path $repo 'play\UserData\Config.damaged-2.toml')).Contains($mine)) '... and what was put aside before is still there'
    Put $config "[paths]`r`nnand_root = `"$Work\gone saves`"`r`n"; & $ended 'settings'
    $ran = & $repair 'settings'
    Check ($ran.code -eq 0 -and (Get-Text $config).Contains("nand_root = `"$($nand.Replace('\', '/'))`"") -and (Get-Event $ran 'done').note.Contains("Your saves were in $Work\gone saves, which is not there now.")) 'repair: a place for the saves that is not there any more is named' "$(Get-Text $config)`n$(Show-Ran $ran)"
    # The small file beside the saves.
    $setting = Join-Path $nand 'title\00000001\00000002\data\setting.txt'
    Put $setting 'damaged'; & $ended 'save-settings'
    $ran = & $repair 'save-settings'
    Check ($ran.code -eq 0 -and !(Test-Path -LiteralPath $setting) -and (Get-Text (Join-Path (Split-Path -Parent $setting) 'setting.damaged.txt')) -eq 'damaged' -and (Get-Text (Join-Path $nand 'title\00010004\524d4350\data\rksys.dat')) -eq 'records') 'repair: a damaged setting.txt goes aside, and the licences stay' (Show-Ran $ran)
    # The place of the game files.
    $good = Join-Path $Work 'own disc'; $lost = Join-Path $Work 'half a disc'
    foreach ($one in @($good, $lost)) { Put (Join-Path $one 'sys\boot.bin') ('RMCP01' + [char]0 + [char]0); Put (Join-Path $one 'files\a.szs') 'file' }
    Put (Join-Path $good 'sys\fst.bin') 'list'
    foreach ($one in @($good, $lost)) {
        Put $config "[paths]`r`ndvd_root = '$one'`r`n"; & $ended 'game-files'
        $ran = & $repair 'game-files'
        $now = if ($one -eq $good) { "'$good'" } else { "`"$($moved.Replace('\', '/'))/GameAssets/DATA`"" }
        Check ($ran.code -eq 0 -and (Get-Text $config) -eq "[paths]`r`ndvd_root = $now`r`n") "repair: the settings name $(Split-Path -Leaf $one)" "$(Get-Text $config)`n$(Show-Ran $ran)"
    }
    # A list in the settings is no new section.
    Put (Join-Path $Work 'races [7]\a.mkwstate') 'race'
    Put $config "[save_states]`r`nkeys = [`"F5`", `"F8`"]`r`nfolder = `"$($Work.Replace('\', '/'))/races [7]`"`r`n[x]`r`nfolder = `"y`"`r`n"
    Check ((Get-Event (Invoke-Job $repo 'state') 'state').saved_races -eq 1) 'saved races in a folder of their own are found'
    Put $config "[save_states]`r`nkeys = 1`r`n[x]`r`nfolder = `"$($Work.Replace('\', '/'))/races [7]`"`r`n"
    Check ((Get-Event (Invoke-Job $repo 'state') 'state').saved_races -eq 0) '... and a folder in another section is not theirs'
    Move-Item -LiteralPath (Join-Path $moved 'GameAssets\DATA\sys\fst.bin') -Destination (Join-Path $Work 'fst.bin')
    Check-Failed (& $repair) 'wrong-disc' 'choose_game' 'damaged: a part of them is missing' 'a WiiCompiled without its list of files'
    & $install -PreflightOnly
    Check ($script:code -ne 0 -and $script:said -match 'Damaged: ') '... and the installer alone says it as well' $script:said
    Move-Item -LiteralPath (Join-Path $Work 'fst.bin') -Destination (Join-Path $moved 'GameAssets\DATA\sys\fst.bin')
    & $ended 'settings'; Put $config "[paths]`r`ndvd_root = `"corrected`"`r`n"; (Get-Item -LiteralPath $config).LastWriteTime = (Get-Date).AddMinutes(5)
    $ran = & $repair 'settings'
    Check ($ran.code -eq 0 -and (Get-Text $config) -match 'corrected') 'repair: settings that were corrected since are left alone' (Show-Ran $ran)
    $ran = Invoke-Job $repo 'install' @{ wiicompiled = $null; editions = @('rr'); folders = @{} }
    Check ($ran.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $Mods 'RetroRewind6\Binaries\Code.pul'))) 'again, with the folders it remembers; the mod is untouched' (Show-Ran $ran)
    Check ((Get-MyFiles $repo) -eq $tracks) '... and so are the player''s own files in MyStuff' (Get-MyFiles $repo)
    # Links go first, so that whoever deletes the work folder can't reach through them.
    foreach ($one in @('play-rr\RetroRewind6\Binaries', 'play-if\ItemFever\Binaries')) { $path = Join-Path $repo $one; if (Test-Path -LiteralPath $path) { [IO.Directory]::Delete($path, $false) } }
}

Part 'folders and links' {
    . (Join-Path $PSScriptRoot 'stage-files.ps1')
    $links = Join-Path $Work 'links [4]'
    Put (Join-Path $links 'target [5] `x\file') 'mine'
    New-Junction (Join-Path $links 'link') (Join-Path $links 'target [5] `x')
    Check ((Get-Text (Join-Path $links 'link\file')) -eq 'mine') 'a link to a folder with brackets in its name'
    [IO.Directory]::Delete((Join-Path $links 'link'), $false)
    Check (Test-Path -LiteralPath (Join-Path $links 'target [5] `x\file')) 'removing it leaves the files'
    # Swaps the versions in a play folder that looks as if an earlier swap was stopped there: { exe; version } for each place.
    $swap = { param($Name, $Here, $Before, $New)
        $stage = Join-Path $links $Name
        foreach ($one in @(@('.', $Here), @('previous', $Before), @('previous.new', $New))) {
            if (!$one[1]) { continue }
            Put (Join-Path $stage "$($one[0])\game.dll") $one[1]
            if ($one[1] -notlike 'no exe*') { Put (Join-Path $stage "$($one[0])\WiiCompiled.exe") $one[1]; Put (Join-Path $stage "$($one[0])\version.txt") $one[1] }
        }
        Switch-Version $stage
        $text = @('WiiCompiled.exe', 'version.txt', 'previous\WiiCompiled.exe', 'previous\version.txt' | ForEach-Object { Get-Text (Join-Path $stage $_) }) -join ' '
        Check ($text -eq 'old old new new' -and !(Test-Path -LiteralPath (Join-Path $stage 'previous.new'))) "versions are swapped: $Name" $text }
    & $swap 'nothing was stopped' 'new' 'old' $null
    & $swap 'stopped while the copy was made' 'new' 'old' 'no exe yet'
    & $swap 'stopped with no game in the folder' 'no exe' 'old' 'new'
    & $swap 'stopped with the earlier game in the folder' 'old' 'old' 'new'
    # What is kept as the version before when a new game comes.
    $stage = Join-Path $links 'keep'; $new = Join-Path $links 'built\WiiCompiled.exe'
    Put (Join-Path $stage 'WiiCompiled.exe') 'two'; Put (Join-Path $stage 'previous\WiiCompiled.exe') 'two'; Put (Join-Path $stage 'previous\version.txt') '2'; Put $new 'three'
    Save-PreviousVersion $stage 'WiiCompiled.exe' $new
    Check ((Get-Text (Join-Path $stage 'previous\version.txt')) -eq '2') 'an installation that was stopped while it copied keeps the whole game it put aside'
    Put (Join-Path $stage 'WiiCompiled.exe') 'three'; Put (Join-Path $stage 'version.txt') '3'; Put $new 'three, built again'; Put (Join-Path $links 'built\version.txt') '3'
    Save-PreviousVersion $stage 'WiiCompiled.exe' $new
    Check ((Get-Text (Join-Path $stage 'previous\WiiCompiled.exe')) -eq 'two') 'the normal game built again beside another mod is not a new version'
    Put $new 'four'; Put (Join-Path $links 'built\version.txt') '4'
    Save-PreviousVersion $stage 'WiiCompiled.exe' $new
    Check ((Get-Text (Join-Path $stage 'previous\WiiCompiled.exe')) -eq 'three') '... a new one is'
    foreach ($same in @($true, $false)) {
        $stage = Join-Path $links "mod $same"
        Put (Join-Path $stage 'ItemFever.exe') 'three'; Put (Join-Path $stage 'version.txt') '4'; Put (Join-Path $stage 'previous\ItemFever.exe') 'two'; Put (Join-Path $stage 'previous\version.txt') '3'
        Save-PreviousVersion $stage 'ItemFever.exe' $new $same
        Check ((Get-Text (Join-Path $stage 'previous\ItemFever.exe')) -eq $(if ($same) { 'two' } else { 'three' })) "a mod built again, and it is the same mod: $same"
    }
}

Write-Host ''
if ($script:failed) { Write-Host "$($script:failed) window job tests failed." -ForegroundColor Red; exit 1 }
Write-Host 'All window job tests passed.'
exit 0   # GitHub's step would otherwise end with the code of the last program, which failed on purpose
