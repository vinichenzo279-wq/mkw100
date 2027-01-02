// mkw100: the loose blocks at the edges of SNES Ghost Valley 2 in races with more than 12 racers.
//
// All 602 blocks are one drivable course part (ObjectsKCL, vtable 0x808D5CE8). A kart or an item that asks it finds the blocks round
// itself in a grid of pointers. A block that is hit falls for 255 steps (+0x170: 0 stands, 1 falls, 2 gone) and stays in the grid: it is
// not drawn any more, but everybody near its place goes on working out its shape, far below the road, and waits for all earlier karts
// (kart_gates.cpp, BlockAround). 1,000 racers, laptop: 43.5 steps a second with the blocks, 55.8 without any. So
//  - a block that is gone also leaves the grid;
//  - [local_vs] loose_blocks (F10, Race, Advanced): offline, in a race of more racers than that the blocks are gone from the start.
// With 12 racers everything is as in the original game.

#include "loose_blocks.h"
#include "abi_bridge.h"
#include "guest_abi/wide_bytes.h"
#include "guest_function_imports.h"
#include "hle/netplay.h"
#include "memory.h"
#include "runtime_log.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace {
constexpr uint32_t kBlocksGrid = 0xB4, kBlocksCells = 122 * 116;             // pointers to blocks or 0
constexpr uint32_t kBlocksCount = 0x10000 - 8748, kBlocksList = kBlocksCount + 4;
constexpr uint32_t kBlocksFallen = 0x10000 - 6120, kBlocksFallenList = kBlocksFallen + 4;  // in the order they began to fall
constexpr uint32_t kBlockState = 0x170, kBlockGone = 2;
constexpr uint32_t kBlocksMost = 1000;                                       // entries of either list at most
constexpr uint32_t kBlocksRaceinfo = 0x809BD730, kBlocksRacedata = 0x809BD728;  // Raceinfo*: stage +0x28, 2 from GO on; Racedata*: racers +0x24

std::atomic<uint32_t> g_keepUpTo{LooseBlocks::kKeepUpTo};

uint32_t CountGone(uint32_t floor) {
    const uint32_t fallen = Memory::Read32(floor + kBlocksFallen);
    uint32_t gone = 0;
    for (uint32_t i = 0; i < fallen && i < kBlocksMost; ++i) gone += Memory::Read32(Memory::Read32(floor + kBlocksFallenList + 4 * i) + kBlockState) == kBlockGone;
    return gone;
}

void EmptyCells(uint32_t floor) {
    for (uint32_t cell = floor + kBlocksGrid; cell < floor + kBlocksGrid + 4 * kBlocksCells; cell += 4) {
        const uint32_t block = Memory::Read32(cell);
        if (block != 0 && Memory::Read32(block + kBlockState) == kBlockGone) Memory::Write32(cell, 0);
    }
}

// Before GO, so a change in the menu counts from the next race and nobody stands on a block that vanishes.
void TakeAllOut(uint32_t floor) {
    const uint32_t info = Memory::Read32(kBlocksRaceinfo), count = Memory::Read32(floor + kBlocksCount);
    if (info == 0 || Memory::Read32(info + 0x28) >= 2 || count == 0 || count > kBlocksMost) return;
    if (Memory::Read32(Memory::Read32(floor + kBlocksList) + kBlockState) == kBlockGone) return;  // done
    for (uint32_t i = 0; i < count; ++i) Memory::Write32(Memory::Read32(floor + kBlocksList + 4 * i) + kBlockState, kBlockGone);
    EmptyCells(floor);
    RT_LOGF("loose-blocks", "%u blocks taken out before the start\n", count);
}
}  // namespace

namespace LooseBlocks {
uint32_t KeepUpTo() { return g_keepUpTo.load(); }
void SetKeepUpTo(uint32_t racers) { g_keepUpTo = racers; }
}  // namespace LooseBlocks

// The blocks' frame: starts those whose time has come and moves the ones that fall.
extern "C" void LooseBlocks_Frame_8080bb28(CpuContext* ctx) {
    static const bool asBefore = std::getenv("MKW100_TEST_GONE_BLOCKS_STAY") != nullptr;
    const uint32_t floor = ctx->gpr[3], racers = WideBytes::Read(Memory::Read32(kBlocksRacedata) + 0x24);
    if (racers <= 12) {
        MKW_GUEST_NEXT(8080BB28)(ctx);
        return;
    }
    if (racers > LooseBlocks::KeepUpTo() && !Netplay::Active()) TakeAllOut(floor);
    const uint32_t before = CountGone(floor);
    MKW_GUEST_NEXT(8080BB28)(ctx);
    if (!asBefore && CountGone(floor) != before) EmptyCells(floor);
}
REGISTER_NATIVE_WRAPPER_AS(0x8080BB28, LooseBlocks_Frame_8080bb28, "LooseBlocks_Frame_8080bb28");
