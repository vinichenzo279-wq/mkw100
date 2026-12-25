// mkw100: save states (save_state.h). One state, kept in memory, for the race that runs.
//
// It is taken and put back at one place: where the game's main loop begins a frame. The last picture is done there, no kart moves, and
// the game's other threads wait for something; if one does not, the state waits a frame. What it holds:
//
//   the guest's memory    every piece once, through the host's view of it, without the pages that are all zero (most of them)
//   the guest's threads   each has a stack of the host with the translated functions it is in, and registers (host_context.h)
//   our own variables     those named with MKW_SAVE_STATE next to them, and the parts that need more than a copy
//
// Left alone: the pictures and textures (the game sends all it draws anew each frame; a texture is read again where its memory changed),
// the sound that is already on its way to the speakers, files, settings, and the controllers.
//
// Both happen on a stack of their own (GuestFiberManager::SaveStateBeside), as the main thread's is one of those to put back. So the call
// that kept the state returns once more after each load, as setjmp does: nothing on the main thread's stack may own memory at that point.

#include "save_state.h"

#include "abi_bridge.h"
#include "fiber_manager.h"
#include "guest_flat_memory.h"
#include "guest_function_imports.h"
#include "gx_guest_write.h"
#include "gx_worker.h"
#include "hle/audio/ax_dsp.h"
#include "hle/netplay.h"
#include "host_context.h"
#include "memory.h"
#include "race_recorder.h"
#include "runtime_log.h"

#include <SDL3/SDL_scancode.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

using Fiber::GuestFiberManager;

constexpr uint32_t kSaveStateRacedata = 0x809BD728;   // Racedata*: the race's mode +0xB70, from 7 on it is an online one
constexpr uint32_t kSaveStateRaceFrames = 0x20;       // Raceinfo
constexpr uint32_t kSaveStateOnlineModes = 7;
constexpr size_t kSaveStatePage = 0x1000;
constexpr uint32_t kSaveStatePatience = 120;          // frames to wait for the game's other threads

std::vector<SaveState::Detail::Variable>& SaveStateVariables() {
    static std::vector<SaveState::Detail::Variable> variables;
    return variables;
}
std::vector<SaveState::Part>& SaveStateParts() {
    static std::vector<SaveState::Part> parts;
    return parts;
}
std::mutex& SaveStateNaming() {  // a function's own variables are named when it first runs, on any thread
    static std::mutex mutex;
    return mutex;
}

// One piece of the guest's memory.
struct SaveStateMemory {
    GuestFlat::BackingStore store;
    std::vector<uint32_t> pages;       // those that are not all zero, in order
    std::unique_ptr<uint8_t[]> bytes;  // of these pages
};

struct SaveStateKept {
    bool there = false;
    uint32_t frame = 0;
    uint64_t threads = 0;  // GuestFiberManager::SaveStateThreads
    CpuContext* cpu = nullptr;
    uint32_t hostFp = 0;
    bool niActive = false;
    double niThreshold = 0;
    std::vector<SaveStateMemory> memory;
    std::vector<std::shared_ptr<void>> variables;  // as in SaveStateVariables, which only grows
};

enum class SaveStateWish { None, Save, Load };

// Game thread, but for the wish.
std::atomic<SaveStateWish> g_saveStateWish{SaveStateWish::None};
uint32_t g_saveStateWaited = 0;
SaveStateKept g_saveState;
const void* g_saveStateMainTop = nullptr;  // the end of the main thread's stack below the game's main loop
bool g_saveStateLoaded = false;            // what the call that kept the state returns from: a load
const char* g_saveStateFailed = nullptr;
std::string g_saveStateReport;             // of the last work, for the log
bool g_saveStateRacing = false;
uint32_t g_saveStateRaceinfo = 0, g_saveStateFrame = 0;
std::string g_saveStateMessage;
double g_saveStateMessageUntil = 0;
bool g_saveStateMessageNew = false;

bool SaveStateEmpty(const uint8_t* page) {
    const auto* const words = reinterpret_cast<const uint64_t*>(page);
    for (size_t i = 0; i < kSaveStatePage / 8; i += 8) {
        if ((words[i] | words[i + 1] | words[i + 2] | words[i + 3] | words[i + 4] | words[i + 5] | words[i + 6] | words[i + 7]) != 0) return false;
    }
    return true;
}

double SaveStateSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

std::vector<SaveStateMemory> SaveStateTakeMemory() {
    std::vector<SaveStateMemory> all;
    for (const GuestFlat::BackingStore& store : GuestFlat::BackingStores()) {
        SaveStateMemory& kept = all.emplace_back();
        kept.store = store;
        const size_t pages = size_t(store.size / kSaveStatePage);
        for (size_t i = 0; i < pages; ++i) {
            if (!SaveStateEmpty(store.host + i * kSaveStatePage)) kept.pages.push_back(uint32_t(i));
        }
        kept.bytes.reset(new uint8_t[kept.pages.size() * kSaveStatePage]);  // not zeroed first
        uint8_t* to = kept.bytes.get();
        for (const uint32_t page : kept.pages) {
            std::memcpy(to, store.host + size_t(page) * kSaveStatePage, kSaveStatePage);
            to += kSaveStatePage;
        }
    }
    return all;
}

size_t SaveStatePagesIn(const std::vector<SaveStateMemory>& memory) {
    size_t pages = 0;
    for (const SaveStateMemory& kept : memory) pages += kept.pages.size();
    return pages;
}

// Every page of the memory with what the state has for it, null for zeros.
template <class See> void SaveStateEachPage(const std::vector<SaveStateMemory>& memory, See see) {
    for (const SaveStateMemory& kept : memory) {
        size_t next = 0;
        for (size_t i = 0; i < size_t(kept.store.size / kSaveStatePage); ++i) {
            const bool has = next < kept.pages.size() && kept.pages[next] == i;
            see(kept.store.host + i * kSaveStatePage, has ? kept.bytes.get() + next++ * kSaveStatePage : nullptr);
        }
    }
}

size_t SaveStatePutMemory(const std::vector<SaveStateMemory>& memory) {
    size_t changed = 0;
    SaveStateEachPage(memory, [&](uint8_t* page, const uint8_t* kept) {
        if (kept != nullptr) {
            if (std::memcmp(page, kept, kSaveStatePage) == 0) return;
            std::memcpy(page, kept, kSaveStatePage);
        } else {
            if (SaveStateEmpty(page)) return;
            std::memset(page, 0, kSaveStatePage);
        }
        ++changed;
        // Textures and display lists in it are read again.
        if (const uint32_t address = GuestFlat::GuestAddress(page)) GxGuestWrite::NotifyWrite(address, uint32_t(kSaveStatePage));
    });
    return changed;
}

void SaveStateDrop() {
    g_saveState = SaveStateKept{};
    GuestFiberManager::SaveStateDrop();
}

// --- Tests

// MKW100_TEST_SAVE_STATE=<a>,<b>[,<times>]: a scripted race is kept after race frame a and put back after race frame b, so often (once).
// Frames a + 1 to b then have to give the same hashes again, and the race its usual result.
// MKW100_TEST_SAVE_STATE_CHECK=1: also lists the memory that differs some frames after the load from what it was the first time, and the
// variables of the program that a load did not bring back.
// MKW100_TEST_SAVE_STATE_HOLD=<frame>[,<frame>...]: stands still for four seconds at these race frames, for pictures to compare.
struct SaveStateTest {
    uint32_t save = 0, load = 0, times = 1;
    bool check = false;
};
const SaveStateTest& SaveStateTesting() {
    static const SaveStateTest test = [] {
        SaveStateTest t;
        if (const char* text = std::getenv("MKW100_TEST_SAVE_STATE")) {
            if (std::sscanf(text, "%u,%u,%u", &t.save, &t.load, &t.times) < 2 || t.save == 0 || t.load <= t.save) {
                std::printf("[save-state] FAIL: MKW100_TEST_SAVE_STATE is <frame>,<later frame>[,<times>]\n");
                t = SaveStateTest{};
            }
            t.check = std::getenv("MKW100_TEST_SAVE_STATE_CHECK") != nullptr;
        }
        return t;
    }();
    return test;
}

const std::vector<uint32_t>& SaveStateHolds() {
    static const std::vector<uint32_t> frames = [] {
        std::vector<uint32_t> list;
        const char* text = std::getenv("MKW100_TEST_SAVE_STATE_HOLD");
        while (text != nullptr && *text != 0) {
            char* end = nullptr;
            list.push_back(uint32_t(std::strtoul(text, &end, 10)));
            text = *end == ',' ? end + 1 : nullptr;
        }
        return list;
    }();
    return frames;
}

std::vector<uint64_t> g_saveStateHashes;  // by race frame, of the first time
bool g_saveStateTestSaved = false, g_saveStateTestDiffers = false;
uint32_t g_saveStateTestLoads = 0;

// The memory as the main loop began so many frames after the save.
constexpr std::array<uint32_t, 3> kSaveStateLooks{1, 30, 300};
std::array<std::vector<SaveStateMemory>, kSaveStateLooks.size()> g_saveStateLooked;
uint32_t g_saveStateFramesSince = 0;
std::vector<uint8_t> g_saveStateProgram;  // the program's own variables, as they were

#if defined(_WIN32)
// The program's variables: its section .data, with .bss at the end of it.
std::pair<uint8_t*, size_t> SaveStateProgramData() {
    auto* const base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(headers);
    for (uint32_t i = 0; i < headers->FileHeader.NumberOfSections; ++i, ++section) {
        if (std::strncmp(reinterpret_cast<const char*>(section->Name), ".data", sizeof section->Name) == 0) {
            return {base + section->VirtualAddress, section->Misc.VirtualSize & ~size_t(7)};
        }
    }
    return {nullptr, 0};
}
uint32_t SaveStateProgramOffset(const uint8_t* at) {
    return uint32_t(at - reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr)));
}
#else
std::pair<uint8_t*, size_t> SaveStateProgramData() { return {nullptr, 0}; }
uint32_t SaveStateProgramOffset(const uint8_t*) { return 0; }
#endif

// After a load: what is not as it was when the state was kept. tools: llvm-nm has the names (save-state-names.py).
void SaveStateCheckProgram() {
    const auto [start, size] = SaveStateProgramData();
    if (g_saveStateProgram.size() != size || size == 0) return;
    const auto named = [](const uint8_t* at) {
        for (const SaveState::Detail::Variable& v : SaveStateVariables()) {
            const auto* const from = static_cast<const uint8_t*>(v.address);
            if (at + 8 > from && at < from + v.size) return true;
        }
        return false;
    };
    size_t found = 0;
    for (size_t i = 0; i < size; i += 8) {
        if (std::memcmp(start + i, g_saveStateProgram.data() + i, 8) == 0 || named(start + i)) continue;
        size_t end = i + 8;
        while (end < size && std::memcmp(start + end, g_saveStateProgram.data() + end, 8) != 0 && !named(start + end)) end += 8;
        if (++found <= 2000) std::printf("[save-state] not brought back: +0x%X %zu\n", SaveStateProgramOffset(start + i), end - i);
        i = end - 8;
    }
    std::printf("[save-state] %zu places in the program's variables not brought back\n", found);
}

void SaveStateCheckMemory(const std::vector<SaveStateMemory>& before, uint32_t frames) {
    size_t pages = 0, shown = 0;
    SaveStateEachPage(before, [&](const uint8_t* page, const uint8_t* kept) {
        static const uint8_t zeros[kSaveStatePage] = {};
        if (kept == nullptr) kept = zeros;
        if (std::memcmp(page, kept, kSaveStatePage) == 0) return;
        ++pages;
        if (pages <= 400) std::printf("[save-state] %u frames on: page 0x%08X\n", frames, GuestFlat::GuestAddress(page));
        for (size_t i = 0; i < kSaveStatePage && shown < 200; i += 4) {
            if (std::memcmp(page + i, kept + i, 4) == 0) continue;
            ++shown;
            std::printf("[save-state] %u frames on: 0x%08X was %02X%02X%02X%02X, now %02X%02X%02X%02X\n", frames, GuestFlat::GuestAddress(page + i),
                        kept[i], kept[i + 1], kept[i + 2], kept[i + 3], page[i], page[i + 1], page[i + 2], page[i + 3]);
        }
    });
    std::printf("[save-state] %u frames on: %zu pages of memory differ from the first time\n", frames, pages);
    std::fflush(stdout);
}

void SaveStateLook() {
    if (!SaveStateTesting().check || !g_saveState.there) return;
    ++g_saveStateFramesSince;
    for (size_t i = 0; i < kSaveStateLooks.size(); ++i) {
        if (g_saveStateFramesSince != kSaveStateLooks[i]) continue;
        if (g_saveStateTestLoads == 0) g_saveStateLooked[i] = SaveStateTakeMemory();
        else if (!g_saveStateLooked[i].empty()) SaveStateCheckMemory(g_saveStateLooked[i], kSaveStateLooks[i]);
    }
}

// --- The work, on a stack of its own

void SaveStateTakeAll() {
    const auto start = std::chrono::steady_clock::now();
    g_saveStateLoaded = false;
    g_saveStateFailed = nullptr;
    SaveStateDrop();  // before the new one, for the room
    try {
        SaveStateKept kept;
        for (const SaveState::Part& part : SaveStateParts()) {
            if (part.save != nullptr) part.save();
        }
        {
            const std::lock_guard<std::mutex> lock(SaveStateNaming());
            for (const SaveState::Detail::Variable& v : SaveStateVariables()) kept.variables.push_back(v.take(v.address));
        }
        kept.memory = SaveStateTakeMemory();
        if (!GuestFiberManager::SaveStateTake(g_saveStateMainTop)) {
            g_saveStateFailed = "the threads look different on this system";
            return;
        }
        kept.frame = g_saveStateFrame;
        kept.threads = GuestFiberManager::SaveStateThreads();
        kept.cpu = g_currentCpuContext;
        kept.hostFp = MkwGetHostFpControl();
        kept.niActive = g_mkwHostNiActive;
        kept.niThreshold = g_mkwNiFlushThreshold;
        kept.there = true;
        g_saveStateFramesSince = 0;
        g_saveState = std::move(kept);
        g_saveStateReport = "kept " + std::to_string(SaveStatePagesIn(g_saveState.memory) * kSaveStatePage >> 20) + " MB of memory and " +
                            std::to_string(g_saveState.variables.size()) + " variables in " + std::to_string(int(SaveStateSince(start))) + " ms";
        if (SaveStateTesting().check) {
            const auto [data, size] = SaveStateProgramData();
            g_saveStateProgram.assign(data, data + size);
        }
    } catch (const std::bad_alloc&) {
        SaveStateDrop();
        g_saveStateFailed = "not enough memory";
    }
}

void SaveStatePutAll() {
    const auto start = std::chrono::steady_clock::now();
    const size_t changed = SaveStatePutMemory(g_saveState.memory);
    {
        const std::lock_guard<std::mutex> lock(SaveStateNaming());
        const std::vector<SaveState::Detail::Variable>& variables = SaveStateVariables();
        for (size_t i = 0; i < variables.size(); ++i) {
            const SaveState::Detail::Variable& v = variables[i];
            // Named after the state was kept: a function that had not run yet.
            const void* const kept = i < g_saveState.variables.size() ? g_saveState.variables[i].get() : v.first.get();
            if (kept != nullptr) v.put(v.address, kept);
        }
    }
    for (const SaveState::Part& part : SaveStateParts()) {
        if (part.load != nullptr) part.load();
    }
    GuestFiberManager::SaveStatePut();  // the main thread now is where it was then
    GxWorker::MarkVtxDescUnknown();
    g_saveStateFrame = g_saveState.frame;
    g_saveStateFramesSince = 0;
    g_saveStateLoaded = true;
    g_saveStateReport = "back, " + std::to_string(changed) + " pages of memory had changed, " + std::to_string(int(SaveStateSince(start))) + " ms";
}

// --- On the main thread

void SaveStateSay(const char* text, const char* why = nullptr) {
    g_saveStateMessage = why != nullptr ? std::string(text) + ": " + why : std::string(text);
    g_saveStateMessageNew = true;
}

// Why there will be none, or null.
const char* SaveStateRefusal(bool load) {
    if (!g_saveStateRacing) return "only in a race";
    if (Netplay::Active() || Netplay::Watching() || Memory::Read32(Memory::Read32(kSaveStateRacedata) + 0xB70) >= kSaveStateOnlineModes) return "not online";
    if (RaceRecorder::Recording()) return "not while the race is recorded";
    if (g_saveStateMainTop == nullptr || !GuestFlat::IsActive() || !HostContext::CanCopy()) return "not on this system";
    if (!load) return nullptr;
    if (!g_saveState.there) return "none in this race yet";
    if (g_saveState.threads != GuestFiberManager::SaveStateThreads()) return "the game has started or ended a thread since";
    if (g_saveState.cpu != g_currentCpuContext) return "the game is somewhere else";
    return nullptr;
}

// Why not at this moment, or null. The threads that draw, mix the sound and run karts are at rest then.
const char* SaveStateBusy() {
    GxWorker::Sync();
    MemoryInline::ResolveDeferredReads(0, GuestFlat::kGuestSpaceSize);  // pictures the game may still want to read
    GxWorker::Sync();
    AxDspHle::JoinMixWorker();
    for (const SaveState::Part& part : SaveStateParts()) {
        if (part.busy == nullptr) continue;
        if (const char* why = part.busy()) return why;
    }
    return GuestFiberManager::SaveStateBusy();
}

// Where the main thread goes on after a save, and once more after every load of it. Nothing it had on its stack is of use but what was
// there at the save.
void SaveStateAfter() {
    if (g_saveStateLoaded) {
        MkwSetHostFpControl(g_saveState.hostFp);
        g_mkwHostNiActive = g_saveState.niActive;
        g_mkwNiFlushThreshold = g_saveState.niThreshold;
    }
    if (g_saveStateFailed != nullptr) {
        RT_LOGF("save-state", "not kept: %s\n", g_saveStateFailed);
        if (SaveStateTesting().save != 0) std::printf("[save-state] FAIL: not kept: %s\n", g_saveStateFailed);
        SaveStateSay("Cannot save the race", g_saveStateFailed);
        return;
    }
    RT_LOGF("save-state", "race frame %u: %s\n", g_saveStateFrame, g_saveStateReport.c_str());
    if (SaveStateTesting().save != 0) {
        std::printf("[save-state] race frame %u: %s\n", g_saveStateFrame, g_saveStateReport.c_str());
        if (g_saveStateLoaded && SaveStateTesting().check) SaveStateCheckProgram();
        std::fflush(stdout);
    }
    SaveStateSay(g_saveStateLoaded ? "Race loaded" : "Race saved");
}

void SaveStateGrant() {
    const bool load = g_saveStateWish.load() == SaveStateWish::Load;
    const char* why = SaveStateRefusal(load);
    if (why == nullptr) {
        why = SaveStateBusy();
        if (why != nullptr && ++g_saveStateWaited <= kSaveStatePatience) return;  // once more in the next frame
    }
    g_saveStateWish = SaveStateWish::None;
    g_saveStateWaited = 0;
    if (why != nullptr) {
        RT_LOGF("save-state", "cannot %s: %s\n", load ? "load" : "save", why);
        if (SaveStateTesting().save != 0) std::printf("[save-state] FAIL: cannot %s: %s\n", load ? "load" : "save", why);
        SaveStateSay(load ? "Cannot load the race" : "Cannot save the race", why);
        return;
    }
    if (load) {
        GuestFiberManager::SaveStateBeside(SaveStatePutAll);  // returns below, from the save
        return;
    }
    if (GuestFiberManager::SaveStateBeside(SaveStateTakeAll)) SaveStateAfter();
}

} // namespace

void SaveState::Detail::Add(Variable variable) {
    const std::lock_guard<std::mutex> lock(SaveStateNaming());
    SaveStateVariables().push_back(std::move(variable));
}

SaveState::KeepPart::KeepPart(const Part& part) { SaveStateParts().push_back(part); }

void SaveState::RaceFrame(uint32_t raceinfo) {
    const uint32_t frame = Memory::Read32(raceinfo + kSaveStateRaceFrames);
    if (!g_saveStateRacing || raceinfo != g_saveStateRaceinfo || frame < g_saveStateFrame) {  // another race
        SaveStateDrop();
        g_saveStateRacing = true;
        g_saveStateRaceinfo = raceinfo;
    }
    g_saveStateFrame = frame;
}

void SaveState::RaceLeft() {
    g_saveStateRacing = false;
    g_saveStateWish = SaveStateWish::None;
    SaveStateDrop();
}

void SaveState::TestFrame(uint32_t frame, uint64_t trajectory) {
    const SaveStateTest& test = SaveStateTesting();
    if (std::find(SaveStateHolds().begin(), SaveStateHolds().end(), frame) != SaveStateHolds().end()) {
        std::printf("[save-state] hold %u, loads so far %u\n", frame, g_saveStateTestLoads);
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::seconds(4));
    }
    if (test.save == 0) return;
    if (frame >= g_saveStateHashes.size()) g_saveStateHashes.resize(size_t(frame) + 3600);
    uint64_t& first = g_saveStateHashes[frame];
    if (first == 0) {
        first = trajectory;
    } else if (first != trajectory && !g_saveStateTestDiffers) {
        g_saveStateTestDiffers = true;
        std::printf("[save-state] race frame %u is not as it was the first time\n", frame);
    }
    if (frame == test.save && !g_saveStateTestSaved) {
        g_saveStateTestSaved = true;
        g_saveStateWish = SaveStateWish::Save;
    }
    if (frame != test.load) return;
    if (g_saveStateTestLoads > 0) {
        std::printf("[save-state] load %u, race frames up to %u once more: %s\n", g_saveStateTestLoads, frame, g_saveStateTestDiffers ? "DIFFERENT" : "the same");
    }
    std::fflush(stdout);
    if (g_saveStateTestLoads < test.times) {
        ++g_saveStateTestLoads;
        g_saveStateTestDiffers = false;
        g_saveStateWish = SaveStateWish::Load;
    }
}

void SaveState::HandleKey(uint32_t scancode, bool down) {
    if (!down || !g_saveStateRacing) return;
    if (scancode == SDL_SCANCODE_F5) g_saveStateWish = SaveStateWish::Save;
    if (scancode == SDL_SCANCODE_F8) g_saveStateWish = SaveStateWish::Load;
}

void SaveState::DrawHud() {
    const double now = ImGui::GetTime();
    if (g_saveStateMessageNew) {
        g_saveStateMessageNew = false;
        g_saveStateMessageUntil = now + 2.5;
    }
    if (now >= g_saveStateMessageUntil || g_saveStateMessage.empty()) return;
    const ImGuiViewport* const view = ImGui::GetMainViewport();
    ImDrawList* const list = ImGui::GetForegroundDrawList();
    const char* const text = g_saveStateMessage.c_str();
    const float size = view->Size.y * 0.035f;
    const ImVec2 wide = ImGui::GetFont()->CalcTextSizeA(size, 10000.0f, 0.0f, text);
    const ImVec2 at(view->Pos.x + (view->Size.x - wide.x) / 2, view->Pos.y + view->Size.y * 0.9f);
    list->AddRectFilled(ImVec2(at.x - size / 2, at.y - size / 6), ImVec2(at.x + wide.x + size / 2, at.y + wide.y + size / 6), IM_COL32(15, 15, 30, 170), size / 4);
    list->AddText(ImGui::GetFont(), size, at, IM_COL32(235, 235, 235, 255), text);
}

// RKSystem::Run(this): the main loop, which never ends. What the main thread's stack holds below this point is the game's; above it is the
// host's main(), with things that other threads of the host use.
extern "C" void SaveState_Run_8000951c(CpuContext* ctx) {
    volatile char top = 0;
    g_saveStateMainTop = const_cast<const char*>(&top);
    MKW_GUEST_NEXT(8000951C)(ctx);
    g_saveStateMainTop = nullptr;
}
REGISTER_NATIVE_WRAPPER_AS(0x8000951C, SaveState_Run_8000951c, "SaveState_Run_8000951c");

// EGG::AsyncDisplay::beginFrame(this): the main loop's first step.
extern "C" void SaveState_BeginFrame_8020fe24(CpuContext* ctx) {
    SaveStateLook();
    if (g_saveStateWish.load(std::memory_order_relaxed) != SaveStateWish::None) SaveStateGrant();
    MKW_GUEST_NEXT(8020FE24)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8020FE24, SaveState_BeginFrame_8020fe24, "SaveState_BeginFrame_8020fe24");
