# MKW100

A fork of the WiiCompiled Mario Kart Wii (PAL) recompiler for big offline races, with up to **10,240 racers**. On an Apple M5 Pro, 1,000 racers run at full speed (60 FPS) and 10,000 at about 23 FPS ([more sizes and a laptop](#more-than-255-racers)). It builds from source on your own PC, from your own game files.

**What is new:** [CHANGELOG.md](CHANGELOG.md). F10 shows which version you have.

**Discord:** for questions, bug reports and races with others, [join the MKW100 server](https://discord.gg/62qgJNNa4s).

![10,240 racers at the start of Luigi Circuit](docs/mkw100/pictures/start-10240.jpg)

10,240 racers at the start of Luigi Circuit. A race this big runs at about 23 FPS on an Apple M5 Pro and 7.5 on a laptop, so slower than normal. [1,000 racers run at full speed](#more-than-255-racers) on the Mac and close to it on the laptop.

<table>
<tr>
<td align="center" valign="top" width="33%"><a href="docs/mkw100/pictures/countdown-10240.jpg"><img src="docs/mkw100/pictures/countdown-10240.jpg" alt="In 1,513th place of 10,240"></a><br>In 1,513th place of 10,240</td>
<td align="center" valign="top" width="33%"><a href="docs/mkw100/pictures/coconut-mall-1000.jpg"><img src="docs/mkw100/pictures/coconut-mall-1000.jpg" alt="1,000 racers on Coconut Mall"></a><br>1,000 racers on Coconut Mall</td>
<td align="center" valign="top" width="33%"><a href="docs/mkw100/pictures/marios-against-luigis.jpg"><img src="docs/mkw100/pictures/marios-against-luigis.jpg" alt="1,000 Marios against 1,000 Luigis"></a><br>1,000 Marios against 1,000 Luigis</td>
</tr>
<tr>
<td align="center" valign="top" width="33%"><a href="docs/mkw100/pictures/balloon-battle-160.jpg"><img src="docs/mkw100/pictures/balloon-battle-160.jpg" alt="Balloon battle with 160 racers"></a><br>Balloon battle with 160 racers</td>
<td align="center" valign="top" width="33%"><a href="docs/mkw100/pictures/results-miis.jpg"><img src="docs/mkw100/pictures/results-miis.jpg" alt="Results of a race against Miis"></a><br>Results of a race against Miis</td>
<td align="center" valign="top" width="33%"><a href="docs/mkw100/pictures/f10-menu.jpg"><img src="docs/mkw100/pictures/f10-menu.jpg" alt="The F10 menu"></a><br>The F10 menu (here in 1.2.0)</td>
</tr>
</table>

How fast 1,000 racers run in each version:

<picture>
<source media="(prefers-color-scheme: dark)" srcset="docs/mkw100/pictures/speed-by-version-dark.svg">
<img src="docs/mkw100/pictures/speed-by-version-light.svg" width="660" alt="FPS with 1,024 racers, measured without the limit of 60. Apple M5 Pro: 17 in version 1.1.0, 84 in 1.2.0 and 152 in 1.2.1. Ryzen 7 PRO 6850U laptop: 13 in 1.1.0, 41 in 1.2.0 and 56 in 1.2.1. Full speed is 60.">
</picture>

## What it does

- **VS race**: 1 to 10,240 racers. Set the count in the new **Racers** row on the VS rules page, or in F10 → Race. [How fast each size runs](#more-than-255-racers).
- **Team VS**: 2 to 12 teams, chosen by team count, by team size, or with a custom size per colour. Races of more than 12 racers use MKW100's team colours, HUD tinting and team results.
- **Balloon battle**: past 12 players, with red/blue team sizes and your team picked on the battle team screen.
- **Grand Prix**: past 12 racers through the award ceremony, with points scaled to the field and a GP rank.
- **Split screen**: 2 to 4 local players, with CPUs filling the rest of the field (5 to 8 with the [8 Player Splitscreen](#8-player-splitscreen) build).
- **Laps**: 1 to 99 laps per race (F10 → Race → Laps). The lap counter shows up to 9.
- **Place change sound**: it plays all the time in a big race. F10 → Screen and sound → **Sound when your place changes** turns it off.
- **200cc** in place of Mirror (the class button reads 200cc), with Pulsar's brake drifting, fast falling and cannon cap. A 200cc Grand Prix has Very Hard CPUs.
- **Easier or harder computer racers**: F10 → Race → CPU difficulty goes from Easy to Impossible. The CPU row on the rules page has Hard, Very Hard and Impossible; a Grand Prix has the racers of its class, as in the original. Hard is the original game; Very Hard racers are faster and never wait for you; Impossible is the ultimate challenge: as fast as they can drive, and faster still when they are behind you. Under Advanced in F10 you set how much faster Very Hard is; Impossible has no setting.
- Position icons for every place past 12th, coloured by how far up the field you are, a speedometer in the race HUD (Pulsar's, as Retro Rewind shows it), instant item boxes, scoring and item-distribution options for big fields, all characters/vehicles/cups unlocked, and optional 30 FPS rendering.
- **Several CPU cores** (F10 → Race → Advanced, on by default): offline races of more than 12 racers update their karts on up to six cores, and past 255 racers on up to eleven threads, for a higher frame rate in big races (on an 8-core laptop 17% with 100 racers, 31% with 255; nothing up to 24). The race should come out the same. Not online, in coin battles, in split screen, or in the mods.
- **Race recording** (off by default): F10 → Recording → **Record races as video** saves every race as an MP4 file in `UserData/Recordings`. The video is smooth and at normal speed even when the race runs slower than that on your PC. See `docs/mkw100/race-recording.md`.
- **Low-detail computer racers** (F10 → Screen and sound, on by default): in races of more than 12 racers, CPUs use the game's split-screen models, for a higher frame rate. With more than 2,000 racers they always do. Online the switch does not count: there they always do in the normal game, and never in Retro Rewind.
- **Every item can lie on the road** (off by default, offline): whoever is hit also drops a Golden Mushroom, a blue shell, a Bullet Bill and the like, and anybody can pick it up. F10 → Items turns it on. Item rain needs it.
- **Debug item cycler**: a port of _Ro's code. In a race, hold Y and press D-pad left/right to pick an item. It is off by default.
- **F10** opens the settings, in nine groups with a search (`docs/mkw100/f10-menu.md` lists them all). They are saved to `UserData/Config.toml` in the play folder.

**Online (being tested)**: MKW100's own online play, not Nintendo's or Wiimmfi's servers. The short way is a room: in the main menu, **F10** → Online, one player opens it and the others join with that player's address, also between Windows and Mac. The other way is the game's own online pages: one player hosts with **Host-OnlineServer.cmd**, the others start **Play-Online.cmd** with the host's address, and there are Worldwide rooms (24 racers, VR) and friend rooms (friend codes, up to 100 racers, the host picks the count). Every player needs the same version, built from their own game files as above. See `docs/mkw100/netplay-tester.md` (joining) and `docs/mkw100/netplay-server.md` (hosting). The mod versions (Retro Rewind, Item Fever and the others) stay offline.

### Retro Rewind

The same checkout can also build a Retro Rewind version from your Retro Rewind 6 pack (offline, no Retro WFC). It runs up to **160 racers**. CPUs get varied skins up to racer 100; past that they keep the stock look, because every skin loads a large kart archive and 128 of them don't fit in memory. CPUs with the stock look use the low-detail models. Retro Rewind's Knockout, Lap Knockout and Royale modes work past 12 racers; Lap Knockout takes a fixed number of knockouts per lap (1 to 25, F10 → Elimination → Advanced) over up to 50 laps.

Character skin packs that install into the Retro Rewind folder, such as **Character Expansion** (YouthfulAngelF), need no installer option: install them into your `RetroRewind6` folder as their readme says, then run the installer with that folder. The game log lists how many skins it found per character. The racer fixes are measured on the WheelWizard RetroRewind6 `Code.pul`; with another build they switch themselves off (and the build warns).

## Installing on Windows

Step by step for a new PC: [INSTALL.md](INSTALL.md).

You need [**WiiCompiled**](https://github.com/patchzyy/Wiicompiled) first, installed with [Wheel Wizard](https://github.com/TeamWheelWizard/WheelWizard/releases/latest) and run once: the folder with `Base`, `Toolkit`, `BuildWorkspace` (including `Assets` with the clean PAL `main.dol`/`StaticR.rel`, and `Dependencies`) and `GameAssets\DATA`. A copy that only has the executable is not enough.

### The easy way: one file

Download **MKW100-Setup.exe** from [the newest release](https://github.com/vinichenzo279-wq/mkw100/releases/latest) and double-click it (Windows; for a Mac see [INSTALL.md](INSTALL.md#installing-on-a-mac)). It asks where MKW100 should go, gets it and opens its window. Windows warns about the file, because it has no paid signature: **More info**, then **Run anyway**. There is no game in it; MKW100 is still built on your PC from your own files.

Or get the folder yourself, with **Git** (`winget install Git.Git`, then a new PowerShell), and double-click **MKW100.cmd** in it. Spaces in the path are fine:

```
git clone --recurse-submodules https://github.com/vinichenzo279-wq/mkw100
```

You have 1.2.0 or 1.2.1, and there is no MKW100.cmd? Double-click **Update-MKW100.cmd** once, then it is there. With 1.1.0 or older see [Updating by hand](INSTALL.md#updating-by-hand).

The window of **MKW100.cmd** installs, plays and updates MKW100:

- It finds your WiiCompiled folder or asks for it, and installs what is missing (.NET, and Python for some versions) when you press the button.
- You click what you want to play: the normal game, Retro Rewind, Item Fever and the others. All of them fit into this one folder. Press **Install**, then **Play**.
- It says when there is a newer version, and can go back to the one before.
- It also opens the windows for starting a race, your own Mii and Gecko codes, and the folders with your saves and recordings.
- If something goes wrong, it says what happened and what to do. **Copy report** puts everything we need to help you into one text, without your user name. Paste it into [a new report](https://github.com/vinichenzo279-wq/mkw100/issues/new/choose); **Help**, **Write to us** opens that page too.
- When the game itself had to close, it says why and can copy the report for you. The MKW100 window shows it too, with the button that helps. **Repair** (also under **Versions**) checks your game files and installs the same version again; your saves stay.

Create a new licence in the game's menus on the first launch.

### The second way: the .cmd files

Everything also works without the window. You need a **.NET SDK**, 8 or newer (`dotnet --list-sdks` must list one), and for Retro Rewind the `RetroRewind6` folder that holds `Binaries\Code.pul`. If you let the WiiCompiled installer set up Retro Rewind, it already recorded that folder.

Double-click **Install-MKW100.cmd**. It asks for your WiiCompiled folder and whether to build Retro Rewind too. Or run it from PowerShell:

```powershell
./Install-MKW100.ps1 -InstallRoot 'D:\Games\WiiCompiled'                        # base game only
./Install-MKW100.ps1 -InstallRoot 'D:\Games\WiiCompiled' -RetroRewind auto      # plus the recorded Retro Rewind folder
./Install-MKW100.ps1 -InstallRoot 'D:\Games\WiiCompiled' -RetroRewind 'D:\RR\RetroRewind6'
```

Play with **Play-MKW100.cmd**, or **Play-RetroRewind.cmd** for Retro Rewind.

The first build takes a while: it translates the game, builds aurora (the graphics layer) with MKW100's patches, then compiles everything. Logs go to `build-logs\`. Later builds are incremental.

### What goes where

| Folder | Contents |
|---|---|
| `play\` | `WiiCompiled.exe`, the base game, with its own `UserData` (settings, NAND saves, logs) |
| `play-rr\` | `RetroRewind.exe` with its own `UserData`, plus `RetroRewind6\`, a folder of links to your pack. Retro Rewind's own save lives in `play-rr\riivolution\save`, so your Dolphin or WheelWizard save is left alone. |
| `play-if\` | `ItemFever.exe` built from Item Fever, with its own `UserData`, `ItemFever\` (links to your pack) and `riivolution\ItemFever.xml` |
| `play-rr-if\` | Experimental: `RetroRewindItemFever.exe` built from Retro Rewind with Item Fever's items, with its own `UserData`, `RetroRewind6\` (links) and `ItemFeverItems\` (Item Fever's item files, merged from your download) |
| `play-ss8\` | `SplitScreen8.exe` built from MKWii 8P Splitscreen, with its own `UserData` and `SplitScreen8\` (links to the pack the build made in the checkout) |
| `play-gecko\` | `GeckoCodes.exe`: the base game with your own Gecko codes built in, with its own `UserData` |
| `install-options.json` | Your WiiCompiled folder and mod choice, reused on the next run |

Your WiiCompiled installation is only read from: the game data and the clean DOL/REL stay there, so keep it where it is. Nothing in it is changed, and your original WiiCompiled saves are not copied.

### My Stuff (replacement files)

Each stage reads a `MyStuff\` folder next to its executable (`play\MyStuff\`, `play-rr\MyStuff\`, `play-if\MyStuff\`, ...), like Riivolution's My Stuff on a Wii. Drop custom tracks (`.szs` named after the course file they replace), texture and UI archives, music (`.brstm`) and character or kart archives there; the game loads them instead of the disc's or the mod's files, so My Stuff wins over the mod. A file is matched by name anywhere in the game, or by path when you mirror the disc's folders (`MyStuff\Race\Course\castle_course.szs`). The folder is read at start; each file it uses is logged as a `[my-stuff]` line. Switch it off in F10 → Screen and sound → Advanced or with `[local_vs] my_stuff = false`. Code mods (Kamek, Pulsar code), tracks that need new slots, and Dolphin PNG texture packs aren't file swaps and don't work this way; Gecko codes have [their own way in](#your-own-gecko-codes). Details: `docs/mkw100/my-stuff.md`.

### Updating

Press **Update** in the window of **MKW100.cmd**, or run **Update-MKW100.cmd**. It shows what is new, asks, copies your settings and saves to `play\backups`, then downloads and builds the new version. The window updates every version you have; Update-MKW100.cmd builds the normal game and the mod you installed last. **Previous-Version.cmd** brings back the one you had. (By hand: `git pull`, `git submodule update --init`, then **Install-MKW100.cmd**.) If your folder is on the old `racers-10k` branch, see [INSTALL.md](INSTALL.md#updating-by-hand). The installer remembers your choices, rebuilds what changed and keeps your settings and saves.

**More than one mod in one folder:** tick them in the window of **MKW100.cmd**, and it builds one after the other. A run of Install-MKW100 builds the normal game and **one** mod, so without the window you run it once for each mod. Every version has a play folder of its own (`play`, `play-rr`, `play-if` and so on), with its own settings and saves.

### Item Fever

An **Item Fever 1.1.2** version (offline, PAL): its 21 new items, Item Rain and Loot Party, up to 255 racers. Unzip the Item Fever download anywhere. In the window of **MKW100.cmd**, click Item Fever and choose the folder that holds `ItemFever\` and `riivolution\`. Or from PowerShell:

```powershell
./Install-MKW100.ps1 -InstallRoot 'D:\Games\WiiCompiled' -ItemFever 'D:\Mods\item-fever-112'
```

Play with **Play-ItemFever.cmd**. It lives in `play-if\` with its own `UserData`; Item Fever's own save (`ifever.dat`) is made from that NAND's save on the first launch. Known gaps: Item Fever's own per-racer data is made for 12 racers, and not all of it has been extended yet, so a crash in a big race is possible. The Boo Mushroom works for everybody, but it takes items only from the first 64 racers. The Boo works only for the first 12, and takes items only from them.

### Retro Rewind with Item Fever's items (experimental)

With `-RetroRewind`, `-ItemFeverItems` adds Item Fever's items and their logic to Retro Rewind: its item table, the 21 new items and the four reworked ones, without Item Fever's menus, settings pages or save. Retro Rewind's own item rules (custom item toggles, item modes) are off in this version, Item Fever's settings stay at their defaults, Item Rain and Loot Party are off, and it is offline only (Retro Rewind's check for a modified game is switched off, so it must never go online). Headless races of up to 128 racers and every Item Fever item at 24 racers pass, and the menus lead into a race. See `docs/mkw100/rr-item-fever.md`.

Double-click **Play-RetroRewindItemFever.cmd**. If this version isn't installed yet, it offers to install it and asks for your folders; the installer also asks if you choose Retro Rewind in its very first run.

You need both mods in folders of your own, **Retro Rewind 6** (6.13.5, 6.14.0 or 6.14.3) and the unzipped **Item Fever 1.1.2** download, and **Python** (python.org, with "Add python.exe to PATH" ticked). MKW100 ships nothing from either mod. The installer reads them from those folders and builds the combined version on your PC, with WiiCompiled, like the other builds (about half an hour). From PowerShell (`auto` is the Retro Rewind folder that the WiiCompiled installer recorded):

```powershell
./Install-MKW100.ps1 -InstallRoot 'D:\Games\WiiCompiled' -RetroRewind auto -ItemFeverItems 'D:\Mods\ItemFever-1.1.2\ItemFever'
```

Play with **Play-RetroRewindItemFever.cmd**. It lives in `play-rr-if\`, next to plain Retro Rewind in `play-rr\`. `-NoItemFeverItems` builds plain Retro Rewind again.

Item Fever's licence allows personal, non-commercial play and forbids redistributing it, modified or not, without the author's written permission. What the installer makes (`play-rr-if\`, its executable and its `ItemFeverItems\` folder) contains both mods: keep it for yourself and don't share it. Anyone else needs their own downloads of both mods and runs the installer themselves.

### 8 Player Splitscreen

**MKWii 8P Splitscreen** by therenow9 ([source](https://github.com/therenow9/mkwii-8p-splitscreen), GPLv3): 5 to 8 local players on one screen (6 or 8 tiles) in VS and Battle, with MKW100's CPUs filling the field past 12: up to 128 racers with 5 to 8 players (eight views of a bigger field overflow the renderer's per-frame buffers), the usual 255 with 1 to 4. It uses the release's "Mario Kart Wii" build (the game plus the 8-player module, no Retro Rewind). Download the release zip (`mkwii-8p-splitscreen-1.2.0.zip`), unzip it anywhere, click **8 players on one screen** in the window of **MKW100.cmd** and choose that folder, or pass it in PowerShell; you don't need to run its setup. The build makes the character pages' extra controls from your own disc files (`scripts/mkw100/ss8_stage_pack.py`, so **python** must be on PATH):

```powershell
./Install-MKW100.ps1 -InstallRoot 'D:\Games\WiiCompiled' -SplitScreen8 'D:\Mods\mkwii-8p-splitscreen-1.2.0'
```

Play with **Play-SplitScreen8.cmd**. It lives in `play-ss8\` with its own `UserData`. Players 1-4 are the GameCube rows in F10's controller page; players 5-8 are its "Wii Remote 1-4" rows (shown only in this build), where any gamepad plays as a Wii Remote with a Classic Controller, or a real Wii Remote on that channel. The main menu gets 5 to 8 Players buttons next to the game's own. `-NoSplitScreen8` leaves it out of the next run.

### Your own Gecko codes

The base game with **PAL Gecko codes** you already have (offline, needs **python** on PATH). In the window of **MKW100.cmd**, open **Gecko codes**. Or pass a `.txt`, `.ini` or `.gct` code list, or a folder of them:

```powershell
./Install-MKW100.ps1 -InstallRoot 'D:\Games\WiiCompiled' -GeckoCodes 'D:\Mods\my-codes.txt'
```

Play with **Play-GeckoCodes.cmd**. It lives in `play-gecko\` with its own `UserData` and starts at 12 racers. The installer says which codes it built in, and why it left any out. Run it again after changing a list. `-NoGeckoCodes` leaves them out of the next run. Which codes work and how to write a list: `docs/mkw100/gecko-codes.md`.

## More than 255 racers

Offline VS races can have up to **10,240 racers**. Set the count in F10 → Race or in the window of **Start-Race.cmd**, or in the Racers row on the game's own rules page. After raising it past what the game was started for, restart the game.

**How fast it runs** (version 1.2.1; 60 FPS is full speed)

| Racers | Mac (Apple M5 Pro) | Laptop (Ryzen 7 PRO 6850U) | Tested on the laptop |
|---|---|---|---|
| 255 | 60 FPS | 60 FPS | all 32 tracks |
| 1,000 | 60 FPS | 56 FPS | one lap on all 32 tracks |
| 2,500 | 60 FPS | 35 FPS | the start on all 32 tracks |
| 10,000 to 10,240 | about 23 FPS | about 7.5 FPS | a whole race of one lap, in 12 minutes |

- **Speed:** below 60 FPS a race runs slower than normal. The numbers are from Luigi Circuit, measured without a game window; some tracks are slower. The Mac's are by IchNukeDichWeg. Since 1.3 the time after the finish runs about as fast as the race: with 1,024 racers the laptop went from 40 to 60 FPS there. The [release page of 1.2.1](https://github.com/vinichenzo279-wq/mkw100/releases/tag/v1.2.1) compares more computers and the older versions.
- **Memory:** 10,240 racers take about 5 GB. A PC with 16 GB can run them with little else open. For that, PCs with less than 24 GB save graphics memory by themselves past 2,048 racers (F10 → Screen and sound → Advanced → Graphics memory).
- **Crowds:** karts always bump, even in a jam. With 600 racers or more, only those near the camera do; far away they pass through each other. F10 → Race → "Karts in a crowd" has two other ways, in case jams hold you too long.
- **Items:** up to 255 racers a race has the game's 30 items out at once, and more with a bigger field (F10 → Items → "Items out at once").
- **Past 255 racers:** Balloon Battles go to 3,072 racers, and to 7,168 in a game started for more than 4,096: more do not fit into memory. Linux builds are not tested there, split screen only with two players and 300 racers. Online races and the mod versions stop at 255 or lower.

Notes for developers: `docs/mkw100/racers-1024.md`.

## Race tools

For offline races of any size:

- **Start-Race.cmd**: a window to pick the track, character, vehicle, racers, laps, start place and driver, then start the race straight away. On the first start of a new version the race waits until its shaders are prepared, a minute or two.
- **Race controls (F9)**: give yourself items during a race, look back, let the computer drive, or turn bumping off. **V** switches the camera between you, the leader, the biggest crowd and a TV view.
- **Save states (F5 and F8, Windows and Apple silicon Macs)**: **F5** saves an offline race while it runs, **F8** goes back to that moment, as often as you like. One save at a time, kept in memory until you leave the race, and not while a race is recorded.
- **Saving to disk (F6, Windows only)**: keeps a race from **Start-Race.cmd** in a file. **Continue-Race.cmd** goes on with it after the game was closed or crashed, with the same version of the game. F10 → Recording can also save long races by itself every few minutes (off by default). More: `docs/mkw100/save-states.md`.
- **Chaos options**, for VS, Grand Prix and battle: engine class up to 9999cc, kart sizes, gravity, handling and more (F10 → Chaos), item rain, one item only and lightning every few seconds (F10 → Items), and races where the last, the fallen or the hit go out (F10 → Elimination, not in battle). Extreme mixes can break a race.
- **Draw distance of computer racers (F10 → Screen and sound → Advanced, off by default)**: leaves far CPU karts undrawn. 20,000 units made 1,024 racers about 8% faster.

More: `docs/mkw100/race-studio.md`.

## Roadmap

Plans, not promises: things can move to another version, and there are no dates.

**1.4**
- **American game.** MKW100 needs the European game today. The normal game comes first, the mods not yet. If that works, the Japanese game follows the same way.
- **Retro Rewind with up to 255 racers** (160 today), and faster, also with Item Fever's items.
- **More speed**, first in large battles, in split screen and on the slowest tracks. The goal is 60 FPS with 10,000 racers on every track. Nobody knows yet if that is possible, and it must not cost the look and feel of a race.

**1.4.1**
- **Real online play.** So far online ran only between games on one PC, with a simulated slow connection. Next is the first race between two computers in different countries, also between Windows and Mac.
- **Chaos, Elimination and item rain online.**

**1.4.2**
- **A first Linux version**, to start with one that builds, starts and drives a race.

**Later**
- **Better computer drivers.** With many racers some still fall, get stuck or take the wrong road.
- **8-player split screen** with Mario Kart Wii 8P's newer version, and the end screen for more than 12 racers. First we find out how much work they are.

## Development

Run the installer again after changing source. Registering a new native wrapper needs translations and dispatch to be regenerated, which the build does. Don't commit `Assets`, `generated`, build output, `play*`, `Dependencies`, game files or saves.

Most MKW100 code is in `runtime/src/hle` (one file per feature, each with a header comment), `runtime/include/guest_abi`, `projects/mkwii/mkw100` and the translator. Aurora changes are patches in `patches/aurora`, applied to a private copy (`aurora-mkw100\`) at build time. Design notes, access tables and the CPU-race oracle are in `docs/mkw100`. macOS builds use `scripts/mkw100/build.sh` and `build_rr.sh` (see `docs/building-macos.md`).

Before sending a change, run `python scripts/mkw100/run_tests.py quick` (about ten minutes, without a window) and paste its report; [docs/mkw100/test-suite.md](docs/mkw100/test-suite.md) says what it needs. Also play what you changed at 12 racers and at a big count, and say which racer counts, modes and controllers you tried. Keep 12-racer behaviour unchanged unless the change is about that.

## Attribution

A fork of WiiCompiled; the upstream documentation is in `README-UPSTREAM.md`. GPLv3, like upstream: keep `LICENSE`, upstream attribution and dependency licences (`THIRD-PARTY-NOTICES.md`). Instant item boxes follow Anarion's inactive-store approach, also documented by Unnamed at https://mariokartwii.com/showthread.php?tid=2206. 200cc follows Pulsar (MelgMKW, MIT), and so does the HUD speedometer: its layout and digit pictures are Pulsar's (`runtime/assets/mkw100/README.md`). The item cycler is _Ro's (https://mariokartwii.com/showthread.php?tid=2674). Position icon credits are in `runtime/assets/rank_icons/README.md`. Never publish game files or built game executables with this source.
