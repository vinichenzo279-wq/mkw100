// mkw100: how many places a Bullet Bill gains, and how long it lasts at most.
//
// Kart::Killer::Activate (0x8059B7B8) sets the place it runs to (Killer +0x14): the racer's place less an entry of a 12-entry s16 table
// by kart count (0x80891FB0: 1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, about half the field), which it copies to its stack frame and indexes
// with the kart count less 1. Past 12 karts that reads the stack behind the copy: whatever earlier code left there. Online a watcher's
// Bullet Bills ran to other places than the racers' by that (docs/mkw100/netplay.md, rep-1b-b); offline it was an accident how far they
// went. Past 12 karts the entry continues the table, half the field, or as much of it as F10 says (Chaos::kBulletPlaces). Online every
// game has the same: half.
//
// Kart::Killer::UpdateDuration (0x8059CC60) ends it at that place or better from frame 180 on, and at frame 480 in any case. In a field of
// hundreds the 480 frames come long before half the field, so F10 has the longest time too (Chaos::kBulletSeconds): the s16 at 0x808B6828,
// which nothing else reads.

#include "hle/bullet_bill.h"

#include "abi_bridge.h"
#include "guest_abi/wide_bytes.h"
#include "guest_function_imports.h"
#include "hle/chaos.h"
#include "kart_workers.h"
#include "memory.h"
#include "runtime_log.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace {

constexpr uint32_t kBulletKartManager = 0x809C18F8, kBulletRaceinfo = 0x809BD730;  // Kart::Manager*, Raceinfo*
constexpr uint32_t kBulletLongest = 0x808B6828;  // s16: frames after which it ends in any case, 480
constexpr uint32_t kBulletGameKarts = 12;

// MKW100_TEST_BULLETS=1: a log line when one starts and when it ends.
bool BulletLog() {
    static const bool on = std::getenv("MKW100_TEST_BULLETS") != nullptr;
    return on;
}

// The RaceinfoPlayer of this Bullet Bill's kart, 0 outside a race.
uint32_t BulletPlayer(uint32_t killer, uint32_t& racer) {
    const uint32_t raceinfo = Memory::Read32(kBulletRaceinfo), parts = Memory::IsObjectRam(killer) ? Memory::Read32(killer) : 0;
    const uint32_t settings = Memory::IsObjectRam(parts) ? Memory::Read32(parts) : 0;
    const uint32_t players = Memory::IsObjectRam(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    if (!Memory::IsObjectRam(settings) || !Memory::IsObjectRam(players)) return 0;
    racer = WideBytes::Read(settings + 0x10);
    const uint32_t player = Memory::Read32(players + 4 * racer);
    return Memory::IsObjectRam(player) ? player : 0;
}

} // namespace

void BulletBill::NewRace() {
    static uint32_t usual = 0;  // what the game, or the mod, has there
    const int seconds = Chaos::Value(Chaos::kBulletSeconds), normal = Chaos::kEntries[Chaos::kBulletSeconds].normal;
    if (usual == 0 && seconds == normal) return;
    if (usual == 0) usual = Memory::Read16(kBulletLongest);
    Memory::Write16(kBulletLongest, uint16_t(seconds == normal ? usual : uint32_t(seconds) * 60));
}

extern "C" void BulletBill_Start_8059b7b8(CpuContext* ctx) {
    const uint32_t killer = ctx->gpr[3];
    KartWorkers::WaitForEarlier();  // the item choice asks every kart for its Bullet Bill
    MKW_GUEST_NEXT(8059B7B8)(ctx);
    const uint32_t manager = Memory::Read32(kBulletKartManager);
    if (!Memory::IsObjectRam(manager)) return;
    const uint32_t karts = WideBytes::Read(manager + 0x24);
    const int share = Chaos::Value(Chaos::kBulletPlaces);
    uint32_t racer = 0;
    const uint32_t player = BulletPlayer(killer, racer);
    if (player == 0 || karts == 0) return;
    const int32_t place = int32_t(WideBytes::Read(player + 0x20)), game = int16_t(Memory::Read16(killer + 0x14));
    if (karts > kBulletGameKarts || share != Chaos::kEntries[Chaos::kBulletPlaces].normal) {
        Memory::Write16(killer + 0x14, uint16_t(std::max<int32_t>(1, place - std::max<int32_t>(1, int32_t(karts - 1) * share / 100))));
    }
    if (BulletLog()) {
        RT_LOGF("bullet", "frame %u: racer %u from place %d to %d (the game's own read: %d)\n", Memory::Read32(Memory::Read32(kBulletRaceinfo) + 0x20), racer,
                place, int16_t(Memory::Read16(killer + 0x14)), game);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8059B7B8, BulletBill_Start_8059b7b8, "BulletBill_Start_8059b7b8");

void BulletBill::Ends(uint32_t killer) {
    uint32_t racer = 0;
    if (!BulletLog()) return;
    if (const uint32_t player = BulletPlayer(killer, racer)) {
        RT_LOGF("bullet", "frame %u: racer %u ends in place %u\n", Memory::Read32(Memory::Read32(kBulletRaceinfo) + 0x20), racer, WideBytes::Read(player + 0x20));
    }
}
