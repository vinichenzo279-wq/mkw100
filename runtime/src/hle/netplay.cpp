// mkw100 netplay prototype: input lockstep over UDP. See netplay.h for the options and
// docs/mkw100/netplay.md for the design and its limits.
//
// Frames are race frames (Raceinfo +0x20) while the race runs (stage 2). At race frame F a client
// records its own pad for frame F + delay and sends its last kSendWindow frames to every peer, so
// a lost datagram is covered by the next one. Then it waits until every peer's pad for F is known.
// Every client applies the same pads at the same race frame, so the deterministic race stays the
// same on all of them. Frames before the first recorded one are neutral (connected, nothing held)
// on every client alike.
//
// Outside the race (loading, countdown, results) nothing is exchanged: remote slots read as a
// connected pad with nothing held. The countdown therefore has no start boost for anyone yet.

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

#include "memory.h"
#include "runtime_log.h"

#include <array>
#include <chrono>
#include <charconv>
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

constexpr uint32_t kNetplayRaceinfoGlobal = 0x809BD730;  // Raceinfo*
constexpr uint32_t kNetplayRaceinfoFrames = 0x20;        // u32 race frames
constexpr uint32_t kNetplayRaceinfoStage = 0x28;         // u32, 2 while the race runs
constexpr uint32_t kNetplayStageRace = 2;

constexpr uint32_t kNetplayMagic = 0x504E4B4Du;  // "MKNP" little-endian
constexpr uint8_t kNetplayVersion = 1;
constexpr uint32_t kNetplaySlots = 4;
constexpr uint32_t kNetplayRing = 512;     // frames of pads kept per slot
constexpr uint32_t kNetplaySendWindow = 16;  // frames per datagram
constexpr uint32_t kNetplayMaxDelay = 60;
constexpr int kNetplayResendMs = 8;
// The first race frame waits for the slowest client to finish loading.
constexpr int kNetplayFirstFrameTimeoutMs = 120000;
// A client can stall for seconds (shader compiles, a busy PC); in lockstep that is only a pause.
constexpr int kNetplayTimeoutMs = 60000;

struct NetplayPeer {
    uint32_t slot = 0;
    std::string host;
    uint16_t port = 0;
    sockaddr_in address{};
    bool dropped = false;
};

struct NetplayWirePad {
    uint16_t button;
    int8_t stickX, stickY, substickX, substickY;
    uint8_t triggerL, triggerR, analogA, analogB;
    int8_t err;
    uint8_t pad;
};
static_assert(sizeof(NetplayWirePad) == 12);

struct NetplayHeader {
    uint32_t magic;
    uint8_t version;
    uint8_t slot;
    uint16_t count;
    uint32_t newest;  // race frame of the last pad in the datagram
};
static_assert(sizeof(NetplayHeader) == 12);

struct NetplayRingEntry {
    uint32_t frame = UINT32_MAX;
    NetplayWirePad pad{};
};

bool g_netplayRequested = false;
uint32_t g_netplaySlot = 0;
uint16_t g_netplayPort = 0;
uint32_t g_netplayDelay = 3;
bool g_netplayOwnView = true;
std::vector<NetplayPeer> g_netplayPeers;

NetplaySocket g_netplaySocket = kNetplayNoSocket;
bool g_netplayStarted = false;
std::array<std::array<NetplayRingEntry, kNetplayRing>, kNetplaySlots> g_netplayPads{};
uint32_t g_netplayFirstFrame = UINT32_MAX;  // first race frame this client processed
uint32_t g_netplayLastFrame = UINT32_MAX;   // last race frame resolved
std::array<PADStatus, kNetplaySlots> g_netplayResolved{};
// Start barrier: a peer is ready once it reached the countdown (a ready datagram) or sent race input.
std::array<bool, kNetplaySlots> g_netplayReady{};
bool g_netplayBarrierPassed = false;
uint64_t g_netplayWaits = 0, g_netplayWaitUs = 0, g_netplayMaxWaitUs = 0, g_netplayFrames = 0;

NetplayWirePad NetplayNeutral() {
    NetplayWirePad pad{};
    pad.err = PAD_ERR_NONE;
    return pad;
}

NetplayWirePad NetplayToWire(const PADStatus& status) {
    NetplayWirePad pad{};
    pad.button = status.button;
    pad.stickX = status.stickX;
    pad.stickY = status.stickY;
    pad.substickX = status.substickX;
    pad.substickY = status.substickY;
    pad.triggerL = status.triggerL;
    pad.triggerR = status.triggerR;
    pad.analogA = status.analogA;
    pad.analogB = status.analogB;
    pad.err = status.err;
    return pad;
}

PADStatus NetplayFromWire(const NetplayWirePad& pad) {
    PADStatus status{};
    status.button = pad.button;
    status.stickX = pad.stickX;
    status.stickY = pad.stickY;
    status.substickX = pad.substickX;
    status.substickY = pad.substickY;
    status.triggerL = pad.triggerL;
    status.triggerR = pad.triggerR;
    status.analogA = pad.analogA;
    status.analogB = pad.analogB;
    status.err = pad.err;
    return status;
}

NetplayRingEntry& NetplayEntry(uint32_t slot, uint32_t frame) {
    return g_netplayPads[slot][frame % kNetplayRing];
}

bool NetplayHas(uint32_t slot, uint32_t frame) {
    return NetplayEntry(slot, frame).frame == frame;
}

void NetplayStore(uint32_t slot, uint32_t frame, const NetplayWirePad& pad) {
    NetplayRingEntry& entry = NetplayEntry(slot, frame);
    entry.frame = frame;
    entry.pad = pad;
}

uint32_t NetplayParseNumber(std::string_view text, uint32_t most, const char* option) {
    uint32_t value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size() || value > most) {
        throw std::invalid_argument(std::string(option) + " expects 0 to " + std::to_string(most));
    }
    return value;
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
    RT_LOGF("netplay", "slot %u on UDP port %u, %zu peer(s), input delay %u race frames\n", g_netplaySlot,
            unsigned(g_netplayPort), g_netplayPeers.size(), g_netplayDelay);
}

void NetplaySend(uint32_t newest) {
    std::array<uint8_t, sizeof(NetplayHeader) + kNetplaySendWindow * sizeof(NetplayWirePad)> buffer{};
    uint32_t count = 0;
    std::array<NetplayWirePad, kNetplaySendWindow> pads{};
    // Oldest first, up to kNetplaySendWindow frames, all of them recorded.
    const uint32_t oldest = newest + 1 >= kNetplaySendWindow ? newest + 1 - kNetplaySendWindow : 0;
    for (uint32_t frame = oldest; frame <= newest; ++frame) {
        if (!NetplayHas(g_netplaySlot, frame)) {
            count = 0;  // keep only the run of consecutive frames that ends at `newest`
            continue;
        }
        pads[count++] = NetplayEntry(g_netplaySlot, frame).pad;
    }
    if (count == 0) return;
    NetplayHeader header{kNetplayMagic, kNetplayVersion, uint8_t(g_netplaySlot), uint16_t(count), newest};
    std::memcpy(buffer.data(), &header, sizeof(header));
    std::memcpy(buffer.data() + sizeof(header), pads.data(), count * sizeof(NetplayWirePad));
    const int length = int(sizeof(header) + count * sizeof(NetplayWirePad));
    for (const NetplayPeer& peer : g_netplayPeers) {
        sendto(g_netplaySocket, reinterpret_cast<const char*>(buffer.data()), length, 0,
               reinterpret_cast<const sockaddr*>(&peer.address), sizeof(peer.address));
    }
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
        if (header.magic != kNetplayMagic || header.version != kNetplayVersion || header.slot >= kNetplaySlots ||
            header.slot == g_netplaySlot) {
            continue;
        }
        if (header.count == 0 && size_t(received) == sizeof(header)) {  // ready datagram
            g_netplayReady[header.slot] = true;
            continue;
        }
        if (header.count == 0 || header.count > kNetplaySendWindow ||
            size_t(received) != sizeof(header) + header.count * sizeof(NetplayWirePad) || header.newest + 1 < header.count) {
            continue;
        }
        g_netplayReady[header.slot] = true;
        const uint32_t first = header.newest + 1 - header.count;
        for (uint32_t i = 0; i < header.count; ++i) {
            NetplayWirePad pad{};
            std::memcpy(&pad, buffer.data() + sizeof(header) + i * sizeof(NetplayWirePad), sizeof(pad));
            NetplayStore(header.slot, first + i, pad);
        }
    }
}

void NetplayWaitReadable(int timeoutMs) {
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(g_netplaySocket, &readable);
    timeval timeout{0, timeoutMs * 1000};
    select(int(g_netplaySocket + 1), &readable, nullptr, nullptr, &timeout);
}

// Start barrier, at the first countdown frame: every client holds there until all of them are in
// the race scene, so nobody's countdown runs while another client is still loading or compiling
// shaders. Peers already past it count as ready through their race datagrams.
void NetplayStartBarrier() {
    g_netplayBarrierPassed = true;
    RT_LOGF("netplay", "countdown reached; waiting for every peer to load\n");
    const NetplayHeader ready{kNetplayMagic, kNetplayVersion, uint8_t(g_netplaySlot), 0, 0};
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        NetplayReceiveAll();
        bool all = true;
        for (const NetplayPeer& peer : g_netplayPeers) all = all && g_netplayReady[peer.slot];
        // Announce before checking, so the last peer to arrive still tells the waiting ones (and a
        // lost announcement is covered by our race datagrams, which count as ready too).
        for (const NetplayPeer& peer : g_netplayPeers) {
            sendto(g_netplaySocket, reinterpret_cast<const char*>(&ready), int(sizeof(ready)), 0,
                   reinterpret_cast<const sockaddr*>(&peer.address), sizeof(peer.address));
        }
        if (all) break;
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(kNetplayFirstFrameTimeoutMs)) {
            RT_LOGF("netplay", "a peer never reached the countdown; starting anyway\n");
            break;
        }
        NetplayWaitReadable(8);
    }
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    RT_LOGF("netplay", "every peer is ready after %lld ms; countdown starts\n", (long long)waited.count());
}

bool NetplayAllPeersHave(uint32_t frame) {
    for (const NetplayPeer& peer : g_netplayPeers) {
        if (!peer.dropped && !NetplayHas(peer.slot, frame)) return false;
    }
    return true;
}

void NetplayResolve(uint32_t frame) {
    if (g_netplayFirstFrame == UINT32_MAX) {
        g_netplayFirstFrame = frame;
        RT_LOGF("netplay", "race running at race frame %u; waiting for every peer\n", frame);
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
    NetplayReceiveAll();
    bool waited = false;
    auto lastNote = start;
    while (!NetplayAllPeersHave(frame)) {
        waited = true;
        const auto now = std::chrono::steady_clock::now();
        if (now - lastNote > std::chrono::seconds(5)) {
            lastNote = now;
            RT_LOGF("netplay", "race frame %u: still waiting for a peer (%lld s)\n", frame,
                    (long long)std::chrono::duration_cast<std::chrono::seconds>(now - start).count());
        }
        // Dropping a peer desyncs the race for good, so it is the last resort: read once more first,
        // in case this thread itself was the one held up (the datagrams are already queued).
        if (now - start > std::chrono::milliseconds(timeoutMs) && (NetplayReceiveAll(), !NetplayAllPeersHave(frame))) {
            for (NetplayPeer& peer : g_netplayPeers) {
                if (!peer.dropped && !NetplayHas(peer.slot, frame)) {
                    peer.dropped = true;
                    RT_LOGF("netplay", "peer slot %u (%s:%u) timed out at race frame %u; its racer gets no input from now on\n",
                            peer.slot, peer.host.c_str(), unsigned(peer.port), frame);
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

    for (uint32_t slot = 0; slot < kNetplaySlots; ++slot) {
        g_netplayResolved[slot] = NetplayFromWire(NetplayNeutral());
    }
    if (!NetplayHas(g_netplaySlot, frame)) {
        RT_LOGF("netplay", "own input for race frame %u was never recorded; using neutral\n", frame);
    } else {
        g_netplayResolved[g_netplaySlot] = NetplayFromWire(NetplayEntry(g_netplaySlot, frame).pad);
    }
    for (const NetplayPeer& peer : g_netplayPeers) {
        if (NetplayHas(peer.slot, frame)) {
            g_netplayResolved[peer.slot] = NetplayFromWire(NetplayEntry(peer.slot, frame).pad);
        }
    }
    if (g_netplayFrames % 600 == 0) {
        RT_LOGF("netplay", "race frame %u: %llu frames, waited on %llu, mean wait %.2f ms, max %.2f ms\n", frame,
                (unsigned long long)g_netplayFrames, (unsigned long long)g_netplayWaits,
                g_netplayWaits ? double(g_netplayWaitUs) / double(g_netplayWaits) / 1000.0 : 0.0,
                double(g_netplayMaxWaitUs) / 1000.0);
    }
    g_netplayLastFrame = frame;
}

bool NetplayGuestRam(uint32_t address) {
    return address >= 0x80000000u && address < 0x81800000u;
}

} // namespace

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
    if (arg == "--netplay-view=own" || arg == "--netplay-view=split") {
        g_netplayOwnView = arg.ends_with("own");
        return true;
    }
    if (arg.starts_with("--netplay-peer=")) {
        // S@HOST:PORT
        const std::string_view text = arg.substr(15);
        const size_t at = text.find('@');
        const size_t colon = text.rfind(':');
        if (at == std::string_view::npos || colon == std::string_view::npos || colon < at + 2) {
            throw std::invalid_argument("--netplay-peer expects SLOT@HOST:PORT");
        }
        NetplayPeer peer;
        peer.slot = NetplayParseNumber(text.substr(0, at), kNetplaySlots - 1, "--netplay-peer slot");
        peer.host = std::string(text.substr(at + 1, colon - at - 1));
        peer.port = uint16_t(NetplayParseNumber(text.substr(colon + 1), 65535, "--netplay-peer port"));
        g_netplayPeers.push_back(peer);
        g_netplayRequested = true;
        return true;
    }
    return false;
}

void Netplay::Validate() {
    if (!g_netplayRequested) return;
    if (g_netplayPort == 0 || g_netplayPeers.empty()) {
        throw std::invalid_argument("netplay needs --netplay-port and at least one --netplay-peer");
    }
    for (size_t i = 0; i < g_netplayPeers.size(); ++i) {
        if (g_netplayPeers[i].slot == g_netplaySlot) {
            throw std::invalid_argument("--netplay-peer: slot " + std::to_string(g_netplaySlot) + " is this client's own");
        }
        for (size_t j = 0; j < i; ++j) {
            if (g_netplayPeers[j].slot == g_netplayPeers[i].slot) {
                throw std::invalid_argument("--netplay-peer: two peers with slot " + std::to_string(g_netplayPeers[i].slot));
            }
        }
    }
}

bool Netplay::Active() {
    return g_netplayRequested;
}

bool Netplay::OwnView() {
    return g_netplayRequested && g_netplayOwnView;
}

uint32_t Netplay::LocalSlot() {
    return g_netplaySlot;
}

void Netplay::ExchangePads(PADStatus* statuses) {
    if (!g_netplayRequested) return;
    if (!g_netplayStarted) NetplayStart();
    PADStatus own = statuses[0];

    const uint32_t raceinfo = Memory::Read32(kNetplayRaceinfoGlobal);
    // No pausing in a netplay race, as online: a pause is an input, so it would pause every client,
    // and while paused the race frame stands still, so the frozen inputs could never unpause it.
    if (NetplayGuestRam(raceinfo)) own.button &= ~PAD_BUTTON_START;
    const bool racing = NetplayGuestRam(raceinfo) && Memory::Read32(raceinfo + kNetplayRaceinfoStage) == kNetplayStageRace;
    if (!g_netplayBarrierPassed && NetplayGuestRam(raceinfo) && Memory::Read32(raceinfo + kNetplayRaceinfoStage) >= 1) {
        NetplayStartBarrier();
    }
    if (!racing) {
        // Not synchronised: own input on own slot, the rest connected and idle. Keep answering
        // peers that are still finishing their race frames.
        for (uint32_t slot = 0; slot < kNetplaySlots; ++slot) {
            statuses[slot] = NetplayFromWire(NetplayNeutral());
        }
        statuses[g_netplaySlot] = own;
        if (g_netplayLastFrame != UINT32_MAX) {
            NetplayReceiveAll();
            NetplaySend(g_netplayLastFrame + g_netplayDelay);
        }
        return;
    }

    const uint32_t frame = Memory::Read32(raceinfo + kNetplayRaceinfoFrames);
    // Diagnostics: a race frame with no pad read, or a second read, breaks the lockstep unless every
    // client does the same. MKW100_NETPLAY_TRACE=1 logs every read in the race.
    static const bool trace = std::getenv("MKW100_NETPLAY_TRACE") != nullptr;
    static uint32_t readsThisFrame = 0;
    if (frame == g_netplayLastFrame) {
        ++readsThisFrame;
        if (readsThisFrame == 2) RT_LOGF("netplay", "race frame %u read more than once\n", frame);
    } else {
        if (g_netplayLastFrame != UINT32_MAX && frame != g_netplayLastFrame + 1) {
            RT_LOGF("netplay", "race frame jumped from %u to %u: frames without a pad read\n", g_netplayLastFrame, frame);
        }
        readsThisFrame = 1;
    }
    if (frame != g_netplayLastFrame) {
        // Own input for frame + delay, unless already recorded (a frame read twice).
        if (!NetplayHas(g_netplaySlot, frame + g_netplayDelay)) {
            NetplayWirePad pad = NetplayToWire(own);
            pad.err = PAD_ERR_NONE;  // a missing host pad must not pause the race on every client
            NetplayStore(g_netplaySlot, frame + g_netplayDelay, pad);
        }
        NetplayResolve(frame);
    }
    for (uint32_t slot = 0; slot < kNetplaySlots; ++slot) {
        statuses[slot] = g_netplayResolved[slot];
    }
    if (trace) {
        const auto threadId = std::hash<std::thread::id>{}(std::this_thread::get_id()) & 0xFFFF;
        std::fprintf(stderr, "[netplay-trace] f%u read %u thread %04zx p0 %04x %d %d p1 %04x %d %d\n", frame, readsThisFrame,
                     threadId, unsigned(statuses[0].button), int(statuses[0].stickX), int(statuses[0].stickY),
                     unsigned(statuses[1].button), int(statuses[1].stickX), int(statuses[1].stickY));
    }
}
