# mkw100 netplay from the menus, on one PC: opens -Windows normal game windows, each with its own
# portable stage (hard links to the exe and DLLs, a copy of the stage's save, controller bindings and
# shader cache) under build-logs/netplay/<Name>/w<n>, so they can host and join each other through the
# in-game online panel (the menus' online button, or F10 > Online). Host with "Only this PC" ticked and
# join 127.0.0.1.
#
# -Bot join: also a headless player that waits in its own main menu, joins the room at 127.0.0.1:-Port
#            once a window opens it, and races every race the host starts until the room closes.
# -Bot host: a headless host that opens a room at 127.0.0.1:-Port and starts a race whenever 2 players
#            are in the room (the joiner's view: join 127.0.0.1 from a window).
#
#   .\scripts\mkw100\play-netplay-menu.ps1 -Windows 1 -Bot join
#   .\scripts\mkw100\play-netplay-menu.ps1 -Windows 1 -Bot host
#   .\scripts\mkw100\play-netplay-menu.ps1 -Windows 2
#   .\scripts\mkw100\play-netplay-menu.ps1 -Windows 1 -Bot none -OnlinePages
#   .\scripts\mkw100\play-netplay-menu.ps1 -Windows 1 -Bot worldwide
#
# -OnlinePages: the Nintendo WFC button opens the game's own online pages on MKW100's online
#               (MKW100_NETPLAY_WFC=1, netplay_wfc.cpp) instead of the online panel.
# -Bot worldwide (sets -OnlinePages): a headless bot that serves the online lobby (UDP 7200) and,
#               once a window searches Worldwide > VS, goes online itself and joins that room; it
#               votes, races (the scripted driver) and votes again with the window.
#
# Each run gets a new folder (-Name, or the time). It refuses to start while any game is running.
param(
    [string]$Name = '',
    [ValidateRange(0, 4)][int]$Windows = 2,
    [ValidateSet('none', 'join', 'host', 'worldwide')][string]$Bot = 'none',
    [int]$Port = 7100,
    [string]$Exe = '',
    # A play folder with the runtime DLLs and a Config.toml whose nand_root holds a save with a license.
    [string]$Stage = '',
    # The bot host's race.
    [string]$Course = '0x08',
    [ValidateRange(2, 255)][int]$Players = 12,
    [switch]$OnlinePages
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$root = Split-Path $repo -Parent
if (!$Exe) { $Exe = Join-Path $repo 'native-build-win/WiiCompiled.exe' }
if (!$Stage) { $Stage = Join-Path $root 'MKW100-094/play-094' }
$configPath = Join-Path $Stage 'UserData/Config.toml'
foreach ($path in @($Exe, $Stage, $configPath)) {
    if (!(Test-Path -LiteralPath $path)) { throw "Missing: $path" }
}
$busy = Get-Process | Where-Object { $_.ProcessName -match '^(WiiCompiled|RetroRewind|ItemFever|FormulaKart|InsaneKart|SplitScreen8|MKW100(?!-server))' }
if ($busy) { throw ('A game is running (' + (($busy | ForEach-Object ProcessName) -join ', ') + '); not starting.') }

$configText = [IO.File]::ReadAllText($configPath)
$save = if ($configText -match '(?m)^nand_root\s*=\s*"([^"]+)"') { $Matches[1] } else { Join-Path $Stage 'UserData/NAND' }
if (!(Test-Path -LiteralPath $save)) { throw "Missing the stage's save: $save" }
if (!$Name) { $Name = 'menu-' + (Get-Date -Format 'MMdd-HHmmss') }
$out = Join-Path $repo "build-logs/netplay/$Name"
for ($n = 2; Test-Path $out; ++$n) { $out = Join-Path $repo "build-logs/netplay/$Name-$n" }
New-Item -ItemType Directory -Force $out | Out-Null
if ($Bot -eq 'worldwide') { $OnlinePages = $true }
if ($OnlinePages) { $env:MKW100_NETPLAY_WFC = '1' }  # the games started below inherit it
# Every racer's state every 30 race frames in each game's stdout: a play-test's desync can be
# located afterwards (its first racer and frame). Not part of the race.
$env:MKW100_TEST_TRACE_EVERY = '30'

function New-Stage([string]$Dir, [bool]$Bindings) {
    New-Item -ItemType Directory -Force (Join-Path $Dir 'UserData') | Out-Null
    New-Item -ItemType HardLink -Path (Join-Path $Dir 'WiiCompiled.exe') -Target (Resolve-Path $Exe).Path | Out-Null
    Get-ChildItem -LiteralPath $Stage -File | Where-Object { $_.Extension -in '.dll', '.bin', '.db' } | ForEach-Object {
        New-Item -ItemType HardLink -Path (Join-Path $Dir $_.Name) -Target $_.FullName | Out-Null
    }
    foreach ($folder in @('mkw100_assets', 'rank_icons')) {
        $source = Join-Path $Stage $folder
        if (Test-Path $source) { New-Item -ItemType Junction -Path (Join-Path $Dir $folder) -Target $source | Out-Null }
    }
    Set-Content -LiteralPath (Join-Path $Dir 'portable.txt') -Value '1' -Encoding ascii
    $cache = Join-Path $Stage 'UserData/Cache'
    if (Test-Path $cache) { Copy-Item -LiteralPath $cache -Destination (Join-Path $Dir 'UserData/Cache') -Recurse }
    if ($Bindings) {
        Get-ChildItem -LiteralPath (Join-Path $Stage 'UserData') -File | Where-Object { $_.Name -ne 'Config.toml' } |
            ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $Dir 'UserData') }
    }
    $copy = Join-Path $Dir 'UserData/NAND'
    Copy-Item -LiteralPath $save -Destination $copy -Recurse
    $text = [regex]::Replace($configText, '(?m)^nand_root\s*=.*$', ('nand_root = "' + $copy.Replace('\', '/') + '"'))
    [IO.File]::WriteAllText((Join-Path $Dir 'UserData/Config.toml'), $text, [Text.UTF8Encoding]::new($false))
}

for ($n = 0; $n -lt $Windows; ++$n) {
    $dir = Join-Path $out "w$n"
    New-Stage $dir $true
    Start-Process -FilePath (Join-Path $dir 'WiiCompiled.exe') -WorkingDirectory $dir `
        -RedirectStandardOutput (Join-Path $dir 'stdout.txt') -RedirectStandardError (Join-Path $dir 'stderr.txt') | Out-Null
    Write-Host "window ${n}: $dir"
}
if ($Bot -ne 'none') {
    $dir = Join-Path $out 'bot'
    New-Stage $dir $false
    # A player of its own: the main menu (--boot-menu), then the room the way the panel plays it.
    $arguments = @('--race-auto', '--headless', '--lockstep', '--boot-menu', '--netplay-name=bot', '--netplay-auto-races=0')
    if ($Bot -eq 'worldwide') {
        # The online pages' own test driver: it serves the lobby, waits for a searching player,
        # then taps through to Worldwide > VS. The variables reach only this process.
        $arguments = @('--headless', '--boot-menu', '--race-auto', '--netplay-name=bot')
        $env:MKW100_NETPLAY_WFC_TEST = '1'
        $env:MKW100_NETPLAY_WFC_TEST_WAIT = '1'
        $env:MKW100_NETPLAY_LOBBY_SERVE = '7200'
    } elseif ($Bot -eq 'join') {
        $arguments += "--netplay-auto-join=127.0.0.1:$Port"
    } else {
        $arguments += @("--netplay-auto-host=$Port", '--netplay-auto-start=2', "--netplay-auto-race=${Course}:$Players")
    }
    Start-Process -FilePath (Join-Path $dir 'WiiCompiled.exe') -ArgumentList $arguments -WorkingDirectory $dir -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $dir 'stdout.txt') -RedirectStandardError (Join-Path $dir 'stderr.txt') | Out-Null
    Write-Host "bot (${Bot}): $dir"
    foreach ($name in 'MKW100_NETPLAY_WFC_TEST', 'MKW100_NETPLAY_WFC_TEST_WAIT', 'MKW100_NETPLAY_LOBBY_SERVE') {
        Remove-Item "Env:$name" -ErrorAction SilentlyContinue
    }
}
Write-Host "Logs: $out\<w0|w1|bot>\stderr.txt (netplay lines) and stdout.txt (race results)"
if ($OnlinePages) { Remove-Item Env:MKW100_NETPLAY_WFC -ErrorAction SilentlyContinue }
Remove-Item Env:MKW100_TEST_TRACE_EVERY -ErrorAction SilentlyContinue
