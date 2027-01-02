// mkw100: how fast the computer racers of a big race drive.
//
// The game gives every computer racer a place to aim for and with it a distance to the computer racer in front (0x80743F1C: 4,500 units
// times a number per place; the table has places up to 13). Who is closer than that brakes, down to 30, 40 or 50 by class; who is farther
// back gets up to 10 on top of the base speed, all of it from 4,800 units on (0x80743FB8). Only 12 of them get such a place, in three
// groups (0x80741A10). Everybody else keeps -1, "3,600 units behind the first one", is never that close, and drove with the full 10 on top
// for the whole race: with 1,000 racers 97 % of them, with 12 about a third for a part of it. Two of the three groups aim for the place
// they are in, and from the 14th on that read whatever lies behind the table.
//
// In three races of 12 (three tracks, 50cc and 150cc; 02.01.2027) the quarter in front drove 2 below its base speed on average, the next
// ones 5 and 7, the last one 10; each one changed between slower and faster all the time. A race of more than 12 computer racers does the
// same without the distances, which mean nothing in a field that is longer than a lap: more and more below the base speed towards the
// back, and a slow wave for each racer, so that they pass each other. Who is far behind for a field of this size brakes less, and then
// catches up, as in the original: otherwise the last ones lose ground for the whole race. The first computer racer drives its base speed
// as before, and the two extras for a human who leads (0x80742944, 0x807434D0) come on top as before.
//
// With 12 computer racers or fewer the game's function runs unchanged. Online the game has no such places at all (0x807397BC).
//
// All of that is Hard and below. Very Hard and Impossible (ai_impossible.cpp; the user's choice, 02.01.2027) do not look at places: every
// racer drives the speed of its difficulty, give or take the wave, with any number of racers. The game's brakes and its two extras for a human
// who leads are worked out as before and then not used (AIPace_Drive_80743fb8). One of them (0x807434D0) held the first three computer
// racers at the human's own speed for about a minute, which made Impossible easier than it should be.
//
// Impossible has a rubber band on top: who is behind the best human drives faster, all of kImpossibleCatchUp from 12,000 units (about two
// and a half seconds) on, and the game's highest speed for karts goes up by as much, because at +80 everybody is at that already.

#include "ai_pace.h"

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "guest_abi/wide_bytes.h"
#include "memory.h"
#include "save_state.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr uint32_t kPaceManager = 0x809C2BE8;   // AI::Manager*, the places of all (ai_rank.cpp) at +0x84
constexpr uint32_t kPaceRaceinfo = 0x809BD730;  // Raceinfo*, steps since the race was set up at +0x20
constexpr uint32_t kPaceGameRacers = 12;
constexpr float kPaceRoom = 4800.0f;            // units too close or too far for all of the brake or of the extra speed

// The distance from the first to the last one of a field that is as long as it should be: about 55,000 units with 12 racers at the end of a
// race, more with a field that needs more road.
constexpr float kPaceField = 55000.0f, kPaceRoadEach = 115.0f;
constexpr float kPaceCatchUp = 10.0f;

// In the game's speed: a kart's top speed is about 65 to 85. What the racers right behind the first one get on top of their base speed, how
// much less the last one gets, and how far the wave goes up and down.
struct PaceShape { float front = 0.0f, back = 13.0f, wave = 6.0f; bool game = false; };

// MKW100_TEST_CPU_PACE: "game" for the rules of 1.3.1 (up to 255 racers the same races), or "front,back,wave" to try other numbers.
const PaceShape& Shape() {
    static const PaceShape shape = [] {
        PaceShape s;
        if (const char* text = std::getenv("MKW100_TEST_CPU_PACE")) s.game = std::sscanf(text, "%f,%f,%f", &s.front, &s.back, &s.wave) != 3;
        return s;
    }();
    return shape;
}

// From -1 to 1 and back in 30 to 50 seconds, for each racer at another time. Racer and step only: the same in every run.
float Wave(uint32_t racer, uint32_t step) {
    const uint32_t length = 1800 + racer * 373 % 1200;
    const uint32_t at = (step + racer * 1009) % length;
    const float turn = 4.0f * float(at) / float(length);
    return turn < 2.0f ? turn - 1.0f : 3.0f - turn;
}

// How far behind the best human the rubber band of Impossible starts, and where it pulls with all it has.
constexpr float kPaceBandFrom = 1000.0f, kPaceBandAll = 12000.0f;
constexpr uint32_t kPaceTop = 0x808B59F4;  // f32, the highest speed of a kart: 120, more with 200cc (cc200.cpp)
constexpr float kPaceTopMost = 200.0f;     // the game's own for 200cc

struct PaceBand {
    int tier = 0;       // 1 Very Hard, 2 Impossible
    float most = 0.0f;  // the extra speed of who is far behind
    float human = 0.0f; // how far the best human still racing has come, in units
};
PaceBand g_paceBand;  // written by AI::Manager's turn, only read while the karts drive
MKW_SAVE_STATE(g_paceBand);

} // namespace

void AIPace::NewRace() { g_paceBand = {}; }

void AIPace::Note(bool human, float at) {
    // For tests: another number, and everybody far behind.
    static const char* const tuned = std::getenv("MKW100_TEST_CPU_CATCHUP");
    static const bool everybody = std::getenv("MKW100_TEST_CPU_ALL_BEHIND") != nullptr;
    PaceBand band;
    band.tier = Shape().game ? 0 : Tier();
    if (band.tier >= 2 && human) band.most = tuned ? float(std::atof(tuned)) : kImpossibleCatchUp, band.human = everybody ? 1.0e9f : at;
    g_paceBand = band;
}

// The speed a computer racer wants (0x80743DF4 calls it in every step, on several threads): reads g_paceBand and this racer, writes this one.
extern "C" void AIPace_Drive_80743fb8(CpuContext* ctx) {
    const uint32_t self = ctx->gpr[3];
    MKW_GUEST_NEXT(80743FB8)(ctx);  // also uses up the extras of this step and counts the first lap's bonus down
    const PaceBand& band = g_paceBand;
    const uint32_t info = Memory::Read32(kPaceRaceinfo);
    if (band.tier == 0 || info == 0) return;
    const uint32_t rank = Memory::Read32(self + 0x14);
    const uint32_t pointers = Memory::Read32(Memory::Read32(Memory::Read32(self + 4)));
    const uint32_t movement = Memory::Read32(pointers + 0x28), kart = Memory::Read32(pointers + 4), state = Memory::Read32(kart + 0xC);
    const float behind = band.human - Memory::ReadFloat32(rank + 0x20);
    // Less of it the more the kart steers (its stick, -1 to 1), none from two thirds on: at full pull through the bends too, they fell off
    // Ghost Valley 2 so often that they were slower than with a quarter of it.
    const float straight = std::max(1.0f - 1.5f * std::fabs(Memory::ReadFloat32(kart + 0x88)), 0.0f);
    const float pull = band.most * std::clamp((behind - kPaceBandFrom) / (kPaceBandAll - kPaceBandFrom), 0.0f, 1.0f) * straight;
    const float wave = Shape().wave * Wave(AIPace::RacerOf(rank), Memory::Read32(info + 0x20));
    float want = Memory::ReadFloat32(self + 0x28) + wave + pull;
    if (state & 0x10000000) want *= 0.8f;  // as the game does
    Memory::WriteFloat32(movement + 0x1C, want);
    // Its own highest speed. A Bullet Bill (bit 27) has another one.
    if (band.tier >= 2 && !(state & 0x08000000)) {
        const float top = Memory::ReadFloat32(kPaceTop);
        Memory::WriteFloat32(movement + 0x2C, std::max(top, std::min(top + std::max(wave, 0.0f) + pull, kPaceTopMost)));
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80743FB8, AIPace_Drive_80743fb8, "AIPace_Drive_80743fb8");

uint32_t AIPace::RacerOf(uint32_t rank) {  // as 0x8073F4D4 and 0x80590A5C
    return WideBytes::Read(Memory::Read32(Memory::Read32(Memory::Read32(Memory::Read32(rank + 4)))) + 0x10);
}

bool AIPace_GameRule() { return Shape().game; }  // ai_rank.cpp

// The distance (f1) this computer racer should have to the first one. Called once a step for each of them, on several threads: it only
// reads, and only what AI::Manager wrote before the karts' turn.
extern "C" void AIPace_WantedGap_80743f1c(CpuContext* ctx) {
    const uint32_t manager = Memory::Read32(kPaceManager);
    const uint32_t places = manager == 0 ? 0 : Memory::Read32(manager + 0x84);
    const uint32_t racers = places == 0 ? 0 : Memory::Read32(places + 0x178);
    const PaceShape& shape = Shape();
    const uint32_t info = Memory::Read32(kPaceRaceinfo);
    if (racers <= kPaceGameRacers || racers > 0xFFFF || shape.game || info == 0) {
        MKW_GUEST_NEXT(80743F1C)(ctx);
        return;
    }
    const uint32_t rank = Memory::Read32(ctx->gpr[3] + 0x14);
    const uint32_t place = Memory::Read32(rank + 0x14);  // among the computer racers, from 1
    const uint32_t racer = AIPace::RacerOf(rank);
    const float behind = place <= 1 ? 0.0f : place >= racers ? 1.0f : float(place - 1) / float(racers - 1);
    const float gap = Memory::ReadFloat32(rank + 0x24);
    const float away = gap / std::max(kPaceField, kPaceRoadEach * float(racers));  // 1: a field's length behind the first one
    const float want = shape.front - shape.back * behind * (1.0f - std::clamp(away, 0.0f, 1.0f)) +
                       kPaceCatchUp * std::clamp(away - 1.0f, 0.0f, 1.0f) + shape.wave * Wave(racer, Memory::Read32(info + 0x20));
    // The caller takes the racer's own distance off again. Then +4,800 is the whole brake, down to the class's slow speed, and -4,800 all
    // of the extra speed: as much of either as `want` needs.
    const uint32_t self = ctx->gpr[3];
    const float base = Memory::ReadFloat32(self + 0x28) + Memory::ReadFloat32(self + 0xC) + Memory::ReadFloat32(self + 0x10);
    const float most = want < 0.0f ? base - Memory::ReadFloat32(Memory::Read32(self + 8) + 8) : Memory::ReadFloat32(self + 0x1C);
    const float share = most > 0.0f ? std::clamp(-want / most, -1.0f, 1.0f) : 0.0f;
    ctx->fpr[1].d = double(gap + kPaceRoom * share);
}
MKW_NATIVE_KEEPS_FPRS(AIPace_WantedGap_80743f1c);
REGISTER_NATIVE_WRAPPER_AS(0x80743F1C, AIPace_WantedGap_80743f1c, "AIPace_WantedGap_80743f1c");
