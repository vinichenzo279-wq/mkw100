#pragma once
#include <cstdint>
namespace LooseBlocks {
// [local_vs] loose_blocks: offline races of up to this many racers have SNES Ghost Valley 2's loose blocks. The default is here only.
inline constexpr uint32_t kKeepUpTo = 10240;
uint32_t KeepUpTo();
void SetKeepUpTo(uint32_t racers);
}  // namespace LooseBlocks
