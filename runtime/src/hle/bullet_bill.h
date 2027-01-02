#pragma once
#include <cstdint>
// The Bullet Bill's places and its longest time (bullet_bill.cpp).
namespace BulletBill {
void NewRace();              // chaos.cpp, once the settings of the race are known
void Ends(uint32_t killer);  // kart_gates.cpp
}  // namespace BulletBill
