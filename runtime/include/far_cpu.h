// mkw100: how far away CPU racers are still drawn (hle/far_cpu.cpp).
#pragma once

#include <cstdint>

namespace FarCpu {

// [video] far_cpu_distance: course units from the camera, 0 for no limit (the default). Setting it saves
// it and also changes a race that is running.
uint32_t DrawDistance();
void SetDrawDistance(uint32_t units);

} // namespace FarCpu
