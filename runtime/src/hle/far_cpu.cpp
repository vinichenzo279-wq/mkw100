// mkw100: less per-frame work for CPU racers far from the camera, in races of more than 12.
//
// Two parts, both from the camera distance the game already computes every frame for each kart
// (ClipInfoMgr::Update, 0x80787774: the kart's ClipInfo, Kart::Player +0x6C, holds the squared
// distance to each screen's camera at +0xC + 4 * screen):
//  - sound: Audio::KartActor::Update (0x807076D0), the per-kart engine, road, drift and collision
//    sound logic, runs only for the nearest kKeepSound CPU racers (and every human). The others'
//    held sounds (engine, road) stop by themselves once nobody holds them; one-shot sounds already
//    playing finish. At 128 racers the race sound logic plus the sound thread were about 11% of the
//    game thread.
//  - drawing: a CPU kart's ClipInfo far distance (+0x8, squared; ClipInfo::Init 0x80787C24) is
//    lowered to the configured distance, so the game's own clipping (the same flags that hide karts
//    behind the camera) stops drawing it beyond that. Each kart's own far distance is kept and put
//    back when the limit goes, so the setting can change during a race.
// Neither changes the simulation: a race takes the same course with it on or off.
//
// The same far distance also keeps the renderer's frame buffers from filling up, always on: they do not
// hold a view of every racer on every course (Ghost Valley 2 filled three quarters of them at 4096
// racers), and draws that no longer fit are left out (patches/aurora/0006), whatever they are. So once a
// frame nearly filled one, only the nearest CPU karts are drawn until there is room again.
//
// [video] far_cpu_distance (F10, Graphics, "CPU racer draw distance"): drawing only; 0 no limit, the draw
// distance in course units otherwise. Default 0. MKW100_TEST_FAR_CPU=<distance> overrides it and turns
// the sound part on too, MKW100_TEST_FAR_PARTS=sound / draw limits a test to one part,
// MKW100_TEST_FAR_LOG prints the CPU camera distances every 10 s.

#include "abi_bridge.h"
#include "far_cpu.h"
#include "guest_function_imports.h"
#include "hle/knockout.h"
#include "guest_abi/player_slots.h"
#include "guest_abi/wide_bytes.h"
#include "memory.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "save_state.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#include "aurora_extras.h"

extern "C" uint32_t MKW100_PlayerSlotOffset(uint32_t index);

namespace {

constexpr uint32_t FarCpu_Racedata = 0x809BD728;      // RaceConfig::spInstance
constexpr uint32_t FarCpu_RacerCount = 0x24;          // u8
constexpr uint32_t FarCpu_PlayerType = 0x38;          // per scenario player: 1 CPU
constexpr uint32_t FarCpu_KartManager = 0x809C18F8;   // Kart::Manager*: Kart::Player** at +0x20, u8 count at +0x24
constexpr uint32_t FarCpu_PlayerClip = 0x6C;          // Kart::Player: ClipInfo*
constexpr uint32_t FarCpu_ClipFar = 0x8;              // ClipInfo: squared far distance
constexpr uint32_t FarCpu_ClipDistance = 0xC;         // ClipInfo: squared camera distance, screen 0
constexpr uint32_t FarCpu_ActorLink = 0xDC;           // Audio::KartActor: Kart::Link (accessor at +0)
constexpr uint32_t FarCpu_Racers = PlayerSlots::kMaxPlayers;
constexpr uint32_t FarCpu_KeepSound = 12;

bool FarCpu_InRam(uint32_t a) { return Memory::IsObjectRam(a); }

struct FarCpuConfig {
    bool sound = false, draw = true, log = false;
};

const FarCpuConfig& FarCpu_Settings() {
    static const FarCpuConfig c = [] {
        FarCpuConfig c;
        const char* forced = std::getenv("MKW100_TEST_FAR_CPU");
        const char* parts = std::getenv("MKW100_TEST_FAR_PARTS");
        c.sound = forced && std::atoi(forced) > 0 && (parts == nullptr || std::strstr(parts, "sound") != nullptr);
        c.draw = parts == nullptr || std::strstr(parts, "draw") != nullptr;
        c.log = std::getenv("MKW100_TEST_FAR_LOG") != nullptr;
        return c;
    }();
    return c;
}

// The setting; F10 changes it while the game thread reads it.
std::atomic<uint32_t>& FarCpu_Units() {
    static std::atomic<uint32_t> units{[] {
        const char* forced = std::getenv("MKW100_TEST_FAR_CPU");
        return forced ? uint32_t(std::max(std::atoi(forced), 0)) : RuntimeConfigFile::FarCpuDistance(0);
    }()};
    return units;
}

bool g_farCpuSoundOn[FarCpu_Racers];   // this frame: whether the racer's KartActor runs
uint32_t g_farCpuFrame = 0;

constexpr uint32_t FarCpu_Raceinfo = 0x809BD730;      // Raceinfo*: race frames at +0x20
constexpr float FarCpu_BuffersHigh = 0.85f;           // a frame buffer this full: a tenth fewer karts each frame
constexpr float FarCpu_BuffersLow = 0.7f;             // below: a fiftieth more each frame, up to all
constexpr uint32_t FarCpu_DrawnLeast = 100;

uint32_t g_farCpuDrawn = FarCpu_Racers;   // how many of the nearest CPU karts are drawn
std::vector<float> g_farCpuOwnFar;        // each racer's own far distance, while a limit is on
MKW_SAVE_STATE(g_farCpuSoundOn, g_farCpuFrame, g_farCpuDrawn, g_farCpuOwnFar);

// Once a frame: whether fewer karts than the race's are drawn.
bool FarCpu_DrawLimit(uint32_t count) {
    static uint32_t lastFrame = 0, logged = 0;
    MKW_SAVE_STATE_OWN(lastFrame);
    const uint32_t info = Memory::Read32(FarCpu_Raceinfo);
    const uint32_t frame = FarCpu_InRam(info) ? Memory::Read32(info + 0x20) : 0;
    if (count == 0 || frame < lastFrame) {  // a new race: its karts have the game's far distances
        g_farCpuDrawn = FarCpu_Racers;
        g_farCpuOwnFar.clear();
        logged = 0;
    }
    lastFrame = frame;
    const uint32_t drawn = std::min(g_farCpuDrawn, count);
    const float use = aurora_get_frame_buffer_use();
    if (use > FarCpu_BuffersHigh && drawn > FarCpu_DrawnLeast) {
        g_farCpuDrawn = std::max(drawn - drawn / 10, FarCpu_DrawnLeast);
        if (logged == 0 || g_farCpuDrawn < logged - logged / 5) {
            logged = g_farCpuDrawn;
            RT_LOGF("far-cpu", "frame buffers %.0f%% full at race frame %u: the %u nearest of %u karts are drawn\n", use * 100,
                    frame, g_farCpuDrawn, count);
        }
    } else if (use < FarCpu_BuffersLow && drawn < count) {
        g_farCpuDrawn = drawn + drawn / 50 + 1;
        if (g_farCpuDrawn >= count) {
            logged = 0;
            RT_LOGF("far-cpu", "frame buffers %.0f%% full at race frame %u: all karts are drawn again\n", use * 100, frame);
        }
    }
    return std::min(g_farCpuDrawn, count) < count;
}

// Every CPU kart's far distance: the setting's (units, 0 for none), that of the g_farCpuDrawn nearest
// (limited), or its own back. d2: squared camera distances, negative for no CPU kart; sorted: the CPU
// karts' ones, in any order.
void FarCpu_ApplyDrawLimit(uint32_t players, uint32_t count, const float* d2, float* sorted, uint32_t cpus, uint32_t units, bool limited) {
    constexpr float kNoLimit = std::numeric_limits<float>::max();
    float limit = units ? float(units) * float(units) : kNoLimit;
    if (limited && cpus > g_farCpuDrawn) {
        std::nth_element(sorted, sorted + g_farCpuDrawn - 1, sorted + cpus);
        limit = std::min(limit, sorted[g_farCpuDrawn - 1]);
    }
    g_farCpuOwnFar.resize(count, -1.0f);
    for (uint32_t i = 0; i < count; ++i) {
        if (d2[i] < 0) continue;
        const uint32_t clipFar = Memory::Read32(Memory::Read32(players + 4 * i) + FarCpu_PlayerClip) + FarCpu_ClipFar;
        float& own = g_farCpuOwnFar[i];
        if (own < 0) own = Memory::ReadFloat32(clipFar);
        Memory::WriteFloat32(clipFar, std::min(own, limit));
    }
    if (limit == kNoLimit) g_farCpuOwnFar.clear();
}

}  // namespace

uint32_t FarCpu::DrawDistance() { return FarCpu_Units().load(); }

void FarCpu::SetDrawDistance(uint32_t units) {
    if (FarCpu_Units().exchange(units) != units) RuntimeConfigFile::SetFarCpuDistance(units);
}

// Kart::Manager::Update (0x8058FFE8), once a frame before the karts: which CPU racers keep their
// sound logic, and the far distance of their clipping.
void FarPairs_Frame(uint32_t mgr);  // far_pairs.cpp
bool KartLoops_Update(CpuContext* ctx);  // kart_loops.cpp: the karts on several threads

extern "C" void FarCpu_KartManagerUpdate_8058ffe8(CpuContext* ctx) {
    const FarCpuConfig& c = FarCpu_Settings();
    const uint32_t mgr = ctx->gpr[3];
    const uint32_t rd = Memory::Read32(FarCpu_Racedata);
    FarPairs_Frame(mgr);
    const bool race = FarCpu_InRam(mgr) && FarCpu_InRam(rd) && WideBytes::Read(rd + FarCpu_RacerCount) > 12;
    const uint32_t count = race ? std::min<uint32_t>(WideBytes::Read(mgr + 0x24), FarCpu_Racers) : 0;
    const bool fewer = FarCpu_DrawLimit(count);
    const uint32_t units = c.draw ? FarCpu_Units().load() : 0;
    const bool limits = units > 0 || fewer || !g_farCpuOwnFar.empty();
    if (race && (limits || c.sound || c.log)) {
        const uint32_t players = Memory::Read32(mgr + 0x20);
        float d2[FarCpu_Racers];
        uint32_t cpus = 0;
        float sorted[FarCpu_Racers];
        for (uint32_t i = 0; i < count; ++i) {
            g_farCpuSoundOn[i] = true;
            d2[i] = -1;
            const uint32_t player = Memory::Read32(players + 4 * i);
            const uint32_t clip = FarCpu_InRam(player) ? Memory::Read32(player + FarCpu_PlayerClip) : 0;
            if (!FarCpu_InRam(clip) || Memory::Read32(rd + MKW100_PlayerSlotOffset(i) + FarCpu_PlayerType) != 1) continue;
            d2[i] = Memory::ReadFloat32(clip + FarCpu_ClipDistance);
            sorted[cpus++] = d2[i];
        }
        if (limits) FarCpu_ApplyDrawLimit(players, count, d2, sorted, cpus, units, fewer);
        if (c.sound && cpus > FarCpu_KeepSound) {
            std::nth_element(sorted, sorted + FarCpu_KeepSound - 1, sorted + cpus);
            const float limit = sorted[FarCpu_KeepSound - 1];
            for (uint32_t i = 0; i < count; ++i) g_farCpuSoundOn[i] = d2[i] < 0 || d2[i] <= limit;
        }
        if (c.log && cpus > 0 && ++g_farCpuFrame % 600 == 0) {
            std::sort(sorted, sorted + cpus);
            RT_LOGF("far-cpu", "CPU camera distances: min %.0f p25 %.0f median %.0f p75 %.0f max %.0f (%u CPUs)\n",
                    std::sqrt(sorted[0]), std::sqrt(sorted[cpus / 4]), std::sqrt(sorted[cpus / 2]),
                    std::sqrt(sorted[cpus * 3 / 4]), std::sqrt(sorted[cpus - 1]), cpus);
        }
    } else {
        std::fill(std::begin(g_farCpuSoundOn), std::end(g_farCpuSoundOn), true);
    }
    if (!KartLoops_Update(ctx)) MKW_GUEST_NEXT(8058FFE8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8058FFE8, FarCpu_KartManagerUpdate_8058ffe8, "FarCpu_KartManagerUpdate_8058ffe8");

// Audio::KartActor::Update (this): the racer is Link accessor -> settings +0x10.
extern "C" void FarCpu_KartActorUpdate_807076d0(CpuContext* ctx) {
    if (Knockout::GoneKart(ctx->gpr[3] + FarCpu_ActorLink)) return;
    if (FarCpu_Settings().sound) {
        const uint32_t accessor = Memory::Read32(ctx->gpr[3] + FarCpu_ActorLink);
        const uint32_t settings = FarCpu_InRam(accessor) ? Memory::Read32(accessor) : 0;
        if (FarCpu_InRam(settings)) {
            const uint32_t racer = WideBytes::Read(settings + 0x10);
            if (racer < FarCpu_Racers && !g_farCpuSoundOn[racer]) return;
        }
    }
    MKW_GUEST_NEXT(807076D0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807076D0, FarCpu_KartActorUpdate_807076d0, "FarCpu_KartActorUpdate_807076d0");
