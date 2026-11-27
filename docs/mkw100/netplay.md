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

## How it works (`runtime/src/hle/netplay.cpp`)

- **Hook:** `PADRead` (`runtime/src/hle/input/pad.cpp`), after every local input source.
  `statuses[0]` is this client's own input (host pad, or `--race-auto`'s scripted driver, which
  now steers the netplay slot's kart).
- **Frame key:** the race frame counter (Raceinfo +0x20) while the race runs (stage 2).
  - At frame F the client records its own pad for F + delay.
  - It sends its last 16 frames to every peer over UDP, so loss is covered by redundancy. It
    resends every 8 ms while waiting.
  - It blocks until every peer's pad for F has arrived.
  - The first `delay` frames are neutral on every client.
- **Outside the race** (loading, countdown, results) nothing is exchanged. Remote slots read as
  connected and idle. So there is no start boost yet.
- **Seeds:** netplay forces the fixed race seeds `--race-cpu` / `--race-auto` use
  (`RacedataScenario::InitRNG` in `boot_race.cpp`).
- **Peers:** a full mesh of up to 4 clients (slots 0-3 = `--race-locals` players). A peer that
  sends nothing for 10 s (120 s on the first frame, while the others load) is dropped, and its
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

- **Split screen.** Every client draws all the human racers' screens, because the race is a
  `--race-locals` split-screen race. A per-client single view is the next UI step.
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
