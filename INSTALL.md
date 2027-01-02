# Installing MKW100 on a new PC

These steps are for a Windows PC that already has **WiiCompiled** (the Mario Kart Wii PC port) but nothing from MKW100 yet. MKW100 is built on your own PC from your own game files. Nothing here is downloaded as a finished game.

You don't have WiiCompiled yet? It is installed with [Wheel Wizard](https://github.com/TeamWheelWizard/WheelWizard/releases/latest): choose your own PAL (European) game file in its **Settings**, turn on **WiiCompiled (beta)** there, and press install on its home page. The program on WiiCompiled's own release page does nothing when you double-click it.

You installed WiiCompiled with an American or Japanese game? MKW100 only works with the European one: [how to change it](#your-wiicompiled-has-the-american-or-japanese-game).

On a Mac, go to [Installing on a Mac](#installing-on-a-mac).

## What you need

- About **5 GB** of free disk space: 3 GB for the build, the rest for the download, Git and .NET.
- An internet connection for the first build.
- Time: the first build takes about 12 minutes on a laptop with 16 threads, and longer on a slower PC.

## Step 1: Check your WiiCompiled folder

Open the folder where WiiCompiled is installed, for example `D:\Games\WiiCompiled`. It must contain all of these:

| Inside the WiiCompiled folder | What it is |
|---|---|
| `Base` | the WiiCompiled program files |
| `Toolkit` | the compiler tools |
| `BuildWorkspace\Assets\main.dol` and `BuildWorkspace\Assets\StaticR.rel` | the code from your own PAL (European) Mario Kart Wii disc |
| `BuildWorkspace\Dependencies` | libraries the build needs |
| `GameAssets\DATA` | the game data from your disc |

Use a current WiiCompiled: 0.9 or newer. Older ones (0.2.x) do not fit, and the installer says so before it builds. If one of the things in the table is missing, uninstall WiiCompiled in the Settings of Wheel Wizard, install it again there and let it finish. A copy that only has the game's `.exe` is not enough. Your disc must be the **PAL** version (game ID RMCP01).

Remember where that folder is. MKW100 finds it by itself when it is in the usual place, and asks for it otherwise.

### Your WiiCompiled has the American or Japanese game

MKW100 only works with the European one. If you also have your European disc as a file, the MKW100 window unpacks it itself, and your WiiCompiled stays as it is:

1. Open the MKW100 window. Beside "Mario Kart Wii, European version" press **Choose your European game file**. The button is also there when an installation, an update or a repair stops because of the wrong disc.
2. Choose the file. Its name ends in .iso, .wbfs, .rvz, .wia, .ciso, .gcm or .gcz. MKW100 looks at it first and says so if it is another version.
3. Wait a minute or two, then press **Install**. The unpacked game takes 2.5 GB in the folder `game-files` of MKW100. It is only on your PC.

**No such button?** Then your MKW100 is older than 1.3.3. Close its window, double-click **Update-MKW100.cmd** in the MKW100 folder and answer `y`. It gets the new version first. When it then asks for your WiiCompiled folder, or stops because of your disc, close the black window and double-click **MKW100.cmd**: now the button is there.

You want WiiCompiled itself to have the European game as well, or you install [without the window](#without-the-window)? Then WiiCompiled has to be installed once more with it:

1. Open Wheel Wizard, **Settings**, and there the page **Wheel Wizard**. Under "Mario Kart Wii Game File" choose your European (PAL) file.
2. On the page **WiiCompiled** of the same settings press **Uninstall**. This also deletes the saves and Miis you made in WiiCompiled itself. Those of Dolphin stay.
3. Go back to Wheel Wizard's first page, install WiiCompiled again and let it finish.
4. Open MKW100 again. It finds the new one by itself.

## Step 2: Get MKW100

1. Download **MKW100-Setup.exe** from [the newest release](https://github.com/vinichenzo279-wq/mkw100/releases/latest). It is under **Assets**. The file is small: it holds no game, it only gets MKW100 and opens its window. Your browser may hold it back because few people have downloaded it yet. In Edge: open the list of downloads, click the three dots beside the file, then **Keep**.
2. Double-click it. Windows probably says "Windows protected your PC", because the file has no paid signature. Click **More info**, then **Run anyway**. Do that only with the file from this page.
3. Choose where MKW100 should go. If **Git** is missing, press **Install it**: that is the free program that downloads MKW100.
4. Press **Get MKW100**. When the download is done, the window of your new folder opens by itself.

You don't want that file? Then take [the way with PowerShell](#get-mkw100-with-powershell) instead. It ends at the same window.

Windows blocks the file, and there is no **Run anyway**? Look in **Windows Security**, App & browser control. If **Smart App Control** is on there, MKW100 can't run on this PC while that is on, whichever way you take. If it is off, try the way with PowerShell.

## Step 3: Install

The window shows what your PC has and what is missing:

1. **WiiCompiled**: if it was not found, press **Choose folder** and take the folder from step 1.
2. **.NET**: if it is missing, press **Install it**. That is a free Microsoft program that the build needs.
3. **What do you want to play?** The normal game is always part of it. What was found on your PC is ticked already. Click another one to add it, if you have its folder, or a ticked one to leave it out. You can also add them later.
4. Press **Install**. A bar shows how far it is. You can keep using your PC.

MKW100 is built on your own PC, so this takes a while. If something stops it, the window says why and has a button for what to do.

After the first installation the window asks whether you want a shortcut to MKW100 on your desktop. You can also make one later: **Help**, **Shortcut on the desktop**.

Your WiiCompiled folder is only read from; nothing in it is changed, and your normal WiiCompiled saves are left alone.

Does no window open? Look in **Windows Security**, App & browser control. If **Smart App Control** is on there, Windows blocks programs that are built on your own PC, and MKW100 is one: it can't run on this PC while that is on. Otherwise take the other way: [Without the window](#without-the-window).

## Step 4: Play

Press **Play** in the window. Next time, double-click the shortcut on your desktop, or **MKW100.cmd** in your MKW100 folder.

- The first start takes longer, once: a black screen says "Compiling shaders, please hold on" and counts down. Just wait, the game opens by itself after three minutes at most.
- On the first launch, create a new licence in the game's menus.
- Set the number of racers in **F10**, Race, or in the **Racers** row of the VS rules page.
- Press **F10** in the game for MKW100's settings (racers, teams, items, elimination, chaos, picture, sound, controls and more). They are saved in `play\UserData\Config.toml`.
- Your own tracks, textures and music go into the folder `play\MyStuff`, with the names of the game's files. **My Stuff** under **Help** opens it. Retro Rewind, Item Fever and the others have a `MyStuff` in their own folders ([more about it](README.md#my-stuff-replacement-files)).
- Online play is still being tested: in the main menu press **F10**, Online, to open a room or join a friend's. Everybody needs the same version. [How it works](docs/mkw100/netplay-tester.md), also between Windows and a Mac.
- Big races are heavy. Start with about 100 racers and go up while "Game speed" at the bottom right stays near 100%.

## Updating later

**You have 1.2.0 or 1.2.1?** Then there is no **MKW100.cmd** in your folder yet. Double-click **Update-MKW100.cmd** once; after that it is there. 1.1.0 or older: see [Updating by hand](#updating-by-hand).

Close the game. The window says when there is a newer version: press **Update**. To go back to the version you had, open the page **Versions** and press **Back to** with its number.

Without the window, double-click **Update-MKW100.cmd**. It shows what is new and asks before it does anything. Then it downloads the new version and builds it with the choices you made before. When only texts or pictures are new, it just gets them; there is nothing to build. Do you have more than one mod in this folder? Then use the window: it updates all of them, Update-MKW100.cmd only the normal game and the mod you installed last.

- Your settings and saves stay. Copies of them go to `play\backups` first (the last three are kept).
- The version you had is kept too: **Previous-Version.cmd** switches back to it, and forward again.
- Did you save a race to disk (F6)? Finish it first: only the version that saved it can go on with it.
- F10 (at the top) and the first lines of the log say which version you have.

### You have the beta of 1.2.0

Start **Update-MKW100.cmd** in `mkw100-beta`. It moves that folder to the newest finished version; settings and saves stay. If it stops with "Access to the path … is denied", start it once more: another program, such as a virus scanner, was looking at the files. Newer versions wait for that by themselves.

### Updating by hand

**Is there no Update-MKW100.cmd in your folder?** Then you have 1.1.0 or older. Get **MKW100-Setup.exe** ([step 2](#step-2-get-mkw100)), press **Change folder**, take your old `mkw100` folder and press **Use this folder**. It gets the newest files, and the window of that folder opens. Press **Update** there: that builds the new version. Until then, **Play** starts the old one. Your settings and saves stay. Or open PowerShell in the `mkw100` folder once and run these two, then double-click **Install-MKW100.cmd**:

```powershell
git pull
git submodule update --init
```

**Coming from the racers-10k branch?** It is finished, and `git pull` there brings nothing new any more. Everything in it is now in the main version. Open PowerShell in that folder (it is probably called `mkw100-10k`) once and run:

```powershell
git fetch origin
git switch main
```

Then double-click **Update-MKW100.cmd**. Settings and saves stay.

## Get MKW100 with PowerShell

This does the same as MKW100-Setup.exe.

**Install Git.** Open **PowerShell** (Start menu, type `PowerShell`) and run:

```powershell
winget install Git.Git
```

Close PowerShell and open a new one so `git` is found. (Without winget: https://git-scm.com/download/win, default options are fine.)

**Download MKW100.** In PowerShell, go to the folder that should hold MKW100 (spaces in the path are fine) and download it:

```powershell
cd D:\Games
git clone --recurse-submodules https://github.com/vinichenzo279-wq/mkw100
```

This makes a folder `D:\Games\mkw100`. Don't forget `--recurse-submodules`: it also downloads the graphics library the build needs.

**Open it.** Open the `mkw100` folder in Explorer and double-click **MKW100.cmd**. The window opens; go on with [step 3](#step-3-install).

## Without the window

Everything the window does can also be done with the `.cmd` files in the folder. They work as before. You need [step 1](#step-1-check-your-wiicompiled-folder) and an MKW100 folder ([with PowerShell](#get-mkw100-with-powershell)), and then:

**Install the .NET SDK (version 8 or newer).** Open PowerShell and run:

```powershell
winget install Microsoft.DotNet.SDK.10
```

Close PowerShell, open a new one, and check:

```powershell
dotnet --list-sdks
```

It must list at least one version that starts with 8 or higher; this command installs .NET 10. (Without winget, download the SDK, not the "runtime", from https://dotnet.microsoft.com/download.)

**Build and install.** Open the `mkw100` folder in Explorer and double-click **Install-MKW100.cmd**. A window opens and asks:

1. **WiiCompiled installation folder**: paste the path from step 1 and press Enter.
2. **Retro Rewind, Item Fever and 8P Splitscreen**, one after the other: press Enter each time to skip them. What each one needs is in the README.

Then it builds. It translates the game, builds the graphics layer, then compiles everything. Leave the window open until it says:

```
Installed. Run Play-MKW100.cmd. Settings and saves are kept on updates.
```

**Play** with **Play-MKW100.cmd**.

## Your own Mii

Press **My Mii** in the window and then **Choose a Mii**, or double-click **My-Mii.cmd**. Pick your Mii and click **Use this Mii**. Then choose it in the game: licence settings, Change Mii.

The list has the Miis of Dolphin and WheelWizard on this PC. **Open Mii files** adds Wii Mii files (`.mii`, `.miigx`, `.mae`, `.rsd`, `RFL_DB.dat`), and **Open a folder** all Mii files of a folder. For a portable Dolphin choose the folder that `Dolphin.exe` is in. You made a new Mii while the list was open? Press **Read again**. Miis that the game can't use are named below the list, each with the reason. Two Miis with the same ID are one for the game: the one copied last replaces the other.

**Copy all of them** takes the whole list at once:

- **For the computer racers**: into `UserData\Miis` of the normal game, up to 2,000. Then press F10 in the game: Racers, Computer racers as Miis.
- **For me, into the game**: to the Miis you can choose from in the licence settings. The game has room for 100. Close the game first.

It says how many were copied, how many were there already and how many did not fit. Dolphin's and WheelWizard's files are only read, and the game's list as it was before stays beside the new one as `RFL_DB.dat.bak`. Miis from a 3DS, Wii U or Switch don't work.

## If something goes wrong

**In the MKW100 window:** it says what happened and has a button for what to do. If it happens again, press **Copy report**, then **Write to us** (or open [a new report](https://github.com/vinichenzo279-wq/mkw100/issues/new/choose)), and paste it there. It has the version, the reason and the end of the log, but not your user name.

**When the game closes with an error:** its window says what happened and what helps. If it asks **Copy the report now?**, press Yes: the MKW100 window opens with the report already copied, and you only paste it (Ctrl+V) into [a new report](https://github.com/vinichenzo279-wq/mkw100/issues/new/choose). The MKW100 window also shows later what happened. **Repair** there, or under **Versions**, checks your game files and installs the same version again, for files that are gone or damaged. Your saves and settings stay. If the game can't read its settings file, the **Repair** button beside that message puts the file aside as `Config.damaged.toml` and makes a new one.

**With the .cmd files:** the black window shows an error and stops. The common ones:

| Error says | What to do |
|---|---|
| `Missing game data: ...GameAssets\DATA` or `There is no folder ...` | The path you typed is not the WiiCompiled folder. Check step 1 and run again. |
| `WiiCompiled is not in the folder ... any more` | You moved WiiCompiled. Give its new folder; your settings and saves stay. |
| `Missing user-owned main.dol` / `StaticR.rel` / `original cached dependencies` | Your WiiCompiled is not complete. Uninstall it in the Settings of Wheel Wizard and install it again there (step 1). |
| `The game files are not the ones needed` or `The game in this WiiCompiled folder is ...` | The message says what was found: another region, another revision, or a changed or damaged file. MKW100 only works with an unmodified European (PAL) disc, `RMCP01`, although WiiCompiled itself also accepts the American and Japanese ones. Here is [how to change to your European game](#your-wiicompiled-has-the-american-or-japanese-game). |
| `dotnet.exe not on PATH`, `no SDK installed` or `The .NET SDK on this PC is too old` | Install the .NET SDK as in [Without the window](#without-the-window), then open a **new** window and rerun. |
| `Python is needed` | Only for Item Fever's items in Retro Rewind, Gecko codes and 8P Splitscreen: install Python from python.org with "Add python.exe to PATH" ticked, then open a **new** window and rerun. |
| `git.exe is needed` | Install Git ([how](#get-mkw100-with-powershell)), then open a new window and rerun. |
| `Aurora source (run "git submodule update --init" ...)` | You cloned without `--recurse-submodules`: run `git submodule update --init` in the `mkw100` folder, then rerun. Or you downloaded the code as a ZIP, which lacks the graphics library: get MKW100 again in a new folder ([step 2](#step-2-get-mkw100)). |
| `error NU1100: Unable to resolve 'YamlDotNet'` (or `Tomlyn`) | The .NET SDK could not download its packages. Check that you are online, update to the latest `mkw100` (it brings its own package source), then rerun. |
| `Your WiiCompiled is newer than this MKW100 knows` | Double-click **Update-MKW100.cmd**. If there is no newer MKW100 yet, one will follow. |
| `MKW100 needs ... GB of free space` | Make room on that drive and run it again. |
| `Your WiiCompiled install does not fit this MKW100` | Your WiiCompiled is too old. Update it in Wheel Wizard (step 1), then run this installer again. |
| `The processor of this PC can't run MKW100` | It has no AVX2, which MKW100 needs. Intel Core processors have it since 2013 and AMD processors since 2015, but many newer Pentium and Celeron models do not. |
| `Close ...WiiCompiled.exe, then rerun the installer` | The game is still open. Close it and run the installer again. |
| `Build failed` | Something went wrong while building. The reason is in `build_failure.txt` in the folder `mkw100\build-logs\`: attach it, and `build_steps.txt` from the same folder, to [a report to us](https://github.com/vinichenzo279-wq/mkw100/issues/new/choose). |

If only the folder of WiiCompiled is wrong, delete the `install-options.json` file in the `mkw100` folder. The installer then asks for it again.

## Starting over, or removing MKW100

MKW100 is only its own folder. There is nothing to uninstall in Windows, and your WiiCompiled stays as it is.

**First try the small things:** **Repair** under **Versions** installs the same version again and keeps saves and settings. If the settings are mixed up, close the game, rename `play\UserData\Config.toml` and press **Repair** then: it makes a new one with the normal settings.

**A completely new installation:**

1. Close the game and the MKW100 window, and rename the folder `mkw100` to `mkw100-old`.
2. Start **MKW100-Setup.exe** ([step 2](#step-2-get-mkw100)) and choose a new folder.
3. To keep your licence and records, copy the folder `NAND` from `mkw100-old\play\UserData` into the new `play\UserData` before you play. Your videos are in `mkw100-old\play\UserData\Recordings`, and your own tracks and textures in `mkw100-old\play\MyStuff`.
4. When everything works, delete `mkw100-old`. A shortcut on your desktop that belongs to the old folder goes too: the new installation offers a new one.

**To remove MKW100,** keep what you want from `play\UserData` and `play\MyStuff`, and delete the shortcut on your desktop and the `mkw100` folder. Delete the folder in Explorer (right click, Delete), not with a command: the folder `Dependencies` in it is a link into WiiCompiled, and some commands would empty what it leads to.

Retro Rewind and Item Fever versions are described in `README.md`.

## Installing on a Mac

For Macs with Apple silicon and macOS 14 or newer. You need about 5 GB of free disk space and your own disc image of the PAL version (game ID RMCP01). There is no installer window: you run these commands in **Terminal**.

**1. Tools.** Install Apple's command line tools and, with [Homebrew](https://brew.sh), the rest:

```bash
xcode-select --install
brew install git cmake ninja dotnet
```

**2. MKW100.** Don't forget `--recurse-submodules`:

```bash
git clone --recurse-submodules https://github.com/vinichenzo279-wq/mkw100
cd mkw100
```

**3. nodtool.** It takes the files out of the disc image:

```bash
curl -fsSL "https://github.com/encounter/nod/releases/download/v2.0.0-alpha.12/nodtool-macos-arm64" -o nodtool
chmod +x nodtool
```

**4. Build.** Put the path of your disc image after `--game`. It may also be a .wbfs file:

```bash
Launcher/local-build-macos.command --output-dir build-macos/Products --game /path/to/RMCP01.iso --nodtool ./nodtool
```

This makes `build-macos/Products/WiiCompiled.app`. An M5 Pro needs about 2 minutes for it, other Macs need longer.

**5. Tell the game where its files are.** Run this in the `mkw100` folder. It does nothing if you already have settings:

```bash
CONFIG="$HOME/Library/Application Support/WiiCompiled/Config.toml"
mkdir -p "$(dirname "$CONFIG")"
[ -e "$CONFIG" ] || printf '[paths]\ndvd_root = "%s/Assets/DATA"\n' "$PWD" > "$CONFIG"
```

If you have played WiiCompiled on this Mac: MKW100 uses the same settings and saves, in `~/Library/Application Support/WiiCompiled`. Copy that folder first if you want to keep them as they are.

If the game stops with "No DVD root is configured", open `Config.toml` in that folder. Below the line `[paths]`, add `dvd_root = "..."` with the full path of `mkw100/Assets/DATA`.

**6. Play.**

```bash
open build-macos/Products/WiiCompiled.app
```

Create a licence in the game's menus first. The number of racers is in **F10**, Race. The `.cmd` files in this folder are for Windows only.

**Updating:** close the game and run these in the `mkw100` folder. The disc image is not needed again.

```bash
git pull
git submodule update --init
Launcher/local-build-macos.command --output-dir build-macos/Products
```

Retro Rewind on a Mac and building by hand: `docs/building-macos.md`.
