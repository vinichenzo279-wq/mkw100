#pragma once

#include <cstdint>
#include <string_view>

#include <dolphin/pad.h>

// mkw100 netplay prototype (docs/mkw100/online-research.md, docs/mkw100/netplay.md): input
// lockstep between several MKW100 processes. Every client runs the same boot race with the same
// fixed seeds and simulates every racer. A client owns one local racer (its slot) and sends only
// that racer's GameCube pad state per race frame. All clients feed the same pad states into the
// same race frame, so CPUs need no network traffic at all.
//
//   --netplay-slot=N             this client's racer (0..3, a --race-locals player)
//   --netplay-port=P             local UDP port
//   --netplay-peer=S@HOST:PORT   another client and its slot (repeat per client)
//   --netplay-delay=D            input delay in race frames (default 3)
//   --netplay-view=own|split     own (default): one screen with this client's racer; split: every
//                                human's screen, as a --race-locals race
namespace Netplay {
// False when `arg` is not a netplay option; throws on a malformed one.
bool ParseArgument(std::string_view arg);
// After all arguments: checks the options fit together. Throws when they don't.
void Validate();
bool Active();
uint32_t LocalSlot();
// Netplay with --netplay-view=own (the default): the race shows only this client's racer.
bool OwnView();
// PADRead, game thread: `statuses[0]` holds this client's own input (host pad or --race-auto).
// During the race this blocks until every peer's input for the current race frame has arrived,
// then writes every slot's agreed input into `statuses`.
void ExchangePads(PADStatus* statuses);
} // namespace Netplay
