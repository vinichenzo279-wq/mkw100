#pragma once

#include <cstdint>

struct CpuContext;

// mkw100: every item can lie on the road (chaos option `all_land`, landing_items.cpp). Base game, offline, off by default since
// 1.3.3, so that the normal game is the original's (until then on with more than 12 racers).
namespace LandingItems {

bool On();                                             // in this race
bool InThisGame();                                     // whether it can be had here at all
uint32_t Extra();                                      // places more of each of these kinds in this race, for those on the road
uint32_t OnRoad(uint32_t kind);                        // dropped ones of this kind (ItemObjId) that are out now
void OnItemProperties(uint32_t properties, uint32_t racers);  // the race's Item::ObjProperties[15], fresh, before anything reads them (item_limits.cpp)
void Frame(CpuContext* ctx, uint32_t manager);         // once a race step, before the racers' items (chaos.cpp)
void CloudFrom(CpuContext* ctx, uint32_t manager, uint32_t racers, float x, float z);  // item rain: a Thunder Cloud for the racer closest to there

} // namespace LandingItems
