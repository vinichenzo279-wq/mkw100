# The test suite

One command runs the built game through a list of races and menus, without a window, and says what is no longer as it should be. It needs Python 3.11
or newer and nothing else. It is meant for everybody who changes something here: run `quick` before a pull request and paste its report.

```
python scripts/mkw100/run_tests.py quick
```

| Round | For | Time on a laptop with 8 cores |
|---|---|---|
| `quick` | every change | 10 minutes |
| `full` | a release | 2 hours 10 minutes, two games at a time |

`--list` shows every case, `--only lap-100 online-settings` runs just those, `--only lap-1000-*` all that begin like that.

## What it needs

- **A built game.** By default the folder `play` of the checkout, on a Mac `build-macos` or `native-build-macos-arm64`. Another one: `--game <folder>`. If you give only the program
  (`--game some.exe`), `--files <play folder>` names the folder with the files that belong next to it.
- **The files of your own disc.** It takes the folder that the game's own settings name, or `--data <folder>`. Nothing of them is in the repository.
- **Memory:** two games run side by side. With less than 12 GB it is one at a time, or as you say with `--jobs`.
- **Optional:** `--rr`, `--if`, `--rr-if` for Retro Rewind, Item Fever, and both together. Without them their cases are *skipped*, which the
  report says.

For the case that installs everything anew (only in `full`, Windows, a quarter of an hour): `--install-root <WiiCompiled folder>` and `--if-pack <Item Fever download>`.
It installs the last commit, not changes you have not committed.

The suite waits while another copy of the game is running. `--beside-others` starts anyway.

The suite starts from a save of its own, which the normal game makes in the first round. Item Fever makes none: for a first round of only `--if`, give `--game`
as well, or a save with `--save`.

Your settings, saves, videos and the play folder are only read. Everything happens in copies in `build-tests/`, which you can delete at any time.
The game gets the suite's own settings, always the same ones, because settings can change a race with more than 12 racers.

## What it says

| Word | Meaning |
|---|---|
| passed | ended as it should, no error in the log, and every value is the expected one |
| FAILED | a crash, an error in the log, a racer without a place, or another value |
| new value | nothing looks wrong, but there is no expected value for this system. **This does not mean right.** |
| known fault | does not work, and we know it. Does not fail the round. If it works again, the report says so |
| please look | no program can judge it. With `--pictures` the game opens its window and the pictures are in the folder of the run |
| skipped | not run, and why |

At the first crash or standstill it stops, runs that one case again, alone, and says whether it happened again. A different value does not stop the round.
If the drive with the game went away (Windows: exit code 0xC0000006), that is not the game's fault: it says so and repeats nothing.

The report is `build-tests/runs/<time>/report.md`, with all logs next to it. It also says how long each part took. It has no user names and no folders of your computer in it; the logs do, so don't
post those without a look.

Exit codes: 0 nothing failed, 1 something failed, 2 the suite could not run, 3 the drive went away.

## Values

A race with fixed random numbers always ends the same way, whatever the computer's speed. The game prints two numbers for it: one for the places and times, one
for where everybody was in every step. `scripts/mkw100/suite/values.json` has them per case, either for `all` systems or for `windows`, `macos` and `linux`
apart. Up to 255 racers Windows and Macs agree. Past that they don't, so a Mac needs values of its own there.

**When a value changes, find out why first.** With 12 racers the race must stay as the original game plays it, so `lap-12` may never change. Past 12, a change
can be wanted, and then the new value belongs into the same pull request, with the reason.

New values, e.g. the first run on a Mac: run the round twice, compare the two reports, and only then once more with `--save-values`. That writes the
missing ones for your system and never replaces any.

## Adding a case

Whenever something broke, add the case that would have shown it. `scripts/mkw100/suite/cases.json`:

```json
{"name": "peach-2500", "what": "2,500 racers on {track}: nobody in the water or off the road at GO (1.2.1)", "rounds": ["quick", "full"],
 "course": "0x10", "players": 2500, "driver": "auto", "args": ["--race-start=2500"], "perf": 300, "off_road": 0, "about": 45}
```

| Entry | Meaning |
|---|---|
| `kind` | `race` (default), `first-start`, `save-disk`, `online`, `menus`; each is a short function in `suite/cases.py` |
| `game` | `base` (default), `rr`, `if`, `rr-if` |
| `course`, `players`, `laps`, `args`, `env`, `settings` | the race, more options, test switches, entries of `[local_vs]` (`video.<name>`: of `[video]`) |
| `driver` | `cpu`: everybody is a computer racer. `auto`: a script drives the player, needed for several races |
| `on_tracks` | `"all"` or a list: one case per track |
| `races` | so many races in a row |
| `stop_at`, `perf` | end after so many steps instead of at the finish; `perf` runs without waiting for pictures |
| `want`, `never` | patterns that must be, or must not be, in the log |
| `off_road`, `moved` | so many karts may stand off the road at GO, or be pushed away before it |
| `own_racers`, `stand_ins` | `online`: the racer setting of each game; or a host, so many stand-in players, and a guest in the slot behind them; `stand_ins_use_items`: they use what they hold |
| `fields`, `survivors` | `menus`, a knockout series: how many racers each race must have; that those who are left keep character, vehicle and points (`MKW100_TEST_KO_ROSTER`) |
| `rounds` | `quick`, `full`; empty while a case waits for a change that is not in yet (it runs with `--only`) |
| `steps` | also compare where everybody is at these steps (multiples of 600) |
| `same_as` | must come to the value of another case |
| `ghost_from` | steps at which your own racer becomes a ghost (Boo Mushroom): for 90 steps nobody may push them aside, and somebody must have been in the way |
| `known_fault` | what does not work; with `seen_by_eyes` when the log cannot show it |
| `look`, `pictures` | what to look at, and when to take the pictures |
| `alone`, `memory_gb`, `minutes`, `about` | nothing else runs next to it; memory it needs; its time limit; its usual seconds |

## For other systems

Everything that differs between Windows, macOS and Linux is in `scripts/mkw100/suite/system.py`: how a game is started and ended, what its exit code means,
links to folders, which games run, pictures of a window, the computer's name for the report. `python scripts/mkw100/test_run_tests.py` checks the suite
itself with a stand-in for the game, in half a minute and without any game files: crash, standstill, killed game, wrong value, a drive that is gone.
