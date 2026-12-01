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
//   state for F is known, and writes slot 0's into holder 0 (racer 0 is the one real local racer on
//   every client).
// - every other human h drives racer h, a CPU-type racer that boot_race.cpp's IsCPU hooks report as
//   not CPU-controlled, so the kart reads its holder like a human's. Netplay pushes human h's state
//   into that holder each frame, and ControllerHolder::Update (0x80521198) skips the AI's update.
// Every client does the same with the same states on the same frame, so the race stays identical.

#include "netplay_protocol.h"

#include "netplay.h"
#include "netplay_relay.h"
#include "race_oracle.h"

#include "abi_bridge.h"
#include "boot_race.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "runtime_product.h"

#include <SDL3/SDL_events.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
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
constexpr uint32_t kNetplayRaceinfoStage = 0x28;         // u32, 2 while the race runs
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
    return NetplayWire::MakeHeader(kind, g_netplaySlot, count, newest, g_netplayComplete, g_netplayToken);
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
        switch (header.kind) {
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
    const NetplayHeader ping = NetplayMakeHeader(NetplayKind::Ping);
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

bool NetplayRacing(uint32_t raceinfo) {
    return raceinfo && Memory::Read32(raceinfo + kNetplayRaceinfoStage) == kNetplayStageRace;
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
// says which of last round's were used. Both run at the same race frame on every client, so the
// lines are part of the race and must match across clients.
void NetplayProbe(CpuContext* ctx, uint32_t frame) {
    static const bool probe = std::getenv("MKW100_NETPLAY_PROBE") != nullptr;
    static const long give = [] {
        const char* text = std::getenv("MKW100_NETPLAY_GIVE_ITEM");
        return text && *text ? std::strtol(text, nullptr, 0) : -1L;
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
            if (!given[r] || !Netplay::IsRemoteHuman(r)) continue;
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
    uint32_t used[3] = {}, had[3] = {};  // local racer 0, remote humans, CPUs
    for (uint32_t r = 0; r < count; ++r) {
        const uint32_t item = items + r * 0x248;
        const uint32_t held = Memory::Read32(item + 0x88 + 4);
        const uint32_t kind = r == 0 ? 0 : (Netplay::IsRemoteHuman(r) ? 1 : 2);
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
        if (give < 0 || frame < 600 || held != 0x14) continue;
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

// A hash of this game's exe: clients with different builds can't share a race. 1 when the exe can't
// be read (never 0, which marks a test tool).
uint64_t NetplayBuildHash() {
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
        NetplayApplyLocalVs(localVs);
    }
    for (uint32_t slot = 0; slot < body.humans; ++slot) {
        const uint8_t character = choices[slot * 2], vehicle = choices[slot * 2 + 1];
        if (character != NetplayWire::kNoChoice && vehicle != NetplayWire::kNoChoice) BootRace::SetRacer(slot, character, vehicle);
    }
    for (uint32_t slot = 0; slot < body.humans; ++slot) g_netplayHuman[slot] = true;
    g_netplayHumans = body.humans;
    if (!g_netplayDelayGiven) g_netplayDelay = std::min<uint32_t>(body.delay, kNetplayMaxDelay);
    for (const std::string& arg : BootRace::SetupArguments()) race += " " + arg;
    RT_LOGF("netplay", "the host started the race: %u humans, input delay %u,%s\n", g_netplayHumans, g_netplayDelay, race.c_str());
}

// --netplay-host / --netplay-join: the room, before the game starts (Netplay::Validate), so the slot,
// the humans and the race are known when the race is set up. Joining takes a slot; the host's game
// starts the race once --netplay-humans are in the room.
void NetplayJoin() {
    if (!g_netplayPeers.empty()) {
        throw std::invalid_argument("--netplay-peer is for direct play; with --netplay-host or --netplay-join the host passes inputs on");
    }
    if (g_netplayHosting && !g_netplayJoinHost.empty()) {
        throw std::invalid_argument("use --netplay-host or --netplay-join, not both");
    }
    const uint64_t build = NetplayBuildHash();
    const std::string packName(RuntimeProduct::Active().displayName);
    const uint64_t pack = NetplayWire::Fnv1a(packName.data(), packName.size());
    if (g_netplayHosting) {
        if (g_netplayHumansWanted < 2) {
            throw std::invalid_argument("--netplay-host needs --netplay-humans=N (2 to 255): the humans in the race, you included");
        }
        NetplayRelay::Start({g_netplayHostBind, g_netplayHostPort, g_netplayHumansWanted, g_netplayDelay, build, pack, packName});
        g_netplayJoinHost = g_netplayHostBind == "0.0.0.0" ? "127.0.0.1" : g_netplayHostBind;
        g_netplayJoinPort = g_netplayHostPort;
    }
    NetplayPeer relay;
    relay.first = 0;
    relay.last = kNetplaySlots - 1;
    relay.host = g_netplayJoinHost;
    relay.port = g_netplayJoinPort;
    if (!NetplayWire::Resolve(relay.host, relay.port, relay.address)) {
        throw std::runtime_error("netplay: cannot resolve " + relay.host);
    }
    NetplayOpenSocket(NetplayWire::IsLoopback(relay.address));
    g_netplayPeers.push_back(relay);
    g_netplayRelay = true;

    // The host's own game takes slot 0 unless told otherwise; a joiner takes the first free one. Its
    // racer: --netplay-racer, else its --race-player for that slot, else the host's roster.
    const uint32_t wanted = g_netplaySlotGiven || g_netplayHosting ? g_netplaySlot : NetplayWire::kAnySlot;
    std::optional<std::pair<uint32_t, uint32_t>> racer = g_netplayRacer;
    if (!racer && wanted != NetplayWire::kAnySlot) racer = BootRace::RacerFor(wanted);
    std::array<uint8_t, sizeof(NetplayHeader) + sizeof(NetplayWire::JoinBody)> join{};
    const NetplayHeader header = NetplayWire::MakeHeader(NetplayKind::Join, wanted, 1);
    NetplayWire::JoinBody body{};
    body.build = build;
    body.pack = pack;
    std::memcpy(body.name, g_netplayName.data(), std::min(g_netplayName.size(), sizeof(body.name) - 1));
    body.character = racer ? uint8_t(racer->first) : NetplayWire::kNoChoice;
    body.vehicle = racer ? uint8_t(racer->second) : NetplayWire::kNoChoice;
    std::memcpy(join.data(), &header, sizeof(header));
    std::memcpy(join.data() + sizeof(header), &body, sizeof(body));
    RT_LOGF("netplay", "joining the host at %s:%u as %s\n", relay.host.c_str(), unsigned(relay.port), g_netplayName.c_str());

    // The host's race, sent once the room is full.
    std::vector<uint8_t> start;
    if (g_netplayHosting) {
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
        start.resize(sizeof(NetplayHeader) + sizeof(startBody) + text.size());
        std::memcpy(start.data() + sizeof(NetplayHeader), &startBody, sizeof(startBody));
        std::memcpy(start.data() + sizeof(NetplayHeader) + sizeof(startBody), text.data(), text.size());
    }

    using Clock = std::chrono::steady_clock;
    const auto begin = Clock::now();
    auto lastSend = begin - std::chrono::seconds(1);
    auto lastNote = begin;
    bool welcomed = false;
    uint32_t members = 0, shownMembers = 0;
    std::array<uint8_t, 2048> buffer{};
    for (;;) {
        const auto now = Clock::now();
        if (!welcomed && now - begin > std::chrono::milliseconds(kNetplayJoinTimeoutMs)) {
            throw std::runtime_error("netplay: no answer from the host at " + relay.host + ":" + std::to_string(relay.port) +
                                     " (is its game running, and is its UDP port reachable?)");
        }
        if (now - begin > std::chrono::milliseconds(kNetplayLobbyTimeoutMs)) {
            throw std::runtime_error("netplay: the race did not start within 10 minutes");
        }
        if (now - lastSend >= std::chrono::milliseconds(250)) {
            lastSend = now;
            if (!welcomed) {
                NetplaySendTo(join.data(), int(join.size()));  // until answered: datagrams get lost
            } else if (g_netplayHosting && members >= g_netplayHumansWanted) {
                const NetplayHeader startHeader = NetplayMakeHeader(NetplayKind::Start);
                std::memcpy(start.data(), &startHeader, sizeof(startHeader));
                NetplaySendTo(start.data(), int(start.size()));  // until the relay's Start comes back
            } else {
                const NetplayHeader ping = NetplayMakeHeader(NetplayKind::Ping);
                NetplaySendTo(&ping, int(sizeof(ping)));
            }
        }
        if (now - lastNote > std::chrono::seconds(5)) {
            lastNote = now;
            const long long seconds = (long long)std::chrono::duration_cast<std::chrono::seconds>(now - begin).count();
            if (welcomed) {
                RT_LOGF("netplay", "in the room, %u in it, waiting for the host to start (%lld s)\n", members, seconds);
            } else {
                RT_LOGF("netplay", "still waiting for the host at %s:%u (%lld s)\n", relay.host.c_str(), unsigned(relay.port), seconds);
            }
        }
        NetplayWire::WaitReadable(g_netplaySocket, 50);
        sockaddr_in from{};
        for (int received; (received = NetplayWire::Receive(g_netplaySocket, buffer.data(), buffer.size(), from)) > 0;) {
            NetplayHeader reply{};
            if (!NetplayWire::ParseHeader(buffer.data(), size_t(received), reply)) continue;
            const uint8_t* replyBody = buffer.data() + sizeof(reply);
            const size_t replySize = size_t(received) - sizeof(reply);
            switch (reply.kind) {
            case NetplayKind::Refuse: {
                const std::string reason(reinterpret_cast<const char*>(replyBody), replySize);
                RT_LOGF("netplay", "the host refused: %s\n", reason.c_str());
                throw std::runtime_error("netplay: the host refused: " + reason);
            }
            case NetplayKind::Welcome:
                if (!welcomed && replySize >= sizeof(NetplayWire::WelcomeBody) && reply.token != 0) {
                    NetplayWire::WelcomeBody welcome{};
                    std::memcpy(&welcome, replyBody, sizeof(welcome));
                    welcomed = true;
                    g_netplaySlot = reply.slot;
                    g_netplayToken = reply.token;
                    RT_LOGF("netplay", "joined as slot %u after %lld ms\n", g_netplaySlot,
                            (long long)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count());
                }
                break;
            case NetplayKind::Room:
                members = reply.newest;
                if (members != shownMembers && reply.ack == 0) {
                    shownMembers = members;
                    std::string names;
                    for (uint32_t i = 0; i < reply.count && (i + 1) * sizeof(NetplayWire::RoomEntry) <= replySize; ++i) {
                        NetplayWire::RoomEntry entry{};
                        std::memcpy(&entry, replyBody + i * sizeof(entry), sizeof(entry));
                        entry.name[sizeof(entry.name) - 1] = 0;
                        if (i < 8) names += std::string(names.empty() ? "" : ", ") + std::to_string(entry.slot) + " " + entry.name;
                    }
                    RT_LOGF("netplay", "room: %u in it (%s%s)\n", members, names.c_str(), members > 8 ? ", ..." : "");
                }
                break;
            case NetplayKind::Start:
                if (welcomed && replySize >= sizeof(NetplayWire::StartBody)) {
                    NetplayApplyStart(replyBody, replySize);
                    const NetplayHeader ack = NetplayMakeHeader(NetplayKind::StartAck);
                    for (int i = 0; i < 3; ++i) NetplaySendTo(&ack, int(sizeof(ack)));
                    return;
                }
                break;
            default:
                break;
            }
        }
    }
}

} // namespace

extern "C" void Netplay_CanRaceEnd(CpuContext* ctx) {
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

// Input::Manager::Update (0x805238F0): once per frame, after it read the controllers into the real
// controller holders. (RealControllerHolder::Update itself is reached only through a vtable the
// translated game does not route through the native table.)
extern "C" void Netplay_InputManagerUpdate_805238f0(CpuContext* ctx) {
    MKW_GUEST_NEXT(805238F0)(ctx);
    if (!g_netplayRequested) return;
    const uint32_t manager = Memory::Read32(kNetplayInputManager);
    if (!NetplayGuestRam(manager)) return;
    const uint32_t holder = manager + kNetplayRealHolders;  // holder 0, racer 0's
    if (!g_netplayStarted) NetplayStart();
    const uint32_t raceinfo = NetplayRaceinfo();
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
    // Holder 0 is racer 0's, the one real local racer on every client.
    const NetplayState state = NetplayStateFor(0);
    NetplayWriteState(holder, state);
    NetplayTrace(frame, "real", 0, state);
    // Every other human drives a CPU-type racer that the game treats as not CPU-controlled (no AI;
    // boot_race.cpp's IsCPU hooks), so nothing else updates its holder: one frame of input each.
    if (newFrame) {
        for (uint32_t slot = 1; slot < g_netplayHumans; ++slot) {
            if (!g_netplayHuman[slot]) continue;
            if (const uint32_t remote = NetplayHolderOf(raceinfo, slot)) {
                const NetplayState remoteState = NetplayStateFor(slot);
                NetplayPushState(remote, remoteState);
                NetplayTrace(frame, "remote", slot, remoteState);
            }
        }
        NetplayProbe(ctx, frame);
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
            if (slot != UINT32_MAX && slot != 0) return;  // a remote human's: netplay feeds it
        }
    }
    MKW_GUEST_NEXT(80521198)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80521198, Netplay_HolderUpdate_80521198, "Netplay_HolderUpdate_80521198");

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
    return false;
}

void Netplay::Validate(int argc, char** argv) {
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

bool Netplay::IsRemoteHuman(uint32_t racer) {
    return g_netplayRequested && racer != 0 && racer < g_netplayHumans && g_netplayHuman[racer];
}

bool Netplay::RaceSceneRunning() {
    const uint32_t raceinfo = NetplayRaceinfo();
    return raceinfo && Memory::Read32(raceinfo + kNetplayRaceinfoStage) >= 1;
}

bool Netplay::OwnView() {
    return g_netplayRequested;
}

void Netplay::LetPeersFinish() {
    if (!g_netplayHosting || !g_netplayStarted || g_netplayLastFrame == UINT32_MAX) return;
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
