# Starting a race straight away, race controls and chaos options

For offline races: pick everything in one window (or one command), then steer the race with keys or a small panel, and change how the
game plays. Everything here is off unless you ask for it.

## The start window

`Start-Race.cmd` in the MKW100 folder opens it: track, character, vehicle, racers (up to 10240), laps, your place on the grid, who drives (you
or the computer), the other racers and their looks, the camera, recording, and the chaos options below. "Copy as command" gives the same race as one line:

```
Start-Race.cmd -Track "Rainbow Road" -Character "Dry Bowser" -Vehicle "Piranha Prowler" -Racers 1024 -Driver computer -Record
Start-Race.cmd -Racers 1024 -Chaos "size:50,cc:400"
Start-Race.cmd -Racers 255 -GiveMe bulletfirst -FromLap 1
Start-Race.cmd -Racers 255 -Laps 12 -Chaos "knockout:30" -Camera tv -Driver computer
Start-Race.cmd -Racers 1024 -Chaos "size:300" -Save Giants
Start-Race.cmd -Setup Giants
Start-Race.cmd -Racers 1000 -Rivals "500 Bowser on Bowser Bike, 500 Wario on Wario Bike"
Start-Race.cmd -Surprise
Start-Race.cmd -List
```

Names may be shortened as long as one entry fits. `-List` shows every track, character, vehicle and chaos option. `-Start` is a place, `first`
or `last`; `-Rivals` is `varied` or `standard`; `-ShowCommand` prints the game's own options instead of starting it; `-Game` names another
`WiiCompiled.exe` than `play\WiiCompiled.exe`. The window remembers its last choices (`UserData\race-studio.json`), the game's settings stay as they are.

"Give me" (`-GiveMe`) hands you items while you race: a star, a mega or a Bullet Bill again and again, several in turn, or a Bullet Bill first and
then star and mega in turn. "From lap" (`-FromLap`) says when it begins: 0 is GO, 1 is when you first come over the start line, which from the back of a
big field takes up to a whole lap of its own, 2 a lap later.

**Setups.** Type a name next to "Setup" and press Save to keep everything in the window under it; picking a name brings it back (`-Save`, `-Setup`; they
are in `UserData\race-setups.json`). "Surprise me" (`-Surprise`) picks another track, character with a vehicle that fits, and two to four chaos options
from values that play well; racers, laps and the rest stay. On the command line what you name yourself wins over both.

**The other racers** (`-Rivals`, or "Choose" in the window): everybody, the standard twelve, or up to twelve kinds you choose, each a character (or any), a vehicle (or any that
fits) and how many of them. The numbers are shares, the field is always full: `Bowser, Daisy` is half and half, `any on Quacker` puts everybody on the Quacker,
`3 Peach, 1 Funky Kong on Flame Runner` is three to one. You are not counted in, so against 1000 racers it is 999 that are shared out. The kinds are mixed all over the
start grid; with `, together` at the end each kind stands in one block, the first in front. Vehicles go by the American or the PAL name (Flame Runner is the Bowser Bike).
For races from the game's menus the same is in F10, VS, "Choose who the computer racers are" (`rivals` under `[local_vs]` in Config.toml), from the next series on:
Grand Prix, VS and battle, offline.

**Their looks** (`-Looks`): `usual`, `cx` (Character Expansion) or `rr` (Retro Rewind). The other racers then wear custom characters from the folder of that mod,
which has to be there: a `play-rr-cx` or `play-rr` folder next to the game's, or `skins_character_expansion` / `skins_retro_rewind` under `[paths]` in Config.toml. Off
unless you ask for it, as these files have no simple models for racers far away: they cost frame rate. Past 255 racers, 255 of them get one, spread
over the field. F10 (VS, "CPU character skins") sets the same for every race.

**"Unknown command-line option".** The message ("... only accepts --race[=<course id>], ...") means that the game is older than the window: after an update of the
files, run `Install-MKW100.cmd` again, which rebuilds the game and keeps settings and saves. The window says so itself now.

**My Stuff.** The button opens the folder `MyStuff` next to the game: tracks, textures and music there replace the game's files of the same name (see
`runtime/src/hle/my_stuff.cpp`). It works together with everything here. The start grid and the extra item boxes read the road, the computer's route and the checkpoints of
whatever track is loaded, so most custom tracks should do; one with a broken route or without room gets the plain rows behind the line. No custom track was tried past 255 racers.

**The list of moments.** Next to every recorded video is a text file with the same name: what happened to you and when, in the time of the video.

```
0:00 1024 racers
0:04 GO
0:31 Bullet Bill
0:41 Up 212 places, now 803rd
1:10 Lightning
```

It has stars, megas, Bullet Bills, lightning, hits, falls, laps, places won or lost (3% of the field or more within ten seconds), the winner, knockouts and your
finish. The same thing again within a few seconds is not told twice.

What it passes to the game: `--race-studio` (a race to play or watch, not a test: it goes on to the results and the menus), `--race=<track>`,
`--race-players=`, `--race-laps=`, `--race-roster=`, `--race-player=0:<character>:<vehicle>`, `--race-start=<place>`, `--race-cpu` (the
game's own computer driver drives your racer; the camera and the display stay yours), `--race-record` (records this run without turning the setting on), `--race-results=scroll` (the results roll by themselves from your place up to the winner, or down to the last place if you won; F10 VS settings has it as a setting; a video goes on until they are there), `--race-camera=you|leader|crowd|tv`, `--race-skins=off|rr|cx`, `--race-rivals=<character>:<vehicle>:<share>,...` (the game's numbers or `any`, and `together`), `--chaos=<name>:<number>,...` and
`--race-help=<lap>:<item or repeat=...>,...` (the items for you; `use=0` before them leaves them in your slot instead of using them at once, so `--race-help=0:use=0,0:mushroom` starts you with a mushroom; the words are in `race_studio.cpp`).

## Race controls (F9)

In an offline race, while the panel is open or after a start from the window:

| Key | What it does |
|---|---|
| 1 to 9 | gives you a star, mega, Bullet Bill, Bob-omb, golden mushroom, Spiny Shell, lightning, triple red shells, POW block |
| 0 | keeps an item going: off, star, mega, Bullet Bill, star and mega in turn, the three in turn, star with Bob-ombs |
| B | looks back, and ahead again with the next press; held down: looks back until you let go |
| N | looks back now and then: 2.5 seconds of every 12 |
| V | the camera: behind you, behind the leader, the biggest crowd, TV |
| C | a simple driver drives for you, or stops (in a race you started as the driver; it is no match for the game's own) |

The panel has the other items too, "Use it at once" (off: the item waits in your slot), and "Karts bump into each other". They use the game's own item
code: a Bullet Bill waits until the road is under you, nothing is given while you fall. A race with this help is not a clean result.

**The camera** shows somebody else while the race goes on as it was: the place, the items and the map on the screen stay yours. TV changes every eight seconds: behind the
leader, over the biggest crowd, in front of the leader, behind you. It does not look out for walls, so a hill or a tunnel can get in the way for a
moment. Offline and with one player only, from GO to the finish.

## Chaos options (F10, Chaos)

They count from the next race on, for everybody in it, in Grand Prix, VS and battle; never online and not in time trials. Config.toml keeps them
in `[chaos]`. With everything at its normal value the game is not touched: the test races give the same results to the bit.

| Name | Range | Normal | What it does |
|---|---|---|---|
| `cc` | 0 to 9999 | 0 | engine class. 0: the race's own. 200 is 1.5 times 150cc, then it grows with the square root: 1000 is 3.4 times, 9999 is 10.6 times. Below 150 it takes the game's own 50cc or 100cc for the computer drivers |
| `size` | 5 to 1000 % | 100 | size of the karts, on screen and for hits. Speed stays. 50 is about as small as after lightning |
| `my_size` | 0 to 1000 % | 0 | your own; 0 is like the others. The camera moves away from a giant and closer to a small kart |
| `size_mix` | 0, 1 | 0 | every kart another size, from half to twice |
| `size_wave` | 0 to 60 s | 0 | karts grow and shrink, half to twice |
| `bullet_size` | 0 to 1000 % | 0 | Bullet Bills, on screen and for hits; 0 is as big as the kart. Big ones for small karts, or the other way round |
| `gravity` | 5 to 1000 % | 100 | |
| `weight` | 1 to 1000 % | 100 | how hard karts push each other |
| `my_weight` | 0 to 1000 % | 0 | your own; 0 is like the others. Low: everybody pushes you around |
| `handling` | 10 to 500 % | 100 | |
| `acceleration` | 5 to 1000 % | 100 | |
| `grip` | 5 to 200 % | 100 | turning on every kind of road; low is like ice |
| `off_road` | 0, 1 | 1 | 0: grass and sand do not slow you down |
| `item` | -2 to 18 | -1 | what item boxes give: -2 completely random, -1 as usual, else one item only, with enough of it for everybody (up to 255 at once) |
| `everyone` | 0 to 3 | 0 | everybody starts with a star, a mega or a Bullet Bill |
| `everyone_again` | 0 to 120 s | 0 | and again after so many seconds |
| `items_every` | 0 to 600 s | 0 | an item for everybody every so many seconds, as from an item box: the roulette spins, with the odds of your place. Nothing for those who still hold one. A big field gets them within one second |
| `item_rain` | 0 to 60 a second | 0 | items fall round you |
| `lightning` | 0 to 600 s | 0 | lightning for everybody every so many seconds. The last racer who is not you sends it, so it can hit you; stars and Bullet Bills are safe as always |
| `lightning_length` | 10 to 2000 % | 100 | how long lightning keeps karts small, also from item boxes. 100 is the game's own time, longest for those in front. Thunder clouds stay as they are |
| `explosions` | 10 to 2000 % | 100 | Bob-ombs and blue shells: the fireball and what it hits |
| `blue_shells` | 0 to 300 a minute | 0 | racers behind the first quarter get blue shells, on top of the item boxes |
| `bombs_every` | 0 to 600 s | 0 | Bob-ombs for some of the other racers every so many seconds, straight into their hands. Nothing for those who hold an item; others get them each time |
| `bombs_racers` | 1 to 100 % | 10 | how many of the others get one |
| `extra_boxes` | 0 to 20 | 0 | more rows of item boxes a lap, up to five boxes across the road each, away from the track's own |
| `box_rain` | 0 to 10 | 0 | item boxes a second that fall onto the road around you; each stays there for 12 seconds, or until somebody takes it when item boxes do not come back at once |
| `knockout` | 0 to 600 s | 0 | every so many seconds the racers at the back go out, see below |
| `knockout_racers` | 0 to 5000 | 0 | how many at a time; 0 is a tenth of the field, which makes ten rounds |
| `knockout_me` | 0, 1 | 1 | 0: you cannot be sent out before the last knockout |
| `random_hits` | 0, 1 | 0 | every hit does something else |
| `go` | 0, 1 | 0 | you never stop accelerating |

**Knockout.** The first one is so many seconds after GO. Those in the last places go out: they are thrown into the air as by a Bob-omb, their karts shrink and are gone, and the game stops calculating them, so a big race runs faster with
each round. A line at the top of the screen says how many are left, how many go next and when, and for three seconds after a round how many went; it is red for the last five seconds and while you are one of them. It is on recorded videos too (`video_caption.cpp`). If you go out, the camera follows the leader (V changes
that) until the race is over. The last knockout ends the race: whoever is ahead then has won. Places at the end: the later out, the better. Somebody who drives all
laps before that ends the race as usual, so set enough laps; the start window says about how many. With 1024 racers and `knockout:30,knockout_racers:100` there are 11 rounds in 5:30.
For Grand Prix and VS, offline.

**The start grid for other sizes.** Karts bigger than usual stand that much farther apart at the start (`size` 300: three times, with `size_mix` twice more, as
some karts then are twice that big), and farther from the edges of the road. If the field does not fit like that, they stand as far apart as they can, down to the usual
distances. If that is not enough either, they stand inside each other. A kart of yours that is bigger than the rest (`my_size`) starts in the middle of the road
with room around it, the others where they always do. Smaller karts keep the usual distances as
long as the field fits on the road in half a lap; a bigger field of them stands closer, down to the same share of their size (never closer than 0.3 of the usual), before it
takes more of the lap or the grass. What is said about bigger karts also holds for 2 to 12 racers, who otherwise take the game's own grid.


The ranges are wide on purpose. Extreme values and mixes can break a race: karts go through walls at a few times the normal speed, giant karts do not
fit on a small track. Each option was tried on its own in a short race, and six mixes of three to eight options for 1200 frames (build x33). They found one fault: from 200cc on,
`gravity` scaled an entry of the race's racer table instead of an airborne kart's gravity (a guest call in `cc200.cpp` overwrites r4), which ended the race before GO.

**Where the ideas are from.** Mario Kart Wii modders did most of this first; their work is described on the Custom Mario Kart Wiiki (mkwiiki.org),
among others 200cc in Pulsar and the 400cc and 999,999cc modes, Item Rain, No Friction, and Melg's Randomized Item & Object Collision. The code here is our own.

**How.** `runtime/src/hle/chaos.cpp`, with the hooks of `cc200.cpp`. Speed: the kart stats after `Kart::ComputeStats` and the game's speed
globals. Gravity: the value the game sets each frame before `Kart::Status::UpdateFromInput`, and the wheels'. Size: `+0x160` of the kart's movement
while `Kart::Movement::UpdateScale` (0x8058160C) runs, which makes both the drawn scale and the hit size from it. Items: the result of the item box's decision; the limit of
a single chosen item goes up (`item_limits.cpp`), or most boxes would give a mushroom. Camera: `EGG::LookAtCamera::DoUpdateMatrix` (0x80214770). Hits: the kind passed to `Kart::Damage::SetDamage`.
Lightning: `Item::ObjThunder::ApplyToPlayers` (0x807B7C20), what the item itself calls; how long it lasts: `Kart::Movement::ApplyShockEffect` (0x80580778). Items for everybody: `Item::Player::DecideItem` (0x80798C38), what an item box calls. Knockout: `knockout.cpp`, with the way karts of racers who leave an online race vanish.
Item boxes: `extra_boxes.cpp` adds entries to the track's list of objects before the game makes them. The camera: `tv_camera.cpp`. The list of moments: `race_moments.cpp`. The other racers: `rivals.cpp`, dealt in `boot_race.cpp` for a race started here and with the
series' racers in `local_vs.cpp` for one from the menus.

`MKW100_TEST_STUDIO=<race frame>:<command>,...` works the panel in tests (commands in `race_studio.cpp`). `MKW100_TEST_SHOW=panel` or `=chaos` starts with the
panel or the Chaos page open, for pictures of them.
