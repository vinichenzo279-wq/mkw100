// mkw100: two karts that do not touch are told apart before the game's own test.
//
// A kart is a handful of spheres (Kart::HitboxGroup). For every other kart round it the game compares each of its spheres with each of
// the other's (0x8056EEF4), and with thousands of solid karts on one course that was the largest single function of a step: 13 percent
// of it with 10,000. Nearly all of these pairs are apart, and then the function changes nothing and returns 0.
//
// So the boxes round the two karts' spheres are compared first, then the spheres, both with a margin wider than any rounding. Only a pair
// that may touch goes on to the game's function, which decides, so the races come out the same.
//
// A mod that changes the function gets its own.
// Tests: MKW100_TEST_PLAIN_PAIRS=1 leaves every pair to the game; MKW100_TEST_VERIFY_PAIRS=1 asks the game as well and reports a difference.

#include "abi_bridge.h"
#include "guest_abi/access_trace.h"
#include "guest_flat_memory.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace {

// Kart::HitboxGroup: the number of spheres (u16) at +0, their list at +0x8C. A sphere: its radius at +4, where it is at +0xC.
constexpr uint32_t kKartPairSpheres = 0x8C, kKartPairStride = 48;
constexpr uint32_t kKartPairMost = 16;     // a kart with more goes to the game
constexpr float kKartPairMargin = 1.0f;    // units; a kart is some 200 long, and a place on a course is exact to a hundredth

uint32_t KartPair_U32(uint32_t address) {
    uint32_t v;
    std::memcpy(&v, MKW_FLAT_GUEST_BASE + address, 4);
    return __builtin_bswap32(v);
}

#if defined(__aarch64__)
struct KartPair_Four {
    float32x4_t v;
    static KartPair_Four Load(uint32_t address) { return {vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(MKW_FLAT_GUEST_BASE + address)))}; }
    static KartPair_Four All(float f) { return {vdupq_n_f32(f)}; }
    friend KartPair_Four operator+(KartPair_Four a, KartPair_Four b) { return {vaddq_f32(a.v, b.v)}; }
    friend KartPair_Four operator-(KartPair_Four a, KartPair_Four b) { return {vsubq_f32(a.v, b.v)}; }
    static KartPair_Four Least(KartPair_Four a, KartPair_Four b) { return {vminq_f32(a.v, b.v)}; }  // not a number if one is
    static KartPair_Four Most(KartPair_Four a, KartPair_Four b) { return {vmaxq_f32(a.v, b.v)}; }
    // Whether a > b in x, y or z.
    static bool AnyMore(KartPair_Four a, KartPair_Four b) {
        return vmaxvq_u32(vsetq_lane_u32(0, vcgtq_f32(a.v, b.v), 3)) != 0;
    }
    float Square() const { const float32x4_t s = vmulq_f32(v, v); return vgetq_lane_f32(s, 0) + vgetq_lane_f32(s, 1) + vgetq_lane_f32(s, 2); }
};
#else
struct KartPair_Four {
    float v[3];
    static KartPair_Four Load(uint32_t address) {
        KartPair_Four r;
        for (uint32_t i = 0; i < 3; ++i) r.v[i] = std::bit_cast<float>(KartPair_U32(address + 4 * i));
        return r;
    }
    static KartPair_Four All(float f) { return {{f, f, f}}; }
    template <typename F> static KartPair_Four Each(const KartPair_Four& a, const KartPair_Four& b, F f) {
        return {{f(a.v[0], b.v[0]), f(a.v[1], b.v[1]), f(a.v[2], b.v[2])}};
    }
    friend KartPair_Four operator+(const KartPair_Four& a, const KartPair_Four& b) { return Each(a, b, [](float x, float y) { return x + y; }); }
    friend KartPair_Four operator-(const KartPair_Four& a, const KartPair_Four& b) { return Each(a, b, [](float x, float y) { return x - y; }); }
    // Not a number if the new one, b, is.
    static KartPair_Four Least(const KartPair_Four& a, const KartPair_Four& b) { return Each(a, b, [](float x, float y) { return x < y ? x : y; }); }
    static KartPair_Four Most(const KartPair_Four& a, const KartPair_Four& b) { return Each(a, b, [](float x, float y) { return x > y ? x : y; }); }
    static bool AnyMore(const KartPair_Four& a, const KartPair_Four& b) { return a.v[0] > b.v[0] || a.v[1] > b.v[1] || a.v[2] > b.v[2]; }
    float Square() const { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }
};
#endif

struct KartPair_Kart {
    uint32_t count;
    KartPair_Four at[kKartPairMost];
    float radius[kKartPairMost];
    KartPair_Four low, high;
};

bool KartPair_Read(uint32_t group, KartPair_Kart& kart) {
    kart.count = KartPair_U32(group) >> 16;
    if (kart.count == 0 || kart.count > kKartPairMost) return false;
    const uint32_t spheres = KartPair_U32(group + kKartPairSpheres);
    for (uint32_t i = 0; i < kart.count; ++i) {
        const uint32_t sphere = spheres + i * kKartPairStride;
        kart.radius[i] = std::bit_cast<float>(KartPair_U32(sphere + 4));
        if (!(kart.radius[i] >= 0.0f)) return false;
        kart.at[i] = KartPair_Four::Load(sphere + 0xC);
        const KartPair_Four r = KartPair_Four::All(kart.radius[i]), low = kart.at[i] - r, high = kart.at[i] + r;
        kart.low = i == 0 ? low : KartPair_Four::Least(kart.low, low);
        kart.high = i == 0 ? high : KartPair_Four::Most(kart.high, high);
    }
    return true;
}

// Whether no sphere of the one touches one of the other for certain. A place that is not a number is never certain.
bool KartPair_Apart(uint32_t one, uint32_t other) {
    KartPair_Kart a, b;
    if (!KartPair_Read(one, a) || !KartPair_Read(other, b)) return false;
    const auto number = [](const KartPair_Kart& k) {
        float sum = 0.0f;
        for (uint32_t i = 0; i < k.count; ++i) sum += k.at[i].Square() + k.radius[i];
        return sum < 1e30f;
    };
    if (!number(a) || !number(b)) return false;
    const KartPair_Four margin = KartPair_Four::All(kKartPairMargin);
    if (KartPair_Four::AnyMore(a.low, b.high + margin) || KartPair_Four::AnyMore(b.low, a.high + margin)) return true;
    for (uint32_t i = 0; i < a.count; ++i) {
        for (uint32_t k = 0; k < b.count; ++k) {
            const float reach = a.radius[i] + b.radius[k] + kKartPairMargin;
            if (!((b.at[k] - a.at[i]).Square() > reach * reach)) return false;
        }
    }
    return true;
}

// Kart::PhysicsHolder and so on, inlined in the game: the kart's group of spheres.
uint32_t KartPair_Group(uint32_t link) { return KartPair_U32(KartPair_U32(KartPair_U32(KartPair_U32(link) + 8) + 0x90) + 8); }

} // namespace

// bool Kart::Collision::CheckKartCollision(this, relative speed, both ends of the contact, the other kart's link)
extern "C" void KartPair_Touch_8056eef4(CpuContext* ctx) {
    // Decided once: a mod's own version of the function, a build that needs or records every guest access, and the test get every pair.
    static const bool plain = GuestFlat::RequiresCheckedAccess() || AccessTrace::kEnabled || std::getenv("MKW100_TEST_PLAIN_PAIRS") != nullptr ||
                              GuestFunctions::NextTranslation(MKW_GADDR(8056EEF4)) != GuestFunctions::BaseTranslation(MKW_GADDR(8056EEF4));
    static const bool verify = std::getenv("MKW100_TEST_VERIFY_PAIRS") != nullptr;
    const bool apart = !plain && KartPair_Apart(KartPair_Group(ctx->gpr[3] + 4), KartPair_Group(ctx->gpr[6]));
    if (verify) {
        static std::atomic<uint64_t> asked{0}, told{0}, touched{0}, wrong{0};
        MKW_GUEST_NEXT(8056EEF4)(ctx);
        told += apart;
        touched += ctx->gpr[3] != 0;
        const bool mistake = apart && ctx->gpr[3] != 0;
        wrong += mistake;
        if (const uint64_t n = ++asked; mistake || n == 10000 || n % 250000 == 0) {
            RT_LOGF("kart-pairs", "%llu pairs, %llu told apart, %llu touched, %llu wrong\n", (unsigned long long)n,
                    (unsigned long long)told.load(), (unsigned long long)touched.load(), (unsigned long long)wrong.load());
        }
        return;
    }
    if (!apart) return MKW_GUEST_NEXT(8056EEF4)(ctx);
    ctx->gpr[3] = 0;
}
MKW_NATIVE_KEEPS_FPRS(KartPair_Touch_8056eef4);
REGISTER_NATIVE_WRAPPER_AS(0x8056EEF4, KartPair_Touch_8056eef4, "KartPair_Touch_8056eef4");
