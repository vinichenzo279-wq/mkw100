# Tests my-mii.ps1 and MiiFiles.cs with made-up Miis in a new, empty folder:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\mkw100\test-my-mii.ps1 -Work G:\tmp\mii-test
# -Database <file>: also takes a Mii from a real RFL_DB.dat, which is only read.
# -Pictures <folder>: keeps the pictures of the window there. It is drawn beside all screens, so no window is seen, and without a sound.
param([Parameter(Mandatory)][string]$Work, [string]$Database, [string]$Pictures)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if (Test-Path -LiteralPath $Work) { throw "Choose a folder that does not exist yet: $Work" }
New-Item -ItemType Directory $Work | Out-Null
Add-Type -Path (Join-Path $PSScriptRoot 'MiiFiles.cs')
$script:failed = 0
function Check([bool]$Good, [string]$What) {
    if ($Good) { Write-Host "ok    $What" } else { Write-Host "FAIL  $What" -ForegroundColor Red; $script:failed++ }
}
function Run([string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    $script:text = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'my-mii.ps1') @Arguments 2>&1 | Out-String
    $script:status = $LASTEXITCODE
}
function New-Mii([string]$Name, [int]$Id) {
    $d = New-Object byte[] 74
    $d[1] = 5 -shl 1                                   # blue
    for ($i = 0; $i -lt $Name.Length; ++$i) { $d[2 + 2 * $i] = [int]$Name[$i] -shr 8; $d[3 + 2 * $i] = [int]$Name[$i] -band 255 }
    $d[0x16] = 64; $d[0x17] = 64
    $d[0x18] = 0x80; $d[0x1A] = $Id -shr 8; $d[0x1B] = $Id -band 255; $d[0x1C] = 7
    $d[0x21] = 4                                       # does not mingle
    $d[0x27] = 0xA2; $d[0x26] = 0x08                   # eyebrows at a place that is allowed
    return ,$d
}
# A Mii database with these Miis in its first places, whatever is wrong with them.
function New-Database([object[]]$Miis) {
    $data = [Mkw100.MiiFiles]::NewDatabase()
    for ($i = 0; $i -lt $Miis.Count; ++$i) { ([byte[]]$Miis[$i]).CopyTo($data, 4 + 74 * $i) }
    $crc = [Mkw100.MiiFiles]::Checksum($data, 0x1F1DE)
    $data[0x1F1DE] = $crc -shr 8; $data[0x1F1DF] = $crc -band 255
    return ,$data
}
function Put([string]$Path, [byte[]]$Bytes) { [void][IO.Directory]::CreateDirectory((Split-Path -Parent $Path)); [IO.File]::WriteAllBytes($Path, $Bytes) }
function Throws([scriptblock]$Do, [string]$Like) { try { & $Do; return $false } catch { return "$_" -like $Like } }

$play = Join-Path $Work 'play'
$nand = Join-Path $play 'UserData\NAND'
New-Item -ItemType Directory $nand | Out-Null
$db = Join-Path $nand 'shared2\menu\FaceLib\RFL_DB.dat'
$one = Join-Path $Work 'one.mii'
[IO.File]::WriteAllBytes($one, (New-Mii ([string][char]0xC4 + 'nna') 1))
$common = @('-NoSearch', '-Stage', $play)

Run ($common + @('-File', $one, '-Import', '1'))
$got = @([Mkw100.MiiFiles]::Read($db))
Check ($status -eq 0 -and $got.Count -eq 1 -and $got[0].Name -ceq ([string][char]0xC4 + 'nna') -and $got[0].Colour -eq 5) 'a Mii goes into a new database'
Check ((Get-Item $db).Length -eq 779968) 'the database has the right size'
Run ($common + @('-File', $one, '-Import', '1'))
Check ($status -eq 0 -and @([Mkw100.MiiFiles]::Read($db)).Count -eq 1) 'the same Mii again does not come twice'
$changed = New-Mii 'Anna2' 1
[IO.File]::WriteAllBytes($one, $changed)
Run ($common + @('-File', $one, '-Import', '1'))
$got = @([Mkw100.MiiFiles]::Read($db))
Check ($got.Count -eq 1 -and $got[0].Name -eq 'Anna2' -and (Test-Path "$db.bak")) 'a changed Mii replaces its old self, with a copy of the old file'

$store = New-Object byte[] 76
(New-Mii 'Store' 2).CopyTo($store, 0)
$crc = [Mkw100.MiiFiles]::Checksum($store, 74)
$store[74] = $crc -shr 8; $store[75] = $crc -band 255
$two = Join-Path $Work 'two.rsd'
[IO.File]::WriteAllBytes($two, $store)
Run ($common + @('-File', $two, '-Import', '1'))
Check ($status -eq 0 -and @([Mkw100.MiiFiles]::Read($db)).Count -eq 2) 'a file with a checksum works, the other Mii stays'
$store[5] = $store[5] -bxor 1
[IO.File]::WriteAllBytes($two, $store)
Check (Throws { [Mkw100.MiiFiles]::Read($two) } '*damaged*') 'a wrong checksum is refused'
$bad = New-Mii 'Bad' 3; $bad[0x22] = 0xFE
[IO.File]::WriteAllBytes($two, $bad)
Check (Throws { [Mkw100.MiiFiles]::Read($two) } '*hair*') 'values out of range are refused'
$topBit = New-Mii 'Top' 4; $topBit[0] = $topBit[0] -bor 0x80
[IO.File]::WriteAllBytes($two, $topBit)
$got = @([Mkw100.MiiFiles]::Read($two))
Check ($got.Count -eq 1 -and $got[0].Name -ceq 'Top' -and $got[0].Raw[0] -eq $topBit[0]) 'a Mii with the top bit of its first byte set is fine, and stays as it is'
$limits = New-Mii 'Limit' 5; $limits[0x16] = 0x80; $limits[0x18] = $limits[0x1A] = $limits[0x1B] = 0   # height 128, an ID whose first half is 0
[IO.File]::WriteAllBytes($two, $limits)
Check (@([Mkw100.MiiFiles]::Read($two)).Count -eq 1) '... and so is one at the edge of what the game allows'
$passing = New-Mii 'Temp' 6; $passing[0x18] = 0x20
[IO.File]::WriteAllBytes($two, $passing)
$into = [Mkw100.MiiFiles]::With([Mkw100.MiiFiles]::NewDatabase(), @([Mkw100.MiiFiles]::Read($two))[0])
Check ($into[4 + 0x18] -eq 0x80 -and $into[4 + 0x1B] -eq 6) '... and one with a temporary ID gets an ordinary one, or the game would not show it'
[IO.File]::WriteAllBytes($two, (New-Object byte[] 96))
Check (Throws { [Mkw100.MiiFiles]::Read($two) } '*3DS*') 'a 3DS Mii is named as one'

$full = [Mkw100.MiiFiles]::NewDatabase()
for ($i = 1; $i -le 100; ++$i) { [IO.File]::WriteAllBytes($two, (New-Mii "M$i" $i)); $full = [Mkw100.MiiFiles]::With($full, @([Mkw100.MiiFiles]::Read($two))[0]) }
[IO.File]::WriteAllBytes($two, (New-Mii 'Extra' 101))
$extra = @([Mkw100.MiiFiles]::Read($two))[0]
Check (Throws { [Mkw100.MiiFiles]::With($full, $extra) } '*100 Miis*') 'a full database is left alone'
$before = [IO.File]::ReadAllBytes($db); $broken = $before.Clone(); $broken[100] = $broken[100] -bxor 1
[IO.File]::WriteAllBytes($db, $broken)
Run ($common + @('-File', $two, '-Import', '1'))
Check ($status -eq 1 -and $text -match 'damaged' -and [IO.File]::ReadAllBytes($db)[100] -eq $broken[100]) 'a damaged database is left alone'
[IO.File]::WriteAllBytes($db, $before)

$other = Join-Path $Work 'dolphin\Wii'
New-Item -ItemType Directory $other | Out-Null
[IO.File]::WriteAllText((Join-Path $play 'UserData\Config.toml'), "[paths]`nnand_root = `"$($other.Replace('\','/'))`"`n")
Run ($common + @('-File', $two, '-Import', '1'))
Check ($status -eq 1 -and $text -match 'left alone' -and @(Get-ChildItem $other).Count -eq 0) "another program's saves are left alone"
# The same behind a link: the settings name the game's own folder, which leads to Dolphin's.
$linked = Join-Path $Work 'play-linked'
New-Item -ItemType Directory (Join-Path $linked 'UserData') | Out-Null
New-Item -ItemType Junction -Path (Join-Path $linked 'UserData\NAND') -Target $other | Out-Null
[IO.File]::WriteAllText((Join-Path $linked 'portable.txt'), '')
Run @('-NoSearch', '-Stage', $linked, '-File', $two, '-Import', '1')
Check ($status -eq 1 -and $text -match 'left alone' -and @(Get-ChildItem $other).Count -eq 0) "another program's saves behind a link are left alone"

# --- what is left out, and why ---
$FaceLib = 'shared2\menu\FaceLib\RFL_DB.dat'
$mixed = Join-Path $Work 'mixed\RFL_DB.dat'
$birthday = New-Mii 'Ben' 12; $birthday[0] = $birthday[0] -bor 0x08           # February, and no day
$hair = New-Mii 'Cleo' 13; $hair[0x22] = 0xFE
$noId = New-Mii 'Dora' 14; $noId[0x18] = $noId[0x1A] = $noId[0x1B] = $noId[0x1C] = 0
$noName = New-Mii '' 15
$mingles = New-Mii 'Gold' 16; $mingles[0x18] = 0; $mingles[0x21] = 0
Put $mixed (New-Database @((New-Mii 'Anna' 11), $birthday, $hair, $noId, $noName, $mingles, (New-Mii 'Emil' 17)))
$out = New-Object 'Collections.Generic.List[Mkw100.LeftOut]'
$good = @([Mkw100.MiiFiles]::Read($mixed, $out))
Check (($good.Name -join ' ') -ceq 'Anna Emil' -and ($out.Name -join ' ') -ceq 'Ben Cleo Dora  Gold') 'a database: the good Miis, and those left out with their names, without its empty places'
Check ($out[0].Why -match 'birthday' -and $out[1].Why -match 'hair' -and $out[2].Why -match 'no Mii ID' -and $out[3].Why -match 'no name' -and $out[4].Why -match 'Mingle') '... each with its reason'
Check (@([Mkw100.MiiFiles]::Read($mixed)).Count -eq 2) '... and without a list for them they are only left out'
Run @('-NoSearch', '-File', $mixed, '-List')
Check ($status -eq 0 -and $text -match '(?m)^Left out: 5 Miis\.' -and $text -match 'Ben +Its birthday is not a real date\. \(.*RFL_DB\.dat\)' -and $text -match '\(no name\) +It has no name') 'the list says how many were left out, which and why'
$folder = Join-Path $Work 'some Miis [1]'
Put (Join-Path $folder 'anna.mii') (New-Mii 'Anna' 11)
Put (Join-Path $folder 'anna copy.mii') (New-Mii 'Anna' 11)
Put (Join-Path $folder 'anna new.mii') (New-Mii 'Annie' 11)
Put (Join-Path $folder 'wiiu.mii') (New-Object byte[] 96)
Put (Join-Path $folder 'readme.txt') (New-Object byte[] 10)
Run @('-NoSearch', '-File', $folder, '-List')
Check ($text -match '(?m)^  2  Annie' -and $text -notmatch '(?m)^  3 ' -and $text -match 'Left out: 1 file\.' -and $text -match 'wiiu\.mii +This looks like a 3DS' -and $text -notmatch 'readme') 'a folder: its Mii files, and a 3DS Mii is named'
Check ($text -match '1 Mii has the same ID as another one' -and $text -match 'Anna +Same ID as Annie further down' -and $text -match '1 more is an exact copy') '... and two Miis with the same ID, and one that is there twice'
$nothing = Join-Path $Work 'nothing'
New-Item -ItemType Directory $nothing | Out-Null
Run @('-NoSearch', '-File', $nothing, '-List')
Check ($text -match 'No Miis found' -and $text -match 'Left out: 1 folder\.' -and $text -match 'There is no Mii file in this folder') 'a folder without Miis'

# --- where the Miis are: a made-up PC ---
$settings = Join-Path $Work 'settings'
Put (Join-Path $settings "Dolphin Emulator\Wii\$FaceLib") (New-Database @(,(New-Mii 'Usual' 21)))
Put (Join-Path $settings "CT-MKWII\Recomp\Nand\$FaceLib") (New-Database @(,(New-Mii 'Wheel' 22)))
$portable = Join-Path $Work 'portable'
Put (Join-Path $portable "User\Wii\$FaceLib") (New-Database @(,(New-Mii 'Portable' 23)))
Put (Join-Path $Work "elsewhere\$FaceLib") (New-Database @(,(New-Mii 'Elsewhere' 24)))
[void][IO.Directory]::CreateDirectory((Join-Path $portable 'User\Config'))
[IO.File]::WriteAllText((Join-Path $portable 'User\Config\Dolphin.ini'), "[General]`r`nNANDRootPath = $(Join-Path $Work 'elsewhere')`r`n")
$gone = [char](@(90..68 | Where-Object { ![IO.Directory]::Exists("$([char]$_):\") })[0])
[IO.File]::WriteAllText((Join-Path $settings 'CT-MKWII\config.json'), (ConvertTo-Json @{ UserFolderPath = "${gone}:\gone"; DolphinLocation = (Join-Path $portable 'Dolphin.exe') }))
$appData = $env:APPDATA
try {
    $env:APPDATA = $settings
    Run @('-Stage', $play, '-List')
    Check ($status -eq 0 -and @('Usual', 'Portable', 'Elsewhere', 'Wheel' | Where-Object { $text -notmatch "(?m)^ +\d  $_" }).Count -eq 0) "the search: Dolphin's Miis, a portable Dolphin's, WheelWizard's own, and a drive that is gone"
} finally { $env:APPDATA = $appData }
foreach ($pick in @($portable, (Join-Path $portable 'User'))) {
    Run @('-NoSearch', '-File', $pick, '-List')
    Check ($text -match 'Portable' -and $text -match 'Elsewhere' -and $text -notmatch 'Left out') "a picked folder: $(if ($pick -eq $portable) { 'the one Dolphin.exe is in' } else { 'the User folder' })"
}
Run @('-NoSearch', '-File', (Join-Path $portable 'User\Wii'), '-List')
Check ($text -match 'Portable') 'a picked folder: the Wii folder'

# --- all of them at once ---
$many = Join-Path $Work 'play-many'
$manyDb = Join-Path $many "UserData\NAND\$FaceLib"
$racers = Join-Path $many 'UserData\Miis'
Put $manyDb (New-Database @((New-Mii 'Here' 31), (New-Mii 'Emil' 17), (New-Mii 'Old' 11)))
$before = [IO.File]::ReadAllBytes($manyDb)
Put (Join-Path $folder 'RFL_DB.dat') ([IO.File]::ReadAllBytes($mixed))
Put (Join-Path $folder 'fritz.mii') (New-Mii 'Fritz' 32)
$all = @('-NoSearch', '-Stage', $many, '-File', $folder)
# In the list: Anna and Annie with one ID, Fritz and Emil.
Run ($all + @('-ImportAll', 'game'))
$got = @([Mkw100.MiiFiles]::Read($manyDb))
Check ($status -eq 0 -and $text -match 'play-many: 2 copied \(1 in the place of one with the same ID\), 1 was there already, 1 not copied because a later one in the list has the same ID\.') 'all at once: one line with what became of them'
Check (($got.Name -join ' ') -ceq 'Here Emil Annie Fritz') '... and the game has them, beside its own'
Check ([Linq.Enumerable]::SequenceEqual([byte[]][IO.File]::ReadAllBytes("$manyDb.bak"), [byte[]]$before)) '... with one copy of the old file'
$after = [IO.File]::ReadAllBytes($manyDb)
Run ($all + @('-ImportAll', 'game'))
Check ($status -eq 0 -and $text -match 'none copied, 3 were there already' -and [Linq.Enumerable]::SequenceEqual([byte[]][IO.File]::ReadAllBytes($manyDb), [byte[]]$after) -and [Linq.Enumerable]::SequenceEqual([byte[]][IO.File]::ReadAllBytes("$manyDb.bak"), [byte[]]$before)) 'all again: nothing is written'
Put $manyDb (New-Database @(1..99 | ForEach-Object { ,(New-Mii "M$_" (100 + $_)) }))
Run ($all + @('-ImportAll', 'game'))
$got = @([Mkw100.MiiFiles]::Read($manyDb))
Check ($status -eq 0 -and $text -match '1 copied, 1 not copied because.*, 2 did not fit: the game has room for 100 Miis\.' -and $got.Count -eq 100 -and $got[98].Name -eq 'M99' -and $got[99].Name -eq 'Annie') 'all into a nearly full game: what fits, and why not the others'
$broken = [IO.File]::ReadAllBytes($manyDb); $broken[100] = $broken[100] -bxor 1
[IO.File]::WriteAllBytes($manyDb, $broken)
Run ($all + @('-ImportAll', 'game'))
Check ($status -eq 1 -and $text -match 'NOT done.*damaged' -and [Linq.Enumerable]::SequenceEqual([byte[]][IO.File]::ReadAllBytes($manyDb), [byte[]]$broken)) 'all into a damaged database: it is left alone'

Run ($all + @('-ImportAll', 'racers'))
Check ($status -eq 1 -and $text -match 'Only the normal game' -and !(Test-Path -LiteralPath $racers)) 'a version without Miis as computer racers gets none'
Put (Join-Path $racers 'Mii Anna.mii') (New-Mii 'Mine' 41)
Put (Join-Path $racers 'notes.txt') (New-Object byte[] 5)
# A program of Windows that only waits stands in for the game.
[IO.File]::Copy((Join-Path $env:SystemRoot 'System32\ping.exe'), (Join-Path $many 'WiiCompiled.exe'))
$info = New-Object Diagnostics.ProcessStartInfo (Join-Path $many 'WiiCompiled.exe'), '-n 60 127.0.0.1'
$info.UseShellExecute = $false; $info.CreateNoWindow = $true; $info.RedirectStandardOutput = $true
$game = [Diagnostics.Process]::Start($info)
try {
    Put $manyDb $after
    Run ($all + @('-ImportAll', 'game'))
    Check ($status -eq 1 -and $text -match 'Close the game first') 'while the game runs its own list is left alone'
    Run ($all + @('-ImportAll', 'racers'))
    Check ($status -eq 0 -and $text -match 'play-many: 4 copied\.' -and $text -match 'F10, Racers') '... and the computer racers get theirs'
} finally { if (!$game.HasExited) { $game.Kill(); $game.WaitForExit() }; $game.Dispose() }
$names = @(Get-ChildItem -LiteralPath $racers | Sort-Object Name | ForEach-Object { $_.Name })
Check (($names -join '|') -ceq 'Mii Anna 2.mii|Mii Anna.mii|Mii Annie.mii|Mii Emil.mii|Mii Fritz.mii|notes.txt' -and @([Mkw100.MiiFiles]::Read((Join-Path $racers 'Mii Anna.mii')))[0].Name -eq 'Mine') '... each as a file of its own, and no file there is replaced'
Run ($all + @('-ImportAll', 'both'))
Check ($status -eq 0 -and $text -match 'none copied, 4 were there already' -and $text -match 'none copied, 3 were there already' -and @(Get-ChildItem -LiteralPath $racers).Count -eq 6) 'for both, again: all are there already'
$crowd = Join-Path $Work 'crowd'
$list = New-Object 'Collections.Generic.List[Mkw100.Mii]'
foreach ($i in 0..19) { Put (Join-Path $crowd "$i.dat") (New-Database @(1..100 | ForEach-Object { ,(New-Mii "C$i" (1000 + 100 * $i + $_)) })) }
foreach ($name in 'Con', 'a/b:c') { [IO.File]::WriteAllBytes($two, (New-Mii $name 5000)); $list.Add(@([Mkw100.MiiFiles]::Read($two))[0]) }
$done = [Mkw100.MiiFiles]::AddFiles($crowd, $list.ToArray())
Check ($done.New -eq 0 -and $done.NoRoom -eq 2 -and $done.Limit -match '2,000' -and @(Get-ChildItem -LiteralPath $crowd).Count -eq 20) 'more than the game reads: they did not fit, and why'
Remove-Item -LiteralPath (Join-Path $crowd '0.dat')
$done = [Mkw100.MiiFiles]::AddFiles($crowd, $list.ToArray())
Check ($done.New -eq 2 -and (Test-Path -LiteralPath (Join-Path $crowd 'Mii Con.mii')) -and (Test-Path -LiteralPath (Join-Path $crowd 'Mii a_b_c.mii'))) 'names that Windows does not allow for files'

$outside = Join-Path $Work 'outside'
New-Item -ItemType Directory $outside | Out-Null
[IO.File]::WriteAllText((Join-Path $linked 'WiiCompiled.exe'), '')
New-Item -ItemType Junction -Path (Join-Path $linked 'UserData\Miis') -Target $outside | Out-Null
Run @('-NoSearch', '-Stage', $linked, '-File', $folder, '-ImportAll', 'both')
Check ($status -eq 1 -and [regex]::Matches($text, 'left alone').Count -eq 2 -and @(Get-ChildItem $outside).Count -eq 0 -and @(Get-ChildItem $other).Count -eq 0) "all at once: another program's folders behind a link are left alone"

# --- the window, drawn beside all screens ---
if (!$Pictures) { $Pictures = Join-Path $Work 'pictures' }
$Pictures = (New-Item -ItemType Directory -Force $Pictures).FullName
Put (Join-Path $folder 'hugo.mii') (New-Mii 'Hugo' 33)
Run ($all + @('-Picture', (Join-Path $Pictures 'my-mii.png'), '-Press', 'racers,game'))
Check ($status -eq 0 -and $text -match 'play-many: 1 copied, 4 were there already\.' -and $text -match 'play-many: 1 copied, 3 were there already, 1 not copied because') 'the window: both buttons that copy all of them'
Check ($text -match 'Left out: 5 Miis and 1 file\. 1 Mii has the same ID' -and (Get-Item -LiteralPath (Join-Path $Pictures 'my-mii.png')).Length -gt 5000) 'the window: what was left out, and a picture of it'
Run ($all + @('-Picture', (Join-Path $Pictures 'my-mii-again.png'), '-Press', 'again'))
Check ($status -eq 0 -and $text -match 'Read again: 5 Miis\.' -and $text -match 'Left out: 5 Miis and 1 file\. 1 Mii has the same ID as another one\. 2 more are') 'the window: reading again shows the same, not everything twice'
Run @('-NoSearch', '-Stage', $many, '-Picture', (Join-Path $Pictures 'my-mii-empty.png'))
Check ($status -eq 0 -and $text -notmatch 'Left out') 'the window without any Miis'
Run @('-NoSearch', '-Stage', $many, '-File', $one, '-Picture', (Join-Path $Pictures 'my-mii-one.png'))
Check ($status -eq 0 -and $text -notmatch 'Left out') 'the window with one good Mii'

if ($Database) {
    $hash = (Get-FileHash -LiteralPath $Database).Hash
    $real = @([Mkw100.MiiFiles]::Read($Database))
    Check ($real.Count -gt 0) "the real database is read ($($real.Count) Mii(s))"
    $copy = [Mkw100.MiiFiles]::NewDatabase()
    foreach ($mii in $real) { $copy = [Mkw100.MiiFiles]::With($copy, $mii) }
    $whole = [IO.File]::ReadAllBytes($Database)
    Check ([Linq.Enumerable]::SequenceEqual([byte[]]$copy, [byte[]]$whole)) 'a database made here from its Miis is the same, byte for byte'
    Check ((Get-FileHash -LiteralPath $Database).Hash -eq $hash) 'the real database is unchanged'
}
if ($failed) { Write-Host "$failed test(s) failed"; Write-Host $text; exit 1 }
Write-Host 'All Mii tests passed.'
