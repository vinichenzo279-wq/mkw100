// mkw100: the AI rank manager's re-ranking (0x80742584 CPUs, 0x807426E4 real players) for races
// of more than 12.
//
// AIRankManager (class ai_rank, runtime/include/guest_abi/array_overflow.h) holds {AI*, AI*}[12]
// for the CPUs at +0xE8 (count +0x178) and {AI*, AI*}[4] for the real players at +0x148 (count
// +0x17C). Each function buckets its AIs by rank (AI +0x14, 1-based) into a stack
// `AI* byRank[12]`, then walks the 12 buckets (unrolled 2 x 6) and lists the AIs found in rank
// order in the elements' second word; the CPU version also renumbers their ranks 1..n. A rank of
// 13+ lands on the caller's saved registers (24 CPUs: AI::Manager::Update's `this` became an AI
// pointer, then a call through 0).
//
// While every count and rank fits 12 the game's functions run unchanged; otherwise these do the
// same with buckets for every possible rank, CPU elements 12+ in the class's shadow windows.

#include "ai_pace.h"
#include "guest_abi/array_overflow.h"
#include "netplay.h"

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "local_vs.h"

#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>

namespace {

constexpr uint32_t kAiRankClass = 2;
constexpr uint32_t kRankArray = 0xE8;     // {AI* ai; AI* byRank;}[12]
constexpr uint32_t kRankStride = 8;
constexpr uint32_t kRankCpuCount = 0x178;
constexpr uint32_t kRealArray = 0x148;    // {AI* ai; AI* byRank;}[4]
constexpr uint32_t kRankRealCount = 0x17C;
constexpr uint32_t kRealSlots = 4;
constexpr uint32_t kAiRank = 0x14;        // s32, 1-based

uint32_t RankElement(const ArrayOverflow::ArrayClass& c, uint32_t self, uint32_t index) {
    if (index < ArrayOverflow::kInlineSlots) {
        return self + kRankArray + index * kRankStride;
    }
    return ArrayOverflow::Window(c, index) + kRankArray;
}

// The AIs of one list bucketed by rank, in rank order; false when the game's own 12 buckets would
// do (every count and rank within 12), so the caller runs the game's function.
using Ranked = std::array<uint32_t, ArrayOverflow::kMaxPlayers>;
template <typename Element>
bool Bucket(uint32_t count, Element element, Ranked& byRank) {
    bool fits = count <= ArrayOverflow::kInlineSlots;
    for (uint32_t i = 0; i < count && i < byRank.size(); ++i) {
        const uint32_t ai = Memory::Read32(element(i));
        const int32_t rank = static_cast<int32_t>(Memory::Read32(ai + kAiRank));
        fits = fits && rank <= static_cast<int32_t>(ArrayOverflow::kInlineSlots);
        // The game skips negative ranks; rank 0 would write byRank[-1] (never seen), skip it too.
        if (rank >= 1 && rank <= static_cast<int32_t>(byRank.size())) {
            byRank[rank - 1] = ai;
        }
    }
    return !fits;
}

} // namespace

bool AIPace_GameRule();  // ai_pace.cpp, for tests

// What 0x80741660 does after it has put everybody in order. The extra speed for a human who leads (0x80742944, 0x807434D0) is used up in
// every step, and the phases of a race (+0x34) count steps: left out with the order, the first worked in one step of four and a
// phase lasted four times as long.
static void AIRankRestOfStep(CpuContext* ctx, uint32_t self) {
    const uint32_t r3 = ctx->gpr[3];
    ctx->gpr[3] = self;
    MKW_GUEST_FUNC(80742944)(ctx);
    ctx->gpr[3] = self;
    InvokeIndirectCpu(Memory::Read32(Memory::Read32(self + 0x34) + 0xC), ctx);
    const uint32_t chase = Memory::Read32(self + 0x190);  // computer racers go for a human in front: 1 on, 2 fading out; how much at +4
    const uint32_t state = Memory::Read32(chase);
    if (state == 1 || state == 2) {
        float much = state == 1 ? 1.0f : Memory::ReadFloat32(chase + 4) - Memory::ReadFloat32(0x808A2920);
        if (much < 0.0f) {
            much = 0.0f;
            Memory::Write32(chase, 0);
        }
        Memory::WriteFloat32(chase + 4, much);
        ctx->fpr[1].d = double(much);
        MKW_GUEST_FUNC(807434D0)(ctx);
    }
    Memory::Write32(self + 0x180, Memory::Read32(self + 0x180) + 1);
    ctx->gpr[3] = r3;
}

// For the rubber band of Impossible (ai_pace.cpp): how far the best human still racing has come. In split screen that is the best of them,
// online too: there the people of the other games stand among the computer racers.
static void AIRankBestHuman(uint32_t self) {
    const uint32_t info = Memory::Read32(0x809BD730), players = info ? Memory::Read32(info + 0xC) : 0;
    if (!players) return;
    bool any = false;
    float best = 0.0f;
    const auto look = [&](uint32_t rank) {
        if (Memory::Read32(Memory::Read32(players + 4 * AIPace::RacerOf(rank)) + 0x38) & 2) return;  // finished, or knocked out
        const float at = Memory::ReadFloat32(rank + 0x20);
        best = any ? std::max(best, at) : at;
        any = true;
    };
    const uint32_t cpus = Memory::Read32(self + kRankCpuCount);
    const ArrayOverflow::ArrayClass& c = ArrayOverflow::Class(kAiRankClass);
    for (uint32_t i = 0; i < std::min(Memory::Read32(self + kRankRealCount), kRealSlots); ++i) look(Memory::Read32(self + kRealArray + i * kRankStride));
    for (uint32_t i = 0; Netplay::Active() && i < cpus; ++i) {
        const uint32_t rank = Memory::Read32(RankElement(c, self, i));
        if (Netplay::IsRemoteHuman(AIPace::RacerOf(rank))) look(rank);
    }
    AIPace::Note(any, best);
    // MKW100_TEST_CPU_PACE_LOG=<n>: every n steps, what speed the computer racers wanted in the last step, and their highest.
    static const uint32_t log = [] { const char* t = std::getenv("MKW100_TEST_CPU_PACE_LOG"); return t ? uint32_t(std::max(1, std::atoi(t))) : 0u; }();
    const uint32_t step = Memory::Read32(info + 0x20);
    if (log == 0 || step == 0 || step % log != 0 || cpus == 0 || cpus > ArrayOverflow::kMaxPlayers) return;
    struct Part { uint32_t racers = 0; float least = 1e9f, most = -1e9f, sum = 0, top = 0; };
    std::array<Part, 2> parts{};  // ahead of the best human (or all, without one), behind
    for (uint32_t i = 0; i < cpus; ++i) {
        const uint32_t rank = Memory::Read32(RankElement(c, self, i));
        const uint32_t movement = Memory::Read32(Memory::Read32(Memory::Read32(Memory::Read32(rank + 4))) + 0x28);
        Part& part = parts[any && Memory::ReadFloat32(rank + 0x20) < best ? 1 : 0];
        const float want = Memory::ReadFloat32(movement + 0x1C);
        ++part.racers;
        part.least = std::min(part.least, want), part.most = std::max(part.most, want), part.sum += want;
        part.top = std::max(part.top, Memory::ReadFloat32(movement + 0x2C));
    }
    for (size_t k = 0; k < parts.size(); ++k) {
        const Part& p = parts[k];
        if (p.racers) RT_LOGF("ai", "step %u, tier %d, %u computer racers %s: want %.1f to %.1f, mean %.1f, highest speed up to %.1f\n", step, AIPace::Tier(), p.racers,
                              k ? "behind the best human" : any ? "ahead of the best human" : "without a human", p.least, p.most, p.sum / float(p.racers), p.top);
    }
}

// the ai uses these standings for pace targets. raceinfo still ranks every kart each tick.
extern "C" void AIRankManager_Update_80741660(CpuContext* ctx) {
    if (LocalVs::LargeField()) {
        const uint32_t info = Memory::Read32(0x809BD730);
        if (info && Memory::Read32(info + 0x28) == 2 && (Memory::Read32(info + 0x20) & 3)) {
            const uint32_t self = ctx->gpr[3];
            if (static_cast<int32_t>(Memory::Read32(self + kRankCpuCount)) > 0 && !AIPace_GameRule()) AIRankRestOfStep(ctx, self);
            return;
        }
    }
    const uint32_t self = ctx->gpr[3];
    MKW_GUEST_NEXT(80741660)(ctx);
    AIRankBestHuman(self);  // only in the steps that put everybody in order: until the next one both distances are from the same step
}
REGISTER_NATIVE_WRAPPER_AS(0x80741660, AIRankManager_Update_80741660, "AIRankManager_Update_80741660");

extern "C" void AIRankManager_RerankCpus_80742584(CpuContext* ctx) {
    const uint32_t self = ctx->gpr[3];
    const uint32_t count = Memory::Read32(self + kRankCpuCount);
    const ArrayOverflow::ArrayClass& c = ArrayOverflow::Class(kAiRankClass);
    Ranked byRank{};
    if (static_cast<int32_t>(count) <= 0 ||
        !Bucket(count, [&](uint32_t i) { return RankElement(c, self, i); }, byRank)) {
        MKW_GUEST_NEXT(80742584)(ctx);
        return;
    }
    uint32_t next = 0;
    for (const uint32_t ai : byRank) {
        if (ai == 0) {
            continue;
        }
        Memory::Write32(ai + kAiRank, next + 1);
        Memory::Write32(RankElement(c, self, next) + 4, ai);
        ++next;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80742584, AIRankManager_RerankCpus_80742584, "AIRankManager_RerankCpus_80742584");

extern "C" void AIRankManager_RerankReal_807426e4(CpuContext* ctx) {
    const uint32_t self = ctx->gpr[3];
    const uint32_t count = Memory::Read32(self + kRankRealCount);
    Ranked byRank{};
    if (static_cast<int32_t>(count) <= 0 || count > kRealSlots ||
        !Bucket(count, [&](uint32_t i) { return self + kRealArray + i * kRankStride; }, byRank)) {
        MKW_GUEST_NEXT(807426E4)(ctx);
        return;
    }
    uint32_t next = 0;
    for (const uint32_t ai : byRank) {
        if (ai != 0) {
            Memory::Write32(self + kRealArray + next++ * kRankStride + 4, ai);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807426E4, AIRankManager_RerankReal_807426e4, "AIRankManager_RerankReal_807426e4");
