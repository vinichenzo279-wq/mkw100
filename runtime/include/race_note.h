#pragma once

#include <cstdint>
#include <string>

// One plain line about the race for a player's report: how many racers, which track, which mode, how many players, online or not. It goes
// into the log when a race is loaded ("[race] ...") and into crash_summary.json, where nobody has to look for it in the settings.
namespace RaceNote {
void SetUp(uint32_t racedata);   // the game has set a race up (Racedata::InitRace), its scene is made next
void NewScene();                 // the scene of a race or of the menus is about to be made
void Step(uint32_t raceinfo);    // every step of a race
std::string Line();              // for a crash, from any thread: the last race and how far it was; empty before the first one
}
