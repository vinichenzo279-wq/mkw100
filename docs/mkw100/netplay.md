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
  from one address (`scripts/mkw100/netplay_hub.py`'s fake humans). Through a host (below), the
  host's relay serves every other slot.
- **Race end (01.12.2026), as online:** the race ends for everyone at the same race frame, when
  every human has finished, every racer but one has finished (the last place is decided; since
  02.12.2026), 30 s after the leader finished, or 5:00 after the start, whichever comes first. The rest finish in their current places (`LocalVs::PollFinishNow`). The game's own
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

## Playing across PCs: through a host (since 01.12.2026)

One player hosts, the others join the host by address. Every client sends only to the host, so
only the host needs a UDP port the others can reach. Tested on one PC only so far (several
processes, with a simulated internet link); nobody has joined from another PC yet.

**Host** (its own game is slot 0; it starts the race once `--netplay-humans` are in the room, the
host included):

    WiiCompiled.exe --race=0x08 --race-players=24 --netplay-racer=0x16:0x17 --netplay-host=7100 --netplay-humans=2 --netplay-delay=4

**Join** (no race options: the host sends its race; it gets the first free slot and the host's input
delay):

    WiiCompiled.exe --netplay-join=HOST:7100 --netplay-racer=0x0A:0x10 --netplay-name=Sam

- **The room (since 01.12.2026):** the joining game asks the host for a slot before it starts
  (`Netplay::Validate`, no window yet), and keeps asking for up to 2 minutes, so it can be started
  before the host. It sends its name (`--netplay-name`) and racer (`--netplay-racer=CHAR:VEHICLE`;
  else the host's `--race-player` for that slot, else the host's roster). The host refuses a game
  whose exe differs from its own (a hash of the exe file) or that runs another pack, when the room is
  full, or once the race has started; the joining game stops with that message. Until the start,
  every game gets the room (each member's slot, name and racer) when it changes and every second,
  and logs it.
- **The start:** once `--netplay-humans` are in, the host's game sends its race: its boot-race
  options (course, racers, CPU tier, mode, laps, `--race-player` for CPUs) and the `[local_vs]`
  settings that change the race (laps, items, CPU difficulty, teams, ...; not frame rate or HUD).
  The relay adds every human's racer and sends it to everyone until each one acknowledges it. A
  joining game drops its own race options for the host's (its Config.toml keeps its own settings:
  the host's are applied in memory only).
- **The race:** the same lockstep race as before. The host waits at the countdown until everyone
  has loaded, as before. Slot h drives racer h, with its own racer. The
  relay lives in the host's game, so the host leaving ends the race for everyone; when a headless
  test race ends, the host's game waits (up to 20 s) until every client has every input to the last
  race frame before it exits.
- **Forwarding (`netplay_relay.cpp`, a thread in the host's game):** each human's input for a race
  frame goes to every other client once, packed with the other humans' new frames into one datagram
  (at most 1200 bytes) every 3 ms. Each client says in every datagram up to which race frame it
  knows every human's input; when that stands still for 40 ms, the host sends it the next 8 frames
  again, which covers lost datagrams. While a client waits for a frame, it resends its own input
  every 30 ms (8 ms in direct play). A client whose address changes (a NAT mapping that expired
  while it loaded) is recognised by the token the host gave it, and pings the host every second
  while it loads.
- **Desync check:** every client sends the race oracle's trajectory hash (every racer's place,
  lap, progress and state flags, folded in every race frame) every 120 race frames. The host
  compares them, logs `DESYNC at race frame F` for the first difference per human and tells every
  client, and logs every 1200 race frames that the races agree. Two different PCs (different CPUs)
  have never shared a race, so this is the first thing to watch in a real test.

**Reaching the host:** any of these, all free:
- **A virtual LAN** (Tailscale, ZeroTier): everyone installs it and joins the host's network; `HOST`
  is the host's address in it. Nothing to set up on a router.
- **Port forwarding:** the host forwards UDP port 7100 on its router to its PC; `HOST` is its public
  IP address.
- **One network** (LAN): `HOST` is the host PC's local address.

Windows Firewall asks whether the game may use the network the first time it hosts (and perhaps
when it joins). The host must allow it for the network the others come from. A joining game only
gets answers to datagrams it sent itself, which a firewall normally lets through either way. Not
tried yet.

**Input delay:** a race frame can only run once every human's input for it has arrived, so each
frame waits for the slowest round trip to the host minus `delay` race frames (16.7 ms each). Rule
of thumb: delay = ping in ms / 16.7 + 1, so 3 on a LAN, 4-5 at 50 ms, 7 at 100 ms. A higher delay
makes the race smoother and the controls later.

**Bandwidth** (the relay logs its traffic every 10 s: `[netplay-relay] race N frames/s; in ... out ...`):

Each player sends one datagram per race frame with its last 16 frames of input (340 bytes). It
receives about 29 bytes per other human per race frame, plus a few datagram headers. Measured per
race frame and game client: 340 B up and 231 B down with 7 other humans (relay-d), 340 B up and
2,880 B down with 99 (relay-100). At 60 race frames/s, plus 28 bytes of UDP/IP per datagram:

| Humans | Each player receives | Each player sends | The host sends in all |
|---|---|---|---|
| 2 | about 5 KB/s | about 22 KB/s | about 5 KB/s |
| 12 | about 25-35 KB/s | about 22 KB/s | about 0.3-0.4 MB/s (3 Mbit/s) |
| 24 | about 45-60 KB/s | about 22 KB/s | about 1.1-1.4 MB/s (10 Mbit/s) |
| 100 | about 175 KB/s (from the measured 2,880 B per race frame) | about 22 KB/s | about 17 MB/s (140 Mbit/s) |

So a player's PC can host about 12-24 humans on a usual home upload. 100 humans need a server
with a fast upload. Most frames repeat the last input, so sending only the changes would cut this
several times (not done yet).

**Test on one PC:** `run-netplay.ps1 -Relay` makes client 0 the host and the others (and the fake
humans' hub) join it. `-Lag <ms>` and `-Loss <percent>` make the host's relay hold back and drop
datagrams to and from every other client (`MKW100_NETPLAY_RELAY_LAG` / `_LOSS`), like an internet
link.

## Playing from the menus: the online panel (since 02.12.2026)

No command line: start the game as usual. The main menu's online button (Nintendo WFC, 1 or 2
players) opens the **online panel** instead of WFC, which this game can't reach; F10 > Online opens
it too. The panel covers the main menu, whose controls are off while it shows (as with F10); use the
mouse.

- **You:** your name (15 characters) and racer: character, then a kart or bike of its weight class.
  In a room, "Use for the next race" changes them between races.
- **Host a room:** the UDP port (7100), "Only this PC" (two game windows on one PC, for testing:
  nobody else can reach it) and the input delay. "Open the room" starts the relay in your game, and
  the panel lists this PC's addresses to give the others (on Tailscale or ZeroTier, its address
  there; with port forwarding, the public address). Reaching the host and the firewall work as above.
- **Join a room:** the host's address, `HOST` or `HOST:PORT` (7100 when left out). "Join" asks the
  host for a slot for up to 20 seconds; a refusal (another exe or pack, a full room, a race already
  running) shows in red and the panel stays.
- **The room:** every member's slot, name, racer, and whether they are in the room or still racing.
  The host picks the course (in cup order, or random), the number of racers (players and CPUs: the
  rest are CPUs, at least the players, at most the build's limit) and the input delay, and presses
  "Start the race". Laps, items, CPU difficulty and teams are the host's Local VS settings (F10),
  which every game races with; a joiner gets its own back when it leaves.
- **The race:** every game in the room starts it from its main menu (the host's race set up as the
  boot race sets it up, then the race section, as a menu page does), waits at the countdown for
  everyone, and races as before. After the race its results pages count down from 15 s ("Back to
  the room in N s" at the top), then the game leaves them by itself, as online, so nobody on them
  holds up the room; a player can also leave them sooner with the pages' own buttons. Back in the
  main menu the panel shows the room again. The host's room opens for the next race once no game is still
  racing (each game tells the host where it is every second; a game quiet for 10 s counts as done,
  and at most 30 s are waited). The host can start the next race as soon as the room is open; a
  player still on the results pages joins that race when they get back.
- **Leaving:** "Leave the room" tells the host; "Close the room" (the host) tells everyone, whose
  panels show that the host closed it. A game heard from no more for 30 s is out of the room; a
  joiner that hears nothing from the host for 30 s leaves it.
- **Between races** players can join (until the host starts) and leave. At each start the slots
  close up (0 to players-1, the host 0), and the start tells each game its slot for that race.
- **Remembered** in Config.toml's `[netplay]`: name, racer, port, "Only this PC", the address last
  joined, course, racers and input delay.

How it hooks: `SectionMgr::SetNextSection` (race_oracle.cpp's wrapper, `Netplay::RouteSection`)
turns the online sections (0x55 and 0x5A) into the main menu (0x41) and asks for the panel, and
after a race of the room sends every section change to the main menu until it is there. The room
runs once per game frame from `Input::Manager::Update` (`NetplayMenuFrame`), so the panel never waits
on the network; the panel only draws (`runtime/src/netplay_panel.cpp`) and queues its actions. A race
starts once the game is in the main menu with no section change under way: `BootRace::StartMenuRace`
writes the menu scenario as `--race` does and calls `SetNextSection` and `RequestSceneChange`. The
race oracle reports the race (result and trajectory lines, the desync check) but does not end the
game. Wire format 4 adds a race number to every datagram, so a late datagram of one race can't land
in the next, plus `Reopen` (the host is back in the room) and `Leave`; `Ping` says where the game is.

**Lockstep covers the countdown (02.12.2026).** It used to run from the race stage only, so in the
countdown racer 0 was driven by each game's own controller. The first menu play-test desynced at
its first check: the player held accelerate in the countdown (the start boost), the bot held
nothing. The command-line tests never showed it because every scripted driver held nothing there.
Now lockstep starts at the first countdown frame (`MKW100_NETPLAY_RACE_ONLY=1` restores the old way
for a before/after test), and remote humans get their own countdown input too, so they can boost.
`run-netplay.ps1 -CountdownInput` and `run-netplay-menu.ps1 -CountdownInput` make each scripted
driver hold accelerate in its own pattern there (`MKW100_NETPLAY_COUNTDOWN_INPUT=1`).

**Play-test on one PC:** `scripts/mkw100/play-netplay-menu.ps1 -Windows 2` opens two game windows,
each with its own copy of the stage's save and settings (host in one with "Only this PC", join
`127.0.0.1` in the other); each run gets a new folder under `build-logs/netplay` (`-Name`, or the
time). `-Windows 1 -Bot join` adds a headless player that waits in its own main menu, joins the
window's room once it is open and races every race until the room closes (the host's view);
`-Bot host` a headless host that starts a race whenever 2 players are in its room (a joiner's view:
join `127.0.0.1` from the window).

**Automated test of the room (no person needed):** `scripts/mkw100/run-netplay-menu.ps1 -Name <new>
[-Games 2-4] [-Races 2] [-Players 12]` starts every game headless in its main menu
(`--boot-menu[=LICENSE]`: the game's own developer boot arguments `-s -l -p`, as Pulsar's "boot into
Wiimmfi", so no title screen), one hosts and the others join through the panel's own actions
(`--netplay-auto-host=PORT`, `--netplay-auto-join=HOST[:PORT]`, `--netplay-auto-start=N`,
`--netplay-auto-race=COURSE:RACERS`, `--netplay-auto-races=K`), the host starts each race from the
main menu, the scripted drivers tap through the results, and everyone comes back to the room for
the next race. It passes when every game raced every race and the race oracle's lines of every
race match.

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
- **Menus:** the online panel hosts and joins rooms (base-game courses, VS races; no track vote,
  battle or GP from the panel yet). On the command line, through a host, the host's race and every
  player's racer are sent at the start; directly, all clients must use the same `--race...` options
  and `[local_vs]` race settings. Always the same build.
- **Desync check at run time only through a host.** Directly, a desync is only found afterwards, by
  comparing logs.
- **No countdown sync**, so no start boosts.
- **Determinism between different PCs is not tested.** Same exe, but different CPUs. The host's
  desync check reports the first race frame where they part.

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
| 01.12.2026 | Through a host (relay-a): client 0 hosts, client 1 and the hub join; 2 clients + 6 mirrored fakes, 12 racers, 1 lap | passed: the same race as direct play (`2652a4555bd5254b`, also mesh-relaybuild on this build), and the run-time check says the 2 races agree |
| 01.12.2026 | Simulated internet (relay-lag-a): 50 ms each way, 5% loss, delay 7 | the host's game finished first and exited, and the relay with it, so client 1 never got its last frames (dropped 2 fakes after 60 s). Fixed: the host waits (up to 20 s) until every client has every input to the last race frame |
| 01.12.2026 | Same, delay 3 (relay-lag-b) | the same race on both clients, but not the race without lag: the hub sent a fake's frame as neutral when the copied frame had not arrived yet. Fixed in the hub (a test tool) |
| 01.12.2026 | Same (relay-lag-c, relay-lag-e) | passed: the same race as without lag (`2652a4555bd5254b`), races agree. Headless it ran about 16 race frames/s: delay 3 covers 50 ms of round trip, not 100. Clients resend their input every 30 ms through a host (8 ms cost about 2 KB per race frame upstream) |
| 01.12.2026 | Final build (relay-d) | passed, same race. The start barrier sends 19 datagrams/s instead of about 4,800 (every Ready was answered at once) |
| 01.12.2026 | Refusal: host with 12 racers, joiner with 13 | the host refuses ("the race settings differ"), and the joining game stops with that message, exit 1. The runtime then crashes in its error path, as it does after any startup error (a bad `--race` too) |
| 01.12.2026 | 100 humans through a host (relay-100): 2 clients + 98 mirrored fakes, 1 lap | passed: same race on both (`b01d4c1ca551786d`, frame 5078), races agree at every check. Per game client and race frame 341 B up, about 2,880 B down |
| 01.12.2026 | The room (lobby-a): the joiner gets no race options, only `--netplay-join`; 2 clients + 6 fakes, 12 racers | passed: the joiner sees the room (8 members with names), gets the host's race at the start, and the race is the same as before (`2652a4555bd5254b`) |
| 01.12.2026 | Own racers and a host-only option (lobby-b): host Funky Kong / Flame Runner, client 1 `--netplay-racer=0x0A:0x10`, `--race-very-hard` on the host only | passed: both games log the same race (`--race-very-hard --race-player=0:0x16:0x17 --race-player=1:0x0A:0x10`), same result on both (`ab891c3857f7fa8d`), races agree |
| 01.12.2026 | 100 humans through the room (lobby-100) | passed: the room (100 members, 2 datagrams) and the start (100 racers) arrive; same race as relay-100 (`b01d4c1ca551786d`) |
| 02.12.2026 | Wire format 4 and the room rewritten for the panel: the command line through a host (menu-lobby-a) and directly (menu-mesh-a), as lobby-a | passed: both the same race as before (`2652a4555bd5254b`) |
| 02.12.2026 | The online panel: host and join from the menus, race from the main menu, back to the room | not tried yet (needs a person at the menus) |
| 02.12.2026 | Your play-tests of the panel (menu-a, menu-c): you host, 1 bot joins | the room, the start and the way back worked, but the races split at the first check: lockstep began at the race stage, so the countdown input (start boost) was each game's own. Also: the race waited 30 s after all but one finished, and the bot's results pages held the room |
| 02.12.2026 | Countdown in lockstep: `run-netplay -RaceOnly -CountdownInput` (cd-before-a), `-CountdownInput` (cd-after-a), lobby-a again (cd-lobby-a) | before: split at race frame 360. After: the same race on both (`e3cd9bc633793b17`). lobby-a unchanged (`2652a4555bd5254b`). Every earlier test matched only because the scripted driver presses nothing in the countdown |
| 02.12.2026 | Room test, headless (`run-netplay-menu.ps1`, roomtest-a, b): 2 games boot into the main menu, host and join, 2 races | stuck at the first race start: the menu-started race had no controller bound for player 1, so it waited on "connect a controller". Fixed: `StartMenuRace` binds the GameCube pad when none is expected |
| 02.12.2026 | Same (roomtest-c) | both races the same on both games, both games back in the room after each, race end at "all but one finished" (race frames 2547, 2537). But the host's game then left: room datagrams are not read during a race, so it counted the race as 30 s of silence from the host. Fixed: the silence clock restarts after each race |
| 02.12.2026 | Same (roomtest-d) | passed: both games boot into the main menu, host and join, race twice and leave the room cleanly (exit 0). Same races on both: race 1 `468647a99fb12112`, race 2 `d4be48a31a65cb79` |
| 02.12.2026 | Your play-test of the joiner's view (joiner-a): a headless bot hosts, you join from the panel | stuck before the countdown: the bot's race lost player 1's controller on the way in (a real gamepad was plugged into the PC; roomtest-d had none) and waited on "connect a controller". Fixed: a room bot binds its GameCube pad again at InitScreens and at the race's controller check. roomtest-e with the gamepad plugged in: passed |
| 02.12.2026 | Same (joiner-b) | the race ran, but your racer had a spectator's camera and the game had no sound at all (not muted in its settings). The camera: racer 0 is the real local racer on every client, so a joiner's own racer is a CPU-type racer |
| 02.12.2026 | Each client's own racer as its real local one (own-cd-a, own-lobby-a, own-room-a; `MKW100_NETPLAY_OWN_RACER=1` keeps it as an experiment) | desync in all three: the CPUs drive relative to the real local racer (racers 3 and 5 of 8 differed from the first race frame), and the joiner's own racer never moved. Back to racer 0 on every client (back-cd-a, back-lobby-a `2652a4555bd5254b`, back-room-a: all passed). The joiner's camera needs a fix in the camera code instead |
| 02.12.2026 | A joiner's camera and "you" (camlog-b, cam2-*, ui-*) | the TV camera came from RaceCamera::Update: bit 0x4 of its flags (+0x334) is set when 0x80531FC8 ("this screen only watches") says the screen's racer is not the real local one. That check now counts this client's own racer as its own; the camlog shows the joiner's bit 0x4 clear. The minimap's own marker, the name balloons and the results' orange "this is you" row also look for player type 0: during those calls only, the own racer and racer 0 swap types and local player numbers (+0x5; the race code never sees it). With the type alone, the results row took the "you" path with a CPU's local player number, -1, as an animation index and both joiners crashed after race 1 (fix-room3-a). Results: CtrlRaceResult::Fill, called directly by the leaderboard pages (Load at 0x807F51D4 is never reached). cd, lobby and a 3-game room: same races as before |
| 02.12.2026 | Your play-test (joiner-c, joiner-d) | joiner-c: still the TV camera, and the orange results row on the bot host's racer. joiner-d: the bot host, idle in its room's main menu for ~7 minutes, went back to the title screen and on to the demo race; the race oracle closed it, so the join had no answer. Fixed: while a room of the panel is open and no room race is set up, any other section goes back to the main menu (logged) |
| 02.12.2026 | Your play-test (joiner-e) | the camera follows your own racer; the results row is yours. The minimap still marked the bot as you: each marker takes its look once, in CtrlRace2DMapCharacter::InitSelf, by the local player number. The swap now covers InitSelf too. Checks (fix-room3-c, fix-cd-c `18cd88d952fb4da2`, fix-lobby-c `2652a4555bd5254b`): passed. idle-a: a bot host alone in its room for 10 minutes; the game wanted section 0x44 (the title screen) and stayed in the main menu, no demo race, the bot still up Points not carried over from race to race: that comes with the room's menus (not done yet) |
| 02.12.2026 | Your play-test (joiner-f) | the minimap still marked the bot: InitSelf is reached only through its vtable (the native wrapper never ran), and the race's pages are built before the old patch point. Its slot now goes to a native function too, and the three slots are patched at the game's first frame (the swap does nothing without netplay). fix-room3-d, fix-cd-d `18cd88d952fb4da2`, fix-lobby-d `2652a4555bd5254b`: passed, 3 slots patched. Your gamepad dropped and came back once in joiner-f (both games logged it at the same moment; no earlier play-test had it); the game then asked for it as player 2's |
| 03.12.2026 | Your play-test (joiner-g), then view-a / view-b (`MKW100_NETPLAY_VIEW_LOG=1`: the first calls of each own-view hook) | still the bot on the minimap. view-a: every hook runs, but the marker's OnUpdate calls its CalculatePosition, so the swap ran twice and the inner one swapped back (the own racer read type 1, local -1 there). Only the outermost swap acts now; view-b: CalculatePosition runs inside the outer swap. fix-room3-e, fix-cd-e `18cd88d952fb4da2`, fix-lobby-e `2652a4555bd5254b`: passed |
| 03.12.2026 | Your play-test (joiner-h), then view-c..e | minimap right now. The sounds (item roulette and use, lap, finish) were the bot's: Audio::KartActor::Link caches a kart's local flag (0x2) and local player number per sound actor, and only that actor plays the 2D sounds (and registers with Audio::RaceMgr::SetKartSound). During Link only, the own kart reads as local and racer 0's as not; the kart flag is put back at once (the race code reads it). The kart link is Link's 2nd argument (it stores it at +0x98 itself: view-d read it too early). view-e on the joiner: racer 1 actor local 1 / local player 0, racer 0 not local; same race `e3cd9bc633793b17`. fix-room3-g, fix-cd-g `18cd88d952fb4da2`, fix-lobby-g `2652a4555bd5254b`: passed |
| 03.12.2026 | Your play-test (joiner-i), then view-f | sounds sometimes yours, sometimes the bot's: four more audio spots read the kart's local flag: Audio::CharacterActor::Link (the driver's voice), Audio::ObjectActor::Link (an object's sound tied to a local kart: item box hit, goal, Lakitu; called in the race), Audio::RaceMgr::Init and RaceRSARPlayer::LoadCharacterGroups (the local drivers' voice sets). One helper (NetplayOwnKartLocal) now swaps the local player numbers and the own and racer 0 kart flags during all five calls. view-f on the joiner: racer 1's kart and voice actors local, racer 0's not, init and voice sets swapped both karts; same race `e3cd9bc633793b17`. fix-room3-h, fix-cd-h `18cd88d952fb4da2`, fix-lobby-h `2652a4555bd5254b`: passed |
| 03.12.2026 | Your play-test (joiner-j), then view-g | the other sounds right now; the item roulette still the bot's: Item::Player::Init caches its racer's local player number at +0x234, and only a local one (< 4) plays the item sounds (roulette spin and stop, item use). During Init only, the local player numbers of racer 0 and the own racer swap; the types do not (Init also caches whether the racer is a CPU, which the item code uses). view-g on the joiner: own item player local 0, racer 0's -1; same race `e3cd9bc633793b17`. fix-room3-i, fix-cd-i `18cd88d952fb4da2`, fix-lobby-i `2652a4555bd5254b`: passed |
| 03.12.2026 | Your play-test (joiner-k) | item roulette sound is yours now; no other sound heard as the bot's. The joiner's view and sound are done |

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
own grid spots (slower than the driver: they bump walls it misses). A fake frame goes out only once
the copied frame has arrived, so lag and loss can't change the fakes' input (relay-lag-b: frames
sent as neutral before the copy arrived made a different race, the same on both clients). `-Extra` passes more game arguments
(`--race-very-hard`).

Racer 0's slow times (4-5 min) are the scripted driver getting stuck on course 0x08, not netplay:
the same input reaches both clients.

## Next steps

1. ~~3 and 4 clients on localhost~~ (done 28.11.2026).
2. ~~A playable test~~ (done 30.11.2026 and 01.12.2026).
3. ~~Past 4 humans~~ (protocol 2, 30.11.2026), ~~a host relay for other PCs and a run-time desync
   check~~ (01.12.2026, one PC only).
4. The in-game online menu. Done: the room, the host's race sent to everyone, each player's own
   racer (command line, 01.12.2026); the online panel, races started from the main menu and back to
   the room after each race (02.12.2026). Next: a track vote, battle and team modes from the panel,
   and the packs' own courses.
5. A real test across PCs: the branch is on GitHub (03.12.2026) with a tester guide,
   [netplay-tester.md](netplay-tester.md). Games built on different PCs match by an id of the code
   folders' git trees (`MKW100_SOURCE_ID`, shown in the panel as "Online version"). The desync check
   shows whether different CPUs keep the same race.
6. Countdown sync (start boosts), Wii Remote input.

## Plan: the game's own online menus (from 03.12.2026)

Goal: the main menu's Nintendo WFC button leads through the game's own pages (Worldwide, Regional,
Friends, the friend room, the vote) into a room of MKW100 players, and a room plays a GP: races in a
row with points, a track vote before each.

The stock pages only talk to `RKNet::Controller` (singleton 0x809C20D8; symbols cover it: `MainLoop`
0x80657504, `ConnectToWFC` 0x80658B9C, `StartSearchWW` 0x806561B4, `StartSearchRegion` 0x80656270,
`JoinFriend` 0x806564A4, `JoinRoom` 0x80656704, `StartRoom` 0x806567D8, `GetConnectionState`
0x80658148, its state at +0x28: shutdown, login start, authorised, friends synced, matching, idle,
room). DWC and GameSpy sit under it. So MKW100 keeps the pages and replaces the controller's network
side with native code that talks to our room/lobby, filling the same fields the pages read (state,
the room's player counts and ids, the host, friends).

Pages and sections (rr-pulsar `Identifiers.hpp`): WFC connect 0x84, WFC main 0x8B (Worldwide /
Regional / Friends), globe search 0x8F, vote 0x92, friend list 0x96, friend room 0x9D; sections
0x55 (1P Wi-Fi), 0x56 / 0x57 (from a friend room / from finding a friend), 0x58 (VS vote), 0x60
(friend room VS vote), 0x68 (Wi-Fi VS race).

Steps, each with a headless test and a play-test:

1. **Connect**: the WFC button runs the stock connect page; `ConnectToWFC` and `MainLoop` report a
   login at once (no DWC), so the WFC main page opens. Back returns to the main menu.
   Headless done (04.12.2026, `runtime/src/hle/netplay_wfc.cpp`, behind `MKW100_NETPLAY_WFC=1`;
   `MKW100_NETPLAY_WFC_TEST=1` drives it): main menu → section 0x55 → the first-time pages (data
   statement 0x85 twice, "allow sending data" 0x86) → login → WFC main 0x8B, connection state idle.
   What it took:
   - `MainLoop` (0x80657504) sets state 5 and VR/BR, without DWC; `ScheduleShutdown` (0x806561A8)
     logs out at once.
   - The ServerMgr request 0x80672E14 (sends the player's Mii and profile to Nintendo's SAKE server
     right after the login) is answered "no request": it failed, set controller error state 7, and
     the game went to the disconnect error page (section 0x78, page 0x89).
   - The section froze at first for a test-only reason: `--boot-menu` skips the license page, which
     is what puts the license's Mii in `SectionParams::localPlayerMiis` (+0x238). The online
     section's driver models (`MenuDriverModelMgr::__ct` 0x80830180 → `MiiHeadsModel` → `InitModel`
     0x8055C580) then built a Mii head with no scene objects, and `ModelCalcCallback::__ct`
     (0x8056022C) wrote its callback to "scene object 0" + 0xD4 = OS memory 0x800000D4 (the current
     OS context). The next thread switch waited forever (the save thread never ran, so the ghost
     page's ghost load looked like the cause). The test now loads a default Mii there first. A
     real player always passes the license page; a run that skips it must fill that Mii.
   Still open for the play-test: the pages with a real pad, Back to the main menu, the panel route
   (the WFC button opens the panel while the flag is off). The globe scene logs thousands of "a
   model could not join its scene group" (seen before this work too, in the room tests).
2. **Worldwide / Regional**: the globe search asks our lobby for an open room (or opens one), and the
   room's members show as found players. The lobby is a small server; it first runs on the host's PC,
   later on free hosting (the user picks).
   Headless done (04.12.2026): two games, each Worldwide → VS, find each other through the lobby,
   the host closes the room, both vote and enter the Wi-Fi VS race section 0x68 on the same course.
   What it took:
   - `runtime/src/hle/netplay_lobby.cpp`: a UDP lobby (its own thread, in the game started with
     `MKW100_NETPLAY_LOBBY_SERVE=PORT`; games find it at `MKW100_NETPLAY_LOBBY=HOST:PORT`, default
     127.0.0.1:7200). It groups searching games by room type (12 aids a group, the first member is
     the host, a quiet member is dropped after 10 s, a suspended group takes no one new), sends each
     member the group every second, and forwards the game's RACE packets aid to aid.
   - The stock `MainLoop` ran the room on its network task; that task ends at the login here, so a
     room pump runs its room branch once per frame on the game thread (`WfcFrame`): in state 5 with
     a room type (set by `StartSearchWW` etc.) it starts the lobby search and goes to state 6; in
     state 6 it handles the controller's action (+0xEC: 1 leave, 2 suspend, 3 resume), delivers
     received packets through `UserRecvCallback` (0x806585F4, a guest buffer from
     `Controller::Alloc`), fills the current `ControllerSub` from the group (what `UpdateSubsAndVR`
     read from DWC: counts, aid bitmaps, group id, own and host aid, players per console, suspended),
     then calls `CombineSplitSendPackets`, `TrySendNextRACEPacket` and `USERHandler::Update`.
     `DWC_SendUnreliable` (0x800E8654) sends through the lobby. A member that leaves gets the stock
     `ConnectionClosedCallback`'s steps (`ProcessPlayerDisconnect`, USER and RH1 resets).
   - The sub's first 8 bytes are the search's start time (OSGetTime): `RH1Handler::Update` has the
     host suspend matching (close the room) 40 s after it or at 6 players, and the globe search page
     moves on to the vote only once the sub says "suspended" (`GlobeSearch` 0x80609CF8, with
     `USERHandler` 0x80662C88 ready). Without the time the room never closed.
   - Worldwide shows the character (0x6B), kart (0x6C) and drift (0x6D) pages while it searches;
     the test taps A on them (`WfcTestPad`, pad.cpp).
   Still open: the race itself. Section 0x68's stock race (its RACE packets through the lobby) runs
   about 30 s, then the game logs out to the disconnect page; step 4 replaces it with the lockstep
   race anyway. The bot as a play-test partner; Regional and battle are the same path, untested.
3. **Vote**: the stock vote page; the room collects every member's course and picks one the stock way
   (a random vote wins), then starts the race.
4. **The race**: section 0x68 is the stock online race (RKNet race packets, 12 players). MKW100 starts
   its lockstep local VS race instead, then comes back to the vote section, keeping the points: a GP
   of N races, the totals on the results pages.
   Headless done (04.12.2026): two games search, vote, race 24 racers in lockstep (the relay's
   checks agree), come back to the vote, vote again and race again, the points adding up over a GP of
   4 races (`Netplay::kWfcGpRaces`). What it took:
   - The race room: once the lobby's room closes, its host opens the in-game room's relay
     (`Netplay::WfcRoomHost`, UDP `MKW100_NETPLAY_ROOM_PORT`, default 7110) and the others join it
     (`WfcRoomJoin`) at the host address and room port the lobby's Group carries (the host's Search
     sends its room port). Each joins with the racer it picked before the search (SELECTHandler's
     send packet, +28 character / +29 vehicle).
   - The start: in the vote section the host waits for the vote's course (SELECTHandler +60, s8,
     -1 until decided; a course left from the last vote is skipped until it was -1 once) and for
     every lobby member in the race room, then `WfcRoomStart(course, kWorldwideRacers = 24)`. Every
     game starts the race from the vote section (`NetplayInMainMenu` is the settled vote section
     for this room), cutting the vote's roulette short; a later SetNextSection(0x68) from the vote
     pages goes to the room's race section instead (`RouteSection`). After the race the results
     time out after 15 s and the game goes back to section 0x58 instead of the main menu.
   - Points: `BootRace::SetSeriesRace` before each room race: race 1 of a GP clears every racer's
     totals (menu scenario player +0xD8 / +0xDA) and the race number (+0xB6C); a later race calls
     `RacedataScenario::AdvanceRace` (0x8052E770, local_vs.cpp wraps it past 12) and sets the race
     number, which the game resets after a race that did not end through its own "next race" page.
   - The headless test drives the races with `--race-auto` (the scripted driver; it taps nothing
     outside a race while `MKW100_NETPLAY_WFC_TEST` drives the pages).
   Still open: the GP's end (an overall standings page after race 4), VR (shown, not kept), and
   other PCs: the lobby gives the host's address as it sees it, so a host on the lobby's own PC
   shows as 127.0.0.1.
   Later (05.12.2026): Worldwide scores VR (kept in the license); every Worldwide race is a series'
   first, so no points or grid carry over. Newcomers between races (wfc28-late: a third game
   searching during race 1 raced races 2-4 with the same results on all three games): while a room
   race runs the host reopens the lobby's room (only the host's Suspend counts, repeated with its
   pings); a newcomer waits on its search page, and when the race is over the host closes the room
   again, so the newcomer goes to the vote with everyone and joins the race room, whose relay holds
   its Join until the room reopens. Field items' redo rolls (item_limits.cpp) restart from their
   seed at every race: carried over, they parted a newcomer's race from the others' (wfc26-late).
   Not yet: watching the race while waiting (a newcomer sees its search page), friend rooms' GPs
   for newcomers (they need the host's series in the Start).
   Past 12 players (05.12.2026): the stock pages have room for 12 aids and 12 players, so a lobby
   group (up to `NetplayLobby::kMaxGroupPlayers` = 24 players in up to 100 games) shows each game
   its own view of at most 12 players: itself, the host, then the earliest others. Each view has
   its own aids, which stay put while the member is in the group. The lobby passes a room packet
   only to a member that sees its sender. What a sender sends the host (the host: its first other
   member) is copied to the members that see the sender but whom the sender doesn't see, so
   everyone hears the host and the votes. The Group also carries the whole group's players and
   games (lobby version 2): the host keeps the room open for newcomers while it has fewer than 24
   players, and its start waits until that many players are in the race room. The stock pages
   list only the view. `MKW100_NETPLAY_LOBBY_VIEW=N` (on the lobby's game) makes views smaller for
   tests. `netplay_hub.py --lobby HOST:PORT --players N` is a cheap test member: N fake players that
   count in the group's totals and join the race room, but are in no game's view. Tests:
   wfc29-view / wfc30-view (3 games with views of 2, so the third game is outside the others'
   views): races 1-3 agree on all three. wfc29-hub (2 games plus 11 fake players: 13 humans and
   11 CPUs) raced in lockstep, then crashed the host at the race end. AutoCameraMoverRace, the
   auto camera once the camera's racer has finished, keeps 12 per-kart entries on a type-4 course
   camera but walks every kart, and karts past 12 wrote past its object. The crash dump showed
   kart 16's weight (0.027) as the current action of the camera's action machine, the next heap
   block (`race_camera.cpp` leaves those karts out). The bug was there for every race past 12
   racers, but only on a type-4 course camera, and only when the heap's leftovers in the
   never-initialized timers were nonzero, so a headless test rarely meets it. wfc30-hub with the
   fix: 4 races, 13 humans, the relay's checks agree. wfc30-view: races 1-3 agree.
   Regressions: wfcreg-a `e3cd9bc633793b17`, the room of 3 games the same on all three, cd
   `18cd88d952fb4da2`, lobby `2652a4555bd5254b`.
   A server anyone can reach (06.12.2026; netplay-server.md): the lobby now runs every group's
   race room too. The room is a relay (`NetplayRelay::OpenRoom`) on a port of the lobby's own
   address, from a range (7110-7125 by default). The host's game no longer runs a relay: it joins
   the lobby's room for slot 0 (`g_netplayRelayElsewhere`, `WfcRoomJoin(address, player, host)`)
   and starts the races from there. Every game sends only to the lobby's PC or server, so no
   player needs a reachable port, and the old "the host shows as 127.0.0.1" problem is gone. The
   Group carries the room's port with address 0, meaning "at the lobby's address". When the host
   leaves the room (Leave, or quiet for 30 s outside a race), the room closes. The lobby opens a
   new one on the next port, and the games rejoin when they see the port change. Lobby protocol 3:
   Search also sends the pack's name hash, and the lobby groups games by mode, build and pack
   (another build gets a group of its own instead of a refusal). `runtime/netplay-server` is the
   lobby alone (lobby and relay sources, plus a logging stand-in), for Linux or Windows. Tests:
   - A server smoke test, without games: room handout, slot 0 kept for the host, another pack
     refused by the room but given its own group, the host's Leave closing the room, and a new
     room on the next port.
   - wfc32-srv: the server as its own process, 2 games plus 11 fake players. 13 humans raced in
     lockstep through the server's room, and every relay check agreed.
   - wfc32-view: the server, 3 games with views of 2. Races 1-3 agree on all three.
   - wfc31-srv / wfc31-view: the lobby in a game, as before. 13 humans, and races 1-3 agree on
     all three games.
   Regressions unchanged.
   Hosting (user, 06.12.2026): on the host's own PC. `Host-OnlineServer.cmd` builds and runs the
   server and shows the router and firewall steps (UDP 7200 and 7110-7125). `Play-Online.cmd`
   starts the game with the online pages and the server's address, which it remembers. Not tested
   across the internet yet: that needs a player on another network, with the same version.
5. **Friends**: friend codes from our lobby (a code per licence), the friend list, joining a friend's
   room, the friend room page with its host start.

Play-tested (04.12.2026, ww-play-a, `play-netplay-menu.ps1 -Windows 1 -Bot worldwide`): the bot
joined the user's Worldwide room and both voted. In the stock race section 0x68 MKW100's racer count
filled the empty slots with CPUs the stock race treats as players: the two humans started 11th and
12th, a CPU (Waluigi) showed as a player head on the minimap and got VR on the stock results page;
the race dropped after 30 s. All of it goes with step 4's lockstep race.

Decided (user, 04.12.2026): racer count in online rooms. Friend rooms: the host picks the total
racers (2-100, or no CPUs at all) on the room page; every game in the room uses it. Worldwide: a
fixed safe default the lobby sends with the group, 24 racers (humans plus CPUs to fill), so no
stranger forces a heavy room; later maybe a lobby setting or a room vote. CPUs cost no network in
lockstep, but every PC simulates every racer and the slowest PC sets the pace.

Open questions: which free hosting for the lobby (the server runs anywhere, `runtime/netplay-server`;
netplay-server.md suggests Oracle Cloud's Always Free tier; the user picks); VR/BR (probably just shown, not kept); how many
players the stock pages can list (12 per room on the pages; a bigger room shows each game a view
of 12, step 4's "Past 12 players"; listing everyone would need changed pages).

Related work: MKW-Server (github.com/mkw-server: an MKW-SP fork for Wii and Dolphin, a Go relay
`mkw-server`, and a wfc-server fork; GPL-3.0 / AGPL-3.0; work in progress as of 15.11.2026). It moves
stock online play from peer-to-peer to a server that rebroadcasts the game's own race packets, so it
keeps the game's state sync and its 12-player room. Its client patches DWC/GT2 inside the game, needs
a WFC login, and is a PowerPC payload, none of which MKW100's recompiled exe can load (see
`online-research.md`). Worth reading if MKW100 moves to state sync for 100 humans worldwide: its
design docs on a server-led countdown start (`RaceManager::m_canCountdownStart`,
`MiscPacketHandler::updateAsRacer`), a match-making replacement for DWC, and server-side item
decisions. Its README says it does not merge code written by an agent.
