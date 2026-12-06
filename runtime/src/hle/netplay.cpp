// mkw100 netplay prototype: input lockstep over UDP. See netplay.h for the options and
// docs/mkw100/netplay.md for the design and its limits.
//
// What travels: the 20 bytes of a racer's Input::State (driving buttons, stick, quantised stick,
// motion flick) per race frame, exactly as the game holds it in guest memory, so no controller type
// matters. Frames are race frames (Raceinfo +0x20) while the race runs (stage 2).
//
// Where it goes: through a host (--netplay-host / --netplay-join, as across PCs), every client sends
// only to the host's relay (netplay_relay.cpp), which passes each human's input on to the others and
// compares the clients' race hashes; directly (--netplay-peer, tests on one PC), to every other client.
// The wire format is netplay_protocol.h.
//
// Where it hooks:
// - after Input::Manager::Update (0x805238F0) filled holder 0, the local racer's: after the game read this
//   client's controller, its fresh state is recorded for frame F + delay and sent (last kSendWindow
//   frames, so a lost datagram is covered by the next). Then the client waits until every human's
//   state for F is known, and writes the real local racer's into holder 0 (Netplay::LocalRacer:
//   racer 0 on every client; making each client's own racer its real local one desyncs).
// - every other human h drives racer h, a CPU-type racer that boot_race.cpp's IsCPU hooks report as
//   not CPU-controlled, so the kart reads its holder like a human's. Netplay pushes human h's state
//   into that holder each frame, and ControllerHolder::Update (0x80521198) skips the AI's update.
// Every client does the same with the same states on the same frame, so the race stays identical.

#include "netplay_protocol.h"

#include "netplay.h"
#include "netplay_relay.h"
#include "runtime_exit.h"
#include "race_oracle.h"

#include "abi_bridge.h"
#include "boot_race.h"
#include "guest_abi/player_slots.h"
#include "guest_function_imports.h"
#include "local_vs.h"
#include "memory.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "runtime_product.h"

#include <SDL3/SDL_events.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using NetplaySocket = NetplayWire::Socket;
constexpr NetplaySocket kNetplayNoSocket = NetplayWire::kNoSocket;
using NetplayKind = NetplayWire::Kind;
using NetplayHeader = NetplayWire::Header;

constexpr uint32_t kNetplayRaceinfoGlobal = 0x809BD730;  // Raceinfo*: RaceinfoPlayer** at +0xC
constexpr uint32_t kNetplayRaceinfoPlayers = 0xC;
constexpr uint32_t kNetplayRaceinfoFrames = 0x20;        // u32 race frames
constexpr uint32_t kNetplayRaceinfoStage = 0x28;         // u32: 1 countdown, 2 race, 3-4 finished
constexpr uint32_t kNetplayStageCountdown = 1;
constexpr uint32_t kNetplayStageRace = 2;
constexpr uint32_t kNetplayPlayerHolder = 0x48;          // RaceinfoPlayer: Input::ControllerHolder*
constexpr uint32_t kNetplayInputManager = 0x809BD70C;    // Input::Manager*: realControllerHolders[4] at +0x4
constexpr uint32_t kNetplayRealHolders = 0x4;
// ControllerHolder: inputStates[2] at +0x28 (current, previous), each an Input::State of 0x18 bytes
// with its vtable first, so the data is the 0x14 bytes after it.
constexpr uint32_t kNetplayHolderState = 0x28 + 4;
constexpr uint32_t kNetplayHolderPrevState = 0x28 + 0x18 + 4;
constexpr uint32_t kNetplayStateBytes = 0x14;

static_assert(kNetplayStateBytes == NetplayWire::kStateBytes);
constexpr uint32_t kNetplaySlots = NetplayWire::kSlots;
constexpr uint32_t kNetplayRealRacers = 12;  // racers 0-11: the scenario's own player slots
constexpr uint32_t kNetplayRing = 512;  // frames kept per slot
constexpr uint32_t kNetplaySendWindow = NetplayWire::kSendWindow;
constexpr uint32_t kNetplayMaxDelay = 60;
constexpr int kNetplayResendMs = 8;
// Through a host, over the internet: every input datagram carries the last 16 frames anyway, and an
// 8 ms resend while waiting cost about 2 KB per race frame upstream (relay-lag-c).
constexpr int kNetplayRelayResendMs = 30;
constexpr int kNetplayFirstFrameTimeoutMs = 120000;
// A client can stall for seconds (shader compiles, a busy PC); in lockstep that is only a pause.
constexpr int kNetplayTimeoutMs = 60000;
// Joining a host: how long to keep asking (the host may still be starting its game), and to wait in
// the room for the start.
constexpr int kNetplayJoinTimeoutMs = 120000;
constexpr int kNetplayLobbyTimeoutMs = 600000;
constexpr uint32_t kNetplayCheckFrames = 120;  // race frames between desync checks

using NetplayState = std::array<uint8_t, kNetplayStateBytes>;  // guest byte order, as in memory

struct NetplayPeer {
    uint32_t first = 0, last = 0;  // the slots this address serves
    std::string host;
    uint16_t port = 0;
    sockaddr_in address{};
};

struct NetplayRingEntry {
    uint32_t frame = UINT32_MAX;
    NetplayState state{};
};

bool g_netplayRequested = false;
uint32_t g_netplaySlot = 0;
bool g_netplaySlotGiven = false;
uint16_t g_netplayPort = 0;
uint32_t g_netplayDelay = 3;
bool g_netplayDelayGiven = false;
std::vector<NetplayPeer> g_netplayPeers;
// Playing through a host's relay (--netplay-host / --netplay-join): the one peer is the relay.
bool g_netplayRelay = false;
bool g_netplayHosting = false;
bool g_netplayRelayElsewhere = false;  // hosting a room another program runs (the online lobby's)
std::string g_netplayHostBind = "0.0.0.0";
uint16_t g_netplayHostPort = 0;
uint32_t g_netplayHumansWanted = 0;  // --netplay-humans (the host's room size)
std::string g_netplayJoinHost;
uint16_t g_netplayJoinPort = 0;
uint32_t g_netplayToken = 0;
std::string g_netplayName = "Player";                         // --netplay-name, shown in the room
std::optional<std::pair<uint32_t, uint32_t>> g_netplayRacer;  // --netplay-racer: this human's character, vehicle
uint32_t g_netplayComplete = UINT32_MAX;  // every human's state is known up to this race frame
std::array<bool, kNetplaySlots> g_netplayHuman{};    // slot is a human (own or a peer's)
std::array<uint16_t, kNetplaySlots> g_netplayVr{};   // each human's VR for this race (the host's Start)
std::array<bool, kNetplaySlots> g_netplayDropped{};  // gave up on this human (no input from it)
uint32_t g_netplayHumans = 0;                        // highest human slot + 1

NetplaySocket g_netplaySocket = kNetplayNoSocket;
bool g_netplayStarted = false;
std::vector<std::array<NetplayRingEntry, kNetplayRing>> g_netplayStates;  // [slot][frame % ring]
std::array<bool, kNetplaySlots> g_netplayReady{};
bool g_netplayBarrierPassed = false;
uint32_t g_netplayFirstFrame = UINT32_MAX;
uint32_t g_netplayLastFrame = UINT32_MAX;  // last race frame resolved
uint64_t g_netplayWaits = 0, g_netplayWaitUs = 0, g_netplayMaxWaitUs = 0, g_netplayFrames = 0;
uint8_t g_netplayRace = 0;  // through a host: the room's race number (Start gives it)

constexpr uint32_t kNetplaySectionMgr = 0x809C1E38;  // SectionMgr*: curSection at +0 (its id at +0)
constexpr uint32_t kNetplaySectionMainMenuFirst = 0x3F, kNetplaySectionMainMenuLast = 0x43;
constexpr uint32_t kNetplaySectionMainMenu = 0x41;   // SECTION_MAIN_MENU_FROM_MENU
constexpr uint32_t kNetplaySectionWifi1 = 0x55, kNetplaySectionWifi2 = 0x5A;  // the menus' online buttons
constexpr uint32_t kNetplaySectionWfcVote = 0x58;   // the online pages' VS vote section
constexpr uint32_t kNetplaySectionWfcRace = 0x68;   // the online pages' VS race (the stock online race)

// The room, through a host: joining takes a slot, the room shows every member, and the host's game
// starts the race (Start: its race and every human's racer). The command line (--netplay-host /
// --netplay-join) waits in it before the game starts (Netplay::Validate, NetplayJoin) and races once.
// The in-game panel (netplay_panel.cpp) polls it once per frame from the menus (NetplayMenuFrame),
// starts each race from the main menu and comes back to it after every race.
using NetplayClock = std::chrono::steady_clock;

struct NetplayRoomEntry {
    uint32_t slot = 0;
    std::string name;
    uint8_t character = NetplayWire::kNoChoice, vehicle = NetplayWire::kNoChoice, flags = 0;
};

struct NetplayRoom {
    bool open = false;        // the socket is open: joining, in the room, or racing
    bool menu = false;        // the in-game panel's room (several races), not the command line's
    bool welcomed = false;
    bool started = false;     // the host's Start arrived: the race is set up, not begun yet
    bool sendStart = false;   // host: Start until the relay's comes back
    bool sendReopen = false;  // host, after a race: Reopen until the room is open again
    uint8_t roomRace = 0;     // the race number the relay's Room carries (the next race)
    uint8_t playedRace = 0;   // the last race this game raced in this room (0: none yet)
    uint32_t members = 0, capacity = 0;
    std::string summary;      // the room as last logged
    std::vector<NetplayRoomEntry> list, building;
    std::vector<uint8_t> join, start;
    std::string error;        // why the room ends (a refusal, the host gone)
    NetplayClock::time_point begin{}, lastSend{}, lastPing{}, lastHeard{}, lastNote{};
};
NetplayRoom g_room;
constexpr auto kNetplayRoomResend = std::chrono::milliseconds(250);
constexpr auto kNetplayHostGone = std::chrono::seconds(30);  // in the room: nothing from the host this long

// In-game room state shared with the panel, which may draw on another thread than the game's.
std::mutex g_panelMutex;
std::vector<std::function<void()>> g_panelCommands;  // the panel's actions, run at the next game frame
Netplay::PanelState g_panelState;
bool g_panelOpenRequest = false;
std::string g_panelError;    // the last action's or room's failure, shown in the panel (game thread)
bool g_menuRace = false;     // a race of the in-game room is set up (from its start to the menus again)
bool g_menuRaceSeen = false; // ... and its race scene has run
bool g_returning = false;    // after a race of the room: every section change goes to the main menu
// The room races for the game's own online pages (netplay_wfc.cpp): its races start from the vote
// section instead of the main menu, and the game goes back to the vote after each.
bool g_wfcRoom = false;
constexpr uint32_t kNetplaySectionNextRace = 0x4B;  // a results page's "next race"
bool g_wfcVoteDone = false;  // the vote's page asked for the stock race: its roulette is over
bool g_heldSceneChange = false;  // that SetNextSection was skipped: skip its RequestSceneChange too
// After a race of the room, as online: its results pages stay this long, then the game goes back to
// the room by itself, so nobody on them holds up the next race.
constexpr auto kNetplayResultsTime = std::chrono::seconds(30);  // 15 s was too short (ww-play-g)
NetplayClock::time_point g_resultsSince{};  // the race ended (Raceinfo stage 4) at
std::string g_savedLocalVs;  // a joiner's own [local_vs] race settings while the host's apply
bool g_localVsSaved = false;

// --netplay-auto-*: a game that plays the in-game room by itself, from its main menu (with
// --boot-menu, headless): it hosts or joins, the host starts each race once enough members are in
// the room, and it leaves after a number of races. For tests and the play-test bot; the races go
// exactly the way a player's do (the panel's own actions, the race started from the main menu).
struct NetplayAuto {
    enum class Mode { Off, Host, Join };
    Mode mode = Mode::Off;
    uint16_t port = Netplay::kPanelDefaultPort;
    std::string address;  // join: HOST[:PORT]
    uint32_t start = 2;   // host: members in the room before each race
    uint32_t races = 0;   // races before leaving; 0: until the room closes
    Netplay::PanelRace race;
    bool issued = false;
    uint32_t done = 0;
    NetplayClock::time_point doneAt{};
};
NetplayAuto g_auto;


NetplayState NetplayNeutral() {
    NetplayState state{};
    state[0x0C] = 7;  // quantisedStickX, centre (State +0x10, here without the vtable)
    state[0x0D] = 7;  // quantisedStickY
    return state;
}

NetplayRingEntry& NetplayEntry(uint32_t slot, uint32_t frame) {
    return g_netplayStates[slot][frame % kNetplayRing];
}

bool NetplayHas(uint32_t slot, uint32_t frame) {
    return NetplayEntry(slot, frame).frame == frame;
}

void NetplayStore(uint32_t slot, uint32_t frame, const NetplayState& state) {
    NetplayRingEntry& entry = NetplayEntry(slot, frame);
    entry.frame = frame;
    entry.state = state;
}

NetplayState NetplayReadState(uint32_t holder) {
    NetplayState state{};
    if (const uint8_t* source = Memory::GetPointer(holder + kNetplayHolderState, kNetplayStateBytes)) {
        std::memcpy(state.data(), source, state.size());
    }
    return state;
}

// A frame of input for a holder the game does not update itself (a remote human's): the current
// state becomes the previous one (the game finds new presses by comparing them), then the new one.
void NetplayPushState(uint32_t holder, const NetplayState& state) {
    uint8_t* current = Memory::GetPointer(holder + kNetplayHolderState, kNetplayStateBytes);
    uint8_t* previous = Memory::GetPointer(holder + kNetplayHolderPrevState, kNetplayStateBytes);
    if (!current || !previous) return;
    std::memcpy(previous, current, kNetplayStateBytes);
    std::memcpy(current, state.data(), kNetplayStateBytes);
}

void NetplayWriteState(uint32_t holder, const NetplayState& state) {
    if (uint8_t* target = Memory::GetPointer(holder + kNetplayHolderState, kNetplayStateBytes)) {
        std::memcpy(target, state.data(), state.size());
    }
}

uint32_t NetplayParseNumber(std::string_view text, uint32_t most, const char* option) {
    uint32_t value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size() || value > most) {
        throw std::invalid_argument(std::string(option) + " expects 0 to " + std::to_string(most));
    }
    return value;
}

// MEM1 or MEM2: Input::Manager and the race's per-player objects live in MEM2 (0x90...).
bool NetplayGuestRam(uint32_t address) {
    return (address >= 0x80000000u && address < 0x81800000u) || (address >= 0x90000000u && address < 0x98000000u);
}

void NetplayCloseSocket() {
    NetplayWire::Close(g_netplaySocket);
    g_netplaySocket = kNetplayNoSocket;
}

// The client's socket. Loopback only when every peer is on this PC: Windows Firewall asks about
// programs that listen on the network, and a test run is a new program path each time.
void NetplayOpenSocket(bool loopback) {
    g_netplaySocket = NetplayWire::OpenUdp(loopback ? INADDR_LOOPBACK : INADDR_ANY, g_netplayPort);
    if (g_netplaySocket == kNetplayNoSocket) {
        throw std::runtime_error(g_netplayPort ? "netplay: cannot bind UDP port " + std::to_string(g_netplayPort)
                                               : std::string("netplay: cannot open a UDP socket"));
    }
}

uint32_t NetplayHumanCount() {
    uint32_t humans = 0;
    for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) humans += g_netplayHuman[slot] ? 1 : 0;
    return humans;
}

void NetplayStart() {
    g_netplayStarted = true;
    g_netplayStates.assign(g_netplayHumans, {});
    if (g_netplayRelay) {  // the socket is open since the join (Netplay::Validate)
        RT_LOGF("netplay", "slot %u through the host at %s:%u: %u humans (racers 0-%u), input delay %u race frames\n",
                g_netplaySlot, g_netplayJoinHost.c_str(), unsigned(g_netplayJoinPort), NetplayHumanCount(), g_netplayHumans - 1,
                g_netplayDelay);
        return;
    }
    bool allLoopback = true;
    for (NetplayPeer& peer : g_netplayPeers) {
        if (!NetplayWire::Resolve(peer.host, peer.port, peer.address)) {
            throw std::runtime_error("netplay: cannot resolve " + peer.host);
        }
        allLoopback = allLoopback && NetplayWire::IsLoopback(peer.address);
    }
    NetplayOpenSocket(allLoopback);
    RT_LOGF("netplay", "slot %u on UDP port %u: %u humans (racers 0-%u), %zu peer address(es), input delay %u race frames\n",
            g_netplaySlot, unsigned(g_netplayPort), NetplayHumanCount(), g_netplayHumans - 1, g_netplayPeers.size(), g_netplayDelay);
}

void NetplaySendTo(const void* data, int length) {
    for (const NetplayPeer& peer : g_netplayPeers) {
        NetplayWire::SendTo(g_netplaySocket, data, size_t(length), peer.address);
    }
}

// Every datagram this client sends carries how far it knows every human's input (the relay resends
// what comes after) and, through a host, its token.
NetplayHeader NetplayMakeHeader(NetplayKind kind, uint32_t count = 0, uint32_t newest = 0) {
    return NetplayWire::MakeHeader(kind, g_netplaySlot, count, newest, g_netplayComplete, g_netplayToken, g_netplayRace);
}

void NetplaySend(uint32_t newest) {
    std::array<uint8_t, sizeof(NetplayHeader) + kNetplaySendWindow * kNetplayStateBytes> buffer{};
    std::array<NetplayState, kNetplaySendWindow> states{};
    uint32_t count = 0;
    // Oldest first: the run of consecutive recorded frames that ends at `newest`.
    const uint32_t oldest = newest + 1 >= kNetplaySendWindow ? newest + 1 - kNetplaySendWindow : 0;
    for (uint32_t frame = oldest; frame <= newest; ++frame) {
        if (!NetplayHas(g_netplaySlot, frame)) {
            count = 0;
            continue;
        }
        states[count++] = NetplayEntry(g_netplaySlot, frame).state;
    }
    if (count == 0) return;
    const NetplayHeader header = NetplayMakeHeader(NetplayKind::Input, count, newest);
    std::memcpy(buffer.data(), &header, sizeof(header));
    std::memcpy(buffer.data() + sizeof(header), states.data(), count * kNetplayStateBytes);
    NetplaySendTo(buffer.data(), int(sizeof(header) + count * kNetplayStateBytes));
}

// Moves g_netplayComplete on over the race frames for which every human's state is known.
void NetplayAdvanceComplete() {
    if (g_netplayFirstFrame == UINT32_MAX) return;
    if (g_netplayComplete == UINT32_MAX) g_netplayComplete = g_netplayFirstFrame - 1;
    for (;;) {
        const uint32_t next = g_netplayComplete + 1;
        for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) {
            if (g_netplayHuman[slot] && !g_netplayDropped[slot] && !NetplayHas(slot, next)) return;
        }
        g_netplayComplete = next;
    }
}

// Another human's states for race frames newest-count+1..newest.
void NetplayStoreRun(uint32_t slot, uint32_t newest, uint32_t count, const uint8_t* states) {
    if (slot >= g_netplayHumans || !g_netplayHuman[slot] || slot == g_netplaySlot) return;
    g_netplayReady[slot] = true;  // racing, so past the start barrier
    const uint32_t first = newest + 1 - count;
    for (uint32_t i = 0; i < count; ++i) {
        NetplayState state{};
        std::memcpy(state.data(), states + i * kNetplayStateBytes, kNetplayStateBytes);
        NetplayStore(slot, first + i, state);
    }
}

void NetplayReceiveAll() {
    std::array<uint8_t, 2048> buffer{};
    sockaddr_in from{};
    bool stored = false;
    for (int received; (received = NetplayWire::Receive(g_netplaySocket, buffer.data(), buffer.size(), from)) > 0;) {
        NetplayHeader header{};
        if (!NetplayWire::ParseHeader(buffer.data(), size_t(received), header)) continue;
        const uint8_t* body = buffer.data() + sizeof(header);
        const size_t bodySize = size_t(received) - sizeof(header);
        // Through a host: race traffic of another race (a late datagram of the last one) is dropped.
        if (g_netplayRelay && header.race != g_netplayRace &&
            (header.kind == NetplayKind::Bundle || header.kind == NetplayKind::ReadySet || header.kind == NetplayKind::Desync)) {
            continue;
        }
        switch (header.kind) {
        case NetplayKind::Refuse:  // through a host: the host closed the room (the in-game room ends after this race)
            if (g_room.open && g_room.error.empty()) {
                g_room.error = std::string(reinterpret_cast<const char*>(body), bodySize);
                RT_LOGF("netplay", "the host: %s\n", g_room.error.c_str());
            }
            break;
        case NetplayKind::Input:  // direct play: one peer's states
            if (header.count == 0 || header.count > kNetplaySendWindow || bodySize != header.count * kNetplayStateBytes ||
                header.newest + 1 < header.count) {
                break;
            }
            NetplayStoreRun(header.slot, header.newest, header.count, body);
            stored = true;
            break;
        case NetplayKind::Ready:  // direct play
            if (header.slot < g_netplayHumans && g_netplayHuman[header.slot]) g_netplayReady[header.slot] = true;
            break;
        case NetplayKind::Bundle: {  // through a host: runs of several humans' states
            size_t at = 0;
            for (uint32_t i = 0; i < header.count && at + sizeof(NetplayWire::Record) <= bodySize; ++i) {
                NetplayWire::Record record{};
                std::memcpy(&record, body + at, sizeof(record));
                at += sizeof(record);
                const size_t bytes = size_t(record.count) * kNetplayStateBytes;
                if (record.count == 0 || at + bytes > bodySize || record.newest + 1 < record.count) break;
                NetplayStoreRun(record.slot, record.newest, record.count, body + at);
                at += bytes;
                stored = true;
            }
            break;
        }
        case NetplayKind::ReadySet:  // through a host: who is at the start barrier
            if (bodySize >= 32) {
                for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) {
                    if ((body[slot / 8] >> (slot % 8)) & 1) g_netplayReady[slot] = true;
                }
            }
            break;
        case NetplayKind::Desync:
            if (bodySize >= sizeof(NetplayWire::DesyncBody)) {
                NetplayWire::DesyncBody desync{};
                std::memcpy(&desync, body, sizeof(desync));
                RT_LOGF("netplay", "DESYNC at race frame %u: slot %u's race (%016llx) differs from slot %u's (%016llx)\n", desync.frame,
                        unsigned(desync.slot), (unsigned long long)desync.hash, unsigned(desync.reference),
                        (unsigned long long)desync.referenceHash);
            }
            break;
        default:
            break;
        }
    }
    if (stored) NetplayAdvanceComplete();
}

void NetplayWaitReadable(int timeoutMs) {
    NetplayWire::WaitReadable(g_netplaySocket, timeoutMs);
    // Waiting on peers blocks the game thread, which is also the window's: let the window take its
    // messages so Windows does not mark it "Not responding" (play-mirror-a: 16 s at the start
    // barrier). Only queued; the game handles the events at its next frame as usual.
    static auto lastPump = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (now - lastPump > std::chrono::milliseconds(50)) {
        lastPump = now;
        SDL_PumpEvents();
    }
}

// Through a host, before the race: a ping every second keeps the path open while the game loads (a
// NAT mapping can expire after half a minute without traffic).
void NetplayPing() {
    static auto last = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(1)) return;
    last = now;
    const NetplayHeader ping = NetplayMakeHeader(NetplayKind::Ping, uint32_t(NetplayWire::Where::Racing));
    NetplaySendTo(&ping, int(sizeof(ping)));
    NetplayReceiveAll();
}

// Through a host: the race oracle's trajectory hash every kNetplayCheckFrames race frames; the relay
// compares every human's and reports the first difference.
void NetplaySendCheck(uint32_t frame) {
    std::array<uint8_t, sizeof(NetplayHeader) + sizeof(NetplayWire::CheckBody)> datagram{};
    const NetplayHeader header = NetplayMakeHeader(NetplayKind::Check, 0, frame);
    const NetplayWire::CheckBody body{RaceOracle::Trajectory()};
    std::memcpy(datagram.data(), &header, sizeof(header));
    std::memcpy(datagram.data() + sizeof(header), &body, sizeof(body));
    NetplaySendTo(datagram.data(), int(datagram.size()));
}

// Start barrier, at the first countdown frame: every client holds there until all humans are in
// the race scene, so no countdown runs while a client is still loading or compiling shaders. Peers
// already past it count as ready through their race datagrams.
void NetplayStartBarrier() {
    g_netplayBarrierPassed = true;
    RT_LOGF("netplay", "countdown reached; waiting for every human to load\n");
    const NetplayHeader ready = NetplayMakeHeader(NetplayKind::Ready);
    const auto start = std::chrono::steady_clock::now();
    // Through a host every Ready is answered at once, so without a pause the two would ping-pong as
    // fast as the round trip (about 4,800 datagrams/s on one PC, relay-c).
    const auto every = std::chrono::milliseconds(g_netplayRelay ? 50 : kNetplayResendMs);
    auto lastReady = start - every;
    for (;;) {
        NetplayReceiveAll();
        // Announce before checking, so the last one to arrive still tells the waiting ones (and a
        // lost announcement is covered by the race datagrams, which count as ready too).
        if (std::chrono::steady_clock::now() - lastReady >= every) {
            NetplaySendTo(&ready, int(sizeof(ready)));
            lastReady = std::chrono::steady_clock::now();
        }
        bool all = true;
        for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) {
            if (g_netplayHuman[slot] && slot != g_netplaySlot && !g_netplayReady[slot]) all = false;
        }
        if (all) break;
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(kNetplayFirstFrameTimeoutMs)) {
            RT_LOGF("netplay", "a human never reached the countdown; starting anyway\n");
            break;
        }
        NetplayWaitReadable(8);
    }
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    RT_LOGF("netplay", "every human is ready after %lld ms; countdown starts\n", (long long)waited.count());
}

uint32_t NetplayMissing(uint32_t frame) {
    for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) {
        if (g_netplayHuman[slot] && !g_netplayDropped[slot] && !NetplayHas(slot, frame)) return slot;
    }
    return UINT32_MAX;
}

// Waits until every human's state for `frame` is known (or drops the ones that never come).
void NetplayResolve(uint32_t frame) {
    if (g_netplayFirstFrame == UINT32_MAX) {
        g_netplayFirstFrame = frame;
        RT_LOGF("netplay", "race running at race frame %u\n", frame);
    }
    // Neutral for frames nobody could record yet (the first `delay` frames), identically everywhere.
    for (uint32_t f = frame; f < frame + g_netplayDelay; ++f) {
        if (!NetplayHas(g_netplaySlot, f) && f < g_netplayFirstFrame + g_netplayDelay) {
            NetplayStore(g_netplaySlot, f, NetplayNeutral());
        }
    }
    NetplayAdvanceComplete();
    const auto start = std::chrono::steady_clock::now();
    const int timeoutMs = g_netplayFrames == 0 ? kNetplayFirstFrameTimeoutMs : kNetplayTimeoutMs;
    NetplaySend(frame + g_netplayDelay);
    auto lastSend = start;
    auto lastNote = start;
    NetplayReceiveAll();
    bool waited = false;
    for (uint32_t missing = NetplayMissing(frame); missing != UINT32_MAX; missing = NetplayMissing(frame)) {
        waited = true;
        const auto now = std::chrono::steady_clock::now();
        if (now - lastNote > std::chrono::seconds(5)) {
            lastNote = now;
            RT_LOGF("netplay", "race frame %u: still waiting for slot %u (%lld s)\n", frame, missing,
                    (long long)std::chrono::duration_cast<std::chrono::seconds>(now - start).count());
        }
        // Dropping a human desyncs the race for good, so it is the last resort: read once more
        // first, in case this thread itself was the one held up.
        if (now - start > std::chrono::milliseconds(timeoutMs) && (NetplayReceiveAll(), NetplayMissing(frame) != UINT32_MAX)) {
            for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) {
                if (g_netplayHuman[slot] && !g_netplayDropped[slot] && !NetplayHas(slot, frame)) {
                    g_netplayDropped[slot] = true;
                    RT_LOGF("netplay", "slot %u timed out at race frame %u; its racer gets no input from now on\n", slot, frame);
                }
            }
            break;
        }
        if (now - lastSend > std::chrono::milliseconds(g_netplayRelay ? kNetplayRelayResendMs : kNetplayResendMs)) {
            NetplaySend(frame + g_netplayDelay);
            lastSend = now;
        }
        NetplayWaitReadable(2);
        NetplayReceiveAll();
    }
    if (waited) {
        const uint64_t us = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start).count());
        ++g_netplayWaits;
        g_netplayWaitUs += us;
        if (us > g_netplayMaxWaitUs) g_netplayMaxWaitUs = us;
    }
    ++g_netplayFrames;
    if (g_netplayFrames % 600 == 0) {
        RT_LOGF("netplay", "race frame %u: %llu frames, waited on %llu, mean wait %.2f ms, max %.2f ms\n", frame,
                (unsigned long long)g_netplayFrames, (unsigned long long)g_netplayWaits,
                g_netplayWaits ? double(g_netplayWaitUs) / double(g_netplayWaits) / 1000.0 : 0.0,
                double(g_netplayMaxWaitUs) / 1000.0);
    }
    g_netplayLastFrame = frame;
}

// Human `slot`'s state for the last resolved frame (neutral for a dropped human).
NetplayState NetplayStateFor(uint32_t slot) {
    if (g_netplayLastFrame != UINT32_MAX && NetplayHas(slot, g_netplayLastFrame)) {
        return NetplayEntry(slot, g_netplayLastFrame).state;
    }
    return NetplayNeutral();
}

uint32_t NetplayRaceinfo() {
    const uint32_t raceinfo = Memory::Read32(kNetplayRaceinfoGlobal);
    return NetplayGuestRam(raceinfo) ? raceinfo : 0;
}

// Lockstep runs from the first countdown frame: what a racer holds in the countdown decides its start
// boost (or burnout), so no client's own controller may drive racer 0 there. Before 02.12.2026 it ran
// from the race stage only, and the first menu play-test desynced at its first check: the player held
// accelerate in the countdown, the bot's scripted driver held nothing. MKW100_NETPLAY_RACE_ONLY=1
// brings that back, for a before/after test.
bool NetplayRacing(uint32_t raceinfo) {
    if (!raceinfo) return false;
    static const bool raceOnly = std::getenv("MKW100_NETPLAY_RACE_ONLY") != nullptr;
    const uint32_t stage = Memory::Read32(raceinfo + kNetplayRaceinfoStage);
    return stage == kNetplayStageRace || (stage == kNetplayStageCountdown && !raceOnly);
}

bool NetplayHumanRacer(uint32_t racer) {
    return racer < g_netplayHumans && g_netplayHuman[racer];
}

uint32_t NetplayHolderOf(uint32_t raceinfo, uint32_t slot) {
    const uint32_t players = Memory::Read32(raceinfo + kNetplayRaceinfoPlayers);
    if (!NetplayGuestRam(players)) return 0;
    const uint32_t player = Memory::Read32(players + slot * 4);
    if (!NetplayGuestRam(player)) return 0;
    const uint32_t holder = Memory::Read32(player + kNetplayPlayerHolder);
    return NetplayGuestRam(holder) ? holder : 0;
}

// The human whose racer's input holder is `holder`, or UINT32_MAX.
uint32_t NetplayHumanForHolder(uint32_t raceinfo, uint32_t holder) {
    const uint32_t players = Memory::Read32(raceinfo + kNetplayRaceinfoPlayers);
    if (!NetplayGuestRam(players)) return UINT32_MAX;
    for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) {
        if (!g_netplayHuman[slot]) continue;
        const uint32_t player = Memory::Read32(players + slot * 4);
        if (player && Memory::Read32(player + kNetplayPlayerHolder) == holder) return slot;
    }
    return UINT32_MAX;
}

void NetplayTrace(uint32_t frame, const char* what, uint32_t slot, const NetplayState& state) {
    static const bool trace = std::getenv("MKW100_NETPLAY_TRACE") != nullptr;
    if (!trace) return;
    std::fprintf(stderr, "[netplay-trace] f%u %s s%u %02x%02x %02x%02x q%u,%u\n", frame, what, slot, state[0], state[1],
                 state[2], state[3], unsigned(state[0x0C]), unsigned(state[0x0D]));
}

// Test probe (MKW100_NETPLAY_PROBE=1): every 300 race frames, per racer (up to 16), the item
// player's human flag and held item and the kart's speed fields, to check that remote humans get
// human treatment. MKW100_NETPLAY_GIVE_ITEM=<ItemId> (4: mushroom): from race frame 600, every 300
// frames, every racer holding nothing gets that item (Item::PlayerInventory::SetItem), and the log
// says which of last round's were used. MKW100_NETPLAY_GIVE_RACERS=<n>: only racers 0..n-1 get it
// (e.g. bullets for the scripted drivers, to put a human in the lead). Both run at the same race
// frame on every client, so the lines are part of the race and must match across clients.
void NetplayProbe(CpuContext* ctx, uint32_t frame) {
    static const bool probe = std::getenv("MKW100_NETPLAY_PROBE") != nullptr;
    static const long give = [] {
        const char* text = std::getenv("MKW100_NETPLAY_GIVE_ITEM");
        return text && *text ? std::strtol(text, nullptr, 0) : -1L;
    }();
    static const uint32_t giveRacers = [] {
        const char* text = std::getenv("MKW100_NETPLAY_GIVE_RACERS");
        return text && *text ? uint32_t(std::strtoul(text, nullptr, 0)) : 0xFFFFFFFFu;
    }();
    if ((!probe && give < 0) || frame == 0) return;
    static std::vector<uint8_t> given;
    if (frame % 300 == 120 && give >= 0) {
        // Before the fakes' tap at 150: a remote human's item gone already was used by something else
        // (the AI's item logic).
        const uint32_t im = Memory::Read32(0x809C3618);
        if (!NetplayGuestRam(im)) return;
        const uint32_t players = Memory::Read32(im + 0x14);
        uint32_t early = 0, total = 0;
        for (uint32_t r = 1; r < given.size(); ++r) {
            if (!given[r] || !NetplayHumanRacer(r)) continue;
            ++total;
            early += Memory::Read32(players + r * 0x248 + 0x88 + 4) != uint32_t(give);
        }
        std::fprintf(stderr, "[netplay-probe] f%u remote humans' items gone before their tap: %u/%u\n", frame, early, total);
        return;
    }
    if (frame % 300 != 0) return;
    const uint32_t manager = Memory::Read32(0x809C3618);  // Item::Manager::sInstance
    if (!NetplayGuestRam(manager)) return;
    const uint32_t count = Memory::Read8(manager + 0x10);
    const uint32_t items = Memory::Read32(manager + 0x14);  // Item::Player[count], 0x248 each
    const uint32_t karts = NetplayGuestRam(Memory::Read32(0x809C18F8)) ? Memory::Read32(Memory::Read32(0x809C18F8) + 0x20) : 0;
    if (!NetplayGuestRam(items)) return;
    given.resize(count, 0);
    uint32_t used[3] = {}, had[3] = {};  // slot 0's racer, the other humans, CPUs (the same on every client)
    for (uint32_t r = 0; r < count; ++r) {
        const uint32_t item = items + r * 0x248;
        const uint32_t held = Memory::Read32(item + 0x88 + 4);
        const uint32_t kind = r == 0 ? 0 : (NetplayHumanRacer(r) ? 1 : 2);
        if (given[r]) {
            ++had[kind];
            if (held != uint32_t(give)) ++used[kind];
            given[r] = 0;
        }
        if (probe && r < 16) {
            uint32_t move = 0;
            if (NetplayGuestRam(karts)) {
                const uint32_t kart = Memory::Read32(karts + r * 4);
                if (NetplayGuestRam(kart)) move = Memory::Read32(kart + 0x1C + 0x28);
            }
            const auto f = [&](uint32_t off) { return NetplayGuestRam(move) ? Memory::ReadFloat32(move + off) : 0.0f; };
            std::fprintf(stderr, "[netplay-probe] f%u r%u kind%u human%u held%02x n%u move %.3f %.3f %.3f %.3f %.3f %.3f\n",
                         frame, r, kind, unsigned(Memory::Read8(item + 0x19)), held, Memory::Read32(item + 0x88 + 8),
                         f(0x14), f(0x18), f(0x1C), f(0x20), f(0x2C), f(0x158));
        }
        if (give < 0 || frame < 600 || held != 0x14 || r >= giveRacers) continue;
        const CpuContext saved = *ctx;
        ctx->gpr[3] = uint32_t(give);
        InvokeIndirectCpu(0x80799BE8, ctx);  // Item::Manager::IsThereCapacityForItem
        const bool room = (ctx->gpr[3] & 0xFF) != 0;
        *ctx = saved;
        if (!room) continue;
        ctx->gpr[3] = item + 0x88;
        ctx->gpr[4] = uint32_t(give);
        ctx->gpr[5] = 0;
        InvokeIndirectCpu(0x807BC940, ctx);  // Item::PlayerInventory::SetItem
        *ctx = saved;
        given[r] = Memory::Read32(item + 0x88 + 4) == uint32_t(give);
    }
    if (give >= 0 && frame > 600) {
        std::fprintf(stderr, "[netplay-probe] f%u item 0x%lX used: local %u/%u, remote humans %u/%u, CPUs %u/%u\n", frame,
                     give, used[0], had[0], used[1], had[1], used[2], had[2]);
    }
}

// The race's end. GMDataVS::CanRaceEnd (0x80536054) asks whether this client's local racers are done,
// and every client has different ones on screen, so clients left the race at different race frames
// (mirror-a: client 1 at its own racer's finish, while client 0 raced on and waited for it).
// CanRaceEnd is only reached through the game mode's vtable, which the native table does not see, so
// in netplay its vtable slot points at kNetplayCanRaceEnd instead: the race may end once every
// human has finished. LocalVs::PollFinishNow ends it for everyone 30 s after the leader or at 5:00,
// as online. Every client sees the same race, so every client ends it at the same race frame.
constexpr uint32_t kNetplayCanRaceEnd = 0x819FF200;  // a free native address (insane_kart_sd.cpp uses 0x819FF1xx)
constexpr uint32_t kNetplayVsCanRaceEnd = 0x80536054;

void NetplayPatchRaceEnd(uint32_t raceinfo) {
    static uint32_t patched = 0;
    if (raceinfo == patched) return;
    // The game mode object: the Raceinfo field whose vtable holds CanRaceEnd.
    for (uint32_t field = 0; field < 0x60; field += 4) {
        const uint32_t object = Memory::Read32(raceinfo + field);
        if (!NetplayGuestRam(object)) continue;
        const uint32_t vtable = Memory::Read32(object);
        if (!NetplayGuestRam(vtable)) continue;
        for (uint32_t slot = 0; slot < 0x40; slot += 4) {
            const uint32_t entry = Memory::Read32(vtable + slot);
            if (entry == kNetplayCanRaceEnd) { patched = raceinfo; return; }  // the same vtable, done before
            if (entry != kNetplayVsCanRaceEnd) continue;
            Memory::Write32(vtable + slot, kNetplayCanRaceEnd);
            RT_LOGF("netplay", "race end: GMDataVS::CanRaceEnd (vtable 0x%08X +0x%X) waits for every human\n", vtable, slot);
            patched = raceinfo;
            return;
        }
    }
}

// The [local_vs] settings that change the race (not frame rate or HUD ones). The host sends the ones
// it has set, and every joiner races with exactly those (in memory only: Config.toml keeps its own).
#define NETPLAY_LOCAL_VS_KEYS(X)                                                                                     \
    X("laps", localVsLaps) X("cpu_difficulty", localVsCpuDifficulty) X("very_hard_boost", localVsVeryHardBoost)     \
    X("impossible_boost", localVsImpossibleBoost) X("impossible_cpus", localVsImpossibleCpus)                      \
    X("lap_ko_per_lap", localVsLapKoPerLap) X("item_distribution", localVsItemDistribution)                       \
    X("item_cycler", localVsItemCycler) X("instant_boxes", localVsInstantBoxes) X("diversity", localVsDiversity)   \
    X("unlocks", localVsUnlocks) X("scoring", localVsScoring) X("teams", localVsTeams) X("team_size", localVsTeamSize) \
    X("team_scoring", localVsTeamScoring) X("team_hits", localVsTeamHits) X("team_custom", localVsTeamCustom)       \
    X("team_sizes", localVsTeamSizes) X("battle_red", localVsBattleRed) X("battle_team", localVsBattleTeam)

template <typename T>
std::string NetplayFormatValue(const std::optional<T>& value) {
    if constexpr (std::is_same_v<T, std::string>) return *value;
    else if constexpr (std::is_same_v<T, bool>) return *value ? "1" : "0";
    else return std::to_string(*value);
}

template <typename T>
void NetplayParseValue(std::optional<T>& value, std::string_view text) {
    if constexpr (std::is_same_v<T, std::string>) {
        value = std::string(text);
    } else if constexpr (std::is_same_v<T, bool>) {
        value = text == "1";
    } else {
        T number{};
        const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);
        if (ec == std::errc{} && end == text.data() + text.size()) value = number;
    }
}

std::string NetplayLocalVsText() {
    const auto& config = RuntimeConfigFile::Get();
    std::string text;
#define NETPLAY_LOCAL_VS_FORMAT(key, field) \
    if (config.field) text += std::string("local_vs:") + key + "=" + NetplayFormatValue(config.field) + "\n";
    NETPLAY_LOCAL_VS_KEYS(NETPLAY_LOCAL_VS_FORMAT)
#undef NETPLAY_LOCAL_VS_FORMAT
    return text;
}

// The host's settings replace this game's (unset ones too), before LocalVs::Initialize reads them.
void NetplayApplyLocalVs(const std::vector<std::pair<std::string, std::string>>& values) {
    auto& config = RuntimeConfigFile::Mutable();
#define NETPLAY_LOCAL_VS_RESET(key, field) config.field.reset();
    NETPLAY_LOCAL_VS_KEYS(NETPLAY_LOCAL_VS_RESET)
#undef NETPLAY_LOCAL_VS_RESET
    for (const auto& [key, value] : values) {
#define NETPLAY_LOCAL_VS_SET(name, field) \
        if (key == name) NetplayParseValue(config.field, value);
        NETPLAY_LOCAL_VS_KEYS(NETPLAY_LOCAL_VS_SET)
#undef NETPLAY_LOCAL_VS_SET
    }
}

#ifndef MKW100_SOURCE_ID
#define MKW100_SOURCE_ID ""
#endif

// This game's build for netplay: games built from the same source (each on its own PC) match. A
// build from a changed checkout has no source id and is matched by a hash of its exe. Never 0, which
// marks a test tool; 1 when the exe can't be read.
uint64_t NetplayBuildHash() {
    constexpr std::string_view source = MKW100_SOURCE_ID;
    if (!source.empty()) {
        const std::string text = "mkw100 netplay source " + std::string(source);
        const uint64_t hash = NetplayWire::Fnv1a(text.data(), text.size());
        return hash > 1 ? hash : 2;
    }
#ifdef _WIN32
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (length == 0 || length >= path.size()) return 1;
    path.resize(length);
    std::ifstream file(std::filesystem::path(path), std::ios::binary);
#else
    std::ifstream file("/proc/self/exe", std::ios::binary);
#endif
    if (!file) return 1;
    uint64_t hash = 0xCBF29CE484222325ull;
    std::vector<char> chunk(1 << 20);
    uint64_t total = 0;
    for (;;) {
        file.read(chunk.data(), std::streamsize(chunk.size()));
        const size_t got = size_t(file.gcount());
        if (got == 0) break;
        total += got;
        // 8 bytes at a time: about 0.1 s for an 80 MB exe.
        size_t i = 0;
        for (; i + 8 <= got; i += 8) {
            uint64_t word = 0;
            std::memcpy(&word, chunk.data() + i, 8);
            hash = (hash ^ word) * 0x100000001B3ull;
        }
        hash = NetplayWire::Fnv1a(chunk.data() + i, got - i, hash);
    }
    hash = (hash ^ total) * 0x100000001B3ull;
    return hash ? hash : 1;
}

// The host's Start: its race (boot-race arguments and [local_vs] settings) and every human's racer.
// The host's own race already is that race; a joiner drops its own race options for the host's.
void NetplayApplyStart(const uint8_t* data, size_t size) {
    NetplayWire::StartBody body{};
    std::memcpy(&body, data, sizeof(body));
    const size_t textLength = std::min<size_t>(body.textLength, size - sizeof(body));
    if (body.humans < 1 || body.humans > kNetplaySlots || sizeof(body) + textLength + body.humans * 2u > size) {
        throw std::runtime_error("netplay: the host sent a bad start");
    }
    const std::string text(reinterpret_cast<const char*>(data) + sizeof(body), textLength);
    const uint8_t* choices = data + sizeof(body) + textLength;
    std::string race;
    if (!g_netplayHosting) {
        BootRace::ResetSetup();
        std::vector<std::pair<std::string, std::string>> localVs;
        size_t at = 0;
        while (at < text.size()) {
            size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            const std::string line = text.substr(at, end - at);
            at = end + 1;
            if (line.empty()) continue;
            if (line.starts_with("local_vs:")) {
                const size_t equals = line.find('=');
                if (equals != std::string::npos) localVs.emplace_back(line.substr(9, equals - 9), line.substr(equals + 1));
            } else if (!BootRace::ParseArgument(line)) {
                throw std::runtime_error("netplay: the host's race has an option this game doesn't know: " + line);
            }
        }
        // The in-game room: this game's own settings come back when it leaves (NetplayRoomClose), and
        // LocalVs takes the host's now (at the command line it reads them once the game starts).
        if (g_room.menu && !g_localVsSaved) {
            g_savedLocalVs = NetplayLocalVsText();
            g_localVsSaved = true;
        }
        NetplayApplyLocalVs(localVs);
        if (g_room.menu) LocalVs::Initialize();
    }
    for (uint32_t slot = 0; slot < body.humans; ++slot) {
        const uint8_t character = choices[slot * 2], vehicle = choices[slot * 2 + 1];
        if (character != NetplayWire::kNoChoice && vehicle != NetplayWire::kNoChoice) BootRace::SetRacer(slot, character, vehicle);
    }
    for (uint32_t slot = 0; slot < body.humans; ++slot) g_netplayHuman[slot] = true;
    // Each human's VR (Worldwide scores it): after the racers when the host's relay sent them.
    const bool vrs = sizeof(body) + textLength + body.humans * 4u <= size;
    for (uint32_t slot = 0; slot < body.humans; ++slot) {
        const uint8_t* vr = choices + body.humans * 2 + slot * 2;
        g_netplayVr[slot] = vrs ? uint16_t(vr[0] | (vr[1] << 8)) : 0;
    }
    g_netplayHumans = body.humans;
    if (!g_netplayDelayGiven) g_netplayDelay = std::min<uint32_t>(body.delay, kNetplayMaxDelay);
    for (const std::string& arg : BootRace::SetupArguments()) race += " " + arg;
    RT_LOGF("netplay", "the host started the race: %u humans, input delay %u,%s\n", g_netplayHumans, g_netplayDelay, race.c_str());
}

// The per-race state, before each race's start.
void NetplayResetRace() {
    g_netplayStarted = false;
    g_netplayStates.clear();
    g_netplayReady.fill(false);
    g_netplayBarrierPassed = false;
    g_netplayFirstFrame = UINT32_MAX;
    g_netplayLastFrame = UINT32_MAX;
    g_netplayComplete = UINT32_MAX;
    g_netplayHuman.fill(false);
    g_netplayDropped.fill(false);
    g_netplayHumans = 0;
    g_netplayWaits = g_netplayWaitUs = g_netplayMaxWaitUs = g_netplayFrames = 0;
}

// Where this game is, for the relay's room (and its reopening after a race).
NetplayWire::Where NetplayWhere() {
    if (!g_netplayRequested) return NetplayWire::Where::Room;
    if (!g_room.menu && !g_room.started) return NetplayWire::Where::Room;  // the command line's room, before the start
    const uint32_t raceinfo = NetplayRaceinfo();
    return raceinfo && Memory::Read32(raceinfo + kNetplayRaceinfoStage) >= 4 ? NetplayWire::Where::Finished
                                                                           : NetplayWire::Where::Racing;
}

// The license's VR (RKSYS::LicenseMgr::GetVR: the current license's Rating at +0x9014, its points
// at +0x9018; licenses at RKSYS::Mgr +0x38, 0x93F0 apart, the current one at +0x36), which the
// Worldwide races score. The game saves it with the license.
constexpr uint32_t kNetplaySaveManager = 0x809BD748;  // RKSYS::Mgr*
constexpr uint32_t kNetplayLicenses = 0x38, kNetplayLicenseSize = 0x93F0, kNetplayLicenseVr = 0x9018;
constexpr uint16_t kNetplayStartVr = 5000, kNetplayMaxVr = 9999;

uint32_t NetplayLicense() {
    const uint32_t save = Memory::Read32(kNetplaySaveManager);
    if (!NetplayGuestRam(save)) return 0;
    const int16_t license = int16_t(Memory::Read16(save + 0x36));
    if (license < 0 || license > 3) return 0;
    return save + kNetplayLicenses + uint32_t(license) * kNetplayLicenseSize;
}

// The license's VR as the menus last saw it (game thread): a command line's Join is built before the
// game's memory exists (wfc14-vr: reading the save manager then crashed every command-line race).
std::atomic<uint16_t> g_netplayOwnVr{0};

void NetplayReadOwnVr() {
    const uint32_t license = NetplayLicense();
    const uint16_t vr = license ? Memory::Read16(license + kNetplayLicenseVr) : 0;
    if (vr >= 1 && vr <= kNetplayMaxVr) g_netplayOwnVr = vr;
}

uint16_t NetplayOwnVr() {
    const uint16_t vr = g_netplayOwnVr;
    return vr >= 1 && vr <= kNetplayMaxVr ? vr : kNetplayStartVr;
}

// The Join datagram: this game's exe and pack, name and racer. Sent again with the token (a member
// already), it changes this member's name and racer.
std::vector<uint8_t> NetplayJoinDatagram(uint32_t wanted) {
    static const uint64_t build = NetplayBuildHash();
    const std::string packName(RuntimeProduct::Active().displayName);
    std::optional<std::pair<uint32_t, uint32_t>> racer = g_netplayRacer;
    if (!racer && wanted != NetplayWire::kAnySlot) racer = BootRace::RacerFor(wanted);
    std::vector<uint8_t> join(sizeof(NetplayHeader) + sizeof(NetplayWire::JoinBody));
    const NetplayHeader header = NetplayWire::MakeHeader(NetplayKind::Join, wanted, 1, 0, NetplayWire::kNoFrame, g_netplayToken);
    NetplayWire::JoinBody body{};
    body.build = build;
    body.pack = NetplayWire::Fnv1a(packName.data(), packName.size());
    std::memcpy(body.name, g_netplayName.data(), std::min(g_netplayName.size(), sizeof(body.name) - 1));
    body.character = racer ? uint8_t(racer->first) : NetplayWire::kNoChoice;
    body.vehicle = racer ? uint8_t(racer->second) : NetplayWire::kNoChoice;
    body.vr = NetplayOwnVr();
    std::memcpy(join.data(), &header, sizeof(header));
    std::memcpy(join.data() + sizeof(header), &body, sizeof(body));
    return join;
}

// Opens the room: the relay first when hosting (the host's own game joins it like any other), then
// this game's socket. Joining goes on in NetplayRoomPoll.
void NetplayRoomOpen(bool menu) {
    if (!g_netplayPeers.empty()) {
        throw std::invalid_argument("--netplay-peer is for direct play; with --netplay-host or --netplay-join the host passes inputs on");
    }
    if (g_netplayHosting && !g_netplayRelayElsewhere && !g_netplayJoinHost.empty()) {
        throw std::invalid_argument("use --netplay-host or --netplay-join, not both");
    }
    if (g_netplayHosting && !g_netplayRelayElsewhere) {
        const std::string packName(RuntimeProduct::Active().displayName);
        NetplayRelay::Start({g_netplayHostBind, g_netplayHostPort, g_netplayHumansWanted, g_netplayDelay, NetplayBuildHash(),
                             NetplayWire::Fnv1a(packName.data(), packName.size()), packName});
        g_netplayJoinHost = g_netplayHostBind == "0.0.0.0" ? "127.0.0.1" : g_netplayHostBind;
        g_netplayJoinPort = g_netplayHostPort;
    }
    NetplayPeer relay;
    relay.first = 0;
    relay.last = kNetplaySlots - 1;
    relay.host = g_netplayJoinHost;
    relay.port = g_netplayJoinPort;
    if (!NetplayWire::Resolve(relay.host, relay.port, relay.address)) {
        if (g_netplayHosting && !g_netplayRelayElsewhere) NetplayRelay::Stop();
        throw std::runtime_error("netplay: cannot find the host " + relay.host);
    }
    NetplayOpenSocket(NetplayWire::IsLoopback(relay.address));
    g_netplayPeers.assign(1, relay);
    g_netplayRelay = true;
    g_room = NetplayRoom{};
    g_room.open = true;
    g_room.menu = menu;
    // The host's own game takes slot 0 unless told otherwise; a joiner takes the first free one. Its
    // racer: --netplay-racer, else its --race-player for that slot, else the host's roster.
    g_room.join = NetplayJoinDatagram(g_netplaySlotGiven || g_netplayHosting ? g_netplaySlot : NetplayWire::kAnySlot);
    const auto now = NetplayClock::now();
    g_room.begin = g_room.lastHeard = g_room.lastNote = now;
    g_room.lastSend = now - std::chrono::seconds(1);
    RT_LOGF("netplay", "joining the host at %s:%u as %s\n", relay.host.c_str(), unsigned(relay.port), g_netplayName.c_str());
}

// Host: the Start datagram for its race (the boot-race options and [local_vs] race settings); its
// header is filled in when sent.
void NetplayBuildStart() {
    std::string text;
    for (const std::string& arg : BootRace::SetupArguments()) text += arg + "\n";
    text += NetplayLocalVsText();
    if (text.size() > NetplayWire::kStartTextMax) {
        throw std::runtime_error("netplay: the race options are too long to send (" + std::to_string(text.size()) + " bytes, at most " +
                                 std::to_string(NetplayWire::kStartTextMax) + ")");
    }
    NetplayWire::StartBody startBody{};
    startBody.delay = uint8_t(g_netplayDelay);
    startBody.textLength = uint16_t(text.size());
    g_room.start.assign(sizeof(NetplayHeader) + sizeof(startBody) + text.size(), 0);
    std::memcpy(g_room.start.data() + sizeof(NetplayHeader), &startBody, sizeof(startBody));
    std::memcpy(g_room.start.data() + sizeof(NetplayHeader) + sizeof(startBody), text.data(), text.size());
}

void NetplayRoomSend(NetplayClock::time_point now) {
    if (now - g_room.lastSend >= kNetplayRoomResend) {
        g_room.lastSend = now;
        if (!g_room.welcomed) {
            NetplaySendTo(g_room.join.data(), int(g_room.join.size()));  // until answered: datagrams get lost
            return;
        }
        if (g_room.sendStart && !g_room.started && !g_room.start.empty()) {
            const NetplayHeader header = NetplayMakeHeader(NetplayKind::Start);
            std::memcpy(g_room.start.data(), &header, sizeof(header));
            NetplaySendTo(g_room.start.data(), int(g_room.start.size()));  // until the relay's Start comes back
        }
        if (g_room.sendReopen) {
            const NetplayHeader reopen = NetplayMakeHeader(NetplayKind::Reopen);
            NetplaySendTo(&reopen, int(sizeof(reopen)));
        }
    }
    // Keeps the path open and tells the room where this game is.
    if (g_room.welcomed && now - g_room.lastPing >= std::chrono::seconds(1)) {
        g_room.lastPing = now;
        const NetplayHeader ping = NetplayMakeHeader(NetplayKind::Ping, uint32_t(NetplayWhere()));
        NetplaySendTo(&ping, int(sizeof(ping)));
    }
}

void NetplayRoomTake(const NetplayHeader& reply, const uint8_t* body, size_t bodySize) {
    g_room.roomRace = reply.race;
    g_room.capacity = reply.slot;
    if (reply.ack == 0) g_room.building.clear();
    if (reply.ack != g_room.building.size()) return;  // a piece got lost: the next round brings it all
    for (uint32_t i = 0; i < reply.count && (i + 1) * sizeof(NetplayWire::RoomEntry) <= bodySize; ++i) {
        NetplayWire::RoomEntry entry{};
        std::memcpy(&entry, body + i * sizeof(entry), sizeof(entry));
        entry.name[sizeof(entry.name) - 1] = 0;
        g_room.building.push_back({entry.slot, entry.name, entry.character, entry.vehicle, entry.flags});
    }
    if (g_room.building.size() < reply.newest) return;
    g_room.list = g_room.building;
    g_room.members = reply.newest;
    std::string summary, names;
    for (size_t i = 0; i < g_room.list.size(); ++i) {
        const NetplayRoomEntry& entry = g_room.list[i];
        summary += std::to_string(entry.slot) + entry.name + char('0' + entry.flags) + ";";
        if (i < 8) names += std::string(names.empty() ? "" : ", ") + std::to_string(entry.slot) + " " + entry.name;
    }
    if (summary != g_room.summary) {
        g_room.summary = summary;
        RT_LOGF("netplay", "room: %u in it (%s%s)\n", g_room.members, names.c_str(), g_room.members > 8 ? ", ..." : "");
    }
}

void NetplayRoomStart(const NetplayHeader& reply, const uint8_t* body, size_t bodySize) {
    if (!g_room.welcomed || bodySize < sizeof(NetplayWire::StartBody)) return;
    const NetplayHeader ack = NetplayWire::MakeHeader(NetplayKind::StartAck, g_netplaySlot, 0, 0, NetplayWire::kNoFrame, g_netplayToken,
                                                      reply.race);
    if (g_room.started || (g_room.playedRace != 0 && reply.race == g_room.playedRace)) {
        // A resend of this start (or of the last race's, late): the acknowledgement got lost.
        NetplaySendTo(&ack, int(sizeof(ack)));
        return;
    }
    g_netplayRace = reply.race;
    if (reply.slot != NetplayWire::kAnySlot) g_netplaySlot = reply.slot;  // the slots close up at each start
    NetplayResetRace();
    NetplayApplyStart(body, bodySize);
    const NetplayHeader ownAck = NetplayMakeHeader(NetplayKind::StartAck);
    for (int i = 0; i < 3; ++i) NetplaySendTo(&ownAck, int(sizeof(ownAck)));
    g_room.started = true;
    g_room.sendStart = false;
}

void NetplayRoomHandle(const uint8_t* data, size_t size) {
    NetplayHeader reply{};
    if (!NetplayWire::ParseHeader(data, size, reply)) return;
    const uint8_t* body = data + sizeof(reply);
    const size_t bodySize = size - sizeof(reply);
    g_room.lastHeard = NetplayClock::now();
    switch (reply.kind) {
    case NetplayKind::Refuse:
        g_room.error = std::string(reinterpret_cast<const char*>(body), bodySize);
        RT_LOGF("netplay", "the host: %s\n", g_room.error.c_str());
        break;
    case NetplayKind::Welcome:
        if (!g_room.welcomed && bodySize >= sizeof(NetplayWire::WelcomeBody) && reply.token != 0) {
            g_room.welcomed = true;
            g_netplaySlot = reply.slot;
            g_netplayToken = reply.token;
            RT_LOGF("netplay", "joined as slot %u after %lld ms\n", g_netplaySlot,
                    (long long)std::chrono::duration_cast<std::chrono::milliseconds>(NetplayClock::now() - g_room.begin).count());
        }
        break;
    case NetplayKind::Room:
        NetplayRoomTake(reply, body, bodySize);
        break;
    case NetplayKind::Start:
        NetplayRoomStart(reply, body, bodySize);
        break;
    default:
        break;  // race traffic: NetplayReceiveAll's
    }
}

// One round in the room, without waiting: what is due goes out, what came in is taken.
void NetplayRoomPoll() {
    NetplayRoomSend(NetplayClock::now());
    std::array<uint8_t, 2048> buffer{};
    sockaddr_in from{};
    for (int received; (received = NetplayWire::Receive(g_netplaySocket, buffer.data(), buffer.size(), from)) > 0;) {
        NetplayRoomHandle(buffer.data(), size_t(received));
    }
}

// --netplay-host / --netplay-join: the room, before the game starts (Netplay::Validate), so the slot,
// the humans and the race are known when the race is set up. The host's game starts the race once
// --netplay-humans are in the room.
void NetplayJoin() {
    if (g_netplayHosting && g_netplayHumansWanted < 2) {
        throw std::invalid_argument("--netplay-host needs --netplay-humans=N (2 to 255): the humans in the race, you included");
    }
    NetplayRoomOpen(false);
    if (g_netplayHosting) NetplayBuildStart();
    for (;;) {
        const auto now = NetplayClock::now();
        if (!g_room.welcomed && now - g_room.begin > std::chrono::milliseconds(kNetplayJoinTimeoutMs)) {
            throw std::runtime_error("netplay: no answer from the host at " + g_netplayJoinHost + ":" + std::to_string(g_netplayJoinPort) +
                                     " (is its game running, and is its UDP port reachable?)");
        }
        if (now - g_room.begin > std::chrono::milliseconds(kNetplayLobbyTimeoutMs)) {
            throw std::runtime_error("netplay: the race did not start within 10 minutes");
        }
        if (g_netplayHosting && g_room.welcomed && g_room.members >= g_netplayHumansWanted) g_room.sendStart = true;
        if (now - g_room.lastNote > std::chrono::seconds(5)) {
            g_room.lastNote = now;
            const long long seconds = (long long)std::chrono::duration_cast<std::chrono::seconds>(now - g_room.begin).count();
            if (g_room.welcomed) {
                RT_LOGF("netplay", "in the room, %u in it, waiting for the host to start (%lld s)\n", g_room.members, seconds);
            } else {
                RT_LOGF("netplay", "still waiting for the host at %s:%u (%lld s)\n", g_netplayJoinHost.c_str(), unsigned(g_netplayJoinPort),
                        seconds);
            }
        }
        NetplayRoomPoll();
        if (!g_room.error.empty()) throw std::runtime_error("netplay: the host refused: " + g_room.error);
        if (g_room.started) return;
        NetplayWire::WaitReadable(g_netplaySocket, 50);
    }
}

// The in-game room ----------------------------------------------------------------------------------

// Leaves the room (telling the host, or closing the room for everyone when hosting) and puts this
// game's own race settings back.
void NetplayRoomClose(bool tell) {
    // A room another program runs closes for everyone when its host leaves (netplay_relay.cpp).
    if (g_room.open && tell && g_room.welcomed && (!g_netplayHosting || g_netplayRelayElsewhere)) {
        const NetplayHeader leave = NetplayMakeHeader(NetplayKind::Leave);
        for (int i = 0; i < 3; ++i) NetplaySendTo(&leave, int(sizeof(leave)));
    }
    if (g_netplayHosting && !g_netplayRelayElsewhere) NetplayRelay::Stop();
    if (g_room.open) RT_LOGF("netplay", "left the room\n");
    NetplayCloseSocket();
    g_netplayPeers.clear();
    g_netplayRelay = false;
    g_netplayHosting = false;
    g_netplayRelayElsewhere = false;
    g_netplayJoinHost.clear();
    g_netplayToken = 0;
    g_netplaySlot = 0;
    g_netplayRace = 0;
    g_room = NetplayRoom{};
    NetplayResetRace();
    g_netplayRequested = false;
    g_menuRace = false;
    g_menuRaceSeen = false;
    g_returning = false;
    g_wfcRoom = false;
    g_wfcVoteDone = false;
    BootRace::ResetSetup();
    BootRace::EndMenuRace();
    if (g_localVsSaved) {
        std::vector<std::pair<std::string, std::string>> values;
        size_t at = 0;
        while (at < g_savedLocalVs.size()) {
            size_t end = g_savedLocalVs.find('\n', at);
            if (end == std::string::npos) end = g_savedLocalVs.size();
            const std::string line = g_savedLocalVs.substr(at, end - at);
            at = end + 1;
            const size_t equals = line.find('=');
            if (line.starts_with("local_vs:") && equals != std::string::npos) values.emplace_back(line.substr(9, equals - 9), line.substr(equals + 1));
        }
        NetplayApplyLocalVs(values);
        LocalVs::Initialize();
        g_localVsSaved = false;
    }
}

void NetplaySetPlayer(const Netplay::PanelPlayer& player) {
    g_netplayName = player.name.empty() ? std::string("Player") : player.name.substr(0, NetplayWire::kNameBytes - 1);
    if (player.character <= 0x2F && player.vehicle <= 0x23) g_netplayRacer = std::make_pair(player.character, player.vehicle);
    else g_netplayRacer.reset();
}

// The main menu, settled (no section change under way): where a race of the room starts. For the
// online pages' room: their vote section.
bool NetplayInMainMenu() {
    const uint32_t sectionMgr = Memory::Read32(kNetplaySectionMgr);
    if (!NetplayGuestRam(sectionMgr)) return false;
    const uint32_t section = Memory::Read32(sectionMgr);
    if (!NetplayGuestRam(section)) return false;
    const uint32_t id = Memory::Read32(section);
    if (Memory::Read32(sectionMgr + 0x30) != 0) return false;
    if (g_wfcRoom) return id == kNetplaySectionWfcVote;
    return id >= kNetplaySectionMainMenuFirst && id <= kNetplaySectionMainMenuLast;
}

// Where the game goes after a race of the room.
uint32_t NetplayRoomHome() {
    return g_wfcRoom ? kNetplaySectionWfcVote : kNetplaySectionMainMenu;
}

void NetplayMenuBeginRace(CpuContext* ctx) {
    g_room.started = false;
    g_room.playedRace = g_netplayRace;
    g_netplayRequested = true;
    g_menuRace = true;
    g_menuRaceSeen = false;
    g_wfcVoteDone = false;
    g_heldSceneChange = false;
    RaceOracle::Reset();
    // The online pages' room (Worldwide) scores VR, not a GP's points: every race is a series' first,
    // so nothing carries over from the last race (its places set the next grid otherwise). A newcomer
    // between races (wfc25-late) has no last race: its grid differed and its race crashed ("racer 0
    // has rank 0 of 24"). Friend rooms' GPs (kWfcGpRaces) will need the host's series in its Start.
    BootRace::SetSeriesRace(g_wfcRoom && g_netplayRace > 0 ? 0 : -1);
    RT_LOGF("netplay", "race %u starts from the menu: slot %u, %u humans\n", unsigned(g_netplayRace), g_netplaySlot, g_netplayHumans);
    if (!BootRace::StartMenuRace(ctx)) throw std::runtime_error("netplay: the race could not be started from this menu");
}

// The race of the room is over (its results are done): back to the menus and the room.
void NetplayMenuRaceOver() {
    if (g_auto.mode != NetplayAuto::Mode::Off) ++g_auto.done;
    g_returning = true;
    g_netplayRequested = false;
    g_menuRace = false;
    g_menuRaceSeen = false;
    BootRace::EndMenuRace();
    if (g_netplayHosting) g_room.sendReopen = true;
    g_room.building.clear();
    // Room datagrams were not read during the race: the host's silence clock starts again here.
    g_room.lastHeard = NetplayClock::now();
}

void NetplayPublishPanel() {
    Netplay::PanelState state;
    if (g_menuRace && g_resultsSince != NetplayClock::time_point{}) {
        const auto left = kNetplayResultsTime - (NetplayClock::now() - g_resultsSince);
        state.resultsLeft = int(std::max<long long>(0, (std::chrono::duration_cast<std::chrono::milliseconds>(left).count() + 999) / 1000));
    }
    state.inRoom = g_room.open && g_room.menu;
    state.welcomed = state.inRoom && g_room.welcomed;
    state.hosting = state.inRoom && g_netplayHosting;
    state.racing = g_menuRace;
    state.roomOpen = state.welcomed && g_room.roomRace != 0 && g_room.roomRace != g_room.playedRace;
    state.starting = state.inRoom && (g_room.sendStart || g_room.started);
    state.wfc = state.inRoom && g_wfcRoom;
    state.slot = g_netplaySlot;
    state.capacity = g_room.capacity;
    if (state.inRoom) {
        state.address = state.hosting ? std::to_string(g_netplayHostPort) : g_netplayJoinHost + ":" + std::to_string(g_netplayJoinPort);
    }
    state.error = g_panelError;
    for (const NetplayRoomEntry& entry : g_room.list) {
        state.members.push_back({entry.slot, entry.name, entry.character, entry.vehicle, (entry.flags & NetplayWire::kRoomTool) != 0,
                                 (entry.flags & NetplayWire::kRoomInRoom) != 0});
    }
    std::lock_guard lock(g_panelMutex);
    g_panelState = std::move(state);
}

void NetplayAutoFrame();

// The race of the room is over (Raceinfo stage 4, the same race frame everywhere): its results pages
// count down, then the game leaves them for the main menu and the room (unless the player already
// did, through the pages' own buttons: SectionMgr::SetNextSection, Netplay::RouteSection).
void NetplayResultsFrame(CpuContext* ctx) {
    if (!g_menuRace || !g_menuRaceSeen) {
        g_resultsSince = {};
        return;
    }
    const uint32_t raceinfo = NetplayRaceinfo();
    if (!raceinfo || Memory::Read32(raceinfo + kNetplayRaceinfoStage) < 4) return;
    const auto now = NetplayClock::now();
    if (g_resultsSince == NetplayClock::time_point{}) g_resultsSince = now;
    if (now - g_resultsSince < kNetplayResultsTime) return;
    const uint32_t sectionMgr = Memory::Read32(kNetplaySectionMgr);
    if (!NetplayGuestRam(sectionMgr) || Memory::Read32(sectionMgr + 0x30) != 0) return;  // a section change under way
    RT_LOGF("netplay", "race %u: its results pages timed out; back to the room\n", unsigned(g_netplayRace));
    g_resultsSince = {};
    NetplayMenuRaceOver();
    // SetNextSection(main menu) and RequestSceneChange, as a page's button does (BootRace::StartMenuRace).
    const uint32_t home = NetplayRoomHome();
    const CpuContext saved = *ctx;
    ctx->gpr[3] = sectionMgr;
    ctx->gpr[4] = home;
    ctx->gpr[5] = 0;
    MKW_GUEST_NEXT(80635A3C)(ctx);
    if (Memory::Read32(sectionMgr + 0xC) != home) Memory::Write32(sectionMgr + 0xC, home);
    ctx->gpr[3] = sectionMgr;
    ctx->gpr[4] = 0;
    ctx->gpr[5] = 0xFF;
    MKW_GUEST_NEXT(80635AC8)(ctx);
    *ctx = saved;
}

// Every game frame (Input::Manager::Update): the panel's actions, the room, and the start of its races.
void NetplayMenuFrame(CpuContext* ctx) {
    NetplayReadOwnVr();
    // A new VR after a Worldwide race: the relay takes the member's Join again once the room is open
    // (not during a race), so the next race's Start has it.
    static uint16_t sentVr = 0;
    if (g_room.open && g_room.welcomed && g_wfcRoom && g_room.roomRace != 0 && g_room.roomRace != g_room.playedRace) {
        const uint16_t vr = NetplayOwnVr();
        if (sentVr == 0) sentVr = vr;
        if (vr != sentVr) {
            sentVr = vr;
            g_room.join = NetplayJoinDatagram(g_netplaySlot);  // with the token: this member's new VR
            for (int i = 0; i < 3; ++i) NetplaySendTo(g_room.join.data(), int(g_room.join.size()));
            RT_LOGF("netplay", "wfc: VR %u for the next race\n", unsigned(vr));
        }
    } else if (!g_room.open) {
        sentVr = 0;
    }
    std::vector<std::function<void()>> commands;
    {
        std::lock_guard lock(g_panelMutex);
        commands.swap(g_panelCommands);
    }
    for (auto& command : commands) {
        try {
            g_panelError.clear();
            command();
        } catch (const std::exception& error) {
            g_panelError = error.what();
            RT_LOGF("netplay", "%s\n", error.what());
            // A room that could not be opened or joined is closed; a failed start leaves it as it is.
            if (!g_menuRace && !(g_room.open && g_room.welcomed)) NetplayRoomClose(false);
        }
    }
    if (g_room.open && g_room.menu) {
        try {
            const auto now = NetplayClock::now();
            if (!g_menuRace) {
                if (g_returning && NetplayInMainMenu()) g_returning = false;
                NetplayRoomPoll();
                if (g_room.welcomed && g_room.error.empty() && now - g_room.lastHeard > kNetplayHostGone) {
                    g_room.error = "no word from the host for 30 seconds";
                }
                if (!g_room.welcomed && g_room.error.empty() && now - g_room.begin > std::chrono::seconds(20)) {
                    g_room.error = "no answer from the host at " + g_netplayJoinHost + ":" + std::to_string(g_netplayJoinPort) +
                                   " (is its room open, and is its UDP port reachable?)";
                }
                if (g_room.sendReopen && g_room.roomRace != g_room.playedRace) g_room.sendReopen = false;
                if (g_room.started && g_room.error.empty() && NetplayInMainMenu()) NetplayMenuBeginRace(ctx);
            } else if (g_room.welcomed && now - g_room.lastPing >= std::chrono::seconds(1)) {
                // Loading, racing or on the results pages: the room learns where this game is (race
                // datagrams are the race code's).
                g_room.lastPing = now;
                const NetplayHeader ping = NetplayMakeHeader(NetplayKind::Ping, uint32_t(NetplayWhere()));
                NetplaySendTo(&ping, int(sizeof(ping)));
            }
        } catch (const std::exception& error) {
            g_room.error = error.what();
        }
        if (!g_room.error.empty() && !g_menuRace) {
            g_panelError = g_room.error;
            NetplayRoomClose(false);
        }
    }
    if (g_room.open && g_room.menu) NetplayResultsFrame(ctx);
    NetplayAutoFrame();
    NetplayPublishPanel();
}

void NetplayPanelCommand(std::function<void()> command) {
    std::lock_guard lock(g_panelMutex);
    g_panelCommands.push_back(std::move(command));
}

uint32_t NetplayMembersInRoom() {
    uint32_t count = 0;
    for (const NetplayRoomEntry& entry : g_room.list) count += (entry.flags & NetplayWire::kRoomInRoom) != 0;
    return count;
}

// --netplay-auto-*: once per game frame, after the room's own work. Acts only in the settled main menu,
// as a player at the panel would.
void NetplayAutoFrame() {
    if (g_auto.mode == NetplayAuto::Mode::Off || g_menuRace || g_returning || !NetplayInMainMenu()) return;
    const auto now = NetplayClock::now();
    if (!g_auto.issued) {
        g_auto.issued = true;
        Netplay::PanelPlayer player;
        player.name = g_netplayName;
        if (g_netplayRacer) {
            player.character = g_netplayRacer->first;
            player.vehicle = g_netplayRacer->second;
        }
        if (g_auto.mode == NetplayAuto::Mode::Host) {
            RT_LOGF("netplay", "auto: hosting a room on 127.0.0.1:%u from the main menu\n", unsigned(g_auto.port));
            Netplay::PanelHost(g_auto.port, true, g_auto.race.delay, player);
        } else {
            RT_LOGF("netplay", "auto: joining the room at %s from the main menu\n", g_auto.address.c_str());
            Netplay::PanelJoin(g_auto.address, player);
        }
        return;
    }
    {
        std::lock_guard lock(g_panelMutex);
        if (!g_panelCommands.empty()) return;  // the host or join action runs at the next frame
    }
    // A bot nobody plays with does not linger (a hidden game blocks the next test).
    static const NetplayClock::time_point since = now;
    if (g_auto.done == 0 && now - since > std::chrono::minutes(10)) {
        RT_LOGF("netplay", "auto: no race in 10 minutes; leaving\n");
        NetplayRoomClose(true);
        RuntimeFlushAndExit(3);
    }
    if (g_netplayHosting && g_auto.races == 0 && g_auto.done > 0 && g_room.welcomed && g_room.list.size() <= 1) {
        RT_LOGF("netplay", "auto: everyone else left after %u races; closing the room\n", g_auto.done);
        NetplayRoomClose(true);
        RuntimeFlushAndExit(EXIT_SUCCESS);
    }
    if (!g_room.open && g_auto.mode == NetplayAuto::Mode::Join && g_auto.done == 0) {
        // Not joined yet (no room there, or it refused): ask again, as a player would.
        static NetplayClock::time_point lastTry{};
        if (lastTry == NetplayClock::time_point{}) {
            RT_LOGF("netplay", "auto: no room at %s yet (%s); asking again\n", g_auto.address.c_str(), g_panelError.c_str());
        }
        if (now - lastTry < std::chrono::seconds(2)) return;
        lastTry = now;
        g_auto.issued = false;
        return;
    }
    if (!g_room.open) {
        // Closed by the host, refused, or never answered: fine only once the races ran (a bot that
        // follows the host's races until it closes the room, or one whose races all ran).
        const bool fine = g_auto.done > 0 && (g_auto.races == 0 || g_auto.done >= g_auto.races);
        RT_LOGF("netplay", "auto: the room is gone after %u races%s%s\n", g_auto.done, g_panelError.empty() ? "" : ": ",
                g_panelError.c_str());
        RuntimeFlushAndExit(fine ? EXIT_SUCCESS : 3);
    }
    if (g_auto.races != 0 && g_auto.done >= g_auto.races) {
        // The host waits until everyone is back in the room (at most 30 s), so closing the room cuts
        // nobody's results short.
        if (g_auto.doneAt == NetplayClock::time_point{}) g_auto.doneAt = now;
        if (g_netplayHosting && NetplayMembersInRoom() < g_room.list.size() && now - g_auto.doneAt < std::chrono::seconds(30)) return;
        RT_LOGF("netplay", "auto: %u races done; leaving the room\n", g_auto.done);
        NetplayRoomClose(true);
        RuntimeFlushAndExit(EXIT_SUCCESS);
    }
    if (g_netplayHosting && g_room.welcomed && !g_room.sendStart && !g_room.started && g_room.roomRace != 0 &&
        g_room.roomRace != g_room.playedRace && NetplayMembersInRoom() >= g_auto.start) {
        Netplay::PanelStartRace(g_auto.race);
    }
}

} // namespace

extern "C" void Netplay_CanRaceEnd(CpuContext* ctx) {
    if (!g_netplayRequested) {
        // An offline race after a race of the in-game room: the vtable slot still points here.
        MKW_GUEST_NEXT(80536054)(ctx);
        return;
    }
    const uint32_t raceinfo = NetplayRaceinfo();
    uint32_t done = 1;
    if (raceinfo) {
        const uint32_t players = Memory::Read32(raceinfo + kNetplayRaceinfoPlayers);
        for (uint32_t slot = 0; slot < g_netplayHumans && done; ++slot) {
            if (!g_netplayHuman[slot]) continue;
            const uint32_t player = NetplayGuestRam(players) ? Memory::Read32(players + slot * 4) : 0;
            if (NetplayGuestRam(player) && !(Memory::Read32(player + 0x38) & 2)) done = 0;  // still racing
        }
    }
    ctx->gpr[3] = done;
}
REGISTER_NATIVE_FUNCTION_AS(0x819FF200, Netplay_CanRaceEnd, "Netplay_CanRaceEnd");

// The finish. RaceinfoPlayer::EndRace gives a racer with a screen on this game (race scenario player
// +0x6, s8, -1: none) a real controller holder at +0x48, and AI::Player::UpdatePostRaceDriving then
// copies the AI's post-race inputs into it (RaceinfoPlayer::CopyCPUInputs); Raceinfo::EndPlayerRace
// ends that screen's ghost writing. Each game's screen shows its own racer, so a finish differed per
// game: play-test ww-play-d desynced at the race frame the host's human won, in 2 of 4 races, racer 0
// first. During both calls the racer counts as having a screen exactly when it is racer 0 (the real
// local racer on every game, Netplay::LocalRacer), screen 0, the same everywhere.
namespace {
constexpr uint32_t kNetplayPlayerScreen = 0x6;  // race scenario RacedataPlayer, s8

struct NetplayCanonicalScreen {
    uint32_t field = 0;
    uint8_t saved = 0;
    explicit NetplayCanonicalScreen(uint32_t racer) {
        const uint32_t racedata = Memory::Read32(PlayerSlots::kRacedataGlobal);
        if (!g_netplayRequested || !NetplayGuestRam(racedata) || racer >= PlayerSlots::kMaxPlayers) return;
        field = PlayerSlots::PlayerAddress(racedata, racedata + PlayerSlots::kScenarioOffsets[0], racer) + kNetplayPlayerScreen;
        saved = Memory::Read8(field);
        const uint8_t canonical = racer == Netplay::LocalRacer() ? 0 : 0xFF;
        if (saved != canonical) {
            RT_LOGF("netplay", "finish: racer %u's screen is %d on this game, %d on every game\n", racer, int(int8_t(saved)),
                    int(int8_t(canonical)));
        }
        Memory::Write8(field, canonical);
    }
    ~NetplayCanonicalScreen() {
        if (field) Memory::Write8(field, saved);
    }
};
}  // namespace

// RaceinfoPlayer::EndRace(this, timer, ...): this +0x8 is the racer.
extern "C" void Netplay_EndRace_805347f4(CpuContext* ctx) {
    NetplayCanonicalScreen screen(Memory::Read8(ctx->gpr[3] + 0x8));
    MKW_GUEST_NEXT(805347F4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805347F4, Netplay_EndRace_805347f4, "Netplay_EndRace_805347f4");

// Raceinfo::EndPlayerRace(this, racer).
extern "C" void Netplay_EndPlayerRace_80533c6c(CpuContext* ctx) {
    NetplayCanonicalScreen screen(ctx->gpr[4] & 0xFF);
    MKW_GUEST_NEXT(80533C6C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80533C6C, Netplay_EndPlayerRace_80533c6c, "Netplay_EndPlayerRace_80533c6c");

void NetplayCameraLog(uint32_t frame);  // below, with the camera hooks
void NetplayPatchOwnViewVtables();  // below, with the camera hooks

// Input::Manager::Update (0x805238F0): once per frame, after it read the controllers into the real
// controller holders. (RealControllerHolder::Update itself is reached only through a vtable the
// translated game does not route through the native table.)
extern "C" void Netplay_InputManagerUpdate_805238f0(CpuContext* ctx) {
    MKW_GUEST_NEXT(805238F0)(ctx);
    NetplayMenuFrame(ctx);  // the in-game room (netplay_panel.cpp): its actions, datagrams and race start
    Netplay::WfcFrame(ctx);  // the game's own online pages (netplay_wfc.cpp)
    NetplayPatchOwnViewVtables();
    if (!g_netplayRequested) return;
    const uint32_t manager = Memory::Read32(kNetplayInputManager);
    if (!NetplayGuestRam(manager)) return;
    const uint32_t holder = manager + kNetplayRealHolders;  // holder 0, racer 0's
    if (!g_netplayStarted) NetplayStart();
    const uint32_t raceinfo = NetplayRaceinfo();
    if (g_menuRace && raceinfo && Memory::Read32(raceinfo + kNetplayRaceinfoStage) >= 1) g_menuRaceSeen = true;
    if (raceinfo) NetplayPatchRaceEnd(raceinfo);
    if (g_netplayRelay && !g_netplayBarrierPassed) NetplayPing();
    if (!g_netplayBarrierPassed && raceinfo && Memory::Read32(raceinfo + kNetplayRaceinfoStage) >= 1) {
        NetplayStartBarrier();
    }
    if (!NetplayRacing(raceinfo)) {
        // Keep answering peers that are still finishing their race frames.
        if (g_netplayLastFrame != UINT32_MAX) {
            NetplayReceiveAll();
            NetplaySend(g_netplayLastFrame + g_netplayDelay);
        }
        return;
    }
    const uint32_t frame = Memory::Read32(raceinfo + kNetplayRaceinfoFrames);
    const bool newFrame = frame != g_netplayLastFrame;
    if (newFrame) {
        if (g_netplayLastFrame != UINT32_MAX && frame != g_netplayLastFrame + 1) {
            RT_LOGF("netplay", "race frame jumped from %u to %u\n", g_netplayLastFrame, frame);
        }
        // This client's controller, just read into holder 0: its input for frame + delay.
        if (!NetplayHas(g_netplaySlot, frame + g_netplayDelay)) {
            NetplayStore(g_netplaySlot, frame + g_netplayDelay, NetplayReadState(holder));
        }
        NetplayResolve(frame);
        if (g_netplayRelay && frame % kNetplayCheckFrames == 0) NetplaySendCheck(frame);
    }
    // Holder 0 is the one real local racer's (Netplay::LocalRacer: this client's own, or racer 0).
    const uint32_t real = Netplay::LocalRacer();
    const NetplayState state = NetplayStateFor(real);
    NetplayWriteState(holder, state);
    NetplayTrace(frame, "real", real, state);
    // Every other human drives a CPU-type racer that the game treats as not CPU-controlled (no AI;
    // boot_race.cpp's IsCPU hooks), so nothing else updates its holder: one frame of input each.
    if (newFrame) {
        for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) {
            if (!g_netplayHuman[slot] || slot == real) continue;
            if (const uint32_t remote = NetplayHolderOf(raceinfo, slot)) {
                const NetplayState remoteState = NetplayStateFor(slot);
                NetplayPushState(remote, remoteState);
                NetplayTrace(frame, "remote", slot, remoteState);
            }
        }
        NetplayProbe(ctx, frame);
        NetplayCameraLog(frame);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805238F0, Netplay_InputManagerUpdate_805238f0, "Netplay_InputManagerUpdate_805238f0");

// ControllerHolder::Update(this, bool writeGhostFrame): every holder's update. A CPU-type racer's
// holder gets here from AIControllerHolder::CopyCPUInputs (0x805219AC, the AI's input; only reached
// through a vtable, so this direct callee is the hook). A remote human's holder is fed by netplay
// instead, so in the race the AI's update of it is skipped.
extern "C" void Netplay_HolderUpdate_80521198(CpuContext* ctx) {
    const uint32_t holder = ctx->gpr[3];
    if (g_netplayRequested && g_netplayStarted) {
        const uint32_t raceinfo = NetplayRaceinfo();
        if (NetplayRacing(raceinfo) && g_netplayLastFrame != UINT32_MAX) {
            const uint32_t slot = NetplayHumanForHolder(raceinfo, holder);
            if (slot != UINT32_MAX && slot != Netplay::LocalRacer()) return;  // a remote human's: netplay feeds it
        }
    }
    MKW_GUEST_NEXT(80521198)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80521198, Netplay_HolderUpdate_80521198, "Netplay_HolderUpdate_80521198");

// The camera of a client whose own racer is not its real local racer (a joiner: racer 0 is the real
// local racer on every client, its own racer a CPU-type racer, Kart settings flags 0x1 instead of
// 0x2). The race camera treated it as a watched racer: RaceCamera::Init links a camera to its kart
// only when the racer's screen matches (a CPU racer has none), and the screen counted as a
// spectator's (below). Both are presentation only; the race code never reads them.
constexpr uint32_t kNetplayKartManager = 0x809C18F8;  // Kart::Manager*: karts at +0x20
constexpr uint32_t kNetplayCameraPlayer = 0x9C;       // RaceCamera: s8 racer
constexpr uint32_t kNetplayKartCamera = 0x24;         // Kart pointers: RaceCamera*
constexpr uint32_t kNetplayKartSettings = 0x4;        // Kart pointers: settings*, flags at +0x14

// The kart pointers of `camera`'s racer when it is this client's own racer and not its real local one.
uint32_t NetplayOwnKartPointers(uint32_t camera) {
    if (!g_netplayRequested || g_netplaySlot == Netplay::LocalRacer() || !NetplayGuestRam(camera)) return 0;
    const int32_t racer = int8_t(Memory::Read8(camera + kNetplayCameraPlayer));
    if (racer != int32_t(g_netplaySlot)) return 0;
    const uint32_t manager = Memory::Read32(kNetplayKartManager);
    if (!NetplayGuestRam(manager)) return 0;
    const uint32_t karts = Memory::Read32(manager + 0x20);
    const uint32_t kart = NetplayGuestRam(karts) ? Memory::Read32(karts + uint32_t(racer) * 4) : 0;
    const uint32_t pointers = NetplayGuestRam(kart) ? Memory::Read32(kart) : 0;
    return NetplayGuestRam(pointers) && NetplayGuestRam(Memory::Read32(pointers + kNetplayKartSettings)) ? pointers : 0;
}

// RaceCamera::Init
extern "C" void Netplay_RaceCameraInit_805a2034(CpuContext* ctx) {
    const uint32_t camera = ctx->gpr[3];
    MKW_GUEST_NEXT(805A2034)(ctx);
    const uint32_t pointers = NetplayOwnKartPointers(camera);
    if (!pointers) return;
    if (Memory::Read32(pointers + kNetplayKartCamera) != 0) return;
    Memory::Write32(pointers + kNetplayKartCamera, camera);
    RT_LOGF("netplay", "camera: follows own racer %u as a player's camera\n", g_netplaySlot);
}
REGISTER_NATIVE_WRAPPER_AS(0x805A2034, Netplay_RaceCameraInit_805a2034, "Netplay_RaceCameraInit_805a2034");

// Diagnostic (MKW100_NETPLAY_CAMERA_LOG=1): every 300 race frames, the race camera manager's state.
void NetplayCameraLog(uint32_t frame) {
    static const bool log = std::getenv("MKW100_NETPLAY_CAMERA_LOG") != nullptr;
    if (!log || frame % 300 != 0) return;
    const uint32_t racedata = Memory::Read32(0x809BD728);
    const uint32_t mgr = Memory::Read32(0x809C19B8);
    const uint32_t mover = Memory::Read32(0x809C1998);
    std::string line = "camera-log f" + std::to_string(frame);
    char text[160];
    std::snprintf(text, sizeof(text), " cameraMode %u gameMode %u hud0 %u mover 0x%08X(vt 0x%08X) mgr 0x%08X",
                  NetplayGuestRam(racedata) ? Memory::Read32(racedata + 0xB74) : 0xFFFFFFFFu,
                  NetplayGuestRam(racedata) ? Memory::Read32(racedata + 0xB70) : 0xFFFFFFFFu,
                  NetplayGuestRam(racedata) ? unsigned(Memory::Read8(racedata + 0x20 + 0xB48 + 0x1C)) : 0xFFu, mover,
                  NetplayGuestRam(mover) ? Memory::Read32(mover) : 0, mgr);
    line += text;
    if (NetplayGuestRam(mgr)) {
        std::snprintf(text, sizeof(text), " n %u/%u b36 %02X%02X%02X%02X", Memory::Read32(mgr + 28), Memory::Read32(mgr + 32),
                      Memory::Read8(mgr + 36), Memory::Read8(mgr + 37), Memory::Read8(mgr + 38), Memory::Read8(mgr + 39));
        line += text;
        const uint32_t cameras = Memory::Read32(mgr + 20);
        for (uint32_t i = 0; i < std::min<uint32_t>(Memory::Read32(mgr + 28), 4) && NetplayGuestRam(cameras); ++i) {
            const uint32_t camera = Memory::Read32(cameras + i * 4);
            if (!NetplayGuestRam(camera)) continue;
            std::snprintf(text, sizeof(text), " [cam%u vt 0x%08X racer %d f820 0x%04X b828 %u b830 %u]", i, Memory::Read32(camera),
                          int(int8_t(Memory::Read8(camera + 156))), Memory::Read16(camera + 820), Memory::Read16(camera + 828),
                          Memory::Read8(camera + 830));
            line += text;
        }
    }
    RT_LOGF("netplay", "%s\n", line.c_str());
}

// Racedata 0x80531FC8 (named LoadNextGPTrack in the symbol map; it is "this screen only watches"):
// true for camera modes 2+ and when the racer shown on screen r4 (hudPlayerIds) is neither a real local
// nor an online racer. RaceCamera::Update, its only caller, then sets camera flag 0x4 (+0x334): the
// broadcast camera that cuts between trackside shots. A joiner's own racer is a CPU-type racer, so it
// got that camera (joiner-c, 02.12.2026). Its own racer's screen is a player's, not a spectator's.
extern "C" void Netplay_ScreenWatches_80531fc8(CpuContext* ctx) {
    const uint32_t racedata = ctx->gpr[3];
    const uint32_t screen = ctx->gpr[4];
    if (g_netplayRequested && g_netplaySlot != Netplay::LocalRacer() && screen < 4 &&
        Memory::Read32(racedata + 0xB74) < 2 &&  // camera mode: normal race
        int8_t(Memory::Read8(racedata + 0xB84 + screen)) == int32_t(g_netplaySlot)) {
        ctx->gpr[3] = 0;
        return;
    }
    MKW_GUEST_FUNC(80531FC8)(ctx);
}
REGISTER_NATIVE_FUNCTION_AS(0x80531FC8, Netplay_ScreenWatches_80531fc8, "Netplay_ScreenWatches_80531fc8");

// The race's pages find "you" by the player type (0: the real local racer): the minimap's own marker
// (CtrlRace2DMapCharacter InitSelf, OnUpdate and CalculatePosition), the name balloons (none over your own kart,
// CtrlRaceNameBalloon::UpdateInfo) and the results' "this is you" row (CtrlRaceResult::Fill). For a
// joiner those showed racer 0, the host's (joiner-c), and the orange results row went to the bot
// host (joiner-d). During those calls only, the joiner's own racer
// has the real local type and racer 0 the CPU type, and both are put back before the call returns:
// the race code, which runs between page updates, never sees it. The local player number (+0x5: 0 for
// player 1, -1 for a CPU) goes with the type: the results row colours "you" by it, and a CPU's -1 as
// an animation index crashed both joiners (fix-room3-a). The hooks nest (the marker's OnUpdate calls
// its CalculatePosition): only the outermost swaps, or the inner one swapped them back (view-a: the
// joiner's own marker read type 1, local -1 in CalculatePosition, so the minimap still showed the host).
struct NetplayOwnTypeSwap {
    static constexpr uint32_t kType = 0x10, kLocalPlayer = 0x5;
    static inline bool active = false;  // game thread only
    uint32_t real = 0, own = 0, realType = 0, ownType = 0;
    uint8_t realLocal = 0, ownLocal = 0;
    bool swapType = true;
    // swapType false: only the local player numbers (+0x5), for code that also caches the type.
    explicit NetplayOwnTypeSwap(bool type = true) : swapType(type) {
        if (active || !g_netplayRequested || g_netplaySlot == Netplay::LocalRacer()) return;
        const uint32_t racedata = Memory::Read32(PlayerSlots::kRacedataGlobal);
        if (!NetplayGuestRam(racedata)) return;
        const uint32_t scenario = racedata + PlayerSlots::kScenarioOffsets[0];
        real = PlayerSlots::PlayerAddress(racedata, scenario, Netplay::LocalRacer());
        own = PlayerSlots::PlayerAddress(racedata, scenario, g_netplaySlot);
        realType = Memory::Read32(real + kType);
        ownType = Memory::Read32(own + kType);
        realLocal = Memory::Read8(real + kLocalPlayer);
        ownLocal = Memory::Read8(own + kLocalPlayer);
        if (swapType) {
            Memory::Write32(real + kType, ownType);
            Memory::Write32(own + kType, realType);
        }
        Memory::Write8(real + kLocalPlayer, ownLocal);
        Memory::Write8(own + kLocalPlayer, realLocal);
        active = true;
    }
    ~NetplayOwnTypeSwap() {
        if (!real) return;
        active = false;
        if (swapType) {
            Memory::Write32(real + kType, realType);
            Memory::Write32(own + kType, ownType);
        }
        Memory::Write8(real + kLocalPlayer, realLocal);
        Memory::Write8(own + kLocalPlayer, ownLocal);
    }
    NetplayOwnTypeSwap(const NetplayOwnTypeSwap&) = delete;
    NetplayOwnTypeSwap& operator=(const NetplayOwnTypeSwap&) = delete;
};

// Diagnostic (MKW100_NETPLAY_VIEW_LOG=1): the first calls of each own-view hook, with what the swap did.
void NetplayViewLog(const char* what, uint32_t* count, const NetplayOwnTypeSwap& swap, uint32_t marker) {
    static const bool log = std::getenv("MKW100_NETPLAY_VIEW_LOG") != nullptr;
    if (!log || ++*count > 6) return;
    const uint32_t player = marker && NetplayGuestRam(marker) ? Memory::Read8(marker + 0x1B4) : 0xFF;
    RT_LOGF("netplay", "view-log %s #%u: marker 0x%08X player %u, slot %u, local racer %u, swapped %d, own type %u local %d\n",
            what, *count, marker, player, g_netplaySlot, Netplay::LocalRacer(), swap.real != 0 ? 1 : (NetplayOwnTypeSwap::active ? 2 : 0),
            swap.own ? Memory::Read32(swap.own + NetplayOwnTypeSwap::kType) : 99u,
            swap.own ? int(int8_t(Memory::Read8(swap.own + NetplayOwnTypeSwap::kLocalPlayer))) : 99);
}

// CtrlRaceNameBalloon::UpdateInfo: called directly by its OnUpdate.
extern "C" void Netplay_NameBalloonInfo_807f0044(CpuContext* ctx) {
    NetplayOwnTypeSwap swap;
    static uint32_t viewLogCount = 0;
    NetplayViewLog("balloon", &viewLogCount, swap, 0);
    MKW_GUEST_NEXT(807F0044)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F0044, Netplay_NameBalloonInfo_807f0044, "Netplay_NameBalloonInfo_807f0044");

// The race's sounds find "you" by the kart's local flag (0x2 in its settings' flags, +0x14) and the
// local player number: each sound actor caches them when it is linked to a kart, and only a local
// player's actors play the 2D sounds (joiner-h: a joiner heard the host's item roulette, item use,
// lap, finish; joiner-i: still some, from the voice and object actors). During those calls only, the
// own kart reads as the local one and racer 0's as not, with the local player numbers swapped too.
// The kart flag is put back at once: the race code (items, respawn, collisions) reads it.
uint32_t NetplayKartSettingsOf(uint32_t racer) {
    const uint32_t manager = Memory::Read32(kNetplayKartManager);
    if (!NetplayGuestRam(manager)) return 0;
    const uint32_t karts = Memory::Read32(manager + 0x20);
    const uint32_t kart = NetplayGuestRam(karts) ? Memory::Read32(karts + racer * 4) : 0;
    const uint32_t pointers = NetplayGuestRam(kart) ? Memory::Read32(kart) : 0;
    const uint32_t settings = NetplayGuestRam(pointers) ? Memory::Read32(pointers + kNetplayKartSettings) : 0;
    return NetplayGuestRam(settings) ? settings : 0;
}

struct NetplayOwnKartLocal {
    static constexpr uint32_t kFlags = 0x14, kLocal = 0x2;
    NetplayOwnTypeSwap type;
    uint32_t settings[2] = {}, flags[2] = {};
    uint32_t player = 0xFF;  // a link's racer
    // link: a kart's link (Kart pointers*), whose kart alone may change (an actor's Link, before the
    // kart manager lists every kart); 0: the own kart and racer 0's, from the kart manager.
    explicit NetplayOwnKartLocal(uint32_t link) {
        if (!type.real) return;
        if (link) {
            const uint32_t pointers = NetplayGuestRam(link) ? Memory::Read32(link) : 0;
            const uint32_t object = NetplayGuestRam(pointers) ? Memory::Read32(pointers) : 0;
            const uint32_t kartSettings = NetplayGuestRam(pointers) ? Memory::Read32(pointers + kNetplayKartSettings) : 0;
            player = NetplayGuestRam(object) ? Memory::Read8(object + 0x10) : 0xFF;
            if (!NetplayGuestRam(kartSettings)) return;
            if (player == g_netplaySlot) Set(0, kartSettings, true);
            else if (player == Netplay::LocalRacer()) Set(1, kartSettings, false);
            return;
        }
        Set(0, NetplayKartSettingsOf(g_netplaySlot), true);
        Set(1, NetplayKartSettingsOf(Netplay::LocalRacer()), false);
    }
    ~NetplayOwnKartLocal() {
        for (int i = 1; i >= 0; --i) {
            if (settings[i]) Memory::Write32(settings[i] + kFlags, flags[i]);
        }
    }
    bool Changed() const { return settings[0] || settings[1]; }
    NetplayOwnKartLocal(const NetplayOwnKartLocal&) = delete;
    NetplayOwnKartLocal& operator=(const NetplayOwnKartLocal&) = delete;

private:
    void Set(int i, uint32_t kartSettings, bool local) {
        if (!kartSettings) return;
        settings[i] = kartSettings;
        flags[i] = Memory::Read32(kartSettings + kFlags);
        Memory::Write32(kartSettings + kFlags, local ? (flags[i] | kLocal) : (flags[i] & ~kLocal));
    }
};

void NetplayAudioLog(const char* what, uint32_t actor, const NetplayOwnKartLocal& swap, uint32_t localAt,
                     uint32_t playerAt) {
    static const bool log = std::getenv("MKW100_NETPLAY_VIEW_LOG") != nullptr;
    static uint32_t logged = 0;
    if (!log || logged++ >= 48) return;
    RT_LOGF("netplay", "view-log %s: actor 0x%08X racer %u (slot %u), swapped %d, flag changed %d, actor local %d, local player %d\n",
            what, actor, swap.player, g_netplaySlot, swap.type.real != 0 ? 1 : 0, swap.Changed() ? 1 : 0,
            localAt ? int(Memory::Read8(actor + localAt)) : -9,
            playerAt ? int(int8_t(Memory::Read8(actor + playerAt))) : -9);
}

// Audio::KartActor::Link(actor, link): the kart's sound actor caches the local flag (+0xE0) and the
// local player number (+0xB3) and, if local, registers with Audio::RaceMgr::SetKartSound. Link stores
// the link at +0x98 itself, first thing, so it comes from the argument.
extern "C" void Netplay_KartActorLink_80707534(CpuContext* ctx) {
    const uint32_t actor = ctx->gpr[3];
    NetplayOwnKartLocal swap(ctx->gpr[4]);
    MKW_GUEST_NEXT(80707534)(ctx);
    NetplayAudioLog("audio-kart", actor, swap, 0xE0, 0xB3);
}
REGISTER_NATIVE_WRAPPER_AS(0x80707534, Netplay_KartActorLink_80707534, "Netplay_KartActorLink_80707534");

// Audio::CharacterActor::Link(actor, link): the driver's voice (item use, hits, finish).
extern "C" void Netplay_CharacterActorLink_80863a9c(CpuContext* ctx) {
    const uint32_t actor = ctx->gpr[3];
    NetplayOwnKartLocal swap(ctx->gpr[4]);
    MKW_GUEST_NEXT(80863A9C)(ctx);
    NetplayAudioLog("audio-voice", actor, swap, 0x6FA, 0);
}
REGISTER_NATIVE_WRAPPER_AS(0x80863A9C, Netplay_CharacterActorLink_80863a9c, "Netplay_CharacterActorLink_80863a9c");

// Audio::ObjectActor::Link(actor, link): an object's sound tied to a kart when the kart is local (item
// box hit, the goal, Lakitu). Called in the race (Itembox::OnCollision); only the flag read changes.
extern "C" void Netplay_ObjectActorLink_8070cda8(CpuContext* ctx) {
    const uint32_t actor = ctx->gpr[3];
    NetplayOwnKartLocal swap(ctx->gpr[4]);
    MKW_GUEST_NEXT(8070CDA8)(ctx);
    NetplayAudioLog("audio-object", actor, swap, 0, 0);
}
REGISTER_NATIVE_WRAPPER_AS(0x8070CDA8, Netplay_ObjectActorLink_8070cda8, "Netplay_ObjectActorLink_8070cda8");

// Audio::RaceMgr::Init and Audio::RaceRSARPlayer::LoadCharacterGroups (the local drivers' voice sets):
// both go over the karts by their local flag.
extern "C" void Netplay_AudioRaceMgrInit_80710a00(CpuContext* ctx) {
    NetplayOwnKartLocal swap(0);
    MKW_GUEST_NEXT(80710A00)(ctx);
    NetplayAudioLog("audio-init", 0, swap, 0, 0);
}
REGISTER_NATIVE_WRAPPER_AS(0x80710A00, Netplay_AudioRaceMgrInit_80710a00, "Netplay_AudioRaceMgrInit_80710a00");
extern "C" void Netplay_LoadCharacterGroups_80716170(CpuContext* ctx) {
    NetplayOwnKartLocal swap(0);
    MKW_GUEST_NEXT(80716170)(ctx);
    NetplayAudioLog("audio-voices", 0, swap, 0, 0);
}
REGISTER_NATIVE_WRAPPER_AS(0x80716170, Netplay_LoadCharacterGroups_80716170, "Netplay_LoadCharacterGroups_80716170");

// Item::Player::Init(itemPlayer, player): the item player caches its racer's local player number at
// +0x234, and only a local one (< 4) plays the item sounds (the roulette spin and stop, item use;
// joiner-j: a joiner heard the host's roulette). Only the local numbers swap: Init also caches whether
// the racer is a CPU, which the item code uses.
extern "C" void Netplay_ItemPlayerInit_807976e0(CpuContext* ctx) {
    const uint32_t itemPlayer = ctx->gpr[3];
    const uint32_t player = ctx->gpr[4] & 0xFF;
    NetplayOwnTypeSwap swap(false);
    MKW_GUEST_NEXT(807976E0)(ctx);
    static const bool log = std::getenv("MKW100_NETPLAY_VIEW_LOG") != nullptr;
    if (log && (player == g_netplaySlot || player == Netplay::LocalRacer())) {
        RT_LOGF("netplay", "view-log item-player: racer %u (slot %u), swapped %d, local player %d\n", player,
                g_netplaySlot, swap.real != 0 ? 1 : (NetplayOwnTypeSwap::active ? 2 : 0),
                int(int32_t(Memory::Read32(itemPlayer + 0x234))));
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807976E0, Netplay_ItemPlayerInit_807976e0, "Netplay_ItemPlayerInit_807976e0");

// CtrlRaceResult::Fill(row, place, player): called directly by the leaderboard pages (GP/VS update and
// total, WW update). It plays the orange "this is you" animation when that player's type is 0.
extern "C" void Netplay_ResultFill_807f5fec(CpuContext* ctx) {
    NetplayOwnTypeSwap swap;
    static uint32_t viewLogCount = 0;
    NetplayViewLog("result-fill", &viewLogCount, swap, 0);
    MKW_GUEST_NEXT(807F5FEC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807F5FEC, Netplay_ResultFill_807f5fec, "Netplay_ResultFill_807f5fec");

// The others are reached only through their vtables (a native hook on the function itself never
// fires): NetplayPatchOwnViewVtables points those vtable slots at these free native addresses.
// CtrlRace2DMapCharacter::InitSelf: when the race's pages are built, each minimap marker takes the
// "player" look by its racer's local player number (joiner-e, joiner-f: the joiner's marker was the
// host's; a native wrapper on InitSelf never ran).
constexpr uint32_t kNetplayMapUpdate = 0x807EB250, kNetplayMapPosition = 0x807EB3CC, kNetplayMapInit = 0x807EAECC;
constexpr uint32_t kNetplayMapUpdateNative = 0x819FF210, kNetplayMapPositionNative = 0x819FF214,
                   kNetplayMapInitNative = 0x819FF218;
extern "C" void Netplay_MapUpdate(CpuContext* ctx) {
    NetplayOwnTypeSwap swap;
    static uint32_t viewLogCount = 0;
    NetplayViewLog("map-update", &viewLogCount, swap, ctx->gpr[3]);
    MKW_GUEST_FUNC(807EB250)(ctx);
}
REGISTER_NATIVE_FUNCTION_AS(0x819FF210, Netplay_MapUpdate, "Netplay_MapUpdate");
extern "C" void Netplay_MapPosition(CpuContext* ctx) {
    NetplayOwnTypeSwap swap;
    static uint32_t viewLogCount = 0;
    NetplayViewLog("map-position", &viewLogCount, swap, ctx->gpr[3]);
    MKW_GUEST_FUNC(807EB3CC)(ctx);
}
REGISTER_NATIVE_FUNCTION_AS(0x819FF214, Netplay_MapPosition, "Netplay_MapPosition");
extern "C" void Netplay_MapInit(CpuContext* ctx) {
    NetplayOwnTypeSwap swap;
    static uint32_t viewLogCount = 0;
    NetplayViewLog("map-init", &viewLogCount, swap, ctx->gpr[3]);
    MKW_GUEST_FUNC(807EAECC)(ctx);
}
REGISTER_NATIVE_FUNCTION_AS(0x819FF218, Netplay_MapInit, "Netplay_MapInit");

// Once per game, at its first frame (the markers are built before a race's first frame, so a patch
// then came too late for InitSelf): the static vtables (StaticR's data) that hold those functions.
// Without netplay the swap does nothing, so the patched slots behave as the originals.
void NetplayPatchOwnViewVtables() {
    static bool done = false;
    if (done) return;
    done = true;
    uint32_t patched = 0;
    for (uint32_t address = 0x80880000; address < 0x80900000; address += 4) {
        const uint32_t entry = Memory::Read32(address);
        const uint32_t native = entry == kNetplayMapUpdate     ? kNetplayMapUpdateNative
                                : entry == kNetplayMapPosition ? kNetplayMapPositionNative
                                : entry == kNetplayMapInit     ? kNetplayMapInitNative
                                                               : 0;
        if (native) {
            Memory::Write32(address, native);
            ++patched;
        }
    }
    RT_LOGF("netplay", "own view: %u page vtable slot(s) find \"you\" by this client's own racer\n", patched);
}

bool Netplay::ParseArgument(std::string_view arg) {
    if (arg.starts_with("--netplay-slot=")) {
        g_netplaySlot = NetplayParseNumber(arg.substr(15), kNetplaySlots - 1, "--netplay-slot");
        g_netplaySlotGiven = true;
        g_netplayRequested = true;
        return true;
    }
    if (arg.starts_with("--netplay-host=")) {
        // [ADDRESS:]PORT; the address defaults to every network (0.0.0.0).
        if (!NetplayWire::ParseHostPort(arg.substr(15), g_netplayHostBind, g_netplayHostPort)) {
            throw std::invalid_argument("--netplay-host expects PORT or ADDRESS:PORT");
        }
        g_netplayHosting = true;
        g_netplayRequested = true;
        return true;
    }
    if (arg.starts_with("--netplay-name=")) {
        g_netplayName = std::string(arg.substr(15, NetplayWire::kNameBytes - 1));
        if (g_netplayName.empty()) g_netplayName = "Player";
        return true;
    }
    if (arg.starts_with("--netplay-racer=")) {
        // CHARACTER:VEHICLE, game ids, decimal or 0x hex (0x16:0x17 is Funky Kong on the Flame Runner).
        const std::string_view text = arg.substr(16);
        const size_t colon = text.find(':');
        const auto number = [](std::string_view field, uint32_t most) {
            int base = 10;
            if (field.starts_with("0x") || field.starts_with("0X")) {
                field.remove_prefix(2);
                base = 16;
            }
            uint32_t value = 0;
            const auto [end, ec] = std::from_chars(field.data(), field.data() + field.size(), value, base);
            if (field.empty() || ec != std::errc{} || end != field.data() + field.size() || value > most) {
                throw std::invalid_argument("--netplay-racer expects CHARACTER:VEHICLE, e.g. 0x16:0x17");
            }
            return value;
        };
        if (colon == std::string_view::npos) throw std::invalid_argument("--netplay-racer expects CHARACTER:VEHICLE, e.g. 0x16:0x17");
        g_netplayRacer = std::make_pair(number(text.substr(0, colon), 0x2F), number(text.substr(colon + 1), 0x23));
        return true;
    }
    if (arg.starts_with("--netplay-humans=")) {
        g_netplayHumansWanted = NetplayParseNumber(arg.substr(17), kNetplaySlots, "--netplay-humans");
        return true;
    }
    if (arg.starts_with("--netplay-join=")) {
        if (!NetplayWire::ParseHostPort(arg.substr(15), g_netplayJoinHost, g_netplayJoinPort) || g_netplayJoinHost.empty()) {
            throw std::invalid_argument("--netplay-join expects HOST:PORT");
        }
        g_netplayRequested = true;
        return true;
    }
    if (arg.starts_with("--netplay-port=")) {
        g_netplayPort = uint16_t(NetplayParseNumber(arg.substr(15), 65535, "--netplay-port"));
        g_netplayRequested = true;
        return true;
    }
    if (arg.starts_with("--netplay-delay=")) {
        g_netplayDelay = NetplayParseNumber(arg.substr(16), kNetplayMaxDelay, "--netplay-delay");
        g_netplayDelayGiven = true;
        return true;
    }
    if (arg.starts_with("--netplay-peer=")) {
        // S@HOST:PORT or A-B@HOST:PORT
        const std::string_view text = arg.substr(15);
        const size_t at = text.find('@');
        const size_t colon = text.rfind(':');
        if (at == std::string_view::npos || colon == std::string_view::npos || colon < at + 2) {
            throw std::invalid_argument("--netplay-peer expects SLOT@HOST:PORT or FIRST-LAST@HOST:PORT");
        }
        const std::string_view slots = text.substr(0, at);
        const size_t dash = slots.find('-');
        NetplayPeer peer;
        peer.first = NetplayParseNumber(slots.substr(0, dash), kNetplaySlots - 1, "--netplay-peer slot");
        peer.last = dash == std::string_view::npos ? peer.first
                                                    : NetplayParseNumber(slots.substr(dash + 1), kNetplaySlots - 1, "--netplay-peer slot");
        if (peer.last < peer.first) throw std::invalid_argument("--netplay-peer: FIRST-LAST with FIRST <= LAST");
        peer.host = std::string(text.substr(at + 1, colon - at - 1));
        peer.port = uint16_t(NetplayParseNumber(text.substr(colon + 1), 65535, "--netplay-peer port"));
        g_netplayPeers.push_back(peer);
        g_netplayRequested = true;
        return true;
    }
    if (arg == "--netplay-view=own") return true;  // the only view since remote humans are CPU-type racers
    // The automated room (NetplayAutoFrame), from the main menu (--boot-menu): no boot race.
    if (arg.starts_with("--netplay-auto-host=")) {
        g_auto.mode = NetplayAuto::Mode::Host;
        g_auto.port = uint16_t(NetplayParseNumber(arg.substr(20), 65535, "--netplay-auto-host"));
        return true;
    }
    if (arg.starts_with("--netplay-auto-join=")) {
        g_auto.mode = NetplayAuto::Mode::Join;
        g_auto.address = std::string(arg.substr(20));
        if (g_auto.address.empty()) throw std::invalid_argument("--netplay-auto-join expects HOST or HOST:PORT");
        return true;
    }
    if (arg.starts_with("--netplay-auto-start=")) {
        g_auto.start = std::max<uint32_t>(1, NetplayParseNumber(arg.substr(21), kNetplaySlots, "--netplay-auto-start"));
        return true;
    }
    if (arg.starts_with("--netplay-auto-races=")) {
        g_auto.races = NetplayParseNumber(arg.substr(21), 1000, "--netplay-auto-races");
        return true;
    }
    if (arg.starts_with("--netplay-auto-race=")) {
        // COURSE:RACERS, e.g. 0x08:12
        const std::string_view text = arg.substr(20);
        const size_t colon = text.find(':');
        if (colon == std::string_view::npos) throw std::invalid_argument("--netplay-auto-race expects COURSE:RACERS, e.g. 0x08:12");
        std::string_view course = text.substr(0, colon);
        int base = 10;
        if (course.starts_with("0x") || course.starts_with("0X")) {
            course.remove_prefix(2);
            base = 16;
        }
        uint32_t id = 0;
        const auto [end, ec] = std::from_chars(course.data(), course.data() + course.size(), id, base);
        if (course.empty() || ec != std::errc{} || end != course.data() + course.size() || id > 0x1F) {
            throw std::invalid_argument("--netplay-auto-race: the course is 0 to 0x1F");
        }
        g_auto.race.course = id;
        g_auto.race.racers = NetplayParseNumber(text.substr(colon + 1), kNetplaySlots, "--netplay-auto-race racers");
        return true;
    }
    return false;
}

void Netplay::Validate(int argc, char** argv) {
    if (g_auto.mode != NetplayAuto::Mode::Off) {
        if (g_netplayRequested) throw std::invalid_argument("--netplay-auto-* plays the in-game room: no other --netplay-host/-join/-port");
        if (!BootRace::BootMenu()) throw std::invalid_argument("--netplay-auto-* needs --boot-menu");
        g_auto.race.delay = g_netplayDelay;
        return;
    }
    if (!g_netplayRequested) return;
    (void)argc;
    (void)argv;
    if (g_netplayHosting || !g_netplayJoinHost.empty()) {
        NetplayJoin();
        return;
    }
    if (g_netplayPort == 0 || g_netplayPeers.empty()) {
        throw std::invalid_argument("netplay needs --netplay-host, --netplay-join, or --netplay-port with at least one --netplay-peer");
    }
    g_netplayHuman[g_netplaySlot] = true;
    for (const NetplayPeer& peer : g_netplayPeers) {
        for (uint32_t slot = peer.first; slot <= peer.last; ++slot) {
            if (g_netplayHuman[slot]) {
                throw std::invalid_argument("--netplay-peer: slot " + std::to_string(slot) + " is given twice (or is this client's own)");
            }
            g_netplayHuman[slot] = true;
        }
    }
    for (uint32_t slot = 0; slot < kNetplaySlots; ++slot) {
        if (g_netplayHuman[slot]) g_netplayHumans = slot + 1;
    }
    if (!g_netplayHuman[0]) {
        throw std::invalid_argument("netplay: slot 0 must be a human (racer 0 is the race's real local racer)");
    }
}

bool Netplay::Active() {
    return g_netplayRequested;
}

uint32_t Netplay::LocalSlot() {
    return g_netplaySlot;
}

uint32_t Netplay::LocalRacer() {
    // MKW100_NETPLAY_OWN_RACER=1 (experiment): each client's own racer is its real local one. It
    // desyncs (own-cd-a, own-lobby-a, own-room-a, 02.12.2026): the CPUs' driving depends on where the
    // real local racer is (racers 3 and 5 of 8 differed from the first race frame), and the joiner's
    // own racer never moved. So racer 0 stays the real local racer on every client.
    static const bool own = std::getenv("MKW100_NETPLAY_OWN_RACER") != nullptr;
    return own && g_netplaySlot < kNetplayRealRacers ? g_netplaySlot : 0;
}

bool Netplay::IsRemoteHuman(uint32_t racer) {
    return g_netplayRequested && racer != Netplay::LocalRacer() && racer < g_netplayHumans && g_netplayHuman[racer];
}

bool Netplay::RaceSceneRunning() {
    const uint32_t raceinfo = NetplayRaceinfo();
    return raceinfo && Memory::Read32(raceinfo + kNetplayRaceinfoStage) >= 1;
}

bool Netplay::OwnView() {
    return g_netplayRequested;
}

void Netplay::LetPeersFinish() {
    // The in-game room's host stays (its relay with it), so nothing to wait for.
    if (g_room.menu || !g_netplayHosting || !g_netplayStarted || g_netplayLastFrame == UINT32_MAX) return;
    const auto start = std::chrono::steady_clock::now();
    while (NetplayRelay::ClientsKnowUpTo() < g_netplayLastFrame) {
        if (std::chrono::steady_clock::now() - start > std::chrono::seconds(20)) {
            RT_LOGF("netplay", "a client still lacks inputs up to race frame %u after 20 s; closing the host anyway\n",
                    g_netplayLastFrame);
            return;
        }
        NetplayReceiveAll();
        NetplayWaitReadable(20);
    }
    RT_LOGF("netplay", "every client has the race up to frame %u after %lld ms; the host can close\n", g_netplayLastFrame,
            (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

void Netplay::FilterPads(PADStatus* statuses) {
    if (!g_netplayRequested) return;
    // A missing controller reads as connected and idle: the game would otherwise stop the race on
    // "connect a controller", which stops every client's race (online the race goes on).
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
        if (statuses[port].err != PAD_ERR_NONE) {
            statuses[port] = PADStatus{};
            statuses[port].err = PAD_ERR_NONE;
        }
    }
    // No pausing in a netplay race, as online: a pause would stop every client's race frame, and the
    // frozen inputs could never unpause it.
    if (NetplayRaceinfo()) {
        for (uint32_t port = 0; port < PAD_CHANMAX; ++port) statuses[port].button &= ~PAD_BUTTON_START;
    }
}

// The in-game room (netplay_panel.cpp). The panel's actions run at the next game frame
// (NetplayMenuFrame), on the game thread, like everything else here.

void Netplay::PanelHost(uint16_t port, bool thisPcOnly, uint32_t delay, const PanelPlayer& player) {
    NetplayPanelCommand([=] {
        if (g_room.open) NetplayRoomClose(true);
        g_netplayHosting = true;
        g_netplayHostBind = thisPcOnly ? "127.0.0.1" : "0.0.0.0";
        g_netplayHostPort = port;
        g_netplayHumansWanted = 0;  // up to 255; the host starts when it likes
        g_netplaySlot = 0;
        g_netplaySlotGiven = false;
        g_netplayDelay = std::clamp<uint32_t>(delay, 1, kNetplayMaxDelay);
        g_netplayDelayGiven = true;
        NetplaySetPlayer(player);
        NetplayRoomOpen(true);
    });
}

// The room's address typed in the panel (HOST or HOST:PORT), trimmed.
void NetplayParseRoomAddress(const std::string& address, std::string& host, uint16_t& port) {
    host = address;
    port = Netplay::kPanelDefaultPort;
    while (!host.empty() && host.back() == ' ') host.pop_back();
    while (!host.empty() && host.front() == ' ') host.erase(host.begin());
    if (host.find(':') != std::string::npos && !NetplayWire::ParseHostPort(host, host, port)) {
        throw std::invalid_argument("the host's address is HOST or HOST:PORT, e.g. 100.64.1.2:7100");
    }
    if (host.empty()) throw std::invalid_argument("type the host's address first");
}

void Netplay::PanelJoin(const std::string& address, const PanelPlayer& player) {
    NetplayPanelCommand([=] {
        if (g_room.open) NetplayRoomClose(true);
        std::string host;
        uint16_t port = 0;
        NetplayParseRoomAddress(address, host, port);
        g_netplayHosting = false;
        g_netplayJoinHost = host;
        g_netplayJoinPort = port;
        g_netplaySlotGiven = false;
        g_netplayDelayGiven = false;
        NetplaySetPlayer(player);
        NetplayRoomOpen(true);
    });
}

void Netplay::PanelSetPlayer(const PanelPlayer& player) {
    NetplayPanelCommand([=] {
        NetplaySetPlayer(player);
        if (!g_room.open || !g_room.welcomed) return;
        g_room.join = NetplayJoinDatagram(g_netplaySlot);  // with the token: this member's new racer
        for (int i = 0; i < 3; ++i) NetplaySendTo(g_room.join.data(), int(g_room.join.size()));
    });
}

void Netplay::PanelStartRace(const PanelRace& race) {
    NetplayPanelCommand([=] {
        if (!g_room.open || !g_room.menu || !g_netplayHosting || !g_room.welcomed) return;
        if (g_room.roomRace == g_room.playedRace) throw std::runtime_error("the last race is still ending for someone");
        const uint32_t humans = std::max<uint32_t>(g_room.members, 1);
        const uint32_t most = uint32_t(LocalVs::MaxRacers());
        if (humans > most) throw std::runtime_error("more players than this build's " + std::to_string(most) + " racers");
        const uint32_t racers = std::clamp<uint32_t>(std::max(race.racers, humans), 1, most);
        BootRace::ResetSetup();
        char course[32];
        std::snprintf(course, sizeof(course), "--race=0x%02X", unsigned(race.course));
        BootRace::ParseArgument(course);
        BootRace::ParseArgument("--race-players=" + std::to_string(racers));
        if (race.varied) BootRace::ParseArgument("--race-roster=varied");
        g_netplayDelay = std::clamp<uint32_t>(race.delay, 1, kNetplayMaxDelay);
        NetplayBuildStart();
        g_room.sendStart = true;
        g_room.lastSend = NetplayClock::now() - std::chrono::seconds(1);
        RT_LOGF("netplay", "starting race %u: course 0x%02X, %u racers (%u humans), input delay %u\n", unsigned(g_room.roomRace),
                unsigned(race.course), racers, humans, g_netplayDelay);
    });
}

void Netplay::PanelLeave() {
    NetplayPanelCommand([] { NetplayRoomClose(true); });
}

Netplay::PanelState Netplay::PanelSnapshot() {
    std::lock_guard lock(g_panelMutex);
    return g_panelState;
}

bool Netplay::PanelOpenRequested() {
    std::lock_guard lock(g_panelMutex);
    const bool requested = g_panelOpenRequest;
    g_panelOpenRequest = false;
    return requested;
}

uint32_t Netplay::RouteSection(uint32_t id) {
    if (g_returning && g_room.open) return NetplayRoomHome();  // a second section change after the race
    if (g_wfcRoom && id == kNetplaySectionWfcRace) {
        // The vote's result page leaves for the stock online race; the room's own race goes instead.
        // Until the room's race starts the page stays as it is, the roulette's course showing; the
        // host starts the race once its own roulette is over (netplay_wfc.cpp).
        if (g_menuRace) return BootRace::Section();
        if (!g_wfcVoteDone) RT_LOGF("netplay", "wfc: the vote's roulette is over; waiting for the room's race\n");
        g_wfcVoteDone = true;
        g_heldSceneChange = true;
        return Netplay::kRouteHold;
    }
    if (g_menuRace) {
        if (!g_menuRaceSeen) return id;  // the race is still loading
        if (g_wfcRoom && id != kNetplaySectionNextRace) {
            // The online pages' room: the results' Quit (play-test ww-play-d: section 0x41, the game
            // logged out of its online state) leaves the room instead of going back to the vote.
            RT_LOGF("netplay", "race %u over and the player quit (next section 0x%02X): leaving the room\n",
                    unsigned(g_netplayRace), id);
            NetplayMenuRaceOver();
            NetplayRoomClose(true);
            return id;
        }
        RT_LOGF("netplay", "race %u over (next section 0x%02X): back to the room\n", unsigned(g_netplayRace), id);
        NetplayMenuRaceOver();
        return NetplayRoomHome();
    }
    if (id == kNetplaySectionWifi1 && Netplay::WfcMenus()) {
        RT_LOGF("netplay", "online button (section 0x%02X): the game's own online pages\n", id);
        return id;
    }
    if (id == kNetplaySectionWifi1 || id == kNetplaySectionWifi2) {
        // Nintendo WFC is out of reach of this game: the online buttons open the netplay panel.
        RT_LOGF("netplay", "online button (section 0x%02X): the netplay panel opens\n", id);
        std::lock_guard lock(g_panelMutex);
        g_panelOpenRequest = true;
        return kNetplaySectionMainMenu;
    }
    if (g_room.open && g_room.menu && !g_wfcRoom && (id < kNetplaySectionMainMenuFirst || id > kNetplaySectionMainMenuLast)) {
        // A room waits in the main menu. Left idle there, the game goes back to the title screen and
        // on to its demo race (joiner-d: the bot host played the demo after ~7 minutes and the race
        // oracle closed it, so nobody could join). Its own races go through g_menuRace above.
        RT_LOGF("netplay", "the room stays in the main menu (section 0x%02X wanted)\n", id);
        return kNetplaySectionMainMenu;
    }
    return id;
}

void Netplay::WfcRoomJoin(const std::string& address, const PanelPlayer& player, bool host) {
    if (!host) {
        PanelJoin(address, player);
    } else {
        // The host of a room the online lobby runs: slot 0, and it starts the races (PanelStartRace).
        NetplayPanelCommand([=] {
            if (g_room.open) NetplayRoomClose(true);
            std::string relayHost;
            uint16_t relayPort = 0;
            NetplayParseRoomAddress(address, relayHost, relayPort);
            g_netplayHosting = true;
            g_netplayRelayElsewhere = true;
            g_netplayJoinHost = relayHost;
            g_netplayJoinPort = relayPort;
            g_netplayHumansWanted = 0;
            g_netplaySlot = 0;
            g_netplaySlotGiven = true;
            g_netplayDelay = kWfcRoomDelay;
            g_netplayDelayGiven = true;
            NetplaySetPlayer(player);
            NetplayRoomOpen(true);
        });
    }
    NetplayPanelCommand([] { g_wfcRoom = g_room.open; });
}

void Netplay::WfcRoomStart(uint32_t course, uint32_t racers) {
    PanelRace race;
    race.course = course;
    race.racers = racers;
    race.delay = kWfcRoomDelay;
    race.varied = true;
    PanelStartRace(race);
}

bool Netplay::WfcRoom() {
    return g_wfcRoom && g_room.open;
}

bool Netplay::TakeHeldSceneChange() {
    const bool held = g_heldSceneChange;
    g_heldSceneChange = false;
    return held;
}

bool Netplay::WfcVoteDone() {
    return g_wfcVoteDone;
}

uint32_t Netplay::WfcRoomMembers() {
    return g_wfcRoom && g_room.welcomed ? NetplayMembersInRoom() : 0;
}

bool Netplay::MenuRace() {
    return g_room.menu && g_menuRace;
}

float Netplay::ResultsSecondsLeft() {
    if (!g_menuRace || g_resultsSince == NetplayClock::time_point{}) return -1.0f;
    const std::chrono::duration<float> left = kNetplayResultsTime - (NetplayClock::now() - g_resultsSince);
    return std::max(0.0f, left.count());
}

bool Netplay::VrRace() {
    return g_wfcRoom && g_room.menu && g_menuRace;
}

uint32_t Netplay::RoomRace() {
    return g_netplayRace;
}

uint16_t Netplay::RacerVr(uint32_t racer) {
    // Racer = slot for the humans (IsRemoteHuman); a Join without one (a test tool) and the CPUs: 5000.
    const uint16_t vr = racer < g_netplayHumans && g_netplayHuman[racer] ? g_netplayVr[racer] : 0;
    return vr >= 1 && vr <= kNetplayMaxVr ? vr : kNetplayStartVr;
}

void Netplay::SetOwnVr(uint16_t vr) {
    const uint32_t license = NetplayLicense();
    if (license == 0) return;
    Memory::Write16(license + kNetplayLicenseVr, std::clamp<uint16_t>(vr, 1, kNetplayMaxVr));
    g_netplayOwnVr = std::clamp<uint16_t>(vr, 1, kNetplayMaxVr);
}

bool Netplay::AutoMenu() {
    return g_auto.mode != NetplayAuto::Mode::Off;
}

std::string Netplay::BuildId() {
    constexpr std::string_view source = MKW100_SOURCE_ID;
    return source.empty() ? std::string("local changes") : std::string(source);
}

uint64_t Netplay::BuildHash() {
    static const uint64_t build = NetplayBuildHash();
    return build;
}

uint64_t Netplay::PackHash() {
    const std::string packName(RuntimeProduct::Active().displayName);
    return NetplayWire::Fnv1a(packName.data(), packName.size());
}

std::string Netplay::PlayerName() {
    return g_netplayName;
}

std::vector<std::string> Netplay::LocalAddresses() {
    std::vector<std::string> addresses;
    if (!NetplayWire::Startup()) return addresses;
    char name[256] = {};
    if (gethostname(name, int(sizeof(name) - 1)) != 0) return addresses;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(name, nullptr, &hints, &result) != 0) return addresses;
    for (addrinfo* entry = result; entry; entry = entry->ai_next) {
        const sockaddr_in* address = reinterpret_cast<const sockaddr_in*>(entry->ai_addr);
        if (NetplayWire::IsLoopback(*address)) continue;
        char text[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &address->sin_addr, text, sizeof(text));
        if (std::find(addresses.begin(), addresses.end(), text) == addresses.end()) addresses.emplace_back(text);
    }
    freeaddrinfo(result);
    return addresses;
}
