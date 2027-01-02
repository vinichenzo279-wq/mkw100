# Makes the MKW100 window (window\) with the C# compiler that is part of Windows, and prints where the program is:
# build-window\<first 8 of the sources' SHA-256>\MKW100.exe. It does nothing when that one is there already.
#   -Start   also starts it, and waits until its window is there. MKW100.cmd does this.
#   -Report  the window copies a report at once: the game had to close, and the player said yes there.
param([switch]$Start, [switch]$Report)
$ErrorActionPreference = 'Stop'
trap { Write-Host $_.Exception.Message; exit 1 }   # a sentence, not a script error
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$source = Join-Path $repo 'window'
$output = Join-Path $repo 'build-window'
$references = @('System.dll', 'System.Core.dll', 'System.Xaml.dll', 'System.Xml.dll', 'System.Web.Extensions.dll', 'WindowsBase.dll', 'PresentationCore.dll', 'PresentationFramework.dll',
    'UIAutomationProvider.dll', 'UIAutomationTypes.dll')

# In a fixed order, with the names and with this script, as its references and options are part of the program.
$files = @(Get-ChildItem -LiteralPath $source -File | Where-Object { @('.cs', '.xaml', '.manifest', '.ico') -contains $_.Extension })
[string[]]$names = @($files | ForEach-Object { $_.Name })
[Array]::Sort($names, $files, [StringComparer]::Ordinal)
if ($names.Count -eq 0) { throw "The sources of the window are missing: $source" }
$sha = [Security.Cryptography.SHA256]::Create()
$all = New-Object IO.MemoryStream
foreach ($file in @($files | ForEach-Object { $_.FullName }) + $PSCommandPath) {
    $bytes = [Text.Encoding]::UTF8.GetBytes([IO.Path]::GetFileName($file)) + $sha.ComputeHash([IO.File]::ReadAllBytes($file))
    $all.Write($bytes, 0, $bytes.Length)
}
$hash = [BitConverter]::ToString($sha.ComputeHash($all.ToArray())).Replace('-', '').Substring(0, 8).ToLowerInvariant()
$folder = Join-Path $output $hash
$program = Join-Path $folder 'MKW100.exe'

if (!(Test-Path -LiteralPath $program)) {
    $compiler = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
    if (!(Test-Path -LiteralPath $compiler)) { throw 'The C# compiler of Windows (.NET Framework 4.8) is missing on this PC.' }
    # Made beside its place and moved at the end, so a half-written program is never started.
    $work = Join-Path $output ('new-' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
    [void](New-Item -ItemType Directory -Force $work)
    Push-Location -LiteralPath $source      # only plain names for the compiler, whatever the folder above is called
    try {
        $arguments = @('/nologo', '/noconfig', '/target:winexe', '/platform:x64', '/optimize+', '/warn:4', '/codepage:65001', "/out:..\build-window\$(Split-Path -Leaf $work)\MKW100.exe",
            '/win32manifest:app.manifest', '/win32icon:mkw100.ico', "/lib:$(Join-Path (Split-Path -Parent $compiler) 'WPF')") +
            @($references | ForEach-Object { "/reference:$_" }) + @($names | Where-Object { $_ -like '*.xaml' } | ForEach-Object { "/resource:$_,$_" }) + @($names | Where-Object { $_ -like '*.cs' })
        $ErrorActionPreference = 'Continue'
        $text = & $compiler @arguments 2>&1 | Out-String
        $code = $LASTEXITCODE
    }
    finally { Pop-Location; $ErrorActionPreference = 'Stop' }
    try {
        if ($text.Trim()) { Write-Host $text.Trim() }
        if ($code -ne 0) { throw 'The MKW100 window could not be built.' }
        if (!(Test-Path -LiteralPath $program)) {
            [void](New-Item -ItemType Directory -Force $folder)
            try { [IO.File]::Move((Join-Path $work 'MKW100.exe'), $program) }
            catch { if (!(Test-Path -LiteralPath $program)) { throw } }     # a second start was faster
        }
    }
    finally { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }
}

# Older ones go, except one whose window is still open.
foreach ($old in @(Get-ChildItem -LiteralPath $output -Directory | Where-Object { $_.Name -match '^[0-9a-f]{8}$' -and $_.Name -ne $hash })) {
    try { [IO.File]::Delete((Join-Path $old.FullName 'MKW100.exe')); [IO.Directory]::Delete($old.FullName) } catch { }
}

if ($Start) {
    # Through the shell: the window must not keep hold of this console. Not Start-Process, which takes [ ] in a path for wildcards.
    $window = [Diagnostics.Process]::Start((New-Object Diagnostics.ProcessStartInfo -Property @{ FileName = $program; Arguments = $(if ($Report) { '--report' } else { '' }); WorkingDirectory = $repo; UseShellExecute = $true }))
    try { [void]$window.WaitForInputIdle(15000) } catch { }     # it has ended already: then a window was open before
    if ($window.HasExited -and $window.ExitCode -ne 0) { throw 'The MKW100 window closed again at once.' }
}
Write-Output $program
exit 0
