# Made-up things for the tests of the MKW100 window (test-window-jobs.ps1 and test-window.ps1): an MKW100 folder with a
# stand-in installer, a WiiCompiled folder, mods and small programs. Dot-source it; $Work is a new, empty folder.
$Source = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$Utf8 = New-Object Text.UTF8Encoding $false
function Put([string]$Path, [string]$Text) {
    [IO.Directory]::CreateDirectory((Split-Path -Parent $Path)) | Out-Null
    [IO.File]::WriteAllText($Path, $Text, $Utf8)
}
function Get-Text([string]$Path) { return [IO.File]::ReadAllText($Path) }
function Git-In([string]$Folder, [string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    $text = & $RealGit -C $Folder -c user.name=test -c user.email=test@example.invalid -c commit.gpgsign=false -c core.autocrlf=false @Arguments 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { throw "git $($Arguments -join ' '): $text" }
    return $text.Trim()
}
# Git for Windows has a git.exe for everybody in cmd\; the others in it need more of its folders in PATH.
$RealGit = (Get-Command git.exe -CommandType Application | Select-Object -First 1).Source
$usual = [IO.Path]::GetFullPath((Join-Path (& $RealGit --exec-path) '..\..\..\cmd\git.exe'))
if (Test-Path -LiteralPath $usual) { $RealGit = $usual }

# One small program for git's friends: it prints <name>.out, copies what <name>.copies says, notes how it was called, and
# ends with the code in <name>.code. As a game it runs until <name>.wait is gone. <name>.<first argument>.out, .code and .wait
# are only for calls with that word; .tree then names a folder that is copied to the third argument, as nodtool unpacks a disc.
$StandIn = Join-Path $Work 'stand-in.exe'
Add-Type -OutputAssembly $StandIn -OutputType ConsoleApplication -TypeDefinition @'
using System; using System.IO; using System.Threading;
static class StandIn {
    static int Main(string[] args) {
        string me = System.Reflection.Assembly.GetExecutingAssembly().Location, name = me.Substring(0, me.Length - 4);
        File.AppendAllText(name + ".calls", string.Join(" ", args) + "\n");
        if (File.Exists(name + ".out")) Console.Write(File.ReadAllText(name + ".out"));
        if (File.Exists(name + ".copies")) foreach (string line in File.ReadAllLines(name + ".copies")) {
            string[] two = line.Split('|'); File.Copy(two[0], two[1], true);
        }
        string word = args.Length > 1 && args[0].Length > 2 && args[0].IndexOfAny(Path.GetInvalidFileNameChars()) < 0 ? name + "." + args[0] : null;
        if (word != null && File.Exists(word + ".out")) Console.Write(File.ReadAllText(word + ".out"));
        if (word != null && File.Exists(word + ".tree")) {
            string from = File.ReadAllText(word + ".tree");
            foreach (string file in Directory.GetFiles(from, "*", SearchOption.AllDirectories)) {
                string to = args[2] + file.Substring(from.Length); Directory.CreateDirectory(Path.GetDirectoryName(to)); File.Copy(file, to, true);
            }
        }
        if (word != null) name = File.Exists(word + ".code") || File.Exists(word + ".wait") ? word : name;
        for (int i = 0; i < 300 && File.Exists(name + ".wait"); i++) Thread.Sleep(100);
        return File.Exists(name + ".code") ? int.Parse(File.ReadAllText(name + ".code")) : 0;
    }
}
'@
function New-Program([string]$Folder, [string]$Name, [string]$Prints = '') {
    [IO.Directory]::CreateDirectory($Folder) | Out-Null
    Copy-Item -LiteralPath $StandIn -Destination (Join-Path $Folder "$Name.exe")
    if ($Prints) { Put (Join-Path $Folder "$Name.out") $Prints }
}
$Tools = Join-Path $Work 'tools'
New-Program $Tools 'dotnet' "8.0.404 [C:\made up\sdk]`r`n10.0.400 [C:\made up\sdk]`r`n"
New-Program $Tools 'python' (-join ([Text.Encoding]::UTF8.GetBytes((Join-Path $Tools 'python.exe')) | ForEach-Object { $_.ToString('x2') }))
$NoTools = Join-Path $Work 'no tools'
[IO.Directory]::CreateDirectory($NoTools) | Out-Null
$GitFolder = Split-Path -Parent $RealGit

# Prints what Build-MKW100.ps1 prints, and "builds" games out of game.txt with the real functions for the play folders.
$Installer = @'
param([string]$InstallRoot, [string]$RetroRewind, [string]$ItemFever, [string]$ItemFeverItems, [string]$SplitScreen8, [string]$GeckoCodes,
    [switch]$NoRetroRewind, [switch]$NoItemFever, [switch]$NoItemFeverItems, [switch]$NoSplitScreen8, [switch]$NoGeckoCodes, [switch]$SameMod, [int]$Jobs = 4)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'scripts\mkw100\stage-files.ps1')
$logs = Join-Path $PSScriptRoot 'build-logs'
New-Item -ItemType Directory -Force $logs | Out-Null
$call = @($PSBoundParameters.Keys | Sort-Object | ForEach-Object { if ($PSBoundParameters[$_] -is [switch]) { $_ } else { "$_=$($PSBoundParameters[$_])" } }) -join '; '
[IO.File]::AppendAllText((Join-Path $logs 'calls.txt'), $call + "`n")
$plan = Join-Path $PSScriptRoot 'plan.json'
$plan = if (Test-Path -LiteralPath $plan) { [IO.File]::ReadAllText($plan) | ConvertFrom-Json } else { $null }
function Wish([string]$Name) { if ($plan -and $plan.PSObject.Properties[$Name]) { return $plan.$Name } }
$mod = @(@('ItemFeverItems', 'play-rr-if', 'RetroRewindItemFever.exe'), @('RetroRewind', 'play-rr', 'RetroRewind.exe'), @('ItemFever', 'play-if', 'ItemFever.exe'),
    @('SplitScreen8', 'play-ss8', 'SplitScreen8.exe'), @('GeckoCodes', 'play-gecko', 'GeckoCodes.exe')) | Where-Object { $PSBoundParameters[$_[0]] } | Select-Object -First 1
if ((Wish 'throw') -and (!(Wish 'at') -or ($mod -and $mod[0] -eq (Wish 'at')))) { throw (Wish 'throw') }
function Say($t) { Write-Host "[mkw100] $t" }
foreach ($step in @('01_translator', '02_translate', '03_manifest') + @(if ($mod) { '03b_translate_mod' }) + @('04_data_init', '05_shards', '06_configure', '07_compile')) {
    Say "Starting $step"
    if ($step -eq '07_compile') {
        $file = New-Object IO.StreamWriter (New-Object IO.FileStream (Join-Path $logs '07_compile.stdout.txt'), 'Create', 'Write', 'Read')
        $file.AutoFlush = $true
        $file.WriteLine('[0/1] Re-running CMake...'); $file.WriteLine('[1/1900] Building CXX object a.obj')
        # window.ps1 looks twice a second. The first build is the one whose counter is tested, also on a busy PC.
        $pause = if (Test-Path -LiteralPath (Join-Path $PSScriptRoot 'play\WiiCompiled.exe')) { 250 } else { 1000 }
        for ($i = 1; $i -le 4; ++$i) { $file.Write("[$($i * 460)/1840] Building CXX obj"); Start-Sleep -Milliseconds $pause; $file.WriteLine('ect b.obj'); $file.WriteLine('[3/17] of a library') }
        $file.Close()
        if (Wish 'hang') { $child = Start-Process -FilePath (Join-Path $PSHOME 'powershell.exe') -ArgumentList '-NoProfile', '-Command', 'Start-Sleep 120' -NoNewWindow -PassThru; $from = (Get-CimInstance Win32_Process -Filter "ProcessId=$PID").ParentProcessId; [IO.File]::WriteAllText((Join-Path $logs 'hanging.txt'), "$PID $($child.Id) $from"); Start-Sleep 120 }
    }
    if ((Wish 'step') -eq $step) {
        foreach ($line in @(Wish 'output')) { $KeptOutput.Add($line); Write-Host $line }
        $text = if (Wish 'reason') { Wish 'reason' } else { "$step failed with exit 1 (see $logs)" }
        Write-Host "[mkw100] BUILD/PREFLIGHT FAILED: $text" -ForegroundColor Red
        Save-BuildFailure $logs $text 'MKW100 1.3.0, made up'
        throw 'Build failed; build_failure.txt in the folder build-logs has the reason.'
    }
    Say "Completed $step"
}
Say 'BUILD SUCCESS. New executable SHA256 0'
$number = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'VERSION.txt')).Trim()
$git = Get-Command git.exe -ErrorAction SilentlyContinue
if ($git -and (Test-Path -LiteralPath (Join-Path $PSScriptRoot '.git'))) { $number += '+' + (& $git.Source -C $PSScriptRoot log -1 --abbrev=7 --format=%cs-%h) }
foreach ($stage in @(, @('', 'play', 'WiiCompiled.exe')) + @(if ($mod) { , $mod })) {
    $folder = Join-Path $PSScriptRoot $stage[1]
    $new = Join-Path $logs 'new.exe'
    [IO.File]::WriteAllText($new, $stage[1] + [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'runtime\game.txt')))
    New-Item -ItemType Directory -Force $folder | Out-Null
    Save-PreviousVersion $folder $stage[2] $new ($SameMod -and $stage[1] -ne 'play')
    Copy-Item -LiteralPath $new -Destination (Join-Path $folder $stage[2]) -Force
    [IO.File]::WriteAllText((Join-Path $folder 'initial_pipeline_cache.db'), 'x')
    [IO.File]::WriteAllText((Join-Path $folder 'portable.txt'), '')
    [IO.File]::WriteAllText((Join-Path $folder 'version.txt'), $number)
    Write-Host "staged in $folder."
}
Add-MyStuff $PSScriptRoot
$saved = Join-Path $PSScriptRoot 'install-options.json'
$chosen = [ordered]@{ InstallRoot = $InstallRoot; RetroRewind = $RetroRewind; ItemFever = $ItemFever; ItemFeverItems = $ItemFeverItems; SplitScreen8 = $SplitScreen8; GeckoCodes = $GeckoCodes }
if (Test-Path -LiteralPath $saved) { $old = [IO.File]::ReadAllText($saved) | ConvertFrom-Json; foreach ($name in @('Editions', 'Folders', 'Built')) { if ($old.PSObject.Properties[$name]) { $chosen[$name] = $old.$name } } }
[pscustomobject]$chosen | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $saved -Encoding UTF8
# A helper that outlives the installer and keeps its output open, as a compiler server does.
if (Wish 'helper') { [IO.File]::WriteAllText((Join-Path $logs 'helper.txt'), ''); Start-Process -FilePath (Join-Path $PSHOME 'powershell.exe') -ArgumentList '-NoProfile', '-Command', 'Start-Sleep 25' -NoNewWindow }
'@

function Get-Sha([string]$Text, [string]$Kind = 'SHA256') { $sum = [Security.Cryptography.HashAlgorithm]::Create($Kind); return -join ($sum.ComputeHash($Utf8.GetBytes($Text)) | ForEach-Object { $_.ToString('x2') }) }
$Accent = [string][char]0xF6
# The files of an MKW100 folder that the jobs need, with a made-up disc and made-up mods in the lists of the known ones.
function New-Repo([string]$Folder) {
    foreach ($file in @('scripts\mkw100\window.ps1', 'scripts\mkw100\stage-files.ps1', 'scripts\mkw100\previous-version.ps1', 'Launcher\NativeBuildFlags.ps1', 'Update-MKW100.ps1')) {
        Put (Join-Path $Folder $file) (Get-Text (Join-Path $Source $file))
    }
    Put (Join-Path $Folder 'Install-MKW100.ps1') $Installer
    Put (Join-Path $Folder 'VERSION.txt') "1.3.0`n"
    Put (Join-Path $Folder 'README.md') 'text'
    Put (Join-Path $Folder 'runtime\game.txt') 'one'
    Put (Join-Path $Folder 'aurora-main\CMakeLists.txt') ''
    Put (Join-Path $Folder 'aurora-main\cmake\AuroraDependencyVersions.cmake') 'set(AURORA_SDL3_VERSION "3.4.0")'
    Put (Join-Path $Folder 'projects\mkwii\mkw100\mod-builds.txt') ("# made up`n" + ((@(@('retro-rewind', 'Retro Rewind 6.14.3 (Code.pul SHA-256 ', 'rr'), @('item-fever', 'Item Fever 1.1.2 (Code.pul SHA-256 ', 'if'),
        @('splitscreen8', 'MKWii 8P Splitscreen 1.2.0, payload/mkw/Code.pul (SHA-256 ', 'ss8')) | ForEach-Object { "$($_[0])  $(Get-Sha $_[2] 'SHA1')  # $($_[1])$((Get-Sha $_[2]).Substring(0, 8))...)`n" }) -join ''))
    $pins = (Get-Text (Join-Path $Source 'projects\mkwii\recomp.yml')) -split "`r?`n"
    $sums = @((Get-Sha 'dol'), (Get-Sha 'rel')); $at = 0
    Put (Join-Path $Folder 'projects\mkwii\recomp.yml') (@($pins | ForEach-Object { if ($_ -match '^\s*sha256:') { "    sha256: $($sums[$at])"; $at++ } else { $_ } }) -join "`n")
    Put (Join-Path $Folder '.gitignore') "/play/`n/game-files/`n/Assets/`n/play-*/`n/build-logs/`n/install-options.json`n/plan.json`n"
}
function New-Wii([string]$Folder, [string]$Id = 'RMCP01', [string]$Sdl = '3.4.0', [string]$Dol = 'dol') {
    foreach ($file in @('Base\a.dll', 'BuildWorkspace\Assets\StaticR.rel', 'Toolkit\CMake\bin\cmake.exe', 'Toolkit\Ninja\ninja.exe') +
        @('clang', 'clang++', 'windres' | ForEach-Object { "Toolkit\llvm-mingw\bin\x86_64-w64-mingw32-$_.exe" })) { Put (Join-Path $Folder $file) 'rel' }
    Put (Join-Path $Folder 'BuildWorkspace\Assets\main.dol') $Dol
    Put (Join-Path $Folder 'GameAssets\DATA\sys\boot.bin') ($Id + [char]0 + [char]0)
    Put (Join-Path $Folder 'GameAssets\DATA\sys\fst.bin') 'list'
    Put (Join-Path $Folder 'GameAssets\DATA\files\a.szs') 'file'
    $version = $Sdl -split '\.'
    Put (Join-Path $Folder 'BuildWorkspace\Dependencies\SDL\include\SDL3\SDL_version.h') "#define SDL_MAJOR_VERSION   $($version[0])`n#define SDL_MINOR_VERSION   $($version[1])`n#define SDL_MICRO_VERSION   $($version[2])`n"
}
$Mods = Join-Path $Work "mods [x] h${Accent}me"
Put (Join-Path $Mods 'RetroRewind6\Binaries\Code.pul') 'rr'
Put (Join-Path $Mods 'IF\ItemFever\Binaries\Code.pul') 'if'
Put (Join-Path $Mods 'IF\riivolution\ItemFever.xml') '<x/>'
Put (Join-Path $Mods 'mkwii-8p-splitscreen-1.2.0\payload\mkw\Code.pul') 'ss8'
Put (Join-Path $Mods 'new\RetroRewind6\Binaries\Code.pul') 'rr of tomorrow'
Put (Join-Path $Mods 'new\RetroRewind6\version.txt') "6.99.0`n"
