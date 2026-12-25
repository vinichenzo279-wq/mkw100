// mkw100: no kart-vs-kart collision between two karts both far from every camera.
//
// MKW100_TEST_FAR_PAIRS=<distance>: Kart::Collision::CheckKartCollision (0x8056F7F0, through
// teams.cpp's wrapper) is skipped for a pair when both karts are farther than <distance> from every
// screen's camera (ClipInfo per-screen squared distance, Player +0x6C, +0xC + 4 * screen), in races
// of more than 12. Everything else (driving, the course, items, AI) stays simulated, so far karts
// only lose bumping each other. A kart in a star, a mega mushroom or a Bullet Bill never counts as
// far: this check is also what makes those hit, and far CPUs' stars did not (r1k-star-w45). Kart-vs-kart is the one cost that grows with the square of the racer
// count (fps-limits.md), and at large counts most pairs are far from the camera.
//
// On by default (distance 3000) in races of more than 255, where it saves 8-10% of the game
// thread at 1024 (nothing measurable at 512). MKW100_TEST_FAR_PAIRS=0 turns it off; any other value sets the distance and
// applies past 12. Never online: each PC's camera differs, so lockstep peers would skip
// different pairs and desync.
//
// The search for the karts near a kart (entity_manager.cpp, FarPairs_Units) leaves those pairs out itself. Skipping them one by
// one in the wrapper cost more than everything else in a crowd: of the 14.7 million pairs a frame of 10240 racers in one heap, 98%
// were far from the camera, and they took 5 of the 5.5 seconds of that frame (23.12.2026).
//
// Near the camera, karts in a crowd pass through each other too. Far karts drive through each other, so they reach the camera in
// any number and on top of each other. Solid at once there, they threw each other into the air and piled up round the player, who
// stayed in it: 10240 racers on Rainbow Road, up to 950 karts within 3000 units, no way forward in 40 seconds (23.12.2026).
//
// A kart passes through others while it is in a crowd: kMany others are within kClose of it, or it is that close to a kart with so
// many (so that the edge of a crowd is no wall either). In races of 512 a kart has 0 to 2 others that close, 6 or more in the thick of
// a start; in the jam above 5 to 14 (Tests: MKW100_TEST_POSITIONS). It turns solid again once at most kFew are that close and none
// is within kRoom, where karts would be inside each other. A kart that comes near the camera, or has stood for a second (the player's
// too: then until it has driven for two seconds), is treated the same. Karts push each other from about 200 units on. Two karts pass
// through each other only if both are like that; everybody else is solid. The F10 setting "Karts in a jam drive through each other" ([local_vs] crowd_through, on by
// default) and MKW100_TEST_CROWD=0 turn this off. Only where far pairs
// are skipped: past 255, offline.

#include "abi_bridge.h"
#include "guest_abi/array_overflow.h"
#include "guest_abi/player_slots.h"
#include "guest_abi/wide_bytes.h"
#include "local_vs.h"
#include "memory.h"
#include "netplay.h"
#include "hle/knockout.h"
#include "hle/race_studio.h"
#include "runtime_log.h"
#include "save_state.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace {

bool Pair_InRam(uint32_t a) { return Memory::IsObjectRam(a); }

// Distance for a race of `racers`; 0: off.
float Pair_Distance(uint32_t racers) {
    static const char* const v = std::getenv("MKW100_TEST_FAR_PAIRS");
    if (Netplay::Active()) return 0.0f;
    if (RaceStudio::NoBumps()) return 1.0f;  // everybody is farther away than that
    if (v) return racers > 12 ? float(std::atof(v)) : 0.0f;
    return racers > 255 ? 3000.0f : 0.0f;
}

// 1 for a kart that passes through others (far from every camera, or in a crowd), by its unit in the EntityManager's pool
// (entity_manager.cpp), which its pointers have at +0x4C.
std::vector<uint8_t> g_farUnits(65536);
std::vector<uint32_t> g_farSet;  // the units set in it
MKW_SAVE_STATE(g_farUnits, g_farSet);
std::atomic<uint64_t> g_pairCalls{0}, g_pairSkipped{0}, g_pairLeftOut{0};  // karts may run on several threads

constexpr float kStands = 5.0f;        // slower than this a kart stands
constexpr uint8_t kStuckAfter = 60;    // frames it has stood
constexpr uint8_t kFreeAfter = 120;    // frames it has to drive then
constexpr float kRoom = 120.0f;        // karts on the start grid are 150 or more apart, karts inside each other less than 100
constexpr float kClose = 250.0f;
constexpr uint32_t kMany = 6;          // others within kClose: a crowd
constexpr uint32_t kFew = 2;           // no crowd any more

struct CrowdKart {
    uint8_t stood = 0;     // frames in a row, up to kStuckAfter
    uint8_t toDrive = 0;   // frames left to drive after having been stuck
    bool through = false;  // passes through others like it
};
struct NearKart {
    uint32_t kart, unit;
    float x, y, z;
    bool hits;             // Pair_Hits
    uint32_t others = 0;   // within kClose
    bool room = true;      // none within kRoom
    bool edge = false;     // within kClose of a kart in a crowd
};
std::vector<CrowdKart> g_crowd;  // by kart
std::vector<NearKart> g_near;    // this frame's karts near a camera
uint32_t g_crowdNow = 0;
MKW_SAVE_STATE(g_crowd, g_near, g_crowdNow);

// From GO on (before it everybody stands), once a frame for a kart: true while it is stuck.
bool Crowd_Stuck(CrowdKart& c, uint32_t pointers) {
    const uint32_t movement = Memory::Read32(pointers + 0x28);
    if (!Pair_InRam(movement)) return false;
    if (std::abs(Memory::ReadFloat32(movement + 0x20)) < kStands) {
        if (c.stood < kStuckAfter) ++c.stood;
        if (c.stood == kStuckAfter) c.toDrive = kFreeAfter;
    } else {
        c.stood = 0;
        if (c.toDrive > 0) --c.toDrive;
    }
    return c.toDrive > 0;
}

// Counts the karts close to each kart in g_near (sorted by x for it).
void Crowd_Count() {
    std::sort(g_near.begin(), g_near.end(), [](const NearKart& a, const NearKart& b) { return a.x < b.x; });
    const auto pairs = [](auto&& visit) {
        for (size_t i = 0; i < g_near.size(); ++i) {
            NearKart& a = g_near[i];
            for (size_t k = i + 1; k < g_near.size() && g_near[k].x - a.x < kClose; ++k) {
                NearKart& b = g_near[k];
                const float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z, d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < kClose * kClose) visit(a, b, d2);
            }
        }
    };
    pairs([](NearKart& a, NearKart& b, float d2) {
        ++a.others; ++b.others;
        if (d2 < kRoom * kRoom) a.room = b.room = false;
    });
    pairs([](NearKart& a, NearKart& b, float) {
        if (a.others >= kMany) b.edge = true;
        if (b.others >= kMany) a.edge = true;
    });
}

uint32_t Pair_Unit(uint32_t pointers) {
    const uint32_t unit = (Memory::Read32(pointers + 0x4C) - ArrayOverflow::kEntityUnits) / 0x20;
    return std::min<uint32_t>(unit, 65535);  // no kart has the last one
}

// In a star (state +8), a mega mushroom or a Bullet Bill (+0xC), as CheckKartCollision reads them.
bool Pair_Hits(uint32_t pointers) {
    if (!Pair_InRam(pointers)) return false;
    const uint32_t state = Memory::Read32(pointers + 4);
    if (!Pair_InRam(state)) return false;
    return (Memory::Read32(state + 8) & 0x80000000u) != 0 || (Memory::Read32(state + 0xC) & 0x08008000u) != 0;
}

}  // namespace

void FarPairs_Reset() {
    for (const uint32_t unit : g_farSet) g_farUnits[unit] = 0;
    g_farSet.clear();
}

// For a new EntityManager, whose units start over.
void FarPairs_NewRace() {
    FarPairs_Reset();
    g_crowd.assign(PlayerSlots::kMaxPlayers, CrowdKart{});
}

// From far_cpu.cpp's Kart::Manager::Update wrapper, before the karts update.
void FarPairs_Frame(uint32_t mgr) {
    FarPairs_Reset();
    if (!Pair_InRam(mgr)) return;
    const uint32_t rd = Memory::Read32(0x809BD728);
    if (!Pair_InRam(rd)) return;
    const float D = Pair_Distance(WideBytes::Read(rd + 0x24));
    if (D <= 0) return;
    const uint32_t players = Memory::Read32(mgr + 0x20);
    const uint32_t count = WideBytes::Read(mgr + 0x24);
    const uint32_t screens = std::clamp<uint32_t>(LocalVs::LocalPlayers(), 1, 4);
    static const bool crowdOff = [] { const char* v = std::getenv("MKW100_TEST_CROWD"); return v && v[0] == '0'; }();
    const bool crowd = !crowdOff && LocalVs::CrowdThrough() && !g_crowd.empty();
    const uint32_t raceinfo = Memory::Read32(0x809BD730);
    const bool racing = Pair_InRam(raceinfo) && Memory::Read32(raceinfo + 0x28) >= 2;
    const auto passThrough = [](uint32_t unit) {
        g_farSet.push_back(unit);
        g_farUnits[unit] = 1;
    };
    g_near.clear();
    g_crowdNow = 0;
    // How far the karts are, for choosing <distance>: counts past 3000 / 6000 / 10000 / 20000.
    static uint32_t frame = 0;
    MKW_SAVE_STATE_OWN(frame);
    uint32_t past[4] = {}, seen = 0;
    const float marks[4] = {3000, 6000, 10000, 20000};
    for (uint32_t i = 0; i < std::min<uint32_t>(count, PlayerSlots::kMaxPlayers); ++i) {
        const uint32_t player = Memory::Read32(players + 4 * i);
        if (!Pair_InRam(player)) continue;
        const uint32_t clip = Memory::Read32(player + 0x6C);
        if (!Pair_InRam(clip)) continue;
        float d2 = 1e30f;
        for (uint32_t s = 0; s < screens; ++s) d2 = std::min(d2, Memory::ReadFloat32(clip + 0xC + 4 * s));
        ++seen;
        for (int k = 0; k < 4; ++k) past[k] += d2 > marks[k] * marks[k];
        const uint32_t pointers = Memory::Read32(player);
        if (!Pair_InRam(pointers)) continue;
        const uint32_t unit = Pair_Unit(pointers);
        if (unit == 65535) continue;
        if (Knockout::Gone(i)) { passThrough(unit); continue; }
        const bool hits = Pair_Hits(pointers), away = d2 > D * D;
        if (away && !hits) passThrough(unit);
        if (!crowd) continue;
        CrowdKart& c = g_crowd[i];
        if ((racing && Crowd_Stuck(c, pointers)) || away) c.through = true;
        if (d2 > (D + 200) * (D + 200)) continue;
        const uint32_t position = Memory::Read32(Memory::Read32(pointers + 0x4C));
        if (!Pair_InRam(position)) continue;
        g_near.push_back({i, away ? 65535 : unit, Memory::ReadFloat32(position), Memory::ReadFloat32(position + 4),
                          Memory::ReadFloat32(position + 8), hits});
    }
    if (crowd) Crowd_Count();
    for (const NearKart& k : g_near) {
        CrowdKart& c = g_crowd[k.kart];
        if (k.unit == 65535) continue;  // away: done above
        const bool packed = k.edge || k.others >= kMany;
        if (racing && packed) c.through = true;
        if (!c.through) continue;
        if (c.toDrive == 0 && !packed && k.room && k.others <= kFew) { c.through = false; continue; }
        ++g_crowdNow;
        if (!k.hits) passThrough(k.unit);
    }
    if (++frame % 600 == 0) {
        RT_LOGF("far-pairs", "karts %u, far %zu; past 3000/6000/10000/20000: %u/%u/%u/%u; pair checks %llu, skipped %llu (%.1f%%); %llu left out of the search; %u of %zu near ones in a crowd\n",
                seen, g_farSet.size(), past[0], past[1], past[2], past[3], (unsigned long long)g_pairCalls,
                (unsigned long long)g_pairSkipped, g_pairCalls ? 100.0 * double(g_pairSkipped) / double(g_pairCalls) : 0.0,
                (unsigned long long)g_pairLeftOut, g_crowdNow, g_near.size());
    }
}

// For the search from a kart's unit: 1 by unit number for the karts that pass through others, null if this kart is not one (it
// gets all of them then).
const uint8_t* FarPairs_Units(uint32_t unit) { return unit < g_farUnits.size() && g_farUnits[unit] ? g_farUnits.data() : nullptr; }

void FarPairs_LeftOut(uint32_t pairs) { g_pairLeftOut.fetch_add(pairs, std::memory_order_relaxed); }

// From teams.cpp's CheckKartCollision wrapper: r3 Kart::Collision (own kart pointers +4), r4 the
// other kart (its pointers +0). True: skip the check.
bool FarPairs_Skip(uint32_t collision, uint32_t other) {
    if (Pair_InRam(other) && Knockout::GoneKart(other)) return true;
    if (g_farSet.empty()) return false;
    g_pairCalls.fetch_add(1, std::memory_order_relaxed);
    if (!Pair_InRam(collision) || !Pair_InRam(other)) return false;
    const uint32_t own = Memory::Read32(collision + 4), its = Memory::Read32(other);
    const bool skip = Pair_InRam(own) && Pair_InRam(its) && g_farUnits[Pair_Unit(own)] && g_farUnits[Pair_Unit(its)];
    if (skip) g_pairSkipped.fetch_add(1, std::memory_order_relaxed);
    return skip;
}
