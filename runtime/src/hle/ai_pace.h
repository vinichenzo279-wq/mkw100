#pragma once

#include <cstdint>

// mkw100: the speed computer racers want (ai_pace.cpp).
namespace AIPace {

int Tier();                       // what this race's computer racers are (ai_impossible.cpp): 0 Hard and below, 1 Very Hard, 2 Impossible
void NewRace();                   // before the computer racers of a race are set up
void Note(bool human, float at);  // once a step, before the karts' turn: how far the best human still racing has come, if there is one
uint32_t RacerOf(uint32_t rank);  // the racer of a place in AI::Manager's order (ai_rank.cpp)

} // namespace AIPace
