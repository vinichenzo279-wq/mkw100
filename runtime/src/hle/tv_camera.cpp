// mkw100: see tv_camera.h.
//
// The game's race camera goes on following the player's racer. When it has worked out where it is (RaceCamera::Update), its view is
// made from the position (+0x64), the point it looks at (+0x70) and up (+0x7C): here those of our own camera take their place. They
// stay until the next RaceCamera::Update, so that everything that asks for the camera in between (what is drawn, how far karts
// are, sound) gets ours; then the game gets its own back, which it goes on from.

#include "hle/tv_camera.h"
#include "save_state.h"

#include "abi_bridge.h"
#include "guest_abi/player_slots.h"
#include "guest_abi/wide_bytes.h"
#include "guest_function_imports.h"
#include "hle/chaos.h"
#include "hle/knockout.h"
#include "hle/netplay.h"
#include "hle/race_studio.h"
#include "local_vs.h"
#include "memory.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr uint32_t kTvRacedata = 0x809BD728;     // Racedata*: racers +0x24
constexpr uint32_t kTvRaceinfo = 0x809BD730;     // Raceinfo*: frames +0x20, stage +0x28 (2: the race runs)
constexpr uint32_t kTvKarts = 0x809C18F8;        // Kart::Manager*: array of karts +0x20
constexpr uint32_t kTvCameraManager = 0x809C19B8;  // RaceCameraMgr*: array of cameras +0x14
constexpr uint32_t kTvOnRespawn = 0x805A49BC;    // RaceCamera::OnRespawn(this): at once behind its kart
constexpr uint32_t kTvPosition = 0x64;           // EGG::LookAtCamera: position, target, up

constexpr std::array<const char*, TvCamera::kViews> kTvNames{{"Behind you", "Behind the leader", "The biggest crowd", "TV: a new view every few seconds"}};
constexpr std::array<std::string_view, TvCamera::kViews> kTvWords{{"you", "leader", "crowd", "tv"}};

// How a view follows its kart, in course units: behind (in front if negative) and above it, and how far above it it looks.
struct TvShot { TvCamera::View who; float behind, above, look; };
constexpr TvShot kTvBehind{TvCamera::kLeader, 620, 230, 110};
constexpr TvShot kTvAbove{TvCamera::kCrowd, 1700, 1000, 0};
constexpr std::array<TvShot, 4> kTvTurns{{kTvBehind, kTvAbove, {TvCamera::kLeader, -900, 330, 60}, {TvCamera::kYou, 620, 230, 110}}};
constexpr uint32_t kTvTurn = 8 * 60;      // race steps for each
constexpr uint32_t kTvCrowdAgain = 600;   // the crowd view looks for a bigger one this often
constexpr float kTvCell = 2500.0f;        // a crowd: karts on a square this big

std::atomic<int> g_tvView{TvCamera::kYou};

// Game thread.
struct Tv {
    uint32_t raceinfo = 0, frame = 0;
    int view = TvCamera::kYou;
    TvShot shot = kTvBehind;
    bool on = false;          // the camera is ours
    bool cut = true;          // the next picture starts a new view
    uint32_t racer = 0, turn = 0, since = 0, placed = 0;
    std::array<float, 3> along{0, 0, 1};  // where the kart is heading, slowly followed
    bool swapped = false;
    std::array<uint32_t, 9> own{};        // the game's position, target and up
};
Tv g_tv;
MKW_SAVE_STATE(g_tv);

struct TvVec { float x = 0, y = 0, z = 0; };
TvVec TvRead(uint32_t at) { return {Memory::ReadFloat32(at), Memory::ReadFloat32(at + 4), Memory::ReadFloat32(at + 8)}; }

uint32_t TvPointers(uint32_t racer) {
    const uint32_t manager = Memory::Read32(kTvKarts);
    const uint32_t karts = Memory::IsObjectRam(manager) ? Memory::Read32(manager + 0x20) : 0;
    const uint32_t kart = Memory::IsObjectRam(karts) ? Memory::Read32(karts + 4 * racer) : 0;
    const uint32_t pointers = Memory::IsObjectRam(kart) ? Memory::Read32(kart) : 0;
    return Memory::IsObjectRam(pointers) ? pointers : 0;
}

// The kart's place (its body's physics, as chaos.cpp reads it) and the direction it moves in, which the game's camera follows too.
bool TvKart(uint32_t racer, TvVec& at, TvVec& along) {
    const uint32_t pointers = TvPointers(racer);
    const uint32_t body = pointers != 0 ? Memory::Read32(pointers + 8) : 0, movement = pointers != 0 ? Memory::Read32(pointers + 0x28) : 0;
    const uint32_t holder = Memory::IsObjectRam(body) ? Memory::Read32(body + 0x90) : 0;
    const uint32_t physics = Memory::IsObjectRam(holder) ? Memory::Read32(holder + 4) : 0;
    if (!Memory::IsObjectRam(physics) || !Memory::IsObjectRam(movement)) return false;
    at = TvRead(physics + 0x68);
    along = TvRead(movement + 0x80);
    return std::isfinite(at.x + at.y + at.z) && std::isfinite(along.x + along.y + along.z);
}

// The racer in the best place who is still driving.
uint32_t TvLeader(uint32_t raceinfo, uint32_t racers) {
    const uint32_t players = Memory::Read32(raceinfo + 0xC), ranking = Memory::Read32(raceinfo + 0x18);
    if (!Memory::IsObjectRam(players) || !Memory::IsObjectRam(ranking)) return 0;
    for (uint32_t place = 0; place < racers; ++place) {
        const uint32_t id = WideBytes::Read(ranking + place);
        const uint32_t player = id < racers ? Memory::Read32(players + 4 * id) : 0;
        if (Memory::IsObjectRam(player) && (Memory::Read32(player + 0x38) & 2) == 0) return id;
    }
    return 0;
}

// The kart nearest to the middle of the fullest square, and how full that is.
uint32_t TvCrowd(uint32_t racers, uint32_t& size) {
    struct Square { uint32_t karts = 0; double x = 0, z = 0; };
    std::unordered_map<uint64_t, Square> squares;
    struct Kart { uint32_t id; uint64_t square; float x, z; };
    std::vector<Kart> karts;
    karts.reserve(racers);
    for (uint32_t id = 0; id < racers; ++id) {
        TvVec at, along;
        if (Knockout::Out(id) || !TvKart(id, at, along)) continue;
        const uint64_t key = uint64_t(uint32_t(int32_t(std::floor(at.x / kTvCell)))) << 32 | uint32_t(int32_t(std::floor(at.z / kTvCell)));
        Square& square = squares[key];
        ++square.karts;
        square.x += at.x;
        square.z += at.z;
        karts.push_back({id, key, at.x, at.z});
    }
    size = 0;
    uint64_t fullest = 0;
    Square most;
    for (const auto& [key, square] : squares) {
        if (square.karts > most.karts || (square.karts == most.karts && key < fullest)) { most = square; fullest = key; }
    }
    uint32_t best = 0;
    double nearest = 1e30;
    for (const Kart& kart : karts) {
        if (kart.square != fullest) continue;
        const double dx = kart.x - most.x / most.karts, dz = kart.z - most.z / most.karts, away = dx * dx + dz * dz;
        if (away < nearest) { nearest = away; best = kart.id; }
    }
    size = most.karts;
    return best;
}

void TvShow(const TvShot& shot, uint32_t racer, uint32_t frame) {
    g_tv.shot = shot;
    g_tv.racer = racer;
    g_tv.since = frame;
    g_tv.cut = true;
}

void TvGiveBack(uint32_t camera) {
    if (!g_tv.swapped) return;
    g_tv.swapped = false;
    for (uint32_t i = 0; i < 9; ++i) Memory::Write32(camera + kTvPosition + 4 * i, g_tv.own[i]);
}

// Not the race of g_tv any more, or not running: left to the menu, or a new one that has not stepped yet.
bool TvSameRace() {
    const uint32_t raceinfo = Memory::Read32(kTvRaceinfo);
    return Memory::IsObjectRam(raceinfo) && raceinfo == g_tv.raceinfo && Memory::Read32(raceinfo + 0x20) >= g_tv.frame;
}

uint32_t TvRaceCamera() {
    const uint32_t manager = Memory::Read32(kTvCameraManager);
    const uint32_t cameras = Memory::IsObjectRam(manager) ? Memory::Read32(manager + 0x14) : 0;
    return Memory::IsObjectRam(cameras) ? Memory::Read32(cameras) : 0;
}

} // namespace

const char* TvCamera::Name(int view) { return kTvNames[size_t(std::clamp(view, 0, kViews - 1))]; }
void TvCamera::Set(int view) { g_tvView = std::clamp(view, 0, kViews - 1); }
int TvCamera::Current() { return g_tvView; }

int TvCamera::ByWord(std::string_view word) {
    const auto it = std::find(kTvWords.begin(), kTvWords.end(), word);
    return it == kTvWords.end() ? -1 : int(it - kTvWords.begin());
}

bool TvCamera::ParseArgument(std::string_view arg) {
    constexpr std::string_view kStart = "--race-camera=";
    if (!arg.starts_with(kStart)) return false;
    const int view = ByWord(arg.substr(kStart.size()));
    if (view < 0) throw std::invalid_argument("--race-camera expects you, leader, crowd or tv");
    g_tvView = view;
    return true;
}

void TvCamera::RaceFrame(uint32_t raceinfo) {
    Tv& tv = g_tv;
    const uint32_t frame = Memory::Read32(raceinfo + 0x20), stage = Memory::Read32(raceinfo + 0x28);
    const uint32_t racedata = Memory::Read32(kTvRacedata);
    if (raceinfo != tv.raceinfo || frame < tv.frame) {
        tv = Tv{};
        tv.raceinfo = raceinfo;
    }
    tv.frame = frame;
    int view = g_tvView;
    if (view == kYou && Knockout::Out(0)) view = kLeader;  // your own kart is gone
    const uint32_t racers = Memory::IsObjectRam(racedata) ? std::min<uint32_t>(WideBytes::Read(racedata + 0x24), PlayerSlots::kMaxPlayers) : 0;
    if (view == kYou || stage != 2 || racers < 2 || Netplay::Active() || LocalVs::LocalPlayers() > 1) {
        tv.on = false;
        tv.view = kYou;
        return;
    }
    const auto look = [&](TvShot shot) {
        if (shot.who == kYou && Knockout::Out(0)) shot.who = kLeader;
        uint32_t size = 0;
        const uint32_t racer = shot.who == kLeader ? TvLeader(raceinfo, racers) : shot.who == kCrowd ? TvCrowd(racers, size) : 0;
        TvShow(shot, racer, frame);
        RT_LOGF("tv-camera", "race frame %u: racer %u (%s%s)\n", frame, racer, shot.who == kLeader ? "the leader" : shot.who == kCrowd ? "the crowd, karts " : "you",
                shot.who == kCrowd ? std::to_string(size).c_str() : "");
    };
    if (view != tv.view) {
        tv.view = view;
        tv.turn = 0;
        look(view == kTv ? kTvTurns[0] : view == kCrowd ? kTvAbove : kTvBehind);
    } else if (view == kTv && frame - tv.since >= kTvTurn) {
        look(kTvTurns[++tv.turn % kTvTurns.size()]);
    } else if (view == kLeader && frame - tv.since >= 60) {  // somebody else is ahead for a second
        if (TvLeader(raceinfo, racers) != tv.racer) look(kTvBehind); else tv.since = frame;
    } else if (view == kCrowd && frame - tv.since >= kTvCrowdAgain) {
        look(kTvAbove);
    } else if (Knockout::Out(tv.racer)) {
        look(tv.shot);
    }
    tv.on = true;
}

bool TvCamera::Place(uint32_t camera) {
    Tv& tv = g_tv;
    if (!tv.on || camera != TvRaceCamera() || !TvSameRace()) return false;
    TvVec at, along;
    if (!TvKart(tv.racer, at, along)) return false;
    const float length = std::sqrt(along.x * along.x + along.y * along.y + along.z * along.z);
    if (length > 0.01f) {
        const float follow = tv.cut ? 1.0f : tv.frame != tv.placed ? 0.08f : 0.0f;
        tv.along[0] += (along.x / length - tv.along[0]) * follow;
        tv.along[1] += (along.y / length - tv.along[1]) * follow;
        tv.along[2] += (along.z / length - tv.along[2]) * follow;
    }
    tv.cut = false;
    tv.placed = tv.frame;
    const float now = std::max(0.01f, std::sqrt(tv.along[0] * tv.along[0] + tv.along[1] * tv.along[1] + tv.along[2] * tv.along[2]));
    const float kart = Chaos::RacerSize(tv.racer), size = kart > 1.0f ? kart : std::sqrt(kart);  // a small one looks small
    const float back = tv.shot.behind * size / now;
    const std::array<float, 9> ours{at.x - tv.along[0] * back, at.y - tv.along[1] * back + tv.shot.above * size, at.z - tv.along[2] * back,
                                    at.x, at.y + tv.shot.look * size, at.z, 0.0f, 1.0f, 0.0f};
    for (uint32_t i = 0; i < 9; ++i) {
        const uint32_t place = camera + kTvPosition + 4 * i;
        if (!tv.swapped) tv.own[i] = Memory::Read32(place);
        Memory::WriteFloat32(place, ours[i]);
    }
    tv.swapped = true;
    return true;
}

// RaceCamera::Update(this, paused)
extern "C" void TvCamera_Update_805a21d0(CpuContext* ctx) {
    const uint32_t camera = ctx->gpr[3];
    if (g_tv.swapped && !TvSameRace()) g_tv.swapped = false;  // the camera of a race that is over
    if (g_tv.swapped && camera == TvRaceCamera()) {
        TvGiveBack(camera);
        if (!g_tv.on && !Knockout::Out(0) && Memory::Read32(g_tv.raceinfo + 0x28) == 2) {  // back to the player's own kart
            const CpuContext saved = *ctx;
            InvokeIndirectCpu(kTvOnRespawn, ctx);
            *ctx = saved;
        }
    }
    const int buttons = !g_tv.on && camera == TvRaceCamera() ? RaceStudio::LookBack(ctx) : -1;
    MKW_GUEST_NEXT(805A21D0)(ctx);
    RaceStudio::LookedBack(ctx, buttons, (Memory::Read16(camera + 0x334) & 0x20) != 0);
}
REGISTER_NATIVE_WRAPPER_AS(0x805A21D0, TvCamera_Update_805a21d0, "TvCamera_Update_805a21d0");
