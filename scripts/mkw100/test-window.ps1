# Tests the whole MKW100 window in one go: compiles it, presses its buttons against the made-up jobs (window-fake-jobs.ps1) and
# against the real ones (window.ps1) in a made-up MKW100 folder, and draws every page as a picture.
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\mkw100\test-window.ps1 [-Pictures <folder>]
# No game, no build of it, no network, no sound, and no window opens. About two minutes. It ends with "passed n of m" and code 0 or 1.
# It works in a new folder in Windows' folder for temporary files, and deletes it. -Work <new folder> keeps everything there.
# The jobs by themselves: test-window-jobs.ps1.
param([string]$Work = '', [string]$Pictures = '')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$keep = [bool]$Work
# TEMP can be a short name like C:\Users\SOMEBO~1, which is not what the programs print.
if (!$keep) { $Work = Join-Path $env:LOCALAPPDATA ('Temp\mkw100-test-' + [Guid]::NewGuid().ToString('N').Substring(0, 8)) }
if (Test-Path -LiteralPath $Work) { throw "Choose a folder that does not exist yet: $Work" }
$Work = (New-Item -ItemType Directory $Work).FullName
$clock = [Diagnostics.Stopwatch]::StartNew()
$script:passed = 0; $script:failed = 0
function Check([bool]$Good, [string]$What, [string]$Seen = '') {
    if ($Good) { $script:passed++; Write-Host "ok      $What" }
    else { $script:failed++; Write-Host "FAILED  $What$(if ($Seen) { "`n        $Seen" })" -ForegroundColor Red }
}
foreach ($name in @('MKW100_WINDOW_JOBS', 'MKW100_WINDOW_TEST', 'MKW100_FAKE', 'MKW100_FAKE_STATE')) { [Environment]::SetEnvironmentVariable($name, $null) }

# --- starting the program ---------------------------------------------------------------------------

# Each start gets its own folder for temporary files, so that two at the same time don't see each other's.
$script:starts = 0
function Start-Window([string]$File, [string]$Arguments) {
    $info = New-Object Diagnostics.ProcessStartInfo $File, $Arguments
    $info.UseShellExecute = $false; $info.CreateNoWindow = $true; $info.RedirectStandardInput = $info.RedirectStandardOutput = $true
    $info.StandardOutputEncoding = New-Object Text.UTF8Encoding $false
    $script:starts++
    $own = (New-Item -ItemType Directory (Join-Path $Work "temporary $($script:starts)")).FullName
    $info.EnvironmentVariables['TEMP'] = $info.EnvironmentVariables['TMP'] = $own
    $process = [Diagnostics.Process]::Start($info)
    $process.StandardInput.Close()
    return @{ process = $process; text = $process.StandardOutput.ReadToEndAsync() }
}
# @{ code; text }. What takes far too long is ended, with everything it started.
function Wait-Window($Run, [int]$Seconds) {
    $ended = $Run.process.WaitForExit($Seconds * 1000)
    if (!$ended) { $Run.process.Kill(); $Run.process.WaitForExit() }
    $code = if ($ended) { $Run.process.ExitCode } else { -1 }
    $Run.process.Dispose()
    return @{ code = $code; text = $Run.text.Result + $(if (!$ended) { "`nended after $Seconds seconds" }) }
}
# The program's own tests, line by line.
function Add-Tests($Ran, [string]$Name) {
    Write-Host "`n$Name"
    Write-Host $Ran.text.TrimEnd()
    $good = [regex]::Matches($Ran.text, '(?m)^ok      ').Count
    $bad = [regex]::Matches($Ran.text, '(?m)^FAILED  ').Count
    $script:passed += $good; $script:failed += $bad
    if (($Ran.code -ne 0 -and $bad -eq 0) -or $good + $bad -eq 0) { Check $false "$Name ended well" "code $($Ran.code)" }
}

try {
    Write-Host 'The program'
    $build = Join-Path $PSScriptRoot 'build-window.ps1'
    $said = @(& (Join-Path $PSHOME 'powershell.exe') -NoProfile -ExecutionPolicy Bypass -File $build)
    $code = $LASTEXITCODE
    $program = if ($said.Count -gt 0) { [string]$said[-1] } else { '' }
    Check ($code -eq 0 -and $said.Count -eq 1 -and (Test-Path -LiteralPath $program)) 'it is compiled, without a warning' ($said -join "`n")
    if (!(Test-Path -LiteralPath $program)) { throw 'Nothing can be tested without the program.' }

    # --- a made-up PC -------------------------------------------------------------------------------

    . (Join-Path $PSScriptRoot 'window-test-folders.ps1')
    $seed = Join-Path $Work 'seed'; $remote = Join-Path $Work 'remote.git'; $library = Join-Path $Work 'library'
    $target = Join-Path $Work "J${Accent}rg's [1] games & more\MKW100"
    New-Repo $seed
    # The real parts that the program itself uses, and the real list of what git leaves alone.
    foreach ($file in @('Build-MKW100.ps1', 'MKW100.cmd', 'scripts\mkw100\build-window.ps1', 'docs\mkw100\pictures\start-10240.jpg') +
        @(Get-ChildItem -LiteralPath (Join-Path $Source 'window') -File | ForEach-Object { "window\$($_.Name)" })) {
        [IO.Directory]::CreateDirectory((Split-Path -Parent (Join-Path $seed $file))) | Out-Null
        [IO.File]::Copy((Join-Path $Source $file), (Join-Path $seed $file), $true)
    }
    Put (Join-Path $seed '.gitignore') ((Get-Text (Join-Path $Source '.gitignore')) + "`n/plan.json`n")
    # git refuses submodules from a folder otherwise.
    $env:GIT_CONFIG_COUNT = '1'; $env:GIT_CONFIG_KEY_0 = 'protocol.file.allow'; $env:GIT_CONFIG_VALUE_0 = 'always'
    Git-In $Work @('init', '-q', '-b', 'main', $library) | Out-Null
    [IO.Directory]::Move((Join-Path $seed 'aurora-main\cmake'), (Join-Path $library 'cmake'))
    Put (Join-Path $library 'CMakeLists.txt') 'made up'
    [IO.Directory]::Delete((Join-Path $seed 'aurora-main'), $true)
    Git-In $library @('add', '-A') | Out-Null; Git-In $library @('commit', '-q', '-m', 'library') | Out-Null
    Git-In $seed @('init', '-q', '-b', 'main') | Out-Null
    Git-In $seed @('submodule', 'add', '-q', $library, 'aurora-main') | Out-Null
    Git-In $seed @('add', '-A') | Out-Null; Git-In $seed @('commit', '-q', '-m', 'one') | Out-Null
    Git-In $Work @('clone', '-q', '--bare', $seed, $remote) | Out-Null
    Git-In $seed @('remote', 'add', 'origin', $remote) | Out-Null

    $wii = Join-Path $Work "Wii [2] $Accent"
    New-Wii $wii
    $settings = Join-Path $Work 'settings of the player'; $usual = Join-Path $settings 'CT-MKWII\Recomp\Install'
    New-Wii $usual
    Put (Join-Path $usual 'install-state.json') (ConvertTo-Json @{ RetroRewindRoot = (Join-Path $Mods 'RetroRewind6') })
    # A PC on which winget "installs" Git and .NET.
    $fresh = Join-Path $Work 'fresh'; $later = Join-Path $Work 'later'
    New-Program $fresh 'winget' "Found it`r`n"
    New-Program $later 'git'
    Put (Join-Path $fresh 'winget.copies') ((@("$later\git.exe|$fresh\git.exe") + @('dotnet.exe', 'dotnet.out' | ForEach-Object { "$Tools\$_|$fresh\$_" })) -join "`r`n")
    $pages = Join-Path $Work 'pages'
    [IO.Directory]::CreateDirectory($pages) | Out-Null
    Put (Join-Path $Work 'world.json') (ConvertTo-Json ([ordered]@{ target = $target; seed = $seed; remote = $remote; wii = $wii; moved = (Join-Path $Work "WiiCompiled moved [3] $Accent")
        settings = $settings; mods = $Mods; tools = $Tools; git = $GitFolder; fresh = $fresh; empty = $NoTools; standin = $StandIn; pages = $pages }))
    # The program alone, in a folder with nothing else.
    $alone = Join-Path $Work 'downloads'
    [IO.Directory]::CreateDirectory($alone) | Out-Null
    $single = Join-Path $alone 'MKW100.exe'
    [IO.File]::Copy($program, $single)

    # --- the tests ----------------------------------------------------------------------------------

    # Programs that mostly wait for PowerShell, so they run side by side.
    $madeUp = @(1..3 | ForEach-Object { Start-Window $program "--self-test --part $_/3" })
    $story = Start-Window $single "--self-test `"$Work`""
    for ($i = 0; $i -lt 3; ++$i) { Add-Tests (Wait-Window $madeUp[$i] 600) "The buttons, with made-up jobs, part $($i + 1) of 3" }
    Add-Tests (Wait-Window $story 600) 'From the program alone to the newest version, with the real jobs'

    Write-Host "`nStarting, ending and the pictures"
    # Started twice. --start-test does all that a start does, but opens no window.
    $own = @(Get-ChildItem -LiteralPath (Join-Path $target 'build-window') -Filter 'MKW100.exe' -Recurse -File -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | ForEach-Object { $_.FullName })
    Check ($own.Count -ge 1) 'the made-up MKW100 folder has its own window'
    if ($own.Count -gt 0) {
        $first = Start-Window $own[0] '--start-test 20'
        for ($i = 0; $i -lt 20; ++$i) {
            $second = Wait-Window (Start-Window $own[0] '--start-test') 30
            if ($second.text -match 'open already') { break }
            # The second one was quicker, so it was the only one. Then the first may have seen it, and has ended.
            if ($first.process.WaitForExit(500)) { [void](Wait-Window $first 30); $first = Start-Window $own[0] '--start-test 20' }
        }
        $first = Wait-Window $first 30
        Check ($second.text -match 'a window is open already' -and $first.text -match 'called to the front' -and $first.text.Contains("opens a window for $target")) 'started twice: the second one only calls the first' ($first.text + $second.text)
    }
    # The program is ended from outside in the middle of an installation.
    $mark = Join-Path $target 'build-logs\hanging.txt'
    Remove-Item -LiteralPath $mark -Force -ErrorAction SilentlyContinue
    $hold = Start-Window $single "--self-test `"$Work`" hold"
    $ids = @()
    for ($i = 0; $i -lt 600 -and $ids.Count -lt 3 -and !$hold.process.HasExited; ++$i) {
        Start-Sleep -Milliseconds 100
        if (Test-Path -LiteralPath $mark) { try { $ids = @(([IO.File]::ReadAllText($mark)) -split ' ' | Where-Object { $_ }) } catch { } }
    }
    $there = @(Get-Process -Id $ids -ErrorAction SilentlyContinue).Count
    if (!$hold.process.HasExited) { $hold.process.Kill() }
    $ended = Wait-Window $hold 10
    for ($i = 0; $i -lt 50 -and @(Get-Process -Id $ids -ErrorAction SilentlyContinue).Count -gt 0; ++$i) { Start-Sleep -Milliseconds 100 }
    Check ($ids.Count -eq 3 -and $there -eq 3 -and @(Get-Process -Id $ids -ErrorAction SilentlyContinue).Count -eq 0) 'the program is ended in the middle: all it started has ended too' "processes $($ids -join ' '), running $there. $($ended.text)"

    # MKW100.cmd, with a small program in place of the window.
    $starter = Join-Path $Work "start [4] it's & $Accent"
    foreach ($file in @('MKW100.cmd', 'scripts\mkw100\build-window.ps1', 'window\app.manifest', 'window\mkw100.ico')) {
        [IO.Directory]::CreateDirectory((Split-Path -Parent (Join-Path $starter $file))) | Out-Null
        [IO.File]::Copy((Join-Path $Source $file), (Join-Path $starter $file))
    }
    $run = { param($Main, $With = '') Put (Join-Path $starter 'window\Main.cs') $Main
        Wait-Window (Start-Window (Join-Path $env:SystemRoot 'System32\cmd.exe') "/d /c `"`"$starter\MKW100.cmd`" $With`"") 60 }
    $ran = & $run 'static class P { static int Main() { System.IO.File.WriteAllText("started.txt", "x"); return 0; } }'
    Check ($ran.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $starter 'started.txt')) -and $ran.text -notmatch 'could not') 'MKW100.cmd builds and starts the window, and goes away' $ran.text
    foreach ($bad in @(@('broken', 'static class P { oops }'), @('one that ends at once', 'static class P { static int Main() { return 3; } }'))) {
        $ran = & $run $bad[1]
        Check ($ran.code -eq 1 -and $ran.text -match 'could not be started.*Install-MKW100\.cmd') "MKW100.cmd with a window that is $($bad[0]) names the other way" $ran.text
    }
    # Started by the shortcut, whose black window is minimised. The second window it opens when something is wrong is only named here.
    $whole = Get-Text (Join-Path $starter 'MKW100.cmd')
    $named = $whole.Replace('start "MKW100" /d', 'echo ONCE MORE /d')
    Check ($named -ne $whole) 'the second window of MKW100.cmd --shortcut can be left out here'
    if ($named -ne $whole) {
        Put (Join-Path $starter 'MKW100.cmd') $named
        [IO.File]::Delete((Join-Path $starter 'started.txt'))
        $ran = & $run 'static class P { static int Main() { System.IO.File.WriteAllText("started.txt", "x"); return 0; } }' '--shortcut'
        Check ($ran.code -eq 0 -and (Test-Path -LiteralPath (Join-Path $starter 'started.txt')) -and $ran.text -notmatch 'could not|ONCE MORE') 'MKW100.cmd --shortcut, as the shortcut calls it' $ran.text
        $ran = & $run 'static class P { oops }' '--shortcut'
        Check ($ran.code -eq 1 -and $ran.text -match 'ONCE MORE /d ".*\\start \[4\] it''s & .*\\\." ".*\\cmd\.exe" /d /c \.\\MKW100\.cmd' -and $ran.text -notmatch 'could not be started') '... and when something is wrong, a window of normal size says what' $ran.text
        # What that one runs, in its folder.
        $info = New-Object Diagnostics.ProcessStartInfo $env:ComSpec, '/d /c .\MKW100.cmd'
        $info.WorkingDirectory = $starter; $info.UseShellExecute = $false; $info.CreateNoWindow = $true; $info.RedirectStandardInput = $info.RedirectStandardOutput = $true
        $second = [Diagnostics.Process]::Start($info); $second.StandardInput.Close(); $text = $second.StandardOutput.ReadToEnd(); $second.WaitForExit()
        Check ($second.ExitCode -eq 1 -and $text -match 'could not be started') '... with the way around it' $text
    }

    $drawn = if ($Pictures) { [IO.Directory]::CreateDirectory($Pictures).FullName } else { Join-Path $Work 'pictures' }
    foreach ($scale in @('1', '1.5')) {
        $folder = Join-Path $drawn "scale-$scale"
        $ran = Wait-Window (Start-Window $program "--pictures `"$folder`" --scale $scale") 120
        $files = @(Get-ChildItem -LiteralPath $folder -Filter '*.png' -File -ErrorAction SilentlyContinue)
        # An empty page would be a few KB.
        Check ($ran.code -eq 0 -and $files.Count -ge 40 -and @($files | Where-Object { $_.Length -lt 8000 }).Count -eq 0) "$($files.Count) pictures at scale $scale" $ran.text
    }
} catch {
    Check $false 'the tests themselves' "$($_.Exception.Message)`n$($_.ScriptStackTrace)"
} finally {
    if (!$keep) {
        # Links go first and as links, so that nothing behind one is deleted.
        $links = { param($In) foreach ($one in @(Get-ChildItem -LiteralPath $In -Directory -Force -ErrorAction SilentlyContinue)) {
            if ($one.Attributes -band [IO.FileAttributes]::ReparsePoint) { [IO.Directory]::Delete($one.FullName, $false) } else { & $links $one.FullName } } }
        & $links $Work
        for ($i = 0; $i -lt 10 -and (Test-Path -LiteralPath $Work); ++$i) { Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue; if (Test-Path -LiteralPath $Work) { Start-Sleep -Milliseconds 500 } }
        if (Test-Path -LiteralPath $Work) { Write-Host "This folder could not be deleted: $Work" }
    }
}
Write-Host ''
Write-Host "passed $($script:passed) of $($script:passed + $script:failed) ($([int]$clock.Elapsed.TotalSeconds) s)" -ForegroundColor $(if ($script:failed) { 'Red' } else { 'Green' })
if ($script:failed) { exit 1 }
exit 0
