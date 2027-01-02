[CmdletBinding()]
param(
    # A Mii file (.mii, .miigx, .mae, .rsd; 74 or 76 bytes), an RFL_DB.dat, or a folder: one with Mii files in it, the one
    # Dolphin.exe is in, Dolphin's User folder or a Wii folder. Its Miis are listed first.
    [string]$File,
    # Without the window: list the Miis found and what was left out, or put the one with this number into the play folders.
    [switch]$List,
    [int]$Import = 0,
    # Without the window: copy all Miis of the list, as your own in the game (game), for the computer racers (racers) or both.
    [ValidateSet('game', 'racers', 'both')][string]$ImportAll,
    # For tests: only this play folder, and no search in Dolphin's and WheelWizard's places.
    [string]$Stage,
    [switch]$NoSearch,
    # For tests: a picture of the window, which stays off the screen, after these buttons: racers, game, again.
    [string]$Picture,
    [string]$Press
)
# Your own Mii for MKW100. Shows the Miis of files you pick and those Dolphin and WheelWizard have, and says which ones
# were left out and why. It copies the one you choose into MKW100's own Mii database (<play folder>\UserData\NAND\
# shared2\menu\FaceLib\RFL_DB.dat), and you then choose it in the game: licence settings, Change Mii. Or it copies all of
# them at once, there or as computer racers (<play folder>\UserData\Miis, docs/mkw100/mii-racers.md). Dolphin's and
# WheelWizard's files are only read; a play folder that is set up to use another program's saves is left alone.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$Repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
. (Join-Path $PSScriptRoot 'stage-files.ps1')
Add-Type -Path (Join-Path $PSScriptRoot 'MiiFiles.cs')
$DatabaseInNand = 'shared2\menu\FaceLib\RFL_DB.dat'
$WheelWizard = if ($env:APPDATA) { [IO.Path]::Combine($env:APPDATA, 'CT-MKWII') } else { '' }
$MiiEndings = @('.mii', '.miigx', '.mae', '.rsd', '.rcd')

function Get-Why($Problem) {
    $why = $Problem.Exception
    while ($why.InnerException) { $why = $why.InnerException }
    return $why.Message
}

# The Mii databases that are there, of these Wii folders. Not Join-Path: it stops at a drive that isn't there.
function Get-Databases([string[]]$Nands) {
    foreach ($nand in $Nands) {
        try { $path = [IO.Path]::GetFullPath([IO.Path]::Combine($nand, $DatabaseInNand)) } catch { continue }
        if ([IO.File]::Exists($path)) { $path }
    }
}

# The Wii folders of a Dolphin user folder: the usual one, and another one that is set in Dolphin.
function Get-Nands([string]$User) {
    try { $ini = [IO.Path]::Combine($User, 'Config\Dolphin.ini') } catch { return }
    [IO.Path]::Combine($User, 'Wii')
    if ([IO.File]::Exists($ini)) {
        $line = Select-String -LiteralPath $ini -Pattern '^\s*NANDRootPath\s*=\s*(.+?)\s*$' | Select-Object -First 1
        if ($line) { $line.Matches[0].Groups[1].Value }
    }
}

function Get-MiiSources {
    if ($NoSearch) { return @() }
    $users = @()
    if ($env:APPDATA) { $users += [IO.Path]::Combine($env:APPDATA, 'Dolphin Emulator') }
    $documents = if ($Stage) { '' } else { [Environment]::GetFolderPath('MyDocuments') }
    if ($documents) { $users += [IO.Path]::Combine($documents, 'Dolphin Emulator') }
    $nands = @()
    if ($WheelWizard) {
        # Its settings name the Dolphin user folder it works with, and its Dolphin.exe. A portable Dolphin has its user
        # folder beside that. What WheelWizard runs without Dolphin has a Wii folder of its own.
        $config = [IO.Path]::Combine($WheelWizard, 'config.json')
        if ([IO.File]::Exists($config)) {
            try {
                $json = Get-Content -LiteralPath $config -Raw -Encoding UTF8 | ConvertFrom-Json
                if ($json.PSObject.Properties['UserFolderPath'] -and $json.UserFolderPath) { $users += [string]$json.UserFolderPath }
                if ($json.PSObject.Properties['DolphinLocation'] -and $json.DolphinLocation) { $users += [IO.Path]::Combine([IO.Path]::GetDirectoryName([string]$json.DolphinLocation), 'User') }
            } catch { Write-Verbose "WheelWizard's config can't be read: $($_.Exception.Message)" }
        }
        $nands += [IO.Path]::Combine($WheelWizard, 'Recomp\Nand')
    }
    return @(Get-Databases (@($users | ForEach-Object { Get-Nands $_ }) + $nands) | Select-Object -Unique)
}

# What a picked file or folder stands for. In a folder: its own Mii files, not those in folders below it, and the
# databases where Dolphin has them.
function Get-PickedFiles([string]$Path) {
    if (![IO.Directory]::Exists($Path)) { return $Path }
    $files = @(Get-ChildItem -LiteralPath $Path -File | Where-Object { $_.Extension -in $MiiEndings -or $_.Name -eq 'RFL_DB.dat' } | Sort-Object Name | ForEach-Object { $_.FullName })
    return @($files + @(Get-Databases (@(Get-Nands ([IO.Path]::Combine($Path, 'User'))) + @(Get-Nands $Path) + $Path)) | Select-Object -Unique)
}

# --- the list ---------------------------------------------------------------------------------------

$miis = New-Object 'Collections.Generic.List[object]'  # the Miis to choose from, each once
$left = New-Object 'Collections.Generic.List[object]'  # the Miis and files that can't be used, each with its reason
$known = @{}   # what is in the two
$read = @{}    # the files read so far
$copies = 0    # Miis that were exactly like one in the list

function Add-LeftOut($What) {
    $key = if ($What.Raw) { [Mkw100.MiiFiles]::Key($What.Raw) } else { "$($What.Source) $($What.Why)" }
    if (!$known.ContainsKey($key)) { $known[$key] = $What; $left.Add($What) }
}

# Reads these files and folders into the two lists. Returns the Miis they have, also those the list had before.
function Add-Miis([string[]]$Paths) {
    foreach ($picked in $Paths) {
        $problem = { Add-LeftOut (New-Object Mkw100.LeftOut -Property @{ Name = (Split-Path -Leaf $path); Why = $why; Source = $path }) }
        $path = $picked
        try { $files = @(Get-PickedFiles $picked) } catch { $why = Get-Why $_; & $problem; continue }
        if ($files.Count -eq 0) { $why = 'There is no Mii file in this folder.'; & $problem; continue }
        foreach ($path in $files) {
            $bad = New-Object 'Collections.Generic.List[Mkw100.LeftOut]'
            $good = @()
            try { $good = @([Mkw100.MiiFiles]::Read($path, $bad)) } catch { $why = Get-Why $_; & $problem }
            foreach ($what in $bad) { Add-LeftOut $what }
            foreach ($mii in $good) {
                $key = [Mkw100.MiiFiles]::Key($mii.Raw)
                if (!$known.ContainsKey($key)) { $known[$key] = $mii; $miis.Add($mii) } elseif (!$read.ContainsKey($path)) { $script:copies++ }
                $known[$key]
            }
            $read[$path] = $true
        }
    }
}

# The Miis that have the same Mii ID as a later one of the list, with that one.
function Get-SameIds {
    $last = @{}
    foreach ($mii in $miis) { $last[[Mkw100.MiiFiles]::Id($mii.Raw)] = $mii }
    foreach ($mii in $miis) {
        $other = $last[[Mkw100.MiiFiles]::Id($mii.Raw)]
        if (![object]::ReferenceEquals($other, $mii)) { [pscustomobject]@{ Mii = $mii; Other = $other } }
    }
}

function Get-Number([int]$Count, [string]$One, [string]$Many) { if ($Count -eq 1) { return "1 $One" } else { return "$Count $Many" } }

# What is below the list of Miis: a line that sums it up, and a row with name, reason and file for each.
function Get-Notes {
    $same = @(Get-SameIds)
    $bad = @($left | Where-Object { $_.Raw }).Count
    $folders = @($left | Where-Object { [IO.Directory]::Exists($_.Source) }).Count
    $what = @()
    if ($bad -gt 0) { $what += Get-Number $bad 'Mii' 'Miis' }
    if ($left.Count -gt $bad + $folders) { $what += Get-Number ($left.Count - $bad - $folders) 'file' 'files' }
    if ($folders -gt 0) { $what += Get-Number $folders 'folder' 'folders' }
    $text = @()
    if ($what.Count -gt 0) { $text += "Left out: $($what -join ' and ')." }
    if ($same.Count -gt 0) { $text += "$(Get-Number $same.Count 'Mii has' 'Miis have') the same ID as another one." }
    if ($copies -gt 0) { $text += "$(Get-Number $copies 'more is an exact copy' 'more are exact copies') of one in the list." }
    $rows = @($left | ForEach-Object { [pscustomobject]@{ Name = $(if ($_.Name) { $_.Name } else { '(no name)' }); Why = $_.Why; Source = $_.Source } })
    $rows += @($same | ForEach-Object { [pscustomobject]@{ Name = $_.Mii.Name; Why = "Same ID as $($_.Other.Name) further down: in the game, the one copied last replaces the other."; Source = $_.Mii.Source } })
    return [pscustomobject]@{ Text = ($text -join ' '); Rows = $rows }
}

function Get-From([string]$Source) {
    if ($Source -notlike "*\$DatabaseInNand") { return Split-Path -Leaf $Source }
    if ($WheelWizard -and (Test-Inside $Source $WheelWizard)) { return 'WheelWizard' }
    # Many players have more than one Dolphin folder, each with its own Miis.
    $user = $Source.Substring(0, $Source.Length - $DatabaseInNand.Length - 1)
    $documents = [Environment]::GetFolderPath('MyDocuments')
    if ($documents -and (Test-Inside $user $documents)) { return 'Dolphin (Documents)' }
    if ($env:APPDATA -and (Test-Inside $user $env:APPDATA)) { return 'Dolphin (AppData)' }
    return "Dolphin ($(if ((Split-Path -Leaf $user) -eq 'Wii') { Split-Path -Parent $user } else { $user }))"
}

function Describe-Body($Mii) {
    $tall = if ($Mii.Height -lt 43) { 'small' } elseif ($Mii.Height -lt 86) { 'medium' } else { 'tall' }
    $wide = if ($Mii.Weight -lt 43) { 'thin' } elseif ($Mii.Weight -lt 86) { 'medium' } else { 'wide' }
    return "$tall, $wide"
}

# --- copying ----------------------------------------------------------------------------------------

function Get-Stages {
    $stages = @(Get-PlayStages $Repo)
    if ($Stage) { $stages = @([IO.Path]::GetFullPath($Stage)) }
    if ($stages.Count -eq 0) { throw 'There is no installed game here yet. Run Install-MKW100.cmd first.' }
    return $stages
}

function Assert-GameClosed([string[]]$Stages) {
    $running = @(Get-RunningGames $Stages)
    if ($running.Count -gt 0) { throw "Close the game first ($($running[0].Path))." }
}

# Puts the Mii into every play folder; returns one line for each.
function Import-Mii($Mii) {
    $stages = @(Get-Stages)
    Assert-GameClosed $stages
    foreach ($folder in $stages) {
        $name = Split-Path -Leaf $folder
        $nand = Get-StageNand $folder
        if (!(Test-ReallyInside (Join-Path $nand $DatabaseInNand) $folder)) { "${name}: left alone, its saves are in another program's folder ($nand)"; continue }
        try {
            [Mkw100.MiiFiles]::Import((Join-Path $nand $DatabaseInNand), $Mii)
            "${name}: done"
        } catch { "${name}: NOT done. $(Get-Why $_)" }
    }
}

function Describe-Copied($Done) {
    $count = $Done.New + $Done.Changed
    $text = if ($count -eq 0) { 'none copied' } else { "$count copied" }
    if ($Done.Changed -gt 0) { $text += " ($($Done.Changed) in the place of one with the same ID)" }
    if ($Done.There -gt 0) { $text += ", $(Get-Number $Done.There 'was' 'were') there already" }
    if ($Done.SameId -gt 0) { $text += ", $($Done.SameId) not copied because a later one in the list has the same ID" }
    if ($Done.NoRoom -gt 0) { $text += ", $($Done.NoRoom) did not fit: $($Done.Limit)" }
    return "$text."
}

# Copies all Miis of the list at once: 'game' puts them where Use this Mii puts one, 'racers' into the folder of the
# computer racers. Returns the lines to show, one for all play folders with the same result, and whether it worked in any.
function Import-AllMiis([string]$Where) {
    $stages = @(Get-Stages)
    if ($Where -eq 'racers') {
        # The other versions have no Miis as computer racers (mii_racers.cpp: not in Retro Rewind or a mod).
        $stages = @($stages | Where-Object { [IO.File]::Exists("$_\WiiCompiled.exe") -or [IO.File]::Exists("$_\GeckoCodes.exe") })
        if ($stages.Count -eq 0) { throw 'Only the normal game has Miis as computer racers, and it is not installed here.' }
    } else { Assert-GameClosed $stages }
    $results = New-Object Collections.Specialized.OrderedDictionary
    $good = $false
    foreach ($folder in $stages) {
        $target = if ($Where -eq 'racers') { Join-Path $folder 'UserData\Miis' } else { Join-Path (Get-StageNand $folder) $DatabaseInNand }
        if (!(Test-ReallyInside $target $folder)) { $line = "left alone, this is in another program's folder ($target)." }
        else {
            try {
                $done = if ($Where -eq 'racers') { [Mkw100.MiiFiles]::AddFiles($target, $miis.ToArray()) } else { [Mkw100.MiiFiles]::ImportAll($target, $miis.ToArray()) }
                $line = Describe-Copied $done
                $good = $true
            } catch { $line = "NOT done. $(Get-Why $_)" }
        }
        $name = Split-Path -Leaf $folder
        if ($results.Contains($line)) { $results[$line] += ", $name" } else { $results[$line] = $name }
    }
    $lines = @($results.Keys | ForEach-Object { "$($results[$_]): $_" })
    if ($good) { $lines += if ($Where -eq 'racers') { 'In the game: F10, Racers, Computer racers as Miis. If it is open now, also press Read again there.' } else { 'In the game: licence settings, Change Mii.' } }
    return [pscustomobject]@{ Lines = $lines; Good = $good }
}

$first = @()
$pickedPaths = New-Object 'Collections.Generic.List[string]'  # what the player opened, for reading it again
if ($File) { $pickedPaths.Add([IO.Path]::GetFullPath($File.Trim('"'))); $first = @(Add-Miis $pickedPaths.ToArray()) }
[void]@(Add-Miis @(Get-MiiSources))

if ($List -or $Import -or $ImportAll) {
    $notes = Get-Notes
    if ($List -or $miis.Count -eq 0) {
        for ($i = 0; $i -lt $miis.Count; ++$i) {
            $mii = $miis[$i]
            Write-Host ('{0,3}  {1,-10}  {2,-11}  {3,-15}  {4}' -f ($i + 1), $mii.Name, [Mkw100.MiiFiles]::Colours[$mii.Colour], (Describe-Body $mii), $mii.Source)
        }
        if ($miis.Count -eq 0) { Write-Host 'No Miis found.' }
        if ($notes.Text) { Write-Host $notes.Text }
        foreach ($row in $notes.Rows) { Write-Host ('     {0,-10}  {1} ({2})' -f $row.Name, $row.Why, $row.Source) }
    }
    if ($Import) {
        if ($Import -lt 1 -or $Import -gt $miis.Count) { Write-Host "There is no Mii number $Import."; exit 1 }
        $lines = @(Import-Mii $miis[$Import - 1])
        $lines | ForEach-Object { Write-Host $_ }
        if (@($lines | Where-Object { $_ -match ': done$' }).Count -eq 0) { exit 1 }
        Write-Host 'In the game: licence settings, Change Mii.'
    }
    if ($ImportAll) {
        if ($miis.Count -eq 0) { exit 1 }
        $failed = $false
        foreach ($where in $(if ($ImportAll -eq 'both') { 'racers', 'game' } else { $ImportAll })) {
            if ($where -eq 'racers') { Write-Host 'For the computer racers:' } else { Write-Host 'As your own in the game:' }
            try { $done = Import-AllMiis $where } catch { $done = [pscustomobject]@{ Lines = @($_.Exception.Message); Good = $false } }
            $done.Lines | ForEach-Object { Write-Host $_ }
            if (!$done.Good) { $failed = $true }
        }
        if ($failed) { exit 1 }
    }
    exit 0
}

# --- the window -------------------------------------------------------------------------------------

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
[Windows.Forms.Application]::EnableVisualStyles()
$swatches = @('#D21E14', '#FF6E19', '#FFD820', '#78D220', '#007830', '#0A48B4', '#3CAADE', '#F55A7D', '#7328AD', '#483818', '#E0E0E0', '#181814')

if ($Picture) {
    # Beside all screens, without a button in the taskbar, and it doesn't take the keyboard from anybody.
    Add-Type -WarningAction SilentlyContinue -ReferencedAssemblies System.Windows.Forms -TypeDefinition 'public class QuietForm : System.Windows.Forms.Form { protected override bool ShowWithoutActivation { get { return true; } } }'
    $form = New-Object QuietForm
    $form.ShowInTaskbar = $false
    $form.StartPosition = 'Manual'
    $form.Location = New-Object Drawing.Point ([Windows.Forms.SystemInformation]::VirtualScreen.Right + 200), 0
} else {
    $form = New-Object Windows.Forms.Form
    $form.StartPosition = 'CenterScreen'
}
$form.Text = 'MKW100: my Mii'
$form.ClientSize = New-Object Drawing.Size 760, 560
$form.MinimumSize = New-Object Drawing.Size 700, 480
$form.Font = New-Object Drawing.Font 'Segoe UI', 9.5

$intro = New-Object Windows.Forms.Label
$intro.SetBounds(12, 10, 736, 40)
$intro.Anchor = 'Top, Left, Right'
$intro.Text = "Choose your Mii and press Use this Mii, or copy all of them at once. They are copied into MKW100; Dolphin's and WheelWizard's files are only read."

function New-List([object[]]$Columns) {
    $list = New-Object Windows.Forms.ListView
    $list.View = 'Details'
    $list.FullRowSelect = $true
    $list.MultiSelect = $false
    $list.HideSelection = $false
    $list.ShowItemToolTips = $true
    foreach ($column in $Columns) { [void]$list.Columns.Add($column[0], $column[1]) }
    return $list
}
$view = New-List @(@('Name', 160), @('Favourite colour', 150), @('Body', 150), @('From', 250))
$view.SetBounds(12, 54, 736, 340)
$view.Anchor = 'Top, Bottom, Left, Right'
$images = New-Object Windows.Forms.ImageList
foreach ($hex in $swatches) {
    $bitmap = New-Object Drawing.Bitmap 16, 16
    $canvas = [Drawing.Graphics]::FromImage($bitmap)
    $canvas.Clear([Drawing.ColorTranslator]::FromHtml($hex))
    $canvas.DrawRectangle([Drawing.Pens]::Gray, 0, 0, 15, 15)
    $canvas.Dispose()
    $images.Images.Add($bitmap)
}
$view.SmallImageList = $images

# What was left out, and why. Only there when there is something to say.
$about = New-Object Windows.Forms.Label
$about.SetBounds(12, 280, 736, 20)
$about.Anchor = 'Bottom, Left, Right'
$about.Visible = $false
$reasons = New-List @(@('Name', 120), @('Why', 480), @('From', 110))
$reasons.SetBounds(12, 302, 736, 92)
$reasons.Anchor = 'Bottom, Left, Right'
$reasons.Visible = $false

$message = New-Object Windows.Forms.Label
$message.SetBounds(12, 400, 736, 76)
$message.Anchor = 'Bottom, Left, Right'

function New-Button([string]$Text, [int]$Left, [int]$Top, [int]$Width, [string]$Anchor) {
    $button = New-Object Windows.Forms.Button
    $button.SetBounds($Left, $Top, $Width, 30)
    $button.Anchor = $Anchor
    $button.Text = $Text
    return $button
}
$every = New-Object Windows.Forms.Label
$every.SetBounds(12, 482, 136, 30)
$every.Anchor = 'Bottom, Left'
$every.TextAlign = 'MiddleLeft'
$every.Text = 'Copy all of them'
$allRacers = New-Button 'For the computer racers' 152 482 190 'Bottom, Left'
$allGame = New-Button 'For me, into the game' 350 482 190 'Bottom, Left'
$again = New-Button 'Read again' 642 482 106 'Bottom, Right'
$open = New-Button 'Open Mii files...' 12 520 136 'Bottom, Left'
$openFolder = New-Button 'Open a folder...' 152 520 136 'Bottom, Left'
$use = New-Button 'Use this Mii' 462 520 170 'Bottom, Right'
$close = New-Button 'Close' 642 520 106 'Bottom, Right'
$close.DialogResult = 'Cancel'
$form.CancelButton = $close
$form.Controls.AddRange(@($intro, $view, $about, $reasons, $message, $every, $allRacers, $allGame, $again, $open, $openFolder, $use, $close))

# Shows what is in the two lists now, and selects this Mii.
function Show-Miis($Select) {
    $view.BeginUpdate()
    while ($view.Items.Count -lt $miis.Count) {
        $mii = $miis[$view.Items.Count]
        $row = New-Object Windows.Forms.ListViewItem $mii.Name, $mii.Colour
        [void]$row.SubItems.Add([Mkw100.MiiFiles]::Colours[$mii.Colour])
        [void]$row.SubItems.Add((Describe-Body $mii))
        [void]$row.SubItems.Add((Get-From $mii.Source))
        $row.ToolTipText = $mii.Source
        $row.Tag = $mii
        [void]$view.Items.Add($row)
    }
    $view.EndUpdate()
    $notes = Get-Notes
    $reasons.BeginUpdate()
    $reasons.Items.Clear()
    foreach ($note in $notes.Rows) {
        $row = New-Object Windows.Forms.ListViewItem $note.Name
        [void]$row.SubItems.Add($note.Why)
        [void]$row.SubItems.Add((Get-From $note.Source))
        $row.ToolTipText = "$($note.Why)`n$($note.Source)"
        [void]$reasons.Items.Add($row)
    }
    $reasons.EndUpdate()
    $about.Text = $notes.Text
    $about.Visible = [bool]$notes.Text
    $reasons.Visible = $notes.Rows.Count -gt 0
    $about.Top = $(if ($notes.Rows.Count -gt 0) { $reasons.Top } else { $message.Top }) - 22
    $view.Height = $(if ($notes.Text) { $about.Top } else { $message.Top }) - 6 - $view.Top
    if ($Select) {
        $row = $view.Items[$miis.IndexOf($Select)]
        $view.SelectedItems.Clear()
        $row.Selected = $true
        $row.EnsureVisible()
    }
    $use.Enabled = $view.SelectedItems.Count -gt 0
    $allRacers.Enabled = $allGame.Enabled = $miis.Count -gt 0
}
function Open-Picked([string[]]$Paths) {
    foreach ($path in $Paths) { if (!$pickedPaths.Contains($path)) { $pickedPaths.Add($path) } }
    $more = @(Add-Miis $Paths)
    $message.Text = if ($more.Count -eq 0) { 'There is no Mii in there that the game can use.' } else { '' }
    Show-Miis $(if ($more.Count -gt 0) { $more[0] })
}
# For a Mii that was made in Dolphin while this window is open.
function Read-Again {
    $chosen = if ($view.SelectedItems.Count -gt 0) { [Mkw100.MiiFiles]::Key($view.SelectedItems[0].Tag.Raw) } else { '' }
    $miis.Clear(); $left.Clear(); $known.Clear(); $read.Clear()
    $script:copies = 0
    $view.Items.Clear()
    [void]@(Add-Miis $pickedPaths.ToArray())
    [void]@(Add-Miis @(Get-MiiSources))
    Show-Miis ($miis | Where-Object { [Mkw100.MiiFiles]::Key($_.Raw) -eq $chosen } | Select-Object -First 1)
    $message.Text = "Read again: $(Get-Number $miis.Count 'Mii' 'Miis')."
}
function Copy-Everybody([string]$Where) {
    $message.Text = ''
    $form.UseWaitCursor = $true
    try { $message.Text = (Import-AllMiis $Where).Lines -join "`n" } catch { $message.Text = $_.Exception.Message }
    $form.UseWaitCursor = $false
}

Show-Miis $(if ($first.Count -gt 0) { $first[0] } elseif ($miis.Count -eq 1) { $miis[0] })
if ($miis.Count -eq 0) { $message.Text = 'No Miis were found on this PC. Open a Mii file you have (.mii, .miigx, .mae, .rsd or RFL_DB.dat), or the folder Dolphin.exe is in.' }

$view.Add_SelectedIndexChanged({ $use.Enabled = $view.SelectedItems.Count -gt 0 })
$open.Add_Click({
    $dialog = New-Object Windows.Forms.OpenFileDialog
    $dialog.Filter = "Wii Miis|$(@($MiiEndings | ForEach-Object { "*$_" }) -join ';');RFL_DB.dat|All files|*.*"
    $dialog.Multiselect = $true
    if ($dialog.ShowDialog($form) -eq 'OK') { Open-Picked $dialog.FileNames }
    $dialog.Dispose()
})
$openFolder.Add_Click({
    $dialog = New-Object Windows.Forms.FolderBrowserDialog
    $dialog.Description = 'Choose a folder with Mii files, or the one Dolphin.exe is in.'
    $dialog.ShowNewFolderButton = $false
    if ($dialog.ShowDialog($form) -eq 'OK') { Open-Picked @($dialog.SelectedPath) }
    $dialog.Dispose()
})
$again.Add_Click({ Read-Again })
$allRacers.Add_Click({ Copy-Everybody 'racers' })
$allGame.Add_Click({ Copy-Everybody 'game' })
$use.Add_Click({
    if ($view.SelectedItems.Count -eq 0) { return }
    $mii = $view.SelectedItems[0].Tag
    try {
        $lines = @(Import-Mii $mii)
        $good = @($lines | Where-Object { $_ -match ': done$' }).Count -gt 0
        $text = ($lines -join "`n") + $(if ($good) { "`n`nNow start the game and choose $($mii.Name): licence settings, Change Mii." } else { '' })
        [void][Windows.Forms.MessageBox]::Show($form, $text, 'MKW100', 'OK', $(if ($good) { 'Information' } else { 'Warning' }))
    } catch {
        [void][Windows.Forms.MessageBox]::Show($form, $_.Exception.Message, 'MKW100', 'OK', 'Warning')
    }
})
if ($Picture) {
    $form.Show()
    foreach ($button in @($Press -split ',' | Where-Object { $_ })) {
        if ($button -eq 'racers') { $allRacers.PerformClick() } elseif ($button -eq 'game') { $allGame.PerformClick() } elseif ($button -eq 'again') { $again.PerformClick() }
        Write-Host $message.Text
    }
    Write-Host $about.Text
    $form.Refresh()
    $bitmap = New-Object Drawing.Bitmap $form.Width, $form.Height
    $form.DrawToBitmap($bitmap, (New-Object Drawing.Rectangle 0, 0, $form.Width, $form.Height))
    $bitmap.Save($Picture)
    $bitmap.Dispose()
} else { [void]$form.ShowDialog() }
$form.Dispose()
