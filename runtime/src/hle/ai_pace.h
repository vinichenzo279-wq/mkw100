#pragma once

#include <cstdint>

// mkw100: the speed computer racers want (ai_pace.cpp).
namespace AIPace {

// Impossible, the ultimate challenge: nothing in F10 makes it easier or harder (the user's choice, 02.01.2027; 1.3.2 had a slider).
constexpr float kImpossibleSpeed = 80.0f;    // on top of Hard's base speed
constexpr float kImpossibleCatchUp = 80.0f;  // and for who is far behind the best human: up to 200, the game's highest speed for 200cc

int Tier();                       // what this race's computer racers are (ai_impossible.cpp): 0 Hard and below, 1 Very Hard, 2 Impossible
void NewRace();                   // before the computer racers of a race are set up
void Note(bool human, float at);  // once a step, before the karts' turn: how far the best human still racing has come, if there is one
uint32_t RacerOf(uint32_t rank);  // the racer of a place in AI::Manager's order (ai_rank.cpp)

} // namespace AIPace
