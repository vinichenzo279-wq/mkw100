# Shared by Install-MKW100.ps1, Build-MKW100.ps1, Update-MKW100.ps1, previous-version.ps1 and window.ps1: what belongs to
# the program in a play folder (a "stage"), what is the player's, and the checks all of them need. Dot-source it; it does nothing by itself.
# Saves, settings and recordings are never part of a version: they stay in UserData when versions change.

# The play folders of this checkout that hold a game.
function Get-PlayStages([string]$Repo) {
    return @(Get-ChildItem -LiteralPath $Repo -Directory -Filter 'play*' -ErrorAction SilentlyContinue |
        Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'portable.txt') } | ForEach-Object { $_.FullName })
}

# Play folders of games that MKW100 no longer builds. Installing and updating never change, copy or
# delete anything in them.
$RetiredStages = @('play-ikw', 'play-fkw')
function Test-Retired([string]$Stage) { return (Split-Path -Leaf $Stage) -in $RetiredStages }

# An empty MyStuff in each play folder, where the player's own tracks, textures and music go (runtime/src/hle/my_stuff.cpp).
# It is the player's: what is there is never touched, and like UserData it is no part of a version. The game starts without it too.
function Add-MyStuff([string]$Repo) {
    foreach ($stage in @(Get-PlayStages $Repo | Where-Object { !(Test-Retired $_) })) {
        $folder = Join-Path $stage 'MyStuff'
        if (Test-Path -LiteralPath $folder) { continue }
        try { [void][IO.Directory]::CreateDirectory($folder) } catch { Write-Warning "The folder $folder could not be made: $($_.Exception.Message)" }
    }
}

# One line for each of them that is there, for the end of an installation.
function Get-RetiredNotes([string]$Repo) {
    foreach ($stage in @(Get-PlayStages $Repo | Where-Object { Test-Retired $_ })) {
        $exe = @(Get-ChildItem -LiteralPath $stage -Filter '*.exe' -File)
        if ($exe.Count -eq 0) { continue }
        $name = Split-Path -Leaf $stage
        "The game in $name was not updated: MKW100 no longer builds it. It stays as it is, with its saves; start it with $name\$($exe[0].Name)."
    }
}

# One line for each game that is still older after an update without the window, which builds only the normal game and the
# mod that was installed last.
function Get-OlderNotes([string]$Repo, [string]$Git, [string]$Commit, [string]$Name) {
    foreach ($stage in @(Get-PlayStages $Repo | Where-Object { !(Test-Retired $_) })) {
        $version = Get-StageVersion $stage
        if (Test-SameGame $Repo $Git $version $Commit $Name) { continue }
        "The game in $(Split-Path -Leaf $stage) is still $(if ($version) { $version -replace '\+.*$', '' } else { 'an older one' }). MKW100.cmd brings every game in this folder up to date: press Update there."
    }
}

# A game running from one of these folders, or nothing.
function Get-RunningGames([string[]]$Stages) {
    $roots = @($Stages | ForEach-Object { [IO.Path]::GetFullPath($_).TrimEnd('\') + '\' })
    return @(Get-Process -ErrorAction SilentlyContinue | Where-Object {
        $path = $null
        try { $path = $_.Path } catch { }
        $path -and @($roots | Where-Object { $path.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }).Count -gt 0
    })
}

# A Python that runs, or nothing. Windows 11 comes with a python.exe on PATH that only opens the Microsoft Store,
# and python.org's installer leaves the py launcher even where its own folder is not on PATH.
$PythonHelp = 'Install Python from python.org with "Add python.exe to PATH" ticked (or run: winget install Python.Python.3.13), close this window and start again.'
function Find-Python {
    $preference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    # The Store's py.exe would otherwise download a Python by itself when it is only asked for one.
    $automatic = $env:PYTHON_MANAGER_AUTOMATIC_INSTALL
    $env:PYTHON_MANAGER_AUTOMATIC_INSTALL = 'false'
    try {
        foreach ($name in @('python.exe', 'py.exe')) {
            foreach ($tool in @(Get-Command $name -CommandType Application -All -ErrorAction SilentlyContinue)) {
                try {
                    # In hex: Python prints in Windows' code page and PowerShell reads in the console's, and the two
                    # have different numbers for the accent in C:\Users\J(o-umlaut)rg.
                    $hex = [string](@(& $tool.Source -I -c "import sys; print(sys.executable.encode('utf-8').hex() if sys.version_info >= (3, 8) else '')" 2>$null) | Select-Object -Last 1)
                    if ($LASTEXITCODE -ne 0 -or $hex -notmatch '^([0-9a-f]{2})+$') { continue }
                    $path = [Text.Encoding]::UTF8.GetString([byte[]]@([regex]::Matches($hex, '..') | ForEach-Object { [Convert]::ToByte($_.Value, 16) }))
                    if (Test-Path -LiteralPath $path) { return $path }
                } catch { }
            }
        }
    } finally {
        $ErrorActionPreference = $preference
        $env:PYTHON_MANAGER_AUTOMATIC_INSTALL = $automatic
    }
    return $null
}

# A folder as the player typed or dragged it, as a full path without a backslash at the end: Windows PowerShell 5.1
# hands "D:\My Packs\RetroRewind6\" to a program in a way that joins it with the next argument.
function Get-TypedPath([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path.Trim().Trim('"'))
    if ($full -eq [IO.Path]::GetPathRoot($full)) { return $full }
    return $full.TrimEnd('\')
}

# The game files: the ones that the button "Choose your European game file" of the window unpacked into this folder, or else
# WiiCompiled's. With files of its own here, WiiCompiled may have been installed with any version of the game.
# (Functions and no variables: the scripts that use this file have names of their own.)
function Get-OwnGameFolder([string]$Repo) { return Join-Path $Repo 'game-files' }
function Get-OwnGame([string]$Repo) {
    $data = Join-Path (Get-OwnGameFolder $Repo) 'GameAssets\DATA'
    if (Test-Path -LiteralPath (Join-Path $data 'sys\fst.bin')) { return $data }
    return ''
}
function Get-GameData([string]$Repo, [string]$InstallRoot) {
    $own = Get-OwnGame $Repo
    if ($own) { return $own }
    return Join-Path $InstallRoot 'GameAssets\DATA'
}
# The build takes the two programs of the game from Assets\. Where they are missing, they come from the files unpacked here.
function Copy-OwnPrograms([string]$Repo) {
    $data = Get-OwnGame $Repo
    if (!$data) { return }
    foreach ($file in @('sys\main.dol', 'files\rel\StaticR.rel')) {
        $copy = Join-Path $Repo "Assets\$(Split-Path -Leaf $file)"
        if ((Test-Path -LiteralPath $copy) -or !(Test-Path -LiteralPath (Join-Path $data $file))) { continue }
        [IO.Directory]::CreateDirectory((Split-Path -Parent $copy)) | Out-Null
        Copy-Item -LiteralPath (Join-Path $data $file) -Destination $copy
    }
}

# The Retro Rewind folder the WiiCompiled installer recorded, if any.
function Get-RecordedRetroRewind([string]$InstallRoot) {
    $state = Join-Path $InstallRoot 'install-state.json'
    if (!(Test-Path -LiteralPath $state)) { return $null }
    $json = [IO.File]::ReadAllText($state) | ConvertFrom-Json
    if ($json.PSObject.Properties['RetroRewindRoot'] -and $json.RetroRewindRoot) { return [string]$json.RetroRewindRoot }
    return $null
}
# Accepts the RetroRewind6 folder itself or the folder holding it; returns the RetroRewind6 path.
function Resolve-RetroRewindPack([string]$Path) {
    $Path = Get-TypedPath $Path
    foreach ($candidate in @($Path, (Join-Path $Path 'RetroRewind6'))) {
        if (Test-Path -LiteralPath (Join-Path $candidate 'Binaries\Code.pul')) { return $candidate }
    }
    throw "Not a Retro Rewind folder (no Binaries\Code.pul): $Path"
}
# Item Fever: the folder holding ItemFever\ and riivolution\, or ItemFever\ itself; returns ItemFever\.
# A ZIP is often unpacked into a folder of its own, so one folder further down is looked at too.
function Resolve-ItemFeverPack([string]$Path) {
    $Path = Get-TypedPath $Path
    $below = @(if (Test-Path -LiteralPath $Path) { Get-ChildItem -LiteralPath $Path -Directory -ErrorAction SilentlyContinue | ForEach-Object { Join-Path $_.FullName 'ItemFever' } })
    foreach ($candidate in @((Join-Path $Path 'ItemFever'), $Path) + $below) {
        $xml = Join-Path (Split-Path -Parent $candidate) 'riivolution\ItemFever.xml'
        if ((Test-Path -LiteralPath (Join-Path $candidate 'Binaries\Code.pul')) -and (Test-Path -LiteralPath $xml)) {
            return $candidate
        }
    }
    throw "Not an Item Fever download (needs ItemFever\Binaries\Code.pul and riivolution\ItemFever.xml beside it): $Path"
}
# MKWii 8P Splitscreen: the unzipped release folder (holding payload\mkw\Code.pul), or the folder above it.
function Resolve-SplitScreen8Release([string]$Path) {
    $Path = Get-TypedPath $Path
    $candidates = @($Path) + @(if (Test-Path -LiteralPath $Path) { Get-ChildItem -LiteralPath $Path -Directory -Filter 'mkwii-8p-splitscreen-*' -ErrorAction SilentlyContinue |
        ForEach-Object { $_.FullName } })
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath (Join-Path $candidate 'payload\mkw\Code.pul')) { return $candidate }
    }
    throw "Not an MKWii 8P Splitscreen release (needs payload\mkw\Code.pul): $Path"
}

# --- what the PC needs; each of these gives a sentence, or '' when all is well ---

# A first build with Retro Rewind fills 1.5 GB (measured), and each further mod some more; a later one replaces most of its
# own files. What a stopped one has filled is there already.
function Get-NeededSpace([string]$Repo) {
    $build = Join-Path $Repo 'native-build-win'
    if (Test-Path -LiteralPath (Join-Path $build 'WiiCompiled.exe')) { return 2 }
    if (!(Test-Path -LiteralPath $build)) { return 3 }
    $there = 0.0
    foreach ($file in @(Get-ChildItem -LiteralPath $build -Recurse -File -Force -ErrorAction SilentlyContinue)) { $there += $file.Length }
    return [Math]::Max(2.0, [Math]::Round(3 - $there / 1GB, 1))
}
# Free space in GB where $Folder is, or $null where Windows doesn't say (a network folder).
function Get-FreeSpace([string]$Folder) {
    try { return [Math]::Round((New-Object IO.DriveInfo ([IO.Path]::GetPathRoot([IO.Path]::GetFullPath($Folder)))).AvailableFreeSpace / 1GB, 1) }
    catch { return $null }
}
function Get-SpaceProblem([string]$Folder, [double]$NeedGb) {
    $free = Get-FreeSpace $Folder
    if ($null -eq $free -or $free -ge $NeedGb) { return '' }
    $number = [Globalization.CultureInfo]::InvariantCulture
    return "MKW100 needs $($NeedGb.ToString($number)) GB of free space on drive $([IO.Path]::GetPathRoot([IO.Path]::GetFullPath($Folder)).TrimEnd('\')), and there are $($free.ToString($number)) GB."
}
# The game is built for x86-64-v3 (runtime/src/host_cpu_baseline.cpp). AVX2 stands for all of it here: no processor
# has one without the other. Called without Add-Type, which would start a compiler for it.
function Get-CpuProblem {
    try {
        # Older Windows versions don't know the question and would say no.
        if ([Environment]::OSVersion.Version.Build -lt 19041 -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') { return '' }
        $type = [AppDomain]::CurrentDomain.DefineDynamicAssembly((New-Object Reflection.AssemblyName 'MkwCpu'), 'Run').DefineDynamicModule('MkwCpu').DefineType('MkwCpu', 'Public')
        $method = $type.DefinePInvokeMethod('IsProcessorFeaturePresent', 'kernel32.dll', 'Public,Static,PinvokeImpl', 'Standard', [bool], @([uint32]), 'Winapi', 'Auto')
        $method.SetImplementationFlags('PreserveSig')
        if ($type.CreateType()::IsProcessorFeaturePresent(40)) { return '' }
    } catch { return '' }
    return 'The processor of this PC can''t run MKW100. It needs AVX2. Intel Core processors have that since 2013 and AMD processors since 2015, but many newer Pentium and Celeron models do not.'
}
# Windows 11 can refuse every program that is not signed or widely known, and one that was built on this PC is neither.
$SmartAppControlText = 'Smart App Control is on in Windows. It blocks programs that are built on your own PC, and MKW100 is one, so the build or the game will probably be stopped. Windows Security, App & browser control, shows it.'
function Test-SmartAppControl {
    $key = Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy' -ErrorAction SilentlyContinue
    return $null -ne $key -and $key.PSObject.Properties['VerifiedAndReputablePolicyState'] -and $key.VerifiedAndReputablePolicyState -eq 1
}
# $Lines: what "dotnet --list-sdks" prints, a line like "10.0.400 [C:\Program Files\dotnet\sdk]" for each.
function Get-SdkProblem([string[]]$Lines) {
    $found = @($Lines | Where-Object { $_ -match '^\d+\.\d' } | ForEach-Object { ($_ -split ' ')[0] })
    if ($found.Count -eq 0) { return 'dotnet is present but no SDK installed. Install the .NET SDK 10 (winget install Microsoft.DotNet.SDK.10; not the runtime), open a new window and start again.' }
    if (@($found | Where-Object { [int]($_ -split '\.')[0] -ge 8 }).Count -gt 0) { return '' }
    return "The .NET SDK on this PC is too old: found $($found -join ', '), and MKW100 needs 8 or newer. Install the .NET SDK 10 (winget install Microsoft.DotNet.SDK.10), open a new window and start again."
}
# The install's SDL source must be the version aurora is made for: aurora patches it during configure and
# stops with "SDL3 patch ... does not apply" on another one. WiiCompiled 0.2.x shipped an older SDL.
function Get-SdlProblem([string]$Dependencies, [string]$Aurora) {
    $header = Join-Path $Dependencies 'SDL\include\SDL3\SDL_version.h'
    $versions = Join-Path $Aurora 'cmake\AuroraDependencyVersions.cmake'
    if (!(Test-Path -LiteralPath $header) -or !(Test-Path -LiteralPath $versions)) { return '' }
    if ((Get-Content -LiteralPath $versions -Raw) -notmatch 'AURORA_SDL3_VERSION\s+"(\d+\.\d+\.\d+)"') { return '' }
    $want = $Matches[1]
    $text = Get-Content -LiteralPath $header -Raw
    $have = @(@('MAJOR', 'MINOR', 'MICRO') | ForEach-Object { if ($text -match "#define\s+SDL_${_}_VERSION\s+(\d+)") { $Matches[1] } }) -join '.'
    if ($have -notmatch '^\d+\.\d+\.\d+$' -or $have -eq $want) { return '' }
    if ([version]$have -gt [version]$want) {
        return ("Your WiiCompiled is newer than this MKW100 knows: it has SDL $have, and this MKW100 is made for SDL $want. " +
            'Update MKW100 with Update-MKW100.cmd. If there is no newer MKW100 yet, one will follow.')
    }
    return ("Your WiiCompiled install does not fit this MKW100: it has SDL $have, and MKW100 needs SDL $want. " +
        'Update WiiCompiled in Wheel Wizard, then run Install-MKW100.cmd again.')
}

# A link to a folder. Windows PowerShell reads -Target as a pattern, where [ ] and ` mean something else.
function New-Junction([string]$Link, [string]$Target) {
    New-Item -ItemType Junction -Path $Link -Target ([WildcardPattern]::Escape($Target.Replace('`', '``'))) -ErrorAction Stop | Out-Null
}

# --- is the game here the one of that source? ---

# Files that are never part of the built game: texts, pictures, and the programs around it.
function Test-GameFile([string]$Path) {
    $Path = $Path.Trim('"')
    if ($Path -match '^Launcher/NativeBuildFlags\.ps1$' -or $Path -match '^scripts/mkw100/(ss8/|third_party/|(combine_pul|pul_hooks|gecko_to_kamek|ss8_stage_pack|stage_rr_item_fever|merge_szs)\.py$)') { return $true }
    return $Path -notmatch '^(docs|window|scripts|Launcher|\.github|translator/tests)/|\.(md|cmd)$|^(LICENSE|Update-MKW100\.ps1|\.gitignore|\.gitattributes|\.recomp\.json)$'
}
# Whether a game with this version.txt was built from the same game files as $Commit, whose full name is $Name.
# Without git's answer only the same name counts.
function Test-SameGame([string]$Repo, [string]$Git, [string]$Version, [string]$Commit, [string]$Name) {
    if (!$Version) { return $false }
    if ($Version -eq $Name) { return $true }
    if (!$Git -or $Version -notmatch '-([0-9a-f]{7,40})$') { return $false }
    $ErrorActionPreference = 'Continue'
    $files = @(& $Git -C $Repo diff --name-only $Matches[1] $Commit -- 2>$null)
    return $LASTEXITCODE -eq 0 -and @($files | Where-Object { Test-GameFile $_ }).Count -eq 0
}

# What a step of the installation printed, kept until the next step, so that build-logs\build_failure.txt can say why
# one failed: players send that file, and the window it was printed in is gone by then.
$KeptOutput = New-Object 'System.Collections.Generic.List[string]'

# Runs a program and passes its lines on, errors included; the caller asks $LASTEXITCODE. Windows PowerShell 5.1 makes
# an error record of each line of a program's error output, and 'Stop' would end the script at the first one.
function Invoke-Kept([string]$Executable, [string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    $KeptOutput.Clear()
    $global:LASTEXITCODE = 9009   # a program that is not there leaves the code of the one before it
    try {
        & $Executable @Arguments 2>&1 | ForEach-Object {
            $line = if ($_ -is [Management.Automation.ErrorRecord]) { [string]$_.TargetObject } else { [string]$_ }
            $KeptOutput.Add($line)
            $line
        }
    } catch { $KeptOutput.Add($_.Exception.Message); throw }
    if ($LASTEXITCODE -eq 0) { $KeptOutput.Clear() }
}

# A line for the files that are meant to be sent to others: without the name of the user's own folder, which is often a
# person's name. The tools write it in several ways: C:\Users\Jane, C:/Users/Jane, C$:/Users/Jane (ninja), C:\\Users\\Jane
# (Python), C:\Users\JANEDO~1, /c/Users/Jane (git), and with the letters of another code page.
function Hide-UserFolder([string]$Text) {
    if ($env:USERPROFILE) {
        $own = (($env:USERPROFILE.TrimEnd('\').Split('\') | ForEach-Object { [regex]::Escape($_) }) -join '[\\/]+') -replace '^([A-Za-z]):', '$1\$?:'
        $Text = $Text -replace ($own + '(?=$|[\\/:;,"''\s)\]])'), '%USERPROFILE%'
    }
    return $Text -replace '(?i)((?:[a-z]\$?:|/[a-z])[\\/]+Users[\\/]+)(?!Public[\\/])[^\\/:;,"'']+', '$1(you)'
}

# The same for a report that is meant to be posted: also without the user's name, the PC's name, mail addresses and
# the addresses of servers and players. $More: other words that must not be in it.
function Hide-Private([string]$Text, [string[]]$More = @()) {
    $Text = Hide-UserFolder $Text
    foreach ($word in @($env:USERNAME, $env:COMPUTERNAME) + $More) {
        # A name of one or two letters ("PC") would take parts of normal sentences away; in a path it is gone already.
        if ($word -and $word.Trim().Length -ge 3) { $Text = $Text -replace ('(?i)(?<![A-Za-z0-9])' + [regex]::Escape($word.Trim()) + '(?![A-Za-z0-9])'), '(hidden)' }
    }
    $Text = $Text -replace '[A-Za-z0-9._%+\-]+@[A-Za-z0-9\-]+(\.[A-Za-z0-9\-]+)+', '(mail address)'
    $Text = $Text -replace '(?i)\b([a-z]+://)(?!(?:[a-z0-9\-]+\.)*(?:github\.com|microsoft\.com|nuget\.org|python\.org|git-scm\.com)(?:[/\s"'')]|$))[^\s/"'')]+', '$1(server)'
    $Text = $Text -replace '(?<![\d.])(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}(?:25[0-5]|2[0-4]\d|1?\d?\d)(?![\d.]*\d)(?::\d{1,5})?', '(server)'
    # IPv6; a time of day looks nearly the same.
    $Text = $Text -replace '(?i)(?<![\w:])(?!\d{1,2}:\d\d:\d\d(?![\w:]))(?=[0-9a-f:]*\d)(?:[0-9a-f]{0,4}:){2,7}[0-9a-f]{1,4}(?![\w:])', '(server)'
    # host.example.org:7200, but not main.cpp:120.
    $files = 'cpp|cc|c|h|hpp|inc|inl|s|asm|cs|py|ps1|psm1|cmd|bat|txt|md|yml|yaml|json|toml|xml|cmake|ninja|o|obj|a|lib|dll|exe|rel|dol|pul|szs|arc|brres|brsar|kmp|kcl|bin|db|dat|log|wgsl|hlsl|glsl'
    return $Text -replace "(?i)(?<![\w.\-\\/])(?:[a-z0-9\-]+\.)+(?!(?:$files):)[a-z]{2,}:\d{2,5}\b", '(server)'
}

# The failure file: the message, which version and what was being built, and the last lines of the step that failed.
function Save-BuildFailure([string]$Logs, [string]$Message, [string]$What) {
    $text = @(('BUILD_FAILED: ' + $Message), $What)
    $text = @($text | ForEach-Object { Hide-UserFolder $_ })
    $kept = @($KeptOutput | Where-Object { $_.Trim() } | Select-Object -Last 60 | ForEach-Object { Hide-UserFolder $_ } |
        ForEach-Object { '  ' + $_.Substring(0, [Math]::Min(400, $_.Length)) })
    if ($kept.Count -gt 0) { $text += @('What that step printed last:') + $kept }
    New-Item -ItemType Directory -Force -Path $Logs | Out-Null
    $text | Set-Content -LiteralPath (Join-Path $Logs 'build_failure.txt') -Encoding UTF8
}

# "MKW100 1.2.1, with Retro Rewind", for the logs.
function Get-BuildTitle([string]$Repo, [string]$ModName) {
    $file = Join-Path $Repo 'VERSION.txt'
    $version = if (Test-Path -LiteralPath $file) { ([string](Get-Content -LiteralPath $file -TotalCount 1)).Trim() } else { '(no VERSION.txt)' }
    return 'MKW100 ' + $version + $(if ($ModName) { ', with ' + $ModName } else { ', without a mod' })
}

$VersionFolders = @('rank_icons', 'mkw100_assets', 'wii_bootstrap')

function Get-VersionFiles([string]$Folder) {
    return @(Get-ChildItem -LiteralPath $Folder -File -Force | Where-Object {
        $_.Extension -in @('.exe', '.dll') -or $_.Name -in @('dsp_coef.bin', 'initial_pipeline_cache.db', 'version.txt') })
}

function Copy-Version([string]$From, [string]$To) {
    New-Item -ItemType Directory -Force $To | Out-Null
    # The exe last: a copy that was cut short has none and is not offered.
    $files = Get-VersionFiles $From
    foreach ($file in @($files | Where-Object { $_.Extension -ne '.exe' }) + @($files | Where-Object { $_.Extension -eq '.exe' })) {
        if ($file.Extension -eq '.exe') {
            foreach ($name in $VersionFolders) {
                $folder = Join-Path $From $name
                Wait-FolderFree { if (Test-Path -LiteralPath $folder) { Copy-Item -LiteralPath $folder -Destination $To -Recurse -Force -ErrorAction Stop } }
            }
        }
        Wait-FolderFree { Copy-Item -LiteralPath $file.FullName -Destination $To -Force -ErrorAction Stop }
    }
}

# Windows refuses to rename or delete a folder while any program has a file in it open: a virus scanner or
# OneDrive looking at the new files, or an Explorer window. That is mostly over in a moment, so try for a while.
$FolderWaitSeconds = 10
function Wait-FolderFree([scriptblock]$Do) {
    $until = [DateTime]::UtcNow.AddSeconds($FolderWaitSeconds)
    while ($true) {
        try { & $Do; return }
        catch {
            if ([DateTime]::UtcNow -ge $until) { throw }
            Start-Sleep -Milliseconds 250
        }
    }
}

# Gives a folder inside a stage its final name. When it stays in use, its files are copied to that name instead.
function Rename-StageFolder([string]$Folder, [string]$NewName) {
    $target = Join-Path (Split-Path -Parent $Folder) $NewName
    if (Test-Path -LiteralPath $target) { throw "$target is there already." }
    try { Wait-FolderFree { Rename-Item -LiteralPath $Folder -NewName $NewName -ErrorAction Stop }; return } catch { }
    try { Copy-Item -LiteralPath $Folder -Destination $target -Recurse -Force -ErrorAction Stop }
    catch {
        Remove-Item -LiteralPath $target -Recurse -Force -ErrorAction SilentlyContinue
        throw "Another program is using the files in $Folder (a virus scanner, OneDrive or an open window?). Close it or wait a little, then try again. $($_.Exception.Message)"
    }
    # What can't be deleted now is deleted the next time.
    Remove-Item -LiteralPath $Folder -Recurse -Force -ErrorAction SilentlyContinue
}

# Deletes one of our own folders inside a stage; refuses anything else.
function Remove-StageFolder([string]$Stage, [string]$Name) {
    if ($Name -notmatch '^(previous|previous\.new|previous\.old)$') { throw "Not a version folder: $Name" }
    $path = Join-Path $Stage $Name
    if (!(Test-Path -LiteralPath $path)) { return }
    if ((Get-Item -LiteralPath $path -Force).LinkType) { throw "$path is a link; not touching it." }
    Wait-FolderFree { if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Recurse -Force -ErrorAction Stop } }
}

# Copies the game in $Stage to $Stage\previous before $NewExe replaces it. Installing the same exe
# again keeps the older one that is there. $SameMod: the game in $Stage was built from the mod that $NewExe was built from.
function Save-PreviousVersion([string]$Stage, [string]$ExeName, [string]$NewExe, [bool]$SameMod = $false) {
    $current = Join-Path $Stage $ExeName
    if (!(Test-Path -LiteralPath $current)) { return }
    $hash = (Get-FileHash -LiteralPath $current).Hash
    if ($hash -eq (Get-FileHash -LiteralPath $NewExe).Hash) { return }
    $kept = Join-Path $Stage "previous\$ExeName"
    if (Test-Path -LiteralPath $kept) {
        # Without its version.txt the game here was stopped in the middle of being copied. The one that is kept is whole.
        if ((Get-StageVersion (Join-Path $Stage 'previous')) -and !(Get-StageVersion $Stage)) { return }
        # An installation that was stopped while it copied: this game is kept already, and by now other files are mixed in here.
        if ($hash -eq (Get-FileHash -LiteralPath $kept).Hash) { return }
        # The normal game is built again beside every mod, a little differently each time. It is still this version, like a mod that
        # is repaired.
        if ($SameMod -or $ExeName -eq 'WiiCompiled.exe') {
            $version = Get-StageVersion $Stage
            if ($version -and $version -notlike '*-changed' -and $version -eq (Get-StageVersion (Split-Path -Parent $NewExe))) { return }
        }
    }
    Remove-StageFolder $Stage 'previous.new'
    Copy-Version $Stage (Join-Path $Stage 'previous.new')
    Remove-StageFolder $Stage 'previous'
    Rename-StageFolder (Join-Path $Stage 'previous.new') 'previous'
}

# Swaps the game in $Stage with the one in $Stage\previous, so doing it twice changes nothing.
function Switch-Version([string]$Stage) {
    $previous = Join-Path $Stage 'previous'
    $earlier = @(Get-ChildItem -LiteralPath $previous -Filter '*.exe' -File -ErrorAction SilentlyContinue)
    if (!$earlier) { throw "No earlier version in $Stage." }
    # A swap that was cut short: previous.new has the game from here (its exe comes last), and here is none or the earlier one.
    # Then this goes on with that swap. Otherwise previous.new is a leftover.
    $here = @(Get-ChildItem -LiteralPath $Stage -Filter '*.exe' -File)
    $cutShort = @(Get-ChildItem -LiteralPath (Join-Path $Stage 'previous.new') -Filter '*.exe' -File -ErrorAction SilentlyContinue).Count -gt 0 -and
        ($here.Count -eq 0 -or (Get-FileHash -LiteralPath $here[0].FullName).Hash -eq (Get-FileHash -LiteralPath $earlier[0].FullName).Hash)
    if (!$cutShort) {
        Remove-StageFolder $Stage 'previous.new'
        Copy-Version $Stage (Join-Path $Stage 'previous.new')
    }
    # A version.txt or exe the earlier version does not have must not stay behind.
    foreach ($file in Get-VersionFiles $Stage) {
        if ($file.Extension -ne '.dll') { Wait-FolderFree { if (Test-Path -LiteralPath $file.FullName) { Remove-Item -LiteralPath $file.FullName -Force -ErrorAction Stop } } }
    }
    Copy-Version $previous $Stage
    Remove-StageFolder $Stage 'previous.old'
    # Its files are in the stage now.
    Remove-StageFolder $Stage 'previous'
    Rename-StageFolder (Join-Path $Stage 'previous.new') 'previous'
}

function Get-StageVersion([string]$Folder) {
    $file = Join-Path $Folder 'version.txt'
    if (!(Test-Path -LiteralPath $file)) { return '' }
    $text = ([IO.File]::ReadAllText($file)).Trim()
    if ($text -match '^[0-9A-Za-z.+\-]{1,60}$') { return $text }
    return ''
}

# The NAND folder (saves) a stage uses, from its Config.toml; the installer's default without one.
function Get-StageNand([string]$Stage) {
    $default = Join-Path $Stage 'UserData\NAND'
    $config = Join-Path $Stage 'UserData\Config.toml'
    if (!(Test-Path -LiteralPath $config)) { return $default }
    $match = [regex]::Match([IO.File]::ReadAllText($config), '(?m)^\s*nand_root\s*=\s*(?:"((?:[^"\\]|\\.)*)"|''([^'']*)'')')
    if (!$match.Success) { return $default }
    $value = if ($match.Groups[1].Success) { $match.Groups[1].Value -replace '\\(.)', '$1' } else { $match.Groups[2].Value }
    if (!$value) { return $default }
    if (![IO.Path]::IsPathRooted($value)) { $value = Join-Path (Split-Path -Parent $config) $value }
    return [IO.Path]::GetFullPath($value)
}

function Test-Inside([string]$Path, [string]$Folder) {
    $root = [IO.Path]::GetFullPath($Folder).TrimEnd('\') + '\'
    return ([IO.Path]::GetFullPath($Path).TrimEnd('\') + '\').StartsWith($root, [StringComparison]::OrdinalIgnoreCase)
}

# Whether a file inside $Folder is really there: not by a link that leads to another program's files.
function Test-ReallyInside([string]$Path, [string]$Folder) {
    if (!(Test-Inside $Path $Folder)) { return $false }
    $root = [IO.Path]::GetFullPath($Folder).TrimEnd('\')
    for ($at = [IO.Path]::GetFullPath($Path).TrimEnd('\'); $at.Length -gt $root.Length; $at = Split-Path -Parent $at) {
        $item = Get-Item -LiteralPath $at -Force -ErrorAction SilentlyContinue
        if ($item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { return $false }
    }
    return $true
}

# Copies settings and saves of a stage to <Stage>\backups\<time> and keeps the newest $Keep of them.
# Returns the folder, or $null when there is nothing to copy.
function Backup-Stage([string]$Stage, [int]$Keep = 3) {
    $items = @('UserData\Config.toml', 'UserData\Miis', 'riivolution\save')
    $nand = Get-StageNand $Stage
    if (Test-Inside $nand $Stage) { $items += $nand.Substring([IO.Path]::GetFullPath($Stage).TrimEnd('\').Length + 1) }
    else { Write-Warning "The saves of $(Split-Path -Leaf $Stage) are in another folder and are not copied: $nand" }
    $items = @($items | Where-Object { Test-Path -LiteralPath (Join-Path $Stage $_) })
    if ($items.Count -eq 0) { return $null }
    $root = Join-Path $Stage 'backups'
    # What a copy that was cut short left behind. A leftover that is in use is no reason to stop: next time.
    foreach ($rest in @(Get-ChildItem -LiteralPath $root -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d\.partial$' -and !$_.LinkType })) {
        Remove-Item -LiteralPath $rest.FullName -Recurse -Force -ErrorAction SilentlyContinue
    }
    $name = Get-Date -Format 'yyyy-MM-dd_HH-mm-ss'
    $partial = Join-Path $root "$name.partial"
    foreach ($item in $items) {
        $target = Join-Path $partial $item
        New-Item -ItemType Directory -Force (Split-Path -Parent $target) | Out-Null
        Copy-Item -LiteralPath (Join-Path $Stage $item) -Destination $target -Recurse -Force
    }
    Rename-StageFolder $partial $name
    # Only folders with our own kind of name are ever deleted.
    $all = @(Get-ChildItem -LiteralPath $root -Directory | Where-Object { $_.Name -match '^\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d$' -and !$_.LinkType } | Sort-Object Name -Descending)
    foreach ($old in @($all | Select-Object -Skip $Keep)) { Remove-Item -LiteralPath $old.FullName -Recurse -Force -ErrorAction SilentlyContinue }
    return (Join-Path $root $name)
}
