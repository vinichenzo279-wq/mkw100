# Updating karts on several cores

Offline GP and VS races of more than 12 racers in the base game can update their karts on several CPU cores. **Off by default until
the long test races are done.** To turn it on: F10 > Local VS > "Use several CPU cores for the karts", or `several_cores = true`
under `[local_vs]` in `Config.toml`. It takes effect at once. The race should come out the same either way.

It uses half of the threads the PC has, less one, and at most six: 6 on an 8-core CPU, 5 on a 6-core one, 3 on a 4-core one. More than
four to six gained nothing on the laptop it was measured on.

It stays off online, in team races, in battles, with several people at one PC, and in the packs (Retro Rewind, Item Fever and the others)
and the Gecko code game. Those run the game's own loop on one core, as before. What limits the frame rate otherwise: `fps-limits.md`.

## Why

At 1024 racers `Kart::Manager::Update` (0x8058FFE8) was 49.6% of the game thread's samples (kept profile
`n2prof1024`, every frame drawn), in two loops over all karts:

| Loop | Share | Inside |
|---|---|---|
| driving: `Kart::Player::UpdateKartSub` 0x8058EEB4 | 19.5% | AI 6.8%, movement 5.8%, physics state 3.0%, status 1.8%, hitboxes 1.0% |
| physics: `Kart::Player::Update2` 0x8058EEBC | 29.9% | `ApplyPhysics` 27.5% (wheels 7.2%, suspension 5.6%, body against the course 4.7%), matrices 1.6%, driver 0.7% |

The time is spread flat: the largest single function has 2.2%. Rewriting some of them natively gains a few
percent. Running karts side by side was the only change found that gains much more.

## The rule: every kart sees what it would have seen in the game's order

The game updates kart 0, then 1, and so on; each sees the ones before it as already moved. The race must not depend
on the number of cores, so a kart here waits for exactly the earlier karts that it can touch, and no others.

1. **Before each loop** `KartLoops_MakePlans` lists the pairs of karts that can touch: hitboxes that overlap in the
   entity index, karts at the same item or course object, a CPU driver and its rival, ink, stars and megas. Human
   drivers are fences: every CPU driver looks at them.
2. **`kart_workers.cpp`** hands the karts out in order. A thread that gets a kart waits for the earlier ones in its
   list. The last kart runs on the game thread, after all others.
3. **Rare shared things** (`kart_gates.cpp`: random numbers, sounds, effects, items, damage; `scene_groups.cpp`: hiding
   or showing a model, which changes the scene's model lists) wait for **all** earlier
   karts, at the moment they are called.
4. **Every helper thread has its own** processor state (rounding mode too), guest stack, entity search results,
   object hit lists and copy of the scratch memory. The translator sends 348 loads and stores of scratch memory
   through `guest_abi/kart_scratch.h`; the list is in `projects/mkwii/mkw100/array-sites.txt`.
5. Two things that would make everybody wait are answered natively: where on the road the others are heading
   (0x8073C394, from notes) and the scene lights (0x8059197C, set after the loop).

6. **Neighbours keep their order too.** If karts A and B both push kart X, their pushes must add up in the game's order: float
   sums in another order differ in the last bit. `KartLoops_Neighbours` therefore orders everything that touches the same kart.
7. **The item roulette** reads one state bit of every other kart. It gets the bits noted at the start of the loop, or the new ones for
   the karts before it, instead of waiting for everybody.

Online the loops stay on one thread, whatever the setting says.

## Finding what one kart takes from another

A race that differs shows only a different checksum, up to 600 frames late. These find the kart, the frame and the code:

- `MKW100_TEST_KART_SUMS=<file>,<first>,<last>`: a checksum of each of the 26 objects of every kart after each loop
  (`kart_sums.cpp`). `scripts/mkw100/kart_sums_diff.py A B` names the first kart and object that differ.
- `MKW100_TEST_KART_RAW=<file>,<first>,<last>`: the objects themselves; `kart_raw_diff.py A B` prints the words.
- The recorder, a build with `-DMKW100_ACCESS_TRACE=ON` in its own folder (`kart_access_trace.cpp`): every byte that two
  karts touch in the same loop, by the code that touches it.
  `MKW100_TEST_KART_TRACE=<first race frame>,<every>,<how many>`; `MKW100_TEST_KART_TRACE_ONE=<kart>` keeps only what that
  kart reads from others. `kart_trace_report.py LOG EXE` names the functions.
- `MKW100_TEST_KART_TRACE_PLAN=1` with it checks the plan: it lists only accesses of two karts that neither the plan nor a wait
  keeps in order. **Run it after every change to the kart loops or to native code they call.**
- The recorder sees guest memory only, not state that native code keeps on the host side.
- `MKW100_TEST_SCENE_LISTS=1`: checks the scene's model lists every 60 frames. Two karts that hid or showed a model at once broke
  them (missing karts and drivers on screen); no race checksum shows that. Neither the recorded frames nor the list of functions
  the loops call had it: Bullet Bills, falls and knockouts are rare, and the lists are reached through objects.

## Switches (tests)

| Variable | |
|---|---|
| `MKW100_TEST_KART_THREADS=<n>` | that many threads, the game's own included; 1: the game's own loop |
| `MKW100_TEST_KART_SWITCH=<n>` | turns the setting on or off every n frames, like clicks on the F10 checkbox |
| `MKW100_TEST_KART_PHASES=1/2/3` | only driving / only physics / both |
| `MKW100_TEST_KART_LOOPS=1` | the native loops on one thread (same race) |

## Results

Not measured yet for this version. The version it comes from (the branch for up to 10,240 racers) ran 255 racers with items about 1.5
times as fast on six threads of an 8-core laptop, with the same race as on one.
