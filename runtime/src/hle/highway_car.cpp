// mkw100: Moonview Highway's cars in the air.
//
// Objects::HighwayCar::Update calls 0x806D827C each frame for a car that was hit. How far it has turned over is
// worked out from: +0x1C0 frames since the hit, +0x204 turn a frame, +0x208 frames until it lands (measured at the
// landing, and divided by from then on), +0x220 whether it landed once. nw4r::math::SinFIdx and CosFIdx bring an angle
// down in steps of a whole turn, so an endless one never comes back: a 10,240-racer race stopped for good that way
// after its results (25.12.2026, last calls 0x806D84C4 -> 0x806B3AC4 -> 0x802303BC). The
// car keeps a flag per racer who touched it, 12 of them, right before these values (+0x1B1): racer 12 marked it as hit without any
// of them being set, racer 111 as landed. Those writes now go elsewhere (array-sites.txt); should the values be wrong
// all the same, they are logged and the car goes on with those of a fresh hit.

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "guest_abi/guest_abi.h"
#include "memory.h"
#include "runtime_log.h"

#include <cmath>
#include <cstdint>

namespace {

constexpr uint32_t kCarHit = 0x1BD, kCarFrames = 0x1C0, kCarTurn = 0x204, kCarFlight = 0x208, kCarLanded = 0x220;
constexpr float kCarFlightFresh = 200.0f / 3.0f, kCarTurnFresh = 390.0f / kCarFlightFresh;  // as 0x806D7EA4 works them out
constexpr uint32_t kCarFramesMost = 216000;  // an hour; a tumble takes a few seconds

bool CarValueOk(float value, float least, float most) { return std::isfinite(value) && value >= least && value <= most; }

} // namespace

extern "C" void HighwayCar_Tumble_806d827c(CpuContext* ctx) {
    const uint32_t car = ctx->gpr[3], frames = Memory::Read32(car + kCarFrames);
    const float turn = Memory::ReadFloat32(car + kCarTurn), flight = Memory::ReadFloat32(car + kCarFlight);
    if (frames > kCarFramesMost || !CarValueOk(turn, -1000.0f, 1000.0f) || !CarValueOk(flight, 1.0f, float(kCarFramesMost))) {
        static uint32_t logged = 0;
        if (logged++ < 20) {
            RT_LOGF("highway-car", "car 0x%08X: tumble put right, frames %u, turn %g (0x%08X), flight %g (0x%08X), hit %u, landed %u %u, kind %u, at (%.0f, %.0f, %.0f)\n",
                   car, frames, turn, Memory::Read32(car + kCarTurn), flight, Memory::Read32(car + kCarFlight), Memory::Read8(car + kCarHit),
                   Memory::Read8(car + kCarLanded), Memory::Read8(car + kCarLanded + 1), Memory::Read32(car + 0x154),
                   Memory::ReadFloat32(car + 0x30), Memory::ReadFloat32(car + 0x34), Memory::ReadFloat32(car + 0x38));
        }
        Memory::WriteFloat32(car + kCarTurn, kCarTurnFresh);
        Memory::WriteFloat32(car + kCarFlight, kCarFlightFresh);
        if (frames > kCarFramesMost) Memory::Write32(car + kCarFrames, 0);
    }
    MKW_GUEST_NEXT(806D827C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806D827C, HighwayCar_Tumble_806d827c, "HighwayCar_Tumble_806d827c");
