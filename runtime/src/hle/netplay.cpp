// mkw100 netplay prototype: input lockstep over UDP. See netplay.h for the options and
// docs/mkw100/netplay.md for the design and its limits.
//
// What travels: the 20 bytes of a racer's Input::State (driving buttons, stick, quantised stick,
// motion flick) per race frame, exactly as the game holds it in guest memory, so no controller type
// matters. Frames are race frames (Raceinfo +0x20) while the race runs (stage 2).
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

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "netplay.h"

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <SDL3/SDL_events.h>

#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

#ifdef _WIN32
using NetplaySocket = SOCKET;
constexpr NetplaySocket kNetplayNoSocket = INVALID_SOCKET;
#else
using NetplaySocket = int;
constexpr NetplaySocket kNetplayNoSocket = -1;
#endif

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

constexpr uint32_t kNetplayMagic = 0x504E4B4Du;  // "MKNP" little-endian
constexpr uint8_t kNetplayVersion = 2;
constexpr uint32_t kNetplaySlots = 255;
constexpr uint32_t kNetplayRing = 512;       // frames kept per slot
constexpr uint32_t kNetplaySendWindow = 16;  // frames per datagram
constexpr uint32_t kNetplayMaxDelay = 60;
constexpr int kNetplayResendMs = 8;
constexpr int kNetplayFirstFrameTimeoutMs = 120000;
// A client can stall for seconds (shader compiles, a busy PC); in lockstep that is only a pause.
constexpr int kNetplayTimeoutMs = 60000;

using NetplayState = std::array<uint8_t, kNetplayStateBytes>;  // guest byte order, as in memory

struct NetplayPeer {
    uint32_t first = 0, last = 0;  // the slots this address serves
    std::string host;
    uint16_t port = 0;
    sockaddr_in address{};
};

struct NetplayHeader {
    uint32_t magic;
    uint8_t version;
    uint8_t slot;
    uint16_t count;   // 0: a ready datagram
    uint32_t newest;  // race frame of the last state in the datagram
};
static_assert(sizeof(NetplayHeader) == 12);

struct NetplayRingEntry {
    uint32_t frame = UINT32_MAX;
    NetplayState state{};
};

bool g_netplayRequested = false;
uint32_t g_netplaySlot = 0;
uint16_t g_netplayPort = 0;
uint32_t g_netplayDelay = 3;
std::vector<NetplayPeer> g_netplayPeers;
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
    if (g_netplaySocket == kNetplayNoSocket) return;
#ifdef _WIN32
    closesocket(g_netplaySocket);
#else
    close(g_netplaySocket);
#endif
    g_netplaySocket = kNetplayNoSocket;
}

void NetplayStart() {
    g_netplayStarted = true;
    g_netplayStates.assign(g_netplayHumans, {});
#ifdef _WIN32
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        throw std::runtime_error("netplay: WSAStartup failed");
    }
#endif
    g_netplaySocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_netplaySocket == kNetplayNoSocket) {
        throw std::runtime_error("netplay: cannot create a UDP socket");
    }
#ifdef _WIN32
    // A datagram to a peer that isn't up yet makes Windows report WSAECONNRESET on the next
    // recvfrom; switch that off (SIO_UDP_CONNRESET).
    BOOL off = FALSE;
    DWORD returned = 0;
    WSAIoctl(g_netplaySocket, _WSAIOW(IOC_VENDOR, 12), &off, sizeof(off), nullptr, 0, &returned, nullptr, nullptr);
    u_long nonBlocking = 1;
    ioctlsocket(g_netplaySocket, FIONBIO, &nonBlocking);
    // Many slots arrive in bursts (a hub sends one datagram per slot).
    int bufferBytes = 4 << 20;
    setsockopt(g_netplaySocket, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufferBytes), sizeof(bufferBytes));
#else
    fcntl(g_netplaySocket, F_SETFL, fcntl(g_netplaySocket, F_GETFL, 0) | O_NONBLOCK);
#endif
    bool allLoopback = true;
    for (NetplayPeer& peer : g_netplayPeers) {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* result = nullptr;
        if (getaddrinfo(peer.host.c_str(), nullptr, &hints, &result) != 0 || !result) {
            throw std::runtime_error("netplay: cannot resolve " + peer.host);
        }
        peer.address = *reinterpret_cast<sockaddr_in*>(result->ai_addr);
        peer.address.sin_port = htons(peer.port);
        freeaddrinfo(result);
        allLoopback = allLoopback && (ntohl(peer.address.sin_addr.s_addr) >> 24) == 127;
    }
    // Every peer on this PC: listen on loopback only. Windows Firewall asks about programs that listen
    // on the network, and a test run is a new program path each time.
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(allLoopback ? INADDR_LOOPBACK : INADDR_ANY);
    local.sin_port = htons(g_netplayPort);
    if (bind(g_netplaySocket, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        NetplayCloseSocket();
        throw std::runtime_error("netplay: cannot bind UDP port " + std::to_string(g_netplayPort));
    }
    uint32_t humans = 0;
    for (uint32_t slot = 0; slot < g_netplayHumans; ++slot) humans += g_netplayHuman[slot] ? 1 : 0;
    RT_LOGF("netplay", "slot %u on UDP port %u: %u humans (racers 0-%u), %zu peer address(es), input delay %u race frames\n",
            g_netplaySlot, unsigned(g_netplayPort), humans, g_netplayHumans - 1, g_netplayPeers.size(), g_netplayDelay);
}

void NetplaySendTo(const void* data, int length) {
    for (const NetplayPeer& peer : g_netplayPeers) {
        sendto(g_netplaySocket, reinterpret_cast<const char*>(data), length, 0,
               reinterpret_cast<const sockaddr*>(&peer.address), sizeof(peer.address));
    }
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
    const NetplayHeader header{kNetplayMagic, kNetplayVersion, uint8_t(g_netplaySlot), uint16_t(count), newest};
    std::memcpy(buffer.data(), &header, sizeof(header));
    std::memcpy(buffer.data() + sizeof(header), states.data(), count * kNetplayStateBytes);
    NetplaySendTo(buffer.data(), int(sizeof(header) + count * kNetplayStateBytes));
}

void NetplayReceiveAll() {
    std::array<uint8_t, 2048> buffer{};
    for (;;) {
        sockaddr_in from{};
#ifdef _WIN32
        int fromLength = sizeof(from);
#else
        socklen_t fromLength = sizeof(from);
#endif
        const int received = int(recvfrom(g_netplaySocket, reinterpret_cast<char*>(buffer.data()), int(buffer.size()), 0,
                                          reinterpret_cast<sockaddr*>(&from), &fromLength));
        if (received <= 0) return;
        if (size_t(received) < sizeof(NetplayHeader)) continue;
        NetplayHeader header{};
        std::memcpy(&header, buffer.data(), sizeof(header));
        if (header.magic != kNetplayMagic || header.version != kNetplayVersion || header.slot >= g_netplayHumans ||
            !g_netplayHuman[header.slot] || header.slot == g_netplaySlot) {
            continue;
        }
        if (header.count == 0 && size_t(received) == sizeof(header)) {  // ready datagram
            g_netplayReady[header.slot] = true;
            continue;
        }
        if (header.count == 0 || header.count > kNetplaySendWindow ||
            size_t(received) != sizeof(header) + header.count * kNetplayStateBytes || header.newest + 1 < header.count) {
            continue;
        }
        g_netplayReady[header.slot] = true;
        const uint32_t first = header.newest + 1 - header.count;
        for (uint32_t i = 0; i < header.count; ++i) {
            NetplayState state{};
            std::memcpy(state.data(), buffer.data() + sizeof(header) + i * kNetplayStateBytes, kNetplayStateBytes);
            NetplayStore(header.slot, first + i, state);
        }
    }
}

void NetplayWaitReadable(int timeoutMs) {
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(g_netplaySocket, &readable);
    timeval timeout{0, timeoutMs * 1000};
    select(int(g_netplaySocket + 1), &readable, nullptr, nullptr, &timeout);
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

// Start barrier, at the first countdown frame: every client holds there until all humans are in
// the race scene, so no countdown runs while a client is still loading or compiling shaders. Peers
// already past it count as ready through their race datagrams.
void NetplayStartBarrier() {
    g_netplayBarrierPassed = true;
    RT_LOGF("netplay", "countdown reached; waiting for every human to load\n");
    const NetplayHeader ready{kNetplayMagic, kNetplayVersion, uint8_t(g_netplaySlot), 0, 0};
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        NetplayReceiveAll();
        // Announce before checking, so the last one to arrive still tells the waiting ones (and a
        // lost announcement is covered by the race datagrams, which count as ready too).
        NetplaySendTo(&ready, int(sizeof(ready)));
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
        if (now - lastSend > std::chrono::milliseconds(kNetplayResendMs)) {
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

void Netplay::Validate() {
    if (!g_netplayRequested) return;
    if (g_netplayPort == 0 || g_netplayPeers.empty()) {
        throw std::invalid_argument("netplay needs --netplay-port and at least one --netplay-peer");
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
