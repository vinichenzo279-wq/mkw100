#pragma once

#include <cstdint>
#include <string_view>

#include <dolphin/pad.h>

// mkw100 netplay prototype (docs/mkw100/online-research.md, docs/mkw100/netplay.md): input
// lockstep between MKW100 processes. Every client runs the same boot race with the same fixed
// seeds and simulates every racer. Human h drives racer h (slot h). Each client sends only its own
// racer's driving input (the game's Input::State, after the controller is read) per race frame,
// and every client applies all humans' inputs on the same race frame, so CPUs need no traffic.
//
// Racer 0 is the race's one real local racer on every client; every other human is a CPU-type racer
// whose AI input is replaced by the human's (Input::AIControllerHolder::CopyCPUInputs). So every
// client's race has exactly the same racer types, whatever its own slot. The screen shows the
// client's own racer.
//
// Through a host (other PCs; netplay_relay.cpp): only the host needs a reachable UDP port.
//   --netplay-host=[ADDRESS:]PORT    host on this UDP port (ADDRESS 127.0.0.1: this PC only); the
//                                    host's own game is slot 0
//   --netplay-humans=N               with --netplay-host: humans in the race, the host included
//   --netplay-join=HOST:PORT         join a host; it gives this client the first free slot
//   --netplay-slot=N                 ask for this slot (tests)
// Direct (every client lists every other; tests on one PC):
//   --netplay-slot=N                 this client's racer (0..254)
//   --netplay-port=P                 local UDP port (optional through a host)
//   --netplay-peer=S@HOST:PORT       another client and its slot (repeat per client)
//   --netplay-peer=A-B@HOST:PORT     slots A..B, all served from one address (scripts/mkw100/
//                                    netplay_hub.py's fake humans)
// Both:
//   --netplay-delay=D                input delay in race frames (default 3; joiners take the host's)
namespace Netplay {
// False when `arg` is not a netplay option; throws on a malformed one.
bool ParseArgument(std::string_view arg);
// After all arguments: checks the options fit together, and joins the host (waiting for its answer).
// Throws when they don't fit or the host refuses.
void Validate(int argc, char** argv);
bool Active();
uint32_t LocalSlot();
// Netplay: the race shows only this client's racer (the 1-player section, own racer on screen 0).
bool OwnView();
// Racer `racer` is a human playing on another client's input (a CPU-type racer, not CPU-controlled).
bool IsRemoteHuman(uint32_t racer);
// The race scene is set up and running (Raceinfo stage 1 countdown or later).
bool RaceSceneRunning();
// PADRead, game thread: removes Start during the race (no pausing in a netplay race).
void FilterPads(PADStatus* statuses);
// Before a test race's game exits at its finish (race_oracle.cpp): the host waits until every
// client has every human's input up to the last race frame, since the relay exits with it.
void LetPeersFinish();
} // namespace Netplay
