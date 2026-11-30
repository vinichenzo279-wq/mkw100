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
//   --netplay-slot=N                 this client's racer (0..254)
//   --netplay-port=P                 local UDP port
//   --netplay-peer=S@HOST:PORT       another client and its slot (repeat per client)
//   --netplay-peer=A-B@HOST:PORT     slots A..B, all served from one address (a hub of fake
//                                    players for tests, or a relay)
//   --netplay-delay=D                input delay in race frames (default 3)
namespace Netplay {
// False when `arg` is not a netplay option; throws on a malformed one.
bool ParseArgument(std::string_view arg);
// After all arguments: checks the options fit together. Throws when they don't.
void Validate();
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
} // namespace Netplay
