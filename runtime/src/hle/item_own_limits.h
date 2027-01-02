#pragma once

#include <cstdint>
#include <string_view>

// mkw100: how many of each item there may be at once, set by the player ("Most of each item", item_own_limits.cpp).
namespace ItemOwnLimits {

bool ParseArgument(std::string_view arg);  // --item-limits=banana:500,bomb:0, for this run (boot_race.cpp)
void BindSettings();                       // for the F10 menu (settings_menu.h)

// Game thread. With nothing set, or in a race the setting is not for, the numbers are 0, 0 and -1 and the three others change nothing.
void OnInitRace(uint32_t racedata);          // a race is set up and its racers are known: fixes its numbers, before anything of it is built (player_slots.cpp)
uint32_t More();                             // objects there will be beyond the usual number, for what is made before them (clip_info_limit.cpp, scene_groups.cpp)
void BeforeCapacities(uint32_t properties);  // round Item::ObjProperties::ComputeCapacities (item_limits.cpp): the race's Item::ObjProperties[15]
void AfterCapacities(uint32_t properties);
int32_t MoreOut();                           // so many more may be out at once (ItemLimits_ItemsOut)
int Of(uint32_t object);                     // the number of this kind (ItemObjId), -1: as usual

} // namespace ItemOwnLimits
