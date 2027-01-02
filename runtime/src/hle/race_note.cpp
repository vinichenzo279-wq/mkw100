#include "race_note.h"

#include "course_names.h"
#include "guest_abi/guest_region.h"
#include "guest_abi/wide_bytes.h"
#include "hle/netplay.h"
#include "memory.h"
#include "runtime_log.h"
#include "runtime_product.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>

namespace {
constexpr uint32_t kNoteScenario = 0x20;
constexpr uint32_t kNoteGameMode = 0xB50;   // 0 Grand Prix, 1 VS, 2 time trial, 3 battle, 7 to 10 over the internet
constexpr uint32_t kNoteGameType = 0xB54;   // 0 a race, 5 the flight over the course, others: the title's races, the prize giving
constexpr uint32_t kNoteStage = 0x28;
constexpr uint32_t kNoteSteps = 0x20;

std::mutex g_noteMutex;
std::string g_noteRace;
std::atomic<uint32_t> g_noteStage{0}, g_noteSteps{0};
std::atomic<bool> g_noteOver{false};        // another scene came after it: the menus

std::string DescribeRace(uint32_t racedata) {
    const uint32_t scenario = racedata + kNoteScenario;
    const uint32_t racers = WideBytes::Read(racedata + 0x24);
    uint32_t players = 0;
    for (uint32_t i = 0; i < std::min(racers, 12u); ++i) players += Memory::Read32(scenario + 8 + i * 0xF0 + 0x10) == 0;
    const uint32_t mode = Memory::Read32(scenario + kNoteGameMode);
    const uint32_t id = Memory::Read32(racedata + 0xB68);
    std::string text = std::to_string(racers) + (racers == 1 ? " racer, " : " racers, ");
    const auto course = std::find_if(kCourseNames.begin(), kCourseNames.end(), [&](const CourseName& c) { return c.id == id; });
    // A mod's courses have names of their own, which only it knows.
    if (RuntimeProduct::IsRetroRewind() || course == kCourseNames.end()) text += (mode == 3 ? "arena " : "track ") + std::to_string(id);
    else text += course->name;
    text += mode == 0 ? ", Grand Prix" : mode == 1 ? ", VS race" : mode == 2 ? ", time trial" : mode == 3 ? ", battle" : ", mode " + std::to_string(mode);
    if (Netplay::Active()) return text + ", online";
    if (players > 1) return text + ", " + std::to_string(players) + " players on one screen";
    return text + ", offline";
}
} // namespace

namespace RaceNote {
void SetUp(uint32_t racedata) {
    if (const uint32_t type = Memory::Read32(racedata + kNoteScenario + kNoteGameType); type != 0 && type != 5) return;   // the title's races
    std::string now = DescribeRace(racedata);
    std::lock_guard lock(g_noteMutex);
    if (g_noteOver || now != g_noteRace) RT_LOGF("race", "%s\n", now.c_str());      // the flight over the course and the race after it are one
    g_noteRace = std::move(now);
    g_noteStage = g_noteSteps = 0;
    g_noteOver = false;
}

void NewScene() {
    if (g_noteStage != 0) g_noteOver = true;    // a race was set up before its scene, and had no step yet
}

void Step(uint32_t raceinfo) {
    g_noteStage.store(Memory::Read32(raceinfo + kNoteStage) + 1, std::memory_order_relaxed);
    g_noteSteps.store(Memory::Read32(raceinfo + kNoteSteps), std::memory_order_relaxed);
}

std::string Line() {
    // The thread that holds it may be the one that stopped.
    const std::unique_lock lock(g_noteMutex, std::try_to_lock);
    if (!lock.owns_lock() || g_noteRace.empty()) return {};
    const uint32_t stage = g_noteStage.load(std::memory_order_relaxed), steps = g_noteSteps.load(std::memory_order_relaxed);
    if (g_noteOver) return g_noteRace + "; it was over, the game was in the menus";
    if (stage == 0) return g_noteRace + "; it was still loading";
    if (stage <= 2) return g_noteRace + "; before GO";
    const std::string seconds = std::to_string(steps / 60);     // the game's own, also when it runs slower than that
    return g_noteRace + (stage == 3 ? "; " + seconds + " seconds into the race" : "; after the finish");
}
} // namespace RaceNote
