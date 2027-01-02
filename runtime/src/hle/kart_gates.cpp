// mkw100: karts on several threads (kart_loops.cpp). The game functions below change what all karts share: sounds, effects, items,
// random numbers. Called from a kart, they first wait until every kart before it in the game's order is done, so they run in that
// order; anywhere else they run as before. Functions with a native wrapper of their own do the same there.

#include "abi_bridge.h"
#include "chaos.h"
#include "fall_trace.h"
#include "guest_abi/access_trace.h"
#include "guest_function_imports.h"
#include "hle/bullet_bill.h"
#include "kart_workers.h"
#include "memory.h"
#include "start_grid.h"
#include "guest_abi/wide_bytes.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
// MKW100_TEST_BOOSTS (cpu_way.cpp): each time a kart starts or ends a boost effect on racer 0, which kart it was. The kart is found
// by its Kart::Move, which the callers keep in one of r25 to r31. Past 255 racers another racer's number cut to a byte shows here.
bool KartGateRam(uint32_t a) { return (a >= 0x80000000u && a < 0x81800000u) || (a >= 0x90000000u && a < 0xA0000000u); }
void KartGateWho(const CpuContext* ctx, const char* what) {
    static const bool on = std::getenv("MKW100_TEST_BOOSTS") != nullptr;
    if (!on) return;
    const uint32_t effects = Memory::Read32(0x809C21D0), players = KartGateRam(effects) ? Memory::Read32(effects + 0x68) : 0;
    const uint32_t manager = Memory::Read32(0x809C18F8), karts = KartGateRam(manager) ? Memory::Read32(manager + 0x20) : 0;
    if (!KartGateRam(players) || !KartGateRam(karts) || Memory::Read32(players) != ctx->gpr[3]) return;
    int racer = -1;
    for (int r = 25; r < 32 && racer < 0; ++r) {
        const uint32_t move = ctx->gpr[r], link = KartGateRam(move) ? Memory::Read32(move) : 0, values = KartGateRam(link) ? Memory::Read32(link) : 0;
        if (!KartGateRam(values)) continue;
        const uint32_t id = WideBytes::Read(values + 0x10);
        const uint32_t kart = id < 0x4000 ? Memory::Read32(karts + 4 * id) : 0;
        if (KartGateRam(kart) && KartGateRam(Memory::Read32(kart)) && Memory::Read32(Memory::Read32(kart) + 0x28) == move) racer = int(id);
    }
    static std::atomic<uint32_t> own{0}, others{0};
    const uint32_t mine = racer == 0 ? ++own : own.load(), wrong = racer > 0 ? ++others : others.load();
    RT_LOGF("boosts", "%s on racer 0 by racer %d, lr %08X, value %d; so far %u of its own, %u of other racers\n", what, racer, ctx->lr, int(ctx->gpr[4]), mine, wrong);
}
} // namespace

bool EffectsOrder_Hidden(uint32_t holder);
bool FarCpu_MutedKart(uint32_t actor);

extern "C" void KartGate_RandomNextFloatLimited_805556a8(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(805556A8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805556A8, KartGate_RandomNextFloatLimited_805556a8, "KartGate_RandomNextFloatLimited_805556a8");

extern "C" void KartGate_EffectsItemVan_8068d5e8(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8068D5E8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8068D5E8, KartGate_EffectsItemVan_8068d5e8, "KartGate_EffectsItemVan_8068d5e8");

extern "C" void KartGate_EffectsBoostA_806a3948(CpuContext* ctx) {
    if (EffectsOrder_Hidden(ctx->gpr[3])) return;
    KartWorkers::WaitForEarlier();
    KartGateWho(ctx, "boost effect A");
    MKW_GUEST_NEXT(806A3948)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806A3948, KartGate_EffectsBoostA_806a3948, "KartGate_EffectsBoostA_806a3948");

extern "C" void KartGate_EffectsBoostB_806a3ac4(CpuContext* ctx) {
    if (EffectsOrder_Hidden(ctx->gpr[3])) return;
    KartWorkers::WaitForEarlier();
    KartGateWho(ctx, "boost effect B");
    MKW_GUEST_NEXT(806A3AC4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806A3AC4, KartGate_EffectsBoostB_806a3ac4, "KartGate_EffectsBoostB_806a3ac4");

extern "C" void KartGate_EffectsHit_806a65ec(CpuContext* ctx) {
    if (EffectsOrder_Hidden(ctx->gpr[3])) return;
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806A65EC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806A65EC, KartGate_EffectsHit_806a65ec, "KartGate_EffectsHit_806a65ec");

// A kart that a POW Block hit calls this in every step until its timer is over (0x805810A8). In a race with many items a few hundred do at
// once, nearly all of them out of sight.
extern "C" void KartGate_EffectsMegaA_806aa1c8(CpuContext* ctx) {
    if (EffectsOrder_Hidden(ctx->gpr[3])) {
        Memory::Write8(ctx->gpr[3] + 0x68, 1);  // the first thing in there
        return;
    }
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806AA1C8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806AA1C8, KartGate_EffectsMegaA_806aa1c8, "KartGate_EffectsMegaA_806aa1c8");

extern "C" void KartGate_EffectsMegaB_806aa4cc(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806AA4CC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806AA4CC, KartGate_EffectsMegaB_806aa4cc, "KartGate_EffectsMegaB_806aa4cc");

extern "C" void KartGate_EffectsMegaC_806aa988(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806AA988)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806AA988, KartGate_EffectsMegaC_806aa988, "KartGate_EffectsMegaC_806aa988");

extern "C" void KartGate_EffectsOutOfCourse_806ab6b0(CpuContext* ctx) {
    const bool leftOut = EffectsOrder_Hidden(ctx->gpr[3]);
    if (FallTrace_On()) FallTrace_Asked(ctx->gpr[3], leftOut);
    if (leftOut) return;
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806AB6B0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806AB6B0, KartGate_EffectsOutOfCourse_806ab6b0, "KartGate_EffectsOutOfCourse_806ab6b0");

extern "C" void KartGate_EffectsWater_806ab8a0(CpuContext* ctx) {
    if (EffectsOrder_Hidden(ctx->gpr[3])) return;
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806AB8A0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806AB8A0, KartGate_EffectsWater_806ab8a0, "KartGate_EffectsWater_806ab8a0");

extern "C" void KartGate_EffectsVenice_806abb1c(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806ABB1C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806ABB1C, KartGate_EffectsVenice_806abb1c, "KartGate_EffectsVenice_806abb1c");

extern "C" void KartGate_EffectsRespawn_806ac400(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806AC400)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806AC400, KartGate_EffectsRespawn_806ac400, "KartGate_EffectsRespawn_806ac400");

extern "C" void KartGate_EffectsRespawnBoost_806b2964(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    KartGateWho(ctx, "respawn boost effect");
    MKW_GUEST_NEXT(806B2964)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806B2964, KartGate_EffectsRespawnBoost_806b2964, "KartGate_EffectsRespawnBoost_806b2964");

extern "C" void KartGate_EffectsBoostEnd_806b2dac(CpuContext* ctx) {
    if (EffectsOrder_Hidden(ctx->gpr[3])) return;
    KartWorkers::WaitForEarlier();
    KartGateWho(ctx, "boost effect end");
    MKW_GUEST_NEXT(806B2DAC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806B2DAC, KartGate_EffectsBoostEnd_806b2dac, "KartGate_EffectsBoostEnd_806b2dac");

extern "C" void KartGate_EffectsOneTime_806b5b28(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(806B5B28)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806B5B28, KartGate_EffectsOneTime_806b5b28, "KartGate_EffectsOneTime_806b5b28");

extern "C" void KartGate_SoundHold_80708040(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80708040)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80708040, KartGate_SoundHold_80708040, "KartGate_SoundHold_80708040");

extern "C" void KartGate_SoundStart_807082d8(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(807082D8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807082D8, KartGate_SoundStart_807082d8, "KartGate_SoundStart_807082d8");

extern "C" void KartGate_SoundGround_80708b44(CpuContext* ctx) {
    // apply the guest's early exits before waiting for shared audio.
    if (KartWorkers::CurrentThread() >= 0 && (ctx->gpr[4] > 7 ||
        (!Memory::Read8(ctx->gpr[3] + 0xE0) && Memory::Read32(0x809C26AC) - 0x32u > 2))) return;
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80708B44)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80708B44, KartGate_SoundGround_80708b44, "KartGate_SoundGround_80708b44");

extern "C" void KartGate_SoundBoost_80708bac(CpuContext* ctx) {
    if (KartWorkers::CurrentThread() >= 0 && FarCpu_MutedKart(ctx->gpr[3])) return;
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80708BAC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80708BAC, KartGate_SoundBoost_80708bac, "KartGate_SoundBoost_80708bac");

extern "C" void KartGate_SoundRamp_80708d48(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80708D48)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80708D48, KartGate_SoundRamp_80708d48, "KartGate_SoundRamp_80708d48");

extern "C" void KartGate_SoundCannon_80709150(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80709150)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80709150, KartGate_SoundCannon_80709150, "KartGate_SoundCannon_80709150");

extern "C" void KartGate_SoundBush_8070b09c(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8070B09C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8070B09C, KartGate_SoundBush_8070b09c, "KartGate_SoundBush_8070b09c");

// (own sound actor, the other kart's): two karts touch, in every frame that they do. It seldom gets as far as a sound: once in 120 frames
// a kart, and then only every second time. Until then it only reads the two karts and counts in its own actor, so it waits for
// nobody: karts that touch run in the game's order anyway.
static bool KartGate_HornSounds(uint32_t own, uint32_t other) {
    if (Memory::Read32(Memory::Read32(Memory::Read32(Memory::Read32(own + 0xDC)) + 4) + 8) & 0x11) return false;
    const uint32_t kind = Memory::Read32(own + 0xE4);
    if (kind < 2 && kind == Memory::Read32(other + 0xE4)) return false;
    return int8_t(Memory::Read8(own + 0xD3)) >= 120 && uint8_t(Memory::Read8(own + 0xD4) + 1) != 2;
}
extern "C" void KartGate_SoundHorn_807091ac(CpuContext* ctx) {
    if (KartWorkers::CurrentThread() < 0 || KartGate_HornSounds(ctx->gpr[3], ctx->gpr[4])) KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(807091AC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807091AC, KartGate_SoundHorn_807091ac, "KartGate_SoundHorn_807091ac");

extern "C" void KartGate_SoundNewLimited_80709980(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80709980)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80709980, KartGate_SoundNewLimited_80709980, "KartGate_SoundNewLimited_80709980");

extern "C" void KartGate_SoundOtherKart_8070c8e4(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8070C8E4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8070C8E4, KartGate_SoundOtherKart_8070c8e4, "KartGate_SoundOtherKart_8070c8e4");

extern "C" void KartGate_SoundObject_808204fc(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(808204FC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x808204FC, KartGate_SoundObject_808204fc, "KartGate_SoundObject_808204fc");

extern "C" void KartGate_VoiceConditional_808646f0(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(808646F0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x808646F0, KartGate_VoiceConditional_808646f0, "KartGate_VoiceConditional_808646f0");

extern "C" void KartGate_VoiceA_80865050(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80865050)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80865050, KartGate_VoiceA_80865050, "KartGate_VoiceA_80865050");

extern "C" void KartGate_VoiceB_80865138(CpuContext* ctx) {
    if (KartWorkers::CurrentThread() >= 0 && !Memory::Read8(ctx->gpr[3] + 0x6FA)) {
        ctx->gpr[3] = 0;
        return;
    }
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80865138)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80865138, KartGate_VoiceB_80865138, "KartGate_VoiceB_80865138");

extern "C" void KartGate_VoiceCollision_80865448(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80865448)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80865448, KartGate_VoiceCollision_80865448, "KartGate_VoiceCollision_80865448");

extern "C" void KartGate_VoiceC_808654a8(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(808654A8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x808654A8, KartGate_VoiceC_808654a8, "KartGate_VoiceC_808654a8");

extern "C" void KartGate_VoiceD_80865518(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80865518)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80865518, KartGate_VoiceD_80865518, "KartGate_VoiceD_80865518");

extern "C" void KartGate_VoiceE_80865534(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80865534)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80865534, KartGate_VoiceE_80865534, "KartGate_VoiceE_80865534");

extern "C" void KartGate_VoiceF_808655b4(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(808655B4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x808655B4, KartGate_VoiceF_808655b4, "KartGate_VoiceF_808655b4");

extern "C" void KartGate_ItemTetherEnd_80798a0c(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80798A0C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80798A0C, KartGate_ItemTetherEnd_80798a0c, "KartGate_ItemTetherEnd_80798a0c");

extern "C" void KartGate_ItemHitEvent_8079c3c4(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8079C3C4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8079C3C4, KartGate_ItemHitEvent_8079c3c4, "KartGate_ItemHitEvent_8079c3c4");

extern "C" void KartGate_ItemLostEvent_8079c6e4(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8079C6E4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8079C6E4, KartGate_ItemLostEvent_8079c6e4, "KartGate_ItemLostEvent_8079c6e4");

extern "C" void KartGate_ItemTable_807ba9d8(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(807BA9D8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807BA9D8, KartGate_ItemTable_807ba9d8, "KartGate_ItemTable_807ba9d8");

extern "C" void KartGate_KillerSetup_8059d97c(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8059D97C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059D97C, KartGate_KillerSetup_8059d97c, "KartGate_KillerSetup_8059d97c");

extern "C" void KartGate_KillerCancel_8059c118(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    BulletBill::Ends(ctx->gpr[3]);
    MKW_GUEST_NEXT(8059C118)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8059C118, KartGate_KillerCancel_8059c118, "KartGate_KillerCancel_8059c118");

extern "C" void KartGate_SeqSoundShutdown_8009a7c0(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8009A7C0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8009A7C0, KartGate_SeqSoundShutdown_8009a7c0, "KartGate_SeqSoundShutdown_8009a7c0");

extern "C" void KartGate_WaveSoundShutdown_800ad5f0(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(800AD5F0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x800AD5F0, KartGate_WaveSoundShutdown_800ad5f0, "KartGate_WaveSoundShutdown_800ad5f0");

extern "C" void KartGate_SoundShutdown_8008f2c0(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8008F2C0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8008F2C0, KartGate_SoundShutdown_8008f2c0, "KartGate_SoundShutdown_8008f2c0");

extern "C" void KartGate_Sound3DSetup_8009c410(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(8009C410)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8009C410, KartGate_Sound3DSetup_8009c410, "KartGate_Sound3DSetup_8009c410");

extern "C" void KartGate_ItemSlotReset_80798848(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80798848)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80798848, KartGate_ItemSlotReset_80798848, "KartGate_ItemSlotReset_80798848");

// A battle's rules for a racer who was hit by an item or by a kart, fell, or came back: they count points, also the other racer's, and move
// balloons.
extern "C" void KartGate_BattleItemHit_80538770(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80538770)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80538770, KartGate_BattleItemHit_80538770, "KartGate_BattleItemHit_80538770");

extern "C" void KartGate_BattleKartHit_80538994(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80538994)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80538994, KartGate_BattleKartHit_80538994, "KartGate_BattleKartHit_80538994");

extern "C" void KartGate_BattleFall_80538bc0(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80538BC0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80538BC0, KartGate_BattleFall_80538bc0, "KartGate_BattleFall_80538bc0");

extern "C" void KartGate_BattleBack_80538e00(CpuContext* ctx) {
    KartWorkers::WaitForEarlier();
    MKW_GUEST_NEXT(80538E00)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80538E00, KartGate_BattleBack_80538e00, "KartGate_BattleBack_80538e00");
// Karts at an item. In the game's order each finds the item as the karts before left it. But most of these karts do not touch it: what
// decides is the box an item has in the entity index, and a ticking Bob-omb's is as large as its blast will be. In a race with many
// Bob-ombs a hundred karts round each one waited for each other. What a kart does to an item that lies, flies or rolls on its own:
//  - flags of a hit or a pick-up, and it is gone. A kart that missed it misses it then as well. So one that misses goes on, and one that
//    hits waits for all karts before it and looks again.
//  - a Bob-omb or a blue shell that a kart drives into also sinks by its own height (0x807A5F6C, 0x807AE414; 92 units at most in five
//    races): a miss can become a hit. Whoever is not far from one waits before looking at all.
//  - a Bob-omb that went off before the loop stays as it is. It hits every kart inside the blast again in each step, but nearly all of
//    them spin already: then the hit does nothing to the kart, which goes on at once, and the bomb only notes speed, direction and
//    number of the kart that hit it last, in the game's order the one with the highest number.
// An item that somebody holds can come off while another kart looks, and a kart that was just hit is safe from held ones only: there
// the order stays. An item's owner waits for the karts at it that come before, as the owner of a hit is told (EntityManager_KartPairs).
namespace {
constexpr uint32_t kObjKind = 0x4, kObjPlace = 0x44, kObjState = 0x78, kObjMore = 0x7C, kObjSink = 0xB4, kObjRadius = 0xB8, kBombState = 0x1A8, kBomb = 9, kBlueShell = 5;
// Bombs that went off before the loop: the last kart that hit it in this one, written with g_burstTurn only. kBombGone: an earlier kart
// took it out of the race since. That happens when a hit kart drops a Bob-omb and the race has no room for one more: the game ends the
// oldest and hands the same object out again, as a fresh bomb (0x80795E04).
constexpr uint32_t kBombGone = 0xFFFFFFFF;
std::unordered_map<uint32_t, std::atomic<uint32_t>> g_burstBombs;
KartWorkers::Turn g_burstTurn;

// The running kart's look at all items (0x80799CAC). The game goes on with the first kListed of the items it hit.
constexpr uint32_t kListed = 15;
struct ItemLook { uint32_t skipped = 0; bool hit = false; };  // blasts that did nothing, all before the first other hit
thread_local ItemLook t_look;

// Item::Obj::OnPlayerCollision (0x807A3790) only notes the kart then.
bool BombBurst(uint32_t item) {
    constexpr uint32_t kKinds = 0x809C2F48, kKindBytes = 0x74;  // +0x58 to +0x5A: what a kart does to this kind
    if (Memory::Read32(item + kObjKind) != kBomb || Memory::Read16(item + kBombState) != 2) return false;
    const uint32_t state = Memory::Read32(item + kObjState), more = Memory::Read32(item + kObjMore), kind = kKinds + kBomb * kKindBytes;
    // hit or going off (0xC0), nobody holds it (1), its speed is not added up (8), nothing is sent to others (0x20)
    return (state & 0xC0) != 0 && (state & 9) == 0 && (more & 0x20) == 0 && Memory::Read8(kind + 0x58) != 0 && Memory::Read8(kind + 0x59) != 0 &&
           Memory::Read8(kind + 0x5A) != 0;
}

// Whether the blast of such a bomb changes nothing at this kart: what Kart::Damage::SetDamage (0x805675DC) turns down. Not for a mega
// kart, a star or a Bullet Bill: those take another way through the game's code.
bool BlastDoesNothing(uint32_t item, uint32_t kart) {
    if (Chaos::Value(Chaos::kRandomHits) != 0 || Chaos::Value(Chaos::kKnockoutHit) != 0) return false;
    constexpr uint32_t kRacedata = 0x809BD728, kMode = 0xB70, kHits = 0x808B4C58, kHitBytes = 12;  // hits by kind: +8 how strong
    const uint32_t pointers = Memory::Read32(kart), state = Memory::Read32(pointers + 4), damage = Memory::Read32(pointers + 0x2C);
    const uint32_t f4 = Memory::Read32(state + 4), f8 = Memory::Read32(state + 8), fc = Memory::Read32(state + 0xC);
    if ((Memory::Read32(state + 0x14) & 8) != 0 || (f8 & 0x80000000) != 0 || (fc & 0x08008000) != 0) return false;
    if (Memory::Read32(Memory::Read32(damage + 0xC) + 0xC) != 0x805675DC) return false;
    if (Memory::Read32(Memory::Read32(kRacedata) + kMode) > 2) return false;  // Grand Prix, VS, time trial
    if ((f8 & 0x112) != 0 || (fc & 0x020C6100) != 0 || (f4 & 0x10) != 0) return true;
    const uint32_t kind = Memory::Read8(item + 0x1D8) == 0 ? 7 : 0;  // 0x805731C8: in the blast or at its edge
    return Memory::Read32(damage + 0x1C) != 0xFFFFFFFF && Memory::Read16(kHits + kind * kHitBytes + 8) <= Memory::Read16(damage + 0xF6);
}

// Too far from a Bob-omb or blue shell to hit it, wherever it sinks to meanwhile. The game adds the two radii as well (0x807A1584).
bool FarFromItem(uint32_t item, uint32_t kart) {
    constexpr float kMargin = 500;
    const uint32_t pointers = Memory::Read32(kart), body = Memory::Read32(Memory::Read32(Memory::Read32(pointers + 8) + 0x90) + 4);
    const float reach = Memory::ReadFloat32(item + kObjRadius) + Memory::ReadFloat32(Memory::Read32(pointers + 0x30) + 0x14) + kMargin;
    float distance = 0;
    for (uint32_t i = 0; i < 12; i += 4) {
        const float way = Memory::ReadFloat32(item + kObjPlace + i) - Memory::ReadFloat32(body + 0x68 + i);
        distance += way * way;
    }
    return distance > reach * reach;
}
}  // namespace

// For the plan of a frame's loops (EntityManager_KartPairs), on the game's thread: a new frame begins; whether the karts at this item have
// to keep their order. radius: of its box, less what the karts at it are hit beyond their own boxes: Chaos makes karts up to ten times as
// large, but not their boxes. crowded: one of them must not find it gone too early or too late; a bomb that went off does not vanish by
// a hit. What sinks also moves sideways on a slope, and the search must find it before as after: a ticking Bob-omb's box of
// 1044 leaves room for that, a fresh one's is as small as the bomb.
void KartGates_BeginItems() { g_burstBombs.clear(); }
bool KartGates_ItemInOrder(uint32_t item, float radius, bool crowded) {
    constexpr uint32_t kKindsSeen = 14;  // the kinds whose hits were looked at: shells, bananas, boxes and what rains, up to the Bullet Bill
    const uint32_t kind = Memory::Read32(item + kObjKind);
    if (kind >= kKindsSeen || (Memory::Read32(item + kObjState) & 1) != 0) return true;
    if (BombBurst(item)) {
        g_burstBombs.try_emplace(item, 0);
        return false;
    }
    if (kind != kBomb && kind != kBlueShell) return crowded;
    if (Chaos::Value(Chaos::kBulletSize) > 100) return true;  // a kart can grow in the loop then, after radius was worked out
    return crowded || !(radius >= Memory::ReadFloat32(item + kObjRadius) + Memory::ReadFloat32(item + kObjSink));
}

// From the EntityManager, as an item's entry goes: the kart that does it has waited for all before. Karts after it may be at the old blast
// still. What they noted there goes with it: a fresh bomb gets its place and speed anew, and a hit writes the rest before anything reads it.
void KartGates_ItemLeaves(uint32_t item) {
    if (KartWorkers::CurrentThread() < 0) return;
    const auto burst = g_burstBombs.find(item);
    if (burst == g_burstBombs.end()) return;
    KartWorkers::TakeTurn(g_burstTurn);
    burst->second = kBombGone;
    KartWorkers::EndTurn();
}

namespace {
// The running kart is in the blast of a bomb that went off before the loop. Runs Item::Obj::OnPlayerCollision if no later kart did yet.
// False: the bomb is gone.
bool NoteBlast(CpuContext* ctx, std::atomic<uint32_t>& lastKart, uint32_t item, uint32_t kart) {
    KartWorkers::TakeTurn(g_burstTurn);
    const uint32_t self = KartWorkers::CurrentKart(), before = lastKart;
    if (before <= self) {
        lastKart = self;
        ctx->gpr[3] = item, ctx->gpr[4] = kart, ctx->gpr[5] = 0;
        MKW_GUEST_NEXT(807A3790)(ctx);
    }
    KartWorkers::EndTurn();
    if (before == kBombGone) return false;
    if (before > self) {
        ctx->gpr[3] = kart;
        MKW_GUEST_FUNC(80590570)(ctx);  // the last thing in there: the controller rumbles
    }
    return true;
}
}  // namespace

// Item::Obj::OnPlayerCollision(this, kart, the kart is mega): what happens to the item.
extern "C" void KartGate_ItemReacts_807a3790(CpuContext* ctx) {
    const uint32_t item = ctx->gpr[3], kart = ctx->gpr[4];
    const auto burst = KartWorkers::CurrentThread() >= 0 && ctx->gpr[5] == 0 ? g_burstBombs.find(item) : g_burstBombs.end();
    if (burst != g_burstBombs.end() && NoteBlast(ctx, burst->second, item, kart)) return;
    ctx->gpr[3] = item, ctx->gpr[4] = kart;
    MKW_GUEST_NEXT(807A3790)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807A3790, KartGate_ItemReacts_807a3790, "KartGate_ItemReacts_807a3790");

// Item::Manager::CheckKartCollision(this, kart): asks all items near the kart and returns how many it hit, kListed at most.
extern "C" void KartGate_ItemsHit_80799cac(CpuContext* ctx) {
    t_look = {};
    MKW_GUEST_NEXT(80799CAC)(ctx);
    ctx->gpr[3] = std::min(ctx->gpr[3], kListed - std::min(t_look.skipped, kListed));
    t_look = {};
}
REGISTER_NATIVE_WRAPPER_AS(0x80799CAC, KartGate_ItemsHit_80799cac, "KartGate_ItemsHit_80799cac");
// Item::Obj::CheckKartCollision(this, kart, distance only): only a hit goes on to change items. For the exact shape it fills in one
// ball that all items share (*0x809C3628), so one kart at a time; nothing in there waits for another kart.
extern "C" void KartGate_ItemHit_807a14d4(CpuContext* ctx) {
    static std::atomic<bool> busy{false};
    const uint32_t item = ctx->gpr[3], kart = ctx->gpr[4];
    if (KartWorkers::CurrentThread() < 0 || ctx->gpr[5] != 0) {
        MKW_GUEST_NEXT(807A14D4)(ctx);
        if (ctx->gpr[3] != 0) KartWorkers::WaitForEarlier();
        return;
    }
    const auto hits = [&] {
        ctx->gpr[3] = item, ctx->gpr[4] = kart, ctx->gpr[5] = 0;
        while (busy.exchange(true, std::memory_order_acquire)) KartWorkers::Relax();
        MKW_GUEST_NEXT(807A14D4)(ctx);
        busy.store(false, std::memory_order_release);
        return ctx->gpr[3] != 0;
    };
    const uint32_t kind = Memory::Read32(item + kObjKind);
    const auto noted = g_burstBombs.find(item);
    const bool burst = noted != g_burstBombs.end() && noted->second != kBombGone;
    if ((kind == kBomb && !burst) || kind == kBlueShell) {
        if (FarFromItem(item, kart)) {
            ctx->gpr[3] = 0;
            return;
        }
        KartWorkers::WaitForEarlier();
    }
    if (!hits()) return;
    // A hit before this one may still change the kart, so what the blast does is known only without one.
    if (burst && !t_look.hit && BlastDoesNothing(item, kart) && NoteBlast(ctx, noted->second, item, kart)) {
        ++t_look.skipped;
        ctx->gpr[3] = 0;  // not into the game's list
        return;
    }
    KartWorkers::WaitForEarlier();
    t_look.hit = hits() || t_look.hit;
}
REGISTER_NATIVE_WRAPPER_AS(0x807A14D4, KartGate_ItemHit_807a14d4, "KartGate_ItemHit_807a14d4");

// Item::Manager, from two karts that touched: goes through all thunder clouds for the one to pass on.
// Nothing happens unless the racer in r4 has a cloud. Who has one is noted as the loop begins, and as one is passed on: only a kart that
// touches a racer can pass one to them, and of the karts round a racer each waits for the one before it. With 100,000 solid karts each
// touch waited for all karts before while there was a single cloud in the race: 4 s of a loop's 13 s of work.
namespace {
constexpr uint32_t kItemManager = 0x809C3618, kCloudArray = 0x244, kCloudCount = 0x254;  // Item::Manager*: its thunder clouds in use
std::vector<uint8_t> g_hasCloud;    // by racer; in a parallel loop only
std::atomic<bool> g_cloudsMoved{false};  // a cloud came in the loop in another way: every touch waits
}
void KartGates_NoteClouds(uint32_t karts) {
    g_hasCloud.assign(karts, 0);
    g_cloudsMoved = false;
    const uint32_t manager = Memory::Read32(kItemManager);
    if (!Memory::IsObjectRam(manager)) return;
    const uint32_t clouds = Memory::Read32(manager + kCloudArray), count = Memory::Read32(manager + kCloudCount);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t racer = WideBytes::Read(Memory::Read32(Memory::Read32(clouds + 4 * i) + 0x1A0) + 0x18);
        if (racer < karts) g_hasCloud[racer] = 1; else g_cloudsMoved = true;
    }
}
void KartGates_NewCloud() {  // Item::Manager gives a racer one (item_limits.cpp)
    if (KartWorkers::CurrentThread() < 0) return;
    KartWorkers::WaitForEarlier();
    g_cloudsMoved = true;
}
extern "C" void KartGate_PassCloud_8079a578(CpuContext* ctx) {
    if (KartWorkers::CurrentThread() >= 0) {
        const uint32_t from = ctx->gpr[4], to = ctx->gpr[5];
        if (!g_cloudsMoved && from < g_hasCloud.size() && to < g_hasCloud.size()) {
            if (g_hasCloud[from] == 0) return;
            g_hasCloud[to] = 1;
        }
        if (Memory::Read32(Memory::Read32(kItemManager) + kCloudCount) != 0) KartWorkers::WaitForEarlier();
    }
    MKW_GUEST_NEXT(8079A578)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8079A578, KartGate_PassCloud_8079a578, "KartGate_PassCloud_8079a578");

// The course's moving floors (ObjectsKCLMgr). What they share between karts, all in a floor's own memory:
//  - its place: a question (r3 manager) works out where the floor is in the frame it is asked about, notes that in the floor and goes on
//    from there. The karts of a loop all ask about the same frame, so any of them may do it, one at a time;
//  - its lists of the triangles near a kart: every kart makes its own before its questions (UpdateKCL), over the last kart's. Here each
//    kart's are kept and laid back into the floor when that kart asks again.
// So one kart at a time has a floor, but in any order. Until 30.12.2026 each kart at a floor waited for all karts before it.
namespace {
constexpr uint32_t kFloorMgr = 0x809C4310;  // ObjectsKCLMgr*: u16 count +4, array +8
constexpr int kMaxControllers = 4;
// A floor's controllers (ObjectKCLController*), by its class (vtable) or else by what the class makes its lists with (vtable +0xE0).
// These are all the game's functions that call ObjectKCLController::Update; classes with another one there have no lists.
// `end`: of what working out its place can change in the floor (from kFloorFrom on), never past the object.
constexpr struct { uint32_t is, end, controllers[kMaxControllers]; } kFloorKinds[] = {
    {0x808D5150, 0x16C, {0xAC, 0x16C, 0x170, 0x174}},  // a VolcanoPiece that puts its +0x174 to +0xAC once it falls
    {0x808044C0, 0x16C, {0xAC, 0x16C, 0x170}},         // VolcanoPiece
    {0x808135F4, 0x158, {0xAC, 0x150, 0x154}},         // moving walks
    {0x806807E8, 0x104, {0xAC}},                       // ObjectExternKCL, most floors
    {0x80802D98, 0x104, {0xAC}},
    {0x8086BB34, 0x104, {0xAC}},                       // the roulette wheel
};
// A gate that notes in itself, past kFloorKinds' end, that it was hit (0x8086DEF0): in a copy that would be lost. Missions have it, and a
// custom track may.
constexpr uint32_t kStarGate = 0x808DC148;
constexpr uint32_t kNoLists = 0x80682914;   // vtable +0xE0 of the classes that make none: a function that only returns
// More of those classes, by vtable. Any other without lists is asked in the game's order.
//  - Ghost Valley 2's blocks are one floor with a grid. A question looks at the blocks in the nine cells around the kart. It moves a shape
//    to each, and the shapes keep the direction where the last two met, so there the order matters. Without a block in those cells the
//    answer is no and nothing is kept;
//  - the conveyor belts of Toad's Factory, the bridge of DK Mountain and the road of Rainbow Road that waves: an answer changes nothing
//    but what the kart gets. The wave is worked out from the time of the race for each question.
constexpr uint32_t kBlocks = 0x808D5CE8;
constexpr uint32_t kBlockGrid = 0xB4;  // pointers to blocks or 0, row after row
constexpr int kBlockColumns = 122, kBlockRows = 116;
constexpr float kBlockCell = 325.0f, kBlockLeft = -30647.498f - kBlockCell / 2, kBlockTop = -21092.5f - kBlockCell / 2;
constexpr uint32_t kBlockSphere = 0xB0, kSphereSize = 0x58;  // pointer to the shape a question moves to the kart
// With a radius of exactly 1 the blocks' sphere keeps the scaled radius of the question before (80836A50), and that may be any kart's. At
// the usual sizes no kart asks with 1. A tiny one does (Chaos: 2 % with a body sphere of 50). Then all karts ask the blocks in the game's
// order, as before. Lightning still halves the size, and the smallest spheres are far bigger than 1 / kTiny.
constexpr float kTiny = 0.4f;
// BeltCurveA, BeltCrossing, BeltEasy, bridge, wave, and the quicksand of a battle arena (0x24), on which most karts stand.
// The quicksand's questions write one shared number, 0x808D5E68: the old one held between two fixed bounds, so the same for every kart.
constexpr uint32_t kFree[] = {0x808D43D8, 0x808D4508, 0x808D4638, 0x808D52D8, 0x808D42A8, 0x808D5E90};
constexpr uint32_t kPlaceSize = 0x68;       // of a controller: its matrices and scale; its lists' KCLController* is at +0
constexpr uint32_t kControllerSize = 0x74;  // with the way it moves in this frame
constexpr uint32_t kListsSize = 0x2A4;      // KCLController
constexpr uint32_t kFloorFrom = 0x2C, kFloorMostEnd = 0x16C;
constexpr uint32_t kFloorUnit = 0x24, kUnitFlags = 0xC;  // its entry in the EntityManager: a VolcanoPiece takes itself out of the searches

constexpr uint32_t kFloorCopies = 0xF0400000, kCopiesEach = 0x80000, kCopySize = 0x2000;  // the threads' copies, see UseCopy
constexpr size_t kMostCopies = 48;
constexpr uint32_t kOwnBlocks = 0x60000, kOwnSphere = 0x70000;  // behind them: Ghost Valley 2's, see NoBlocks
struct Floor {
    KartWorkers::Turn turn;  // all below is for its holder
    uint32_t address = 0;
    uint32_t end = 0;        // kFloorKinds
    uint32_t size = 0;       // of the object, 0: not known, no copies of it
    int count = 0;           // of controllers
    uint32_t vtable = 0;
    uint32_t controllers[kMaxControllers] = {}, lists[kMaxControllers] = {};
    std::atomic<bool> placed{false}, scaled{false};  // a question of this loop has worked it out, or would find it as it is
    bool copied = false;     // threads have copies (FloorCopy): the floor itself stays as it is until the loop ends
    uint32_t index = 0;
    std::mutex adding;
    std::vector<uint32_t> karts;          // those that made lists, in no order, and their lists. Entry 0: none, before the loop
    std::deque<std::array<uint8_t, kMaxControllers * kListsSize>> kept;  // stay where they are as more come
    size_t inside = 0, last = 0;          // whose lists are in the floor; the highest kart's

    uint8_t* Kept(size_t entry, int i) {
        std::lock_guard<std::mutex> lock(adding);
        return kept[entry].data() + size_t(i) * kListsSize;
    }
    void Copy(size_t entry, bool out) {
        for (int i = 0; i < count; ++i) {
            uint8_t* const mine = Kept(entry, i);
            uint8_t* const floor = Memory::GetPointer(lists[i], kListsSize);
            std::memcpy(out ? mine : floor, out ? floor : mine, kListsSize);
        }
    }
    bool Still() const { return size != 0 && placed && scaled; }
    void LayIn(size_t entry) {
        if (inside == entry) return;
        Copy(inside, true);
        Copy(entry, false);
        inside = entry;
    }
    size_t NewEntry(uint32_t kart) {
        std::lock_guard<std::mutex> lock(adding);
        const size_t entry = karts.size();
        karts.push_back(kart);
        if (kept.size() < karts.size()) kept.emplace_back();
        if (last == 0 || kart > karts[last]) last = entry;
        return entry;
    }
    size_t Before(uint32_t kart) {  // the entry of the last kart before it that made lists
        std::lock_guard<std::mutex> lock(adding);
        size_t entry = 0;
        for (size_t i = 1; i < karts.size(); ++i) if (karts[i] < kart && (entry == 0 || karts[i] > karts[entry])) entry = i;
        return entry;
    }
    size_t Add(uint32_t kart) {
        const size_t entry = NewEntry(kart);
        // The same start for all, so that no result depends on which thread came first.
        LayIn(0);
        Copy(0, true);
        inside = entry;
        return entry;
    }
};
std::deque<Floor> g_floors;

// Once a floor is where it belongs in this frame, a question changes nothing in it that another kart would see: it works out the same
// place again, and the lists are the kart's own. So from then on each thread asks a copy of its own, and nobody waits for the floor.
// The copy is in the game's memory (region MKW100_KART_FLOORS in memory.cpp): the floor, its controllers and their lists one behind the
// other, with the pointers between them set to the copy's.
// The wheel that fills a battle arena (0x22) is larger than any other floor with copies, and all karts ask it. Its class answers with the
// common functions only, which note nothing past kFloorKinds' end.
constexpr uint32_t kWheel = 0x808DBE88;
constexpr uint32_t kCopiedFloor = 0x400, kCopiedWheel = 0xA00, kCopyControllers = 0xA00, kCopyLists = 0xC00, kCopyListsEach = 0x2C0;
static_assert(kMaxControllers * 0x80 <= kCopyLists - kCopyControllers && kCopyLists + kMaxControllers * kCopyListsEach <= kCopySize);
static_assert(kControllerSize <= 0x80 && kListsSize <= kCopyListsEach && kFloorMostEnd < kCopiedFloor && kCopiedWheel <= kCopyControllers);
uint32_t g_floorLoop = 0;  // counts the loops: a copy is of one of them
bool g_floorsRun = false;  // in one of them
struct FloorCopy { uint32_t loop = 0, kart = ~0u; };  // the kart that asks it
FloorCopy g_floorCopies[KartWorkers::kMaxThreads][kMostCopies];
// Per kart, only for the thread that runs it: the floors it made lists of in this loop, and which entry they are there.
std::vector<std::vector<std::pair<Floor*, size_t>>> g_kartFloors;
std::vector<std::vector<std::pair<Floor*, size_t>>> g_kartBorrowed;  // the floors it asked with an earlier kart's lists

Floor* FindFloor(uint32_t address) {
    for (Floor& f : g_floors) if (f.address == address) return &f;
    return nullptr;
}

size_t EntryOf(const Floor& f, uint32_t kart) {  // 0: none
    for (const auto& [floor, entry] : g_kartFloors[kart]) if (floor == &f) return entry;
    return 0;
}

uint32_t CopyOf(const Floor& f, int thread) { return kFloorCopies + kCopiesEach * uint32_t(thread) + kCopySize * f.index; }

// The lists of an entry into a thread's copy of a floor or out of it. Kept lists have the floor's own pointers.
void MoveLists(Floor& f, uint32_t copy, size_t entry, bool out) {
    for (int i = 0; i < f.count; ++i) {
        const uint32_t to = copy + kCopyLists + kCopyListsEach * uint32_t(i);
        uint8_t* const lists = Memory::GetPointer(to, kListsSize);
        uint8_t* const mine = f.Kept(entry, i);
        std::memcpy(out ? mine : lists, out ? lists : mine, kListsSize);
        const uint32_t from = out ? to : f.lists[i], now = out ? f.lists[i] : to;
        for (const uint32_t at : {0x68u, 0x28Cu, 0x290u}) {  // pointers into itself
            uint32_t word;
            std::memcpy(&word, lists + at, 4);
            const uint32_t inside = __builtin_bswap32(word) - from;
            word = __builtin_bswap32(now + inside);
            if (inside < kListsSize) std::memcpy((out ? mine : lists) + at, &word, 4);
        }
    }
}

void TakeFloor(Floor& f);
void LeaveFloor();
// The running thread's copy of a floor that is where it belongs, made when the thread first asks for it in a loop.
uint32_t UseCopy(Floor& f) {
    const int thread = KartWorkers::CurrentThread();
    FloorCopy& c = g_floorCopies[thread][f.index];
    const uint32_t copy = CopyOf(f, thread);
    if (c.loop == g_floorLoop) return copy;
    TakeFloor(f);  // nobody is at the floor itself
    if (!f.copied) {
        f.Copy(f.inside, true);
        f.copied = true;
    }
    std::memcpy(Memory::GetPointer(copy, f.size), Memory::GetPointer(f.address, f.size), f.size);
    const auto moved = [&](uint32_t pointer) {
        for (int i = 0; i < f.count; ++i) {
            if (pointer - f.controllers[i] < kControllerSize) return pointer - f.controllers[i] + copy + kCopyControllers + 0x80 * uint32_t(i);
            if (pointer - f.lists[i] < kListsSize) return pointer - f.lists[i] + copy + kCopyLists + kCopyListsEach * uint32_t(i);
        }
        if (pointer - f.address < f.size) return pointer - f.address + copy;
        return pointer;
    };
    for (uint32_t at = 0; at < f.size; at += 4) {
        if (const uint32_t word = Memory::Read32(copy + at); moved(word) != word) Memory::Write32(copy + at, moved(word));
    }
    for (int i = 0; i < f.count; ++i) {
        const uint32_t to = copy + kCopyControllers + 0x80 * uint32_t(i);
        std::memcpy(Memory::GetPointer(to, kControllerSize), Memory::GetPointer(f.controllers[i], kControllerSize), kControllerSize);
        for (uint32_t at = 0; at < kControllerSize; at += 4) {
            if (const uint32_t word = Memory::Read32(to + at); moved(word) != word) Memory::Write32(to + at, moved(word));
        }
    }
    LeaveFloor();
    c = {g_floorLoop, ~0u};
    return copy;
}

// Ghost Valley 2's blocks for a question far from all of them: only its shape is moved, so each thread has its own, with an empty grid.
uint32_t g_noBlocksLoop[KartWorkers::kMaxThreads];
uint32_t NoBlocks(const Floor& f) {
    constexpr uint32_t kBehind = kBlockGrid + 4 * kBlockColumns * kBlockRows;
    const int thread = KartWorkers::CurrentThread();
    const uint32_t own = kFloorCopies + kCopiesEach * uint32_t(thread), copy = own + kOwnBlocks;
    if (std::exchange(g_noBlocksLoop[thread], g_floorLoop) == g_floorLoop) return copy;
    const auto take = [](uint32_t to, uint32_t from, uint32_t size) { std::memcpy(Memory::GetPointer(to, size), Memory::GetPointer(from, size), size); };
    take(copy, f.address, kBlockGrid);
    take(copy + kBehind, f.address + kBehind, f.size - kBehind);
    take(own + kOwnSphere, Memory::Read32(f.address + kBlockSphere), kSphereSize);
    Memory::Write32(copy + kBlockSphere, own + kOwnSphere);
    return copy;
}

// After the loop: what the questions noted in the copies goes to the floor, for the game to go on from. They all note the same.
void TakeBack(Floor& f) {
    uint8_t before[kFloorMostEnd + kMaxControllers * kControllerSize];
    std::memcpy(before, Memory::GetPointer(f.address, f.end), f.end);
    for (int i = 0; i < f.count; ++i) std::memcpy(before + f.end + size_t(i) * kControllerSize, Memory::GetPointer(f.controllers[i], kControllerSize), kControllerSize);
    for (int thread = 0; thread < KartWorkers::kMaxThreads; ++thread) {  // the recorder runs on one, but numbers two
        if (g_floorCopies[thread][f.index].loop != g_floorLoop) continue;
        const uint32_t copy = CopyOf(f, thread);
        const auto back = [&](uint32_t from, uint32_t to, const uint8_t* was, uint32_t size) {
            for (uint32_t at = 0; at < size; at += 4) {
                const uint8_t* const word = Memory::GetPointer(from + at, 4);
                if (std::memcmp(word, was + at, 4) == 0 || Memory::Read32(from + at) - copy < kCopySize) continue;  // or a pointer between its parts
                std::memcpy(Memory::GetPointer(to + at, 4), word, 4);
            }
        };
        back(copy + kFloorFrom, f.address + kFloorFrom, before + kFloorFrom, f.end - kFloorFrom);
        for (int i = 0; i < f.count; ++i) {
            back(copy + kCopyControllers + 0x80 * uint32_t(i), f.controllers[i], before + f.end + size_t(i) * kControllerSize, kControllerSize);
        }
    }
}

// One kart at a time has a floor. The recorder of what karts share (kart_access_trace.cpp) has to know.
void TakeFloor(Floor& f) {
    KartWorkers::TakeTurn(f.turn);
    if constexpr (!AccessTrace::kEnabled) return;
    std::pair<uint32_t, uint32_t> memory[1 + 2 * kMaxControllers] = {{f.address + 4, f.end != 0 ? f.end - 4 : 0}};  // behind its class, which anybody may read
    int count = 1;
    if (f.vtable == kBlocks) memory[count++] = {Memory::Read32(f.address + kBlockSphere), kSphereSize};
    for (int i = 0; i < f.count; ++i) {
        memory[count++] = {f.controllers[i], kControllerSize};
        memory[count++] = {f.lists[i], kListsSize};
    }
    AccessTrace::KartHolds(memory, count);
}
void LeaveFloor() {
    KartWorkers::EndTurn();
    if constexpr (AccessTrace::kEnabled) AccessTrace::KartHolds(nullptr, 0);
}

thread_local uint32_t t_askedAt = 0;  // the running question: pointer to where the kart is
thread_local float t_askedRadius = 0.0f;  // and how far around it
thread_local uint32_t t_knownFloor = 0;   // the running question began with this floor itself, not with a copy

bool g_tinyKarts = false;  // for the loop that runs

bool BlockAround(uint32_t floor, uint32_t position) {
    const float x = Memory::ReadFloat32(position) - kBlockLeft, z = Memory::ReadFloat32(position + 8) - kBlockTop;
    // The game's three by three cells, cut towards 0 as there, and a unit more: its rounding does not have to be repeated here.
    const auto cell = [](float at) { return int(std::clamp(at, -4.0f * kBlockCell, 130.0f * kBlockCell) / kBlockCell); };
    for (int row = std::max(cell(z - 1.0f) - 1, 0); row <= std::min(cell(z + 1.0f) + 1, kBlockRows - 1); ++row) {
        for (int column = std::max(cell(x - 1.0f) - 1, 0); column <= std::min(cell(x + 1.0f) + 1, kBlockColumns - 1); ++column) {
            if (Memory::Read32(floor + kBlockGrid + 4 * (row * kBlockColumns + column)) != 0) return true;
        }
    }
    return false;
}

// The running kart is about to ask `f`. A kart that made no lists of it in this loop finds those of the last kart that did: only that
// one has to wait for all karts before it.
uint32_t AskFloor(Floor& f) {
    if (f.vtable == kBlocks && t_askedAt != 0) {
        if (g_tinyKarts || t_askedRadius == 1.0f || BlockAround(f.address, t_askedAt)) KartWorkers::WaitForEarlier();
        else if (f.size != 0) return NoBlocks(f);
        TakeFloor(f);
        return f.address;
    }
    if (std::ranges::count(kFree, f.vtable) != 0) return f.address;
    if (f.count == 0) { KartWorkers::WaitForEarlier(); return f.address; }  // of a class not above: in the game's order, as before
    const uint32_t kart = KartWorkers::CurrentKart();
    size_t entry = EntryOf(f, kart);
    // An earlier kart may still be the one that puts it where it belongs, and then asks a copy.
    if (entry == 0 && !f.Still()) KartWorkers::WaitForEarlier();
    if (f.address != t_knownFloor && f.Still()) {
        FloorCopy& c = g_floorCopies[KartWorkers::CurrentThread()][f.index];
        const uint32_t copy = UseCopy(f);
        if (c.kart == kart) return copy;
        if (entry == 0) {
            KartWorkers::WaitForEarlier();
            entry = f.Before(kart);
            if (entry != 0) g_kartBorrowed[kart].push_back({&f, entry});  // those from before the loop stay as they are
        }
        MoveLists(f, copy, entry, false);
        c.kart = kart;
        return copy;
    }
    TakeFloor(f);
    if (entry == 0) {
        KartWorkers::WaitForEarlier();
        entry = f.Before(kart);
    }
    f.LayIn(entry);
    return f.address;
}

// The running kart is about to make its lists of `f` (UpdateKCL), where the last question left the floor. In the game's order the first
// karts of a frame still find a floor that moves where it was a frame ago, the ones from the first question on where it is now. So a kart
// before which nobody has asked yet waits for the earlier ones, to see whether one of them does.
uint32_t ListFloor(Floor& f) {
    if (f.count == 0) { KartWorkers::WaitForEarlier(); return f.address; }
    const uint32_t kart = KartWorkers::CurrentKart();
    if (!f.placed || !f.scaled) KartWorkers::WaitForEarlier();  // one without copies, such as the roulette wheel, is asked in any order too
    if (f.Still()) {
        FloorCopy& c = g_floorCopies[KartWorkers::CurrentThread()][f.index];
        const uint32_t copy = UseCopy(f);
        size_t entry = EntryOf(f, kart);
        if (entry == 0) {  // the same start for all, so that no result depends on which thread came first
            entry = f.NewEntry(kart);
            g_kartFloors[kart].push_back({&f, entry});
            std::erase_if(g_kartBorrowed[kart], [&](const auto& lent) {
                if (lent.first != &f) return false;
                if (c.kart == kart) MoveLists(f, copy, lent.second, true);
                return true;
            });
            MoveLists(f, copy, 0, false);
        } else if (c.kart != kart) {
            MoveLists(f, copy, entry, false);
        }
        c.kart = kart;
        return copy;
    }
    TakeFloor(f);
    if (const size_t entry = EntryOf(f, kart); entry != 0) f.LayIn(entry);
    else g_kartFloors[kart].push_back({&f, f.Add(kart)});
    return f.address;
}

thread_local int t_floorQuestions = 0;
thread_local bool t_listsFloors = false;

// The floor that an address inside a thread's copies stands for; any other address as it is.
uint32_t FloorOf(uint32_t address) {
    const uint32_t inside = address - kFloorCopies;
    if (inside >= kCopiesEach * KartWorkers::kMaxThreads) return address;
    const uint32_t at = inside % kCopiesEach;
    for (const Floor& f : g_floors) {
        if (at >= kOwnBlocks ? f.vtable == kBlocks : at / kCopySize == f.index) return f.address;
    }
    return address;
}

// A floor that is hit notes itself in the kart's record. If that was a copy, the kart gets the floor.
void ForgetCopy(uint32_t hits) {
    const uint32_t record = hits != 0 ? Memory::Read32(hits + 0x58) : 0;
    if (record == 0) return;
    const uint32_t noted = Memory::Read32(record + 4), floor = FloorOf(noted);
    if (floor != noted) Memory::Write32(record + 4, floor);
}

struct FloorQuestion {
    explicit FloorQuestion(const CpuContext* ctx, bool knownFirst) : outer(std::exchange(t_askedAt, ctx->gpr[4])),
        outerRadius(std::exchange(t_askedRadius, float(ctx->fpr[1].d))), outerKnown(std::exchange(t_knownFloor, 0u)) {
        ++t_floorQuestions;
        if (KartWorkers::CurrentThread() >= 0 && knownFirst) hits = ctx->gpr[7];
        if (!knownFirst || KartWorkers::CurrentThread() < 0 || Memory::Read16(ctx->gpr[3] + 4) == 0 || ctx->gpr[7] == 0) return;
        const uint32_t known = Memory::Read32(ctx->gpr[7] + 0x58);
        if (known == 0 || (Memory::Read32(known) & 0x100) == 0) return;
        const uint32_t floor = FloorOf(Memory::Read32(known + 4));  // a copy if one question asks another
        if (Floor* f = g_floorsRun ? FindFloor(floor) : nullptr) {
            const uint32_t asked = AskFloor(*f);
            if (asked == floor) { t_knownFloor = floor; return; }
            // The question takes the floor from here, and passes over it when it comes to it again.
            Memory::Write32(known + 4, asked);
        } else if (floor != 0) {
            KartWorkers::WaitForEarlier();
        }
    }
    const uint32_t outer;
    const float outerRadius;
    const uint32_t outerKnown;
    uint32_t hits = 0;  // what the kart gets to know: a pointer to the floor it touches most is at +0x58 -> +4
    ~FloorQuestion() {
        ForgetCopy(hits);
        t_knownFloor = outerKnown;
        t_askedAt = outer;
        t_askedRadius = outerRadius;
        if (--t_floorQuestions == 0) LeaveFloor();
    }
};

// After a question worked something out.
void NoteFloor(uint32_t address, std::atomic<bool> Floor::*what) {
    if (KartWorkers::CurrentThread() < 0) return;
    if (Floor* f = FindFloor(address)) f->*what = true;
}

// Would a question find the floor where it is already? Asks it, looks and puts everything back.
void LookWhetherItMoves(CpuContext* ctx, Floor& f) {
    uint8_t floor[kFloorMostEnd - kFloorFrom], before[kMaxControllers][kControllerSize];
    const uint32_t size = f.end - kFloorFrom, unit = Memory::Read32(f.address + kFloorUnit);
    uint8_t* const at = Memory::GetPointer(f.address + kFloorFrom, size);
    std::memcpy(floor, at, size);
    const uint32_t flags = unit != 0 ? Memory::Read32(unit + kUnitFlags) : 0;
    for (int i = 0; i < f.count; ++i) std::memcpy(before[i], Memory::GetPointer(f.controllers[i], kControllerSize), kControllerSize);
    const auto same = [&] {
        for (int i = 0; i < f.count; ++i) if (std::memcmp(before[i], Memory::GetPointer(f.controllers[i], kPlaceSize), kPlaceSize) != 0) return false;
        return true;
    };
    const CpuContext start = *ctx;
    std::atomic<bool>* const found[] = {&f.placed, &f.scaled};
    for (const uint32_t function : {0x120u, 0x124u}) {
        ctx->gpr[3] = f.address;
        ctx->gpr[4] = 0;  // frames back
        InvokeIndirectCpu(Memory::Read32(Memory::Read32(f.address) + function), ctx);
        *found[function == 0x124u] = same();
        *ctx = start;
        for (int i = 0; i < f.count; ++i) std::memcpy(Memory::GetPointer(f.controllers[i], kControllerSize), before[i], kControllerSize);
        std::memcpy(at, floor, size);
        if (unit != 0) Memory::Write32(unit + kUnitFlags, flags);
    }
}
}  // namespace

// From kart_loops.cpp, around a loop on several threads.
void KartGates_BeginFloors(CpuContext* ctx, uint32_t karts) {
    const uint32_t manager = Memory::Read32(kFloorMgr), floors = Memory::IsObjectRam(manager) ? Memory::Read32(manager + 8) : 0;
    const uint32_t count = Memory::IsObjectRam(floors) ? Memory::Read16(manager + 4) : 0;
    if (g_floors.size() != count) g_floors.clear(), g_floors.resize(count);
    g_tinyKarts = Chaos::SmallestSize() < kTiny;
    for (auto* const floorsOf : {&g_kartFloors, &g_kartBorrowed}) {
        floorsOf->resize(karts);
        for (auto& k : *floorsOf) k.clear();
    }
    ++g_floorLoop;
    g_floorsRun = true;
    for (uint32_t i = 0; i < count; ++i) {
        Floor& f = g_floors[i];
        f.address = Memory::Read32(floors + 4 * i);
        f.index = i;
        f.copied = f.placed = f.scaled = false;
        if (f.kept.empty()) f.kept.emplace_back();
        f.end = 0;
        f.count = 0;
        f.karts.assign(1, 0);
        f.inside = f.last = 0;
        const uint32_t vtable = f.vtable = Memory::Read32(f.address), makes = Memory::Read32(vtable + 0xE0);
        for (const auto& kind : kFloorKinds) {
            if (kind.is != vtable && kind.is != makes) continue;
            if (vtable == kStarGate) break;
            f.end = kind.end;
            for (const uint32_t field : kind.controllers) {
                const uint32_t controller = field != 0 ? Memory::Read32(f.address + field) : 0;
                // A piece that falls has the same one twice: counted twice, its lists from before the loop would go over the last kart's.
                if (controller == 0 || std::count(f.controllers, f.controllers + f.count, controller) != 0) continue;
                f.controllers[f.count] = controller;
                f.lists[f.count++] = Memory::Read32(controller);
            }
            break;
        }
        // The game's heap keeps a block's size in front of it, behind the letters "UD".
        const uint32_t size = Memory::Read16(f.address - 0x10) == 0x5544 ? Memory::Read32(f.address - 0xC) : 0;
        f.size = f.vtable == kBlocks ? (size <= kOwnSphere - kOwnBlocks ? size : 0) : i < kMostCopies && f.end <= size && size <= (f.vtable == kWheel ? kCopiedWheel : kCopiedFloor) ? size : 0;
        if (f.count != 0) LookWhetherItMoves(ctx, f);
    }
}
// A floor is left with the lists of the last kart that made some.
void KartGates_EndFloors() {
    g_floorsRun = false;
    for (Floor& f : g_floors) {
        if (f.copied) TakeBack(f), f.Copy(f.inside = f.last, false);
        else f.LayIn(f.last);
    }
}

// A floor works out its place (vtable +0x120) and its scale (+0x124): the functions of all classes above.
extern "C" void KartGate_FloorPlace_8081ad6c(CpuContext* ctx) {
    const uint32_t floor = ctx->gpr[3];
    MKW_GUEST_NEXT(8081AD6C)(ctx);
    NoteFloor(floor, &Floor::placed);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081AD6C, KartGate_FloorPlace_8081ad6c, "KartGate_FloorPlace_8081ad6c");

extern "C" void KartGate_FloorPlace_80812850(CpuContext* ctx) {
    const uint32_t floor = ctx->gpr[3];
    MKW_GUEST_NEXT(80812850)(ctx);
    NoteFloor(floor, &Floor::placed);
}
REGISTER_NATIVE_WRAPPER_AS(0x80812850, KartGate_FloorPlace_80812850, "KartGate_FloorPlace_80812850");

extern "C" void KartGate_FloorPlace_80818334(CpuContext* ctx) {
    const uint32_t floor = ctx->gpr[3];
    MKW_GUEST_NEXT(80818334)(ctx);
    NoteFloor(floor, &Floor::placed);
}
REGISTER_NATIVE_WRAPPER_AS(0x80818334, KartGate_FloorPlace_80818334, "KartGate_FloorPlace_80818334");

extern "C" void KartGate_FloorScale_8081af28(CpuContext* ctx) {
    const uint32_t floor = ctx->gpr[3];
    MKW_GUEST_NEXT(8081AF28)(ctx);
    NoteFloor(floor, &Floor::scaled);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081AF28, KartGate_FloorScale_8081af28, "KartGate_FloorScale_8081af28");

extern "C" void KartGate_FloorScale_80818674(CpuContext* ctx) {
    const uint32_t floor = ctx->gpr[3];
    MKW_GUEST_NEXT(80818674)(ctx);
    NoteFloor(floor, &Floor::scaled);
}
REGISTER_NATIVE_WRAPPER_AS(0x80818674, KartGate_FloorScale_80818674, "KartGate_FloorScale_80818674");

// ObjectsKCLMgr::UpdateKCL: goes through the floors near the kart, and each makes its lists.
extern "C" void KartGate_ListFloors_8081b7cc(CpuContext* ctx) {
    t_listsFloors = true;
    MKW_GUEST_NEXT(8081B7CC)(ctx);
    t_listsFloors = false;
    LeaveFloor();
}
MKW_NATIVE_KEEPS_FPRS(KartGate_ListFloors_8081b7cc);
REGISTER_NATIVE_WRAPPER_AS(0x8081B7CC, KartGate_ListFloors_8081b7cc, "KartGate_ListFloors_8081b7cc");

// From entity_manager.cpp: the running kart has found a floor near it and goes on to it, in a question or in UpdateKCL. Nothing else
// looks for floors.
// Returns what it is to go on to: the floor or the thread's copy of it.
uint32_t KartGates_FoundFloor(uint32_t address) {
    if (KartWorkers::CurrentThread() < 0) return address;
    // A floor without lists (Ghost Valley 2's blocks, the belts of Toad's Factory): what it is called for is empty.
    if (t_listsFloors && Memory::Read32(Memory::Read32(address) + 0xE0) == kNoLists) return address;
    Floor* const f = g_floorsRun ? FindFloor(address) : nullptr;
    if (f == nullptr) { KartWorkers::WaitForEarlier(); return address; }  // not one of the manager's, or in another loop
    return t_listsFloors ? ListFloor(*f) : AskFloor(*f);
}

// From kart_loops.cpp: a kart is through. A later one may ask with its lists.
void KartGates_KeepLists(int thread, uint32_t kart) {
    if (kart >= g_kartFloors.size()) return;
    for (const auto* const floorsOf : {&g_kartFloors[kart], &g_kartBorrowed[kart]}) {
        for (const auto& [f, entry] : *floorsOf) {
            if (f->index >= kMostCopies) continue;
            const FloorCopy& c = g_floorCopies[thread][f->index];
            if (c.loop == g_floorLoop && c.kart == kart) MoveLists(*f, CopyOf(*f, thread), entry, true);
        }
    }
}

extern "C" void KartGate_Floor_8081b870(CpuContext* ctx) {
    const FloorQuestion question(ctx, false);
    MKW_GUEST_NEXT(8081B870)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081B870, KartGate_Floor_8081b870, "KartGate_Floor_8081b870");

extern "C" void KartGate_Floor_8081b940(CpuContext* ctx) {
    const FloorQuestion question(ctx, false);
    MKW_GUEST_NEXT(8081B940)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081B940, KartGate_Floor_8081b940, "KartGate_Floor_8081b940");

extern "C" void KartGate_Floor_8081ba10(CpuContext* ctx) {
    const FloorQuestion question(ctx, true);
    MKW_GUEST_NEXT(8081BA10)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081BA10, KartGate_Floor_8081ba10, "KartGate_Floor_8081ba10");

extern "C" void KartGate_Floor_8081bb54(CpuContext* ctx) {
    const FloorQuestion question(ctx, true);
    MKW_GUEST_NEXT(8081BB54)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081BB54, KartGate_Floor_8081bb54, "KartGate_Floor_8081bb54");

extern "C" void KartGate_Floor_8081bc98(CpuContext* ctx) {
    const FloorQuestion question(ctx, false);
    MKW_GUEST_NEXT(8081BC98)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081BC98, KartGate_Floor_8081bc98, "KartGate_Floor_8081bc98");

extern "C" void KartGate_Floor_8081bd70(CpuContext* ctx) {
    const FloorQuestion question(ctx, false);
    MKW_GUEST_NEXT(8081BD70)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081BD70, KartGate_Floor_8081bd70, "KartGate_Floor_8081bd70");

extern "C" void KartGate_Floor_8081be48(CpuContext* ctx) {
    if (StartGrid::OnlyCourseFloor()) { ctx->gpr[3] = 0; return; }  // what it answers on a course without moving floors
    const FloorQuestion question(ctx, true);
    MKW_GUEST_NEXT(8081BE48)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081BE48, KartGate_Floor_8081be48, "KartGate_Floor_8081be48");

extern "C" void KartGate_Floor_8081bfa0(CpuContext* ctx) {
    const FloorQuestion question(ctx, true);
    MKW_GUEST_NEXT(8081BFA0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081BFA0, KartGate_Floor_8081bfa0, "KartGate_Floor_8081bfa0");

extern "C" void KartGate_Floor_8081c0f8(CpuContext* ctx) {
    const FloorQuestion question(ctx, false);
    MKW_GUEST_NEXT(8081C0F8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081C0F8, KartGate_Floor_8081c0f8, "KartGate_Floor_8081c0f8");

extern "C" void KartGate_Floor_8081c1e8(CpuContext* ctx) {
    const FloorQuestion question(ctx, false);
    MKW_GUEST_NEXT(8081C1E8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081C1E8, KartGate_Floor_8081c1e8, "KartGate_Floor_8081c1e8");

extern "C" void KartGate_Floor_8081c2d8(CpuContext* ctx) {
    const FloorQuestion question(ctx, true);
    MKW_GUEST_NEXT(8081C2D8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081C2D8, KartGate_Floor_8081c2d8, "KartGate_Floor_8081c2d8");

extern "C" void KartGate_Floor_8081c43c(CpuContext* ctx) {
    const FloorQuestion question(ctx, true);
    MKW_GUEST_NEXT(8081C43C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081C43C, KartGate_Floor_8081c43c, "KartGate_Floor_8081c43c");

extern "C" void KartGate_Floor_8081c5a0(CpuContext* ctx) {
    const FloorQuestion question(ctx, false);
    MKW_GUEST_NEXT(8081C5A0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081C5A0, KartGate_Floor_8081c5a0, "KartGate_Floor_8081c5a0");

extern "C" void KartGate_Floor_8081c6b4(CpuContext* ctx) {
    const FloorQuestion question(ctx, false);
    MKW_GUEST_NEXT(8081C6B4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081C6B4, KartGate_Floor_8081c6b4, "KartGate_Floor_8081c6b4");

extern "C" void KartGate_Floor_8081c7c8(CpuContext* ctx) {
    const FloorQuestion question(ctx, true);
    MKW_GUEST_NEXT(8081C7C8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8081C7C8, KartGate_Floor_8081c7c8, "KartGate_Floor_8081c7c8");

extern "C" void KartGate_Floor_8081c958(CpuContext* ctx) {
    const FloorQuestion question(ctx, true);
    MKW_GUEST_NEXT(8081C958)(ctx);
}
MKW_NATIVE_KEEPS_FPRS(KartGate_Floor_8081c958);
REGISTER_NATIVE_WRAPPER_AS(0x8081C958, KartGate_Floor_8081c958, "KartGate_Floor_8081c958");
