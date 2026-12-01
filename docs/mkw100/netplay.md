# Netplay prototype: input lockstep

Step 1 of online play (see `online-research.md`). Branch `online-lockstep`.

## Why lockstep first

The research doc recommends a relay with state sync for large human counts. The smallest
thing that gives a real multiplayer race, though, is **input lockstep**, which is how Dolphin
netplay runs Mario Kart Wii:

- Every client runs the same race from the same fixed seeds and simulates every racer.
- A client sends only its own racer's GameCube pad state for each race frame.
- Every client applies all pads on the same race frame, so the race stays identical everywhere.

What it gives:
- **CPUs cost no network traffic.** They're deterministic, so filling the field with CPUs
  (3 humans + 97 CPUs) is free.
- **No RKNet, DWC, server, login or online menus.** The stock send loop is skipped entirely.
- **Desyncs are easy to check.** The race oracle's per-600-frame trajectory hashes and the result
  hash must match on every client.

The cost: each frame waits for the slowest client's input (input delay plus round-trip time), and
the slowest PC sets the pace. That is fine for a few humans on LAN or nearby, but not for 100
humans worldwide. That case is still the relay design in `online-research.md`, which can reuse
the transport, room setup and test harness built here.

## Protocol 2: any number of humans (since 30.11.2026)

- **Racers:** human h drives racer h. Racer 0 is the race's one real local racer on every client;
  every other human is a CPU-type racer. So every client has the same racer types, whatever its own
  slot, and the CPUs (rubber-banding against the human) behave the same everywhere. The screen
  (`hudPlayerIds[0]`) shows the client's own racer.
- **What travels:** a racer's `Input::State` (20 bytes: driving buttons, stick, quantised stick,
  motion flick), read from holder 0 right after `Input::Manager::Update` (0x805238F0) read this
  client's controller. Any controller type works the same.
- **Applying it:** after `Input::Manager::Update`, holder 0 gets slot 0's state, and every other
  human's holder (`RaceinfoPlayer + 0x48`) gets one frame of its owner's state (previous <- current,
  so new presses register). From the countdown on, `KartAIController::IsCPU` reports those racers as
  not CPU, so the AI leaves them alone, and `ControllerHolder::Update` (0x80521198) skips the AI's
  update of their holders.
- **Human treatment (01.12.2026):** a CPU-type racer also gets CPU paths outside the AI. Netplay
  gives remote humans the human ones (`boot_race.cpp`):
  - `DriverMgr::IsPlayerComputer` (0x807BD5BC, true for a human despite its name) reports them as
    human. `Item::Player::Init` stores it as the item player's human flag (+0x19), which picks the
    human item odds in `ItemSlotData::DecideItem`. Before, remote humans rolled CPU items.
  - `Kart::Link::IsCPU` reports them as not CPU for its Kart callers only (return address
    0x80570000-0x805A0000: Kart::Move 0x8057A8B4, where a CPU's boost speed factor jumps to its
    target and a human's ramps up; 0x8057B9BC, 0x80587D68, Kart::Status 0x805959D4, 0x80597A88).
    Effects and the AI keep the CPU answer: `Effects::Player::__ct` allocates by the raw racer type,
    and not CPU there crashed `UpdateNonItemEffects`.
  - Not needed: the Very Hard / Impossible speed bonus (`ai_impossible.cpp`) only raises the AI's
    speed limit, and the AI does not drive remote humans. Measured on Very Hard: CPUs' limit 120,
    the local and the remote humans' 84. The AI does not use a remote human's items either.
  - `MKW100_NETPLAY_CPU_PATHS=1` turns this off, for before/after tests.
- **Slots and addresses:** up to 255 slots; `--netplay-peer=A-B@HOST:PORT` serves a range of slots
  from one address (`scripts/mkw100/netplay_hub.py` for fake humans now, a relay later).
- **Race end (01.12.2026), as online:** the race ends for everyone at the same race frame, when
  every human has finished, 30 s after the leader finished, or 5:00 after the start, whichever
  comes first. The rest finish in their current places (`LocalVs::PollFinishNow`). The game's own
  `GMDataVS::CanRaceEnd` (0x80536054) asks whether this client's local racers are done, which
  differs per client: in mirror-a client 1 left at its own racer's finish while client 0 raced on
  and waited for it. That function is only reached through the game mode's vtable, so netplay points
  its vtable slot at a native function at 0x819FF200 (`Netplay_CanRaceEnd`: every human finished).
- **Controller:** a missing controller reads as connected and idle in netplay, so the race does not
  stop on "connect a controller" (the playable test after the CPU fixes hung there).
- **Waiting keeps the window alive:** while netplay waits on peers (start barrier, a late input)
  it lets the window take its messages every 50 ms (`SDL_PumpEvents`, events handled at the next
  frame), so Windows does not mark it "Not responding". A wait never desyncs: lockstep holds every
  client until the slow one catches up; only 60 s of silence drops a peer.
- **Open:** Wii Remote input is untested. Other CPU checks read the racer type inline (about 50
  sites, mostly results, HUD and online game modes); none found so far changes the driving.

## How it worked before (protocol 1, up to 4 humans)

- **Hook:** `PADRead` (`runtime/src/hle/input/pad.cpp`), after every local input source.
  `statuses[0]` is this client's own input (host pad, or `--race-auto`'s scripted driver, which
  now steers the netplay slot's kart).
- **Frame key:** the race frame counter (Raceinfo +0x20) while the race runs (stage 2).
  - At frame F the client records its own pad for F + delay.
  - It sends its last 16 frames to every peer over UDP, so loss is covered by redundancy. It
    resends every 8 ms while waiting.
  - It blocks until every peer's pad for F has arrived.
  - The first `delay` frames are neutral on every client.
- **Start barrier:** at the first countdown frame every client waits until all peers are in the
  race scene (a ready datagram, or any race datagram), so no countdown runs while a client is still
  loading.
- **Outside the race** (loading, countdown, results) inputs are not exchanged. Remote slots read as
  connected and idle. So there is no start boost yet.
- **Seeds:** netplay forces the fixed race seeds `--race-cpu` / `--race-auto` use
  (`RacedataScenario::InitRNG` in `boot_race.cpp`).
- **Peers:** a full mesh of up to 4 clients (slots 0-3 = `--race-locals` players). A peer that
  sends nothing for 60 s (120 s on the first frame, while the others load) is dropped, and its
  racer gets no input.

Options: `--netplay-slot=N --netplay-port=P --netplay-peer=S@HOST:PORT ... [--netplay-delay=D]`,
together with a boot race (`--race-auto --race-locals=<clients>` for tests).

## Test

`scripts/mkw100/run-netplay.ps1 -Name <new> [-Clients 2] [-Players 12] [-Delay 3]` starts the
clients headless on localhost:
- each in its own portable stage under `build-logs/netplay/<Name>/`;
- with `--lockstep`, so VI retraces follow produced frames.

It then compares their oracle lines. "SAME RACE" means every client saw the same race. It
refuses to start while a game is running.

## Known limits (prototype)

- **View.** By default (`--netplay-view=own`) the race runs in the 1-player section, and its one
  screen shows this client's racer. `RacedataScenario::InitScreens` still makes every human a real
  local racer with a controller, so they all take pad input; only the screen order
  (`hudPlayerIds`, settings +0x1C) puts the own racer first. `--netplay-view=split` shows every
  human's screen.
- **A human client.** `run-netplay.ps1 -Human`: client 0 is a normal window with your controller,
  at wall-clock speed, and the others are headless scripted drivers. Netplay counts as a scripted
  race (`BootRace::Scripted`), so every client takes the same paths and prints the race oracle.
- **GameCube pad input only.** Wii Remote and Classic Controller input are not exchanged yet.
- **Boot race only.** There are no menus, room setup or track vote. All clients must use the same
  arguments, the same `Config.toml` `[local_vs]` settings and the same build.
- **No desync check at run time.** Desync is only found afterwards, by comparing logs.
- **No countdown sync**, so no start boosts.
- **Determinism between different PCs is not tested.** Same exe, but different CPUs. Two
  processes on one PC is the first test.

## Status

| Date | What | Result |
|---|---|---|
| 27.11.2026 | Code written | not built yet (the PC was busy) |
| 28.11.2026 | 2 clients, 12 racers (np2-12a) | same race on both, but player 2 never drove: the boot race bound a pad for player 1 only. Fixed: players 2-4 get GameCube pads on ports 2-4 (`BindExtraLocalPads`, ids 0x224/0x324/0x424) |
| 28.11.2026 | 2 clients, 12 racers (np2-12b..f) | 4 of 5 the same race. Both failures (b, e) came from the 10 s peer timeout: one client stalled for over 10 s, its peer dropped it and fed neutral input, and the race split 2 frames later. Inputs were identical up to the drop (traces), so the simulation is deterministic. Fixed: 60 s timeout with a final socket read, a "still waiting" note every 5 s, and test clients get the stage's shader cache |
| 28.11.2026 | 2 clients, 12 racers (np2-12g..i), 24 racers (np2-24a) | all passed. 12: result `79a6034d33dd8878` on every client and every run (also c, d, f). 24: `3706e075748b5b86`. Longest wait was the first frame (the peer still loading, 17 s); in-race stalls up to 3.9 s just paused both clients |
| 28.11.2026 | 3 clients, 12 racers (np3-12a, b) | identical on all 3 at every checkpoint (to race frame 4,800 and 12,000), but neither finished: about 6-7 race frames/s, and in b a scripted driver stayed stuck, so "everyone finished" never came |
| 28.11.2026 | 3 and 4 clients, 12 racers, 1 lap, 30 fps rendering, finish at race frame 4200 (np3-12c, np4-12a) | both passed: 3 clients `b552ae1d9b1d11a2`, 4 clients `80fba89d05d87795`. 11 min each. After the first frame (up to 24 s while the last client loaded) nobody waited on anybody |
| 29.11.2026 | Own view: each client shows only its racer (np2-own-a, b) | same race as split view (`79a6034d33dd8878`, the same times). In a, filling the unused screen entries with none (0xFF) made the HUD rank number and the race audio read racer 0xFF; b keeps every local racer listed with the own one first: no bad reads |
| 30.11.2026 | Playable test (play-1): your window + 1 headless bot | same race on both until you closed it, but Mario ignored your keyboard: 0x8061B5A4 binds every SectionPad slot from the address it is called on (holder i = slot i), and called on slot 1's address it bound player 1 to port 2. So player 1 got player 2's input in every netplay run so far (the bots steered from the wrong kart, hence the stuck 4:34 times). Also: your window was still compiling shaders when its countdown ran |
| 30.11.2026 | Fixes, 2 bots (np2-pads-a) | ids for ports 2-4 first, then one bind from the SectionPad itself: player 1 on port 1 (`actual=0x124`). Start barrier at the first countdown frame. Same race on both (`8de75a5fb9a1b788`), bots 2:02 and 1:44 |
| 30.11.2026 | Playable test (play-2): you on the keyboard + 1 bot | you drove Mario, both clients identical. A pause softlocked both: the pause press is a synced input, so both paused, and the paused race frame stood still, so the frozen inputs could never unpause. Windows Firewall asked for every run (a new exe path each run, listening on every interface) |
| 30.11.2026 | Fixes, 2 bots (np2-pause-a) | Start stripped from netplay input in the race scene (no pausing, as online). Loopback-only socket when every peer is on 127.x: no firewall prompt. Same race as before (`8de75a5fb9a1b788`) |
| 30.11.2026 | 2 clients, 100 racers (np2-100a) | passed: `93d5c44dd656c3a5`, finished at race frame 6944, 4 min, longest in-race wait 113 ms. The 98 CPUs cost no network traffic |
| 30.11.2026 | Playable, 100 racers (play-100a): you + 1 bot | passed: you drove the whole race (2nd of 100, 1:36.183), same race on both (`0add080fdc48e964`). Your window: 4,168 of 6,973 race frames took more than one refresh (both games simulate all 100 racers on one PC) |
| 30.11.2026 | Humans past 4 (protocol 2, below): 2 clients + 6 fake humans (ns8-12f) | same race on both; the weaving fakes drive by their own input (none finished by race frame 6000, the CPUs did). Getting there: native hooks on vtable-only functions never fire (moved to Input::Manager::Update and ControllerHolder::Update); MEM2 addresses were rejected by a MEM1-only check; Kart::Link::IsCPU false crashed Effects::Player; KartAIController::IsCPU false during setup overflowed AI::Manager's human list |
| 30.11.2026 | 100 humans: 2 clients + 98 fake humans, 100 racers (ns100-a) | passed: same race on both (`7c8c1c41bff101ae`), 6000 race frames in 1.9 min, longest wait 1.0 s |
| 01.12.2026 | CPU paths for remote humans: 2 clients + 4 fakes + 2 CPUs, all Funky Kong / Flame Runner, Very Hard, a mushroom for every empty-handed racer every 300 frames, the fakes tap item 150 frames later (`-Probe -GiveItem 4`; cpub-before with `MKW100_NETPLAY_CPU_PATHS=1`, cpub-fixed) | both same race on both clients. Before: remote humans' item human flag 0 (CPU odds); fixed: 1. Speed limit 84 for every human, 120 for the Very Hard CPUs, in both. Remote humans used their mushrooms only on their tap (the one early use per round is client 1's own scripted driver) |
| 01.12.2026 | Same with 98 fakes, 100 racers (cpub-100) | passed: same race on both (`95a7dcdb2c91e069`); 11 of 99 remote humans got a mushroom per round (the item's object capacity), all used on the tap |
| 01.12.2026 | Playable, 100 racers (play-cpub-a): you on Funky Kong / Flame Runner + 1 bot + 10 fakes + 88 CPUs | inputs felt normal (about 50% game speed at 30 fps on this PC). The weaving fakes stuck in a wall at once, so no contact with them. The race waited on "connect a controller" until your pad was connected. After you closed it the bot raced on alone (the stuck fakes never finish) |
| 01.12.2026 | Fakes copy the bot (`-Mirror`), 12 racers, 1 lap (mirror-a) | the fakes drove the course, but the clients left the race at different frames: client 1 at its own racer's finish (`CanRaceEnd` asks about this client's racers), client 0 waited for it. Fixed: shared race end, below |
| 01.12.2026 | Shared race end (mirror-b) | passed: both clients end at race frame 3806, 30 s after the leader, same result (`2652a4555bd5254b`). The fakes were still racing then (places 7-12) |
| 01.12.2026 | Playable, 24 racers (play-mirror-a): you + 1 bot + 14 mirrored fakes + 8 CPUs, controller off at the start | same race on both (`57756db553944637`), you 2nd in 1:31.654, race ended 30 s after the leader. Bumping the fakes works. The window froze for a while: it waited 16 s at the start barrier for the headless client to load (the window's thread blocked), and your controller, switched on then, was picked up after it; connecting it cost up to 0.9 s (client 1's longest wait). Also seen: a Thunder Cloud in 2nd of 24 that did not pass to a CPU (racers 16-23), a >12 item issue outside netplay, own task |
| 01.12.2026 | Window messages during waits (pump-a) | same race as mirror-b (`2652a4555bd5254b`) |

3-4 headless clients on one PC are slow (about 7 race frames/s here, 14.8 GB RAM and an integrated
GPU: every client draws a 3-4 player split screen). `run-netplay.ps1 -Laps 1 -Render30 -FinishAt 4200`
keeps a run to about 11 minutes. Neither option changes the race logic, and every client uses the same
settings.

Diagnostics: `run-netplay.ps1 -TraceFrames N` sets `MKW100_NETPLAY_TRACE` (every pad read in the race,
with the applied pads) and `MKW100_TEST_TRACE_FRAMES` (the race oracle prints every racer's state per
frame). Diffing the two clients' traces finds the first frame where inputs or state differ.
`-Probe` (`MKW100_NETPLAY_PROBE`) logs every 300 race frames each racer's item human flag, held item
and Kart::Move speed fields; `-GiveItem <ItemId>` (`MKW100_NETPLAY_GIVE_ITEM`) also hands every
empty-handed racer that item, makes the fakes tap item, and logs who used it. The probe lines are
part of the race and are compared like the oracle. `-Mirror`: the fakes copy the last client's
input (its scripted driver) frame by frame instead of weaving, so they drive the course from their
own grid spots (slower than the driver: they bump walls it misses). `-Extra` passes more game arguments
(`--race-very-hard`).

Racer 0's slow times (4-5 min) are the scripted driver getting stuck on course 0x08, not netplay:
the same input reaches both clients.

## Next steps

1. ~~3 and 4 clients on localhost~~ (done 28.11.2026).
2. A playable test: 2 windowed clients, a real controller on one, each client showing only its
   own racer's screen.
3. Countdown sync (start boosts), and a run-time desync check (exchange a state hash every
   N frames).
4. Past 4 humans: synthetic clients (input bots without the game) and a relay that forwards
   inputs, then rooms and menus.
