// mkw100 online lobby: see netplay_lobby.h.
//
// Wire: every datagram starts with Header (little-endian, as everything in MKW100's netplay).
//   Search  client -> lobby  SearchBody; repeated every 500 ms until a Group arrives
//   Group   lobby -> client  GroupBody; on every change and every second
//   Packet  both ways        a room packet; aid = where it goes (to the lobby) or where it came from
//   Leave   client -> lobby
//   Suspend client -> lobby  flags 1: the group takes no new members (its vote started), 0: again
//   Ping    client -> lobby  every second while in a group (a member quiet for kGone is dropped)
//   Refuse  lobby -> client  a different MKW100 build

#include "netplay_lobby.h"

#include "netplay_protocol.h"
#include "runtime_log.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace NetplayLobbyDetail {

using namespace NetplayWire;
using NetplayLobby::kMaxAids;
using NetplayLobby::kNoAid;
using Clock = std::chrono::steady_clock;

std::atomic<uint32_t> g_servedMembers{0};

constexpr uint32_t kLobbyMagic = 0x4C574B4Du;  // "MKWL"
constexpr uint8_t kLobbyVersion = 1;
constexpr auto kGone = std::chrono::seconds(10);
constexpr auto kGroupEvery = std::chrono::seconds(1);
constexpr auto kSearchEvery = std::chrono::milliseconds(500);
constexpr auto kPingEvery = std::chrono::seconds(1);
constexpr size_t kLobbyNameBytes = 16;

enum class LobbyKind : uint8_t { Search = 1, Group = 2, Packet = 3, Leave = 4, Suspend = 5, Ping = 6, Refuse = 7 };

struct LobbyHeader {
    uint32_t magic = kLobbyMagic;
    uint8_t version = kLobbyVersion;
    LobbyKind kind = LobbyKind::Ping;
    uint8_t aid = kNoAid;
    uint8_t flags = 0;
};
static_assert(sizeof(LobbyHeader) == 8);

struct SearchBody {
    uint64_t build = 0;
    uint8_t mode = 0;
    uint8_t players = 1;
    uint16_t roomPort = 0;
    uint8_t pad[4] = {};
    char name[kLobbyNameBytes] = {};
};
static_assert(sizeof(SearchBody) == 32);

struct GroupBody {
    uint32_t id = 0;
    uint8_t myAid = kNoAid;
    uint8_t hostAid = kNoAid;
    uint16_t aids = 0;
    uint8_t players[kMaxAids] = {};
    uint32_t hostAddress = 0;  // network byte order
    uint16_t hostRoomPort = 0;
    uint8_t pad[2] = {};
};
static_assert(sizeof(GroupBody) == 28);

template <class Body>
std::vector<uint8_t> Datagram(LobbyKind kind, uint8_t aid, uint8_t flags, const Body* body, size_t bodySize = sizeof(Body)) {
    LobbyHeader header;
    header.kind = kind;
    header.aid = aid;
    header.flags = flags;
    std::vector<uint8_t> out(sizeof(header) + (body ? bodySize : 0));
    std::memcpy(out.data(), &header, sizeof(header));
    if (body) std::memcpy(out.data() + sizeof(header), body, bodySize);
    return out;
}

bool ParseLobby(const uint8_t* data, int size, LobbyHeader& header) {
    if (size < int(sizeof(LobbyHeader))) return false;
    std::memcpy(&header, data, sizeof(header));
    return header.magic == kLobbyMagic && header.version == kLobbyVersion;
}

// ---- the lobby (its own thread) ----

struct Member {
    sockaddr_in address{};
    uint8_t players = 1;
    uint16_t roomPort = 0;
    std::string name;
    Clock::time_point heard{};
};
struct LobbyGroup {
    uint32_t id = 0;
    uint8_t mode = 0;
    bool suspended = false;
    uint8_t host = kNoAid;
    std::array<std::unique_ptr<Member>, kMaxAids> members;
    uint32_t Players() const {
        uint32_t total = 0;
        for (const auto& m : members) total += m ? m->players : 0;
        return total;
    }
    bool Empty() const {
        for (const auto& m : members) if (m) return false;
        return true;
    }
};

class Server {
public:
    bool Start(uint16_t port, uint64_t build) {
        socket_ = OpenUdp(INADDR_ANY, port);
        if (socket_ == kNoSocket) return false;
        build_ = build;
        std::thread([this] { Run(); }).detach();
        return true;
    }

private:
    void Run() {
        auto lastGroups = Clock::now();
        uint8_t buffer[kMaxDatagram + 64];
        for (;;) {
            WaitReadable(socket_, 100);
            sockaddr_in from{};
            for (int size; (size = Receive(socket_, buffer, sizeof(buffer), from)) > 0;) Handle(buffer, size, from);
            const auto now = Clock::now();
            if (now - lastGroups >= kGroupEvery) {
                lastGroups = now;
                DropQuiet(now);
                for (auto& [id, group] : groups_) SendGroup(group);
            }
        }
    }

    bool Find(const sockaddr_in& from, LobbyGroup*& group, uint8_t& aid) {
        for (auto& [id, g] : groups_) {
            for (uint8_t a = 0; a < kMaxAids; ++a) {
                if (g.members[a] && SameAddress(g.members[a]->address, from)) {
                    group = &g;
                    aid = a;
                    return true;
                }
            }
        }
        return false;
    }

    void Handle(const uint8_t* data, int size, const sockaddr_in& from) {
        LobbyHeader header;
        if (!ParseLobby(data, size, header)) return;
        const uint8_t* body = data + sizeof(header);
        const int bodySize = size - int(sizeof(header));
        LobbyGroup* group = nullptr;
        uint8_t aid = kNoAid;
        const bool known = Find(from, group, aid);
        if (known) group->members[aid]->heard = Clock::now();
        switch (header.kind) {
        case LobbyKind::Search: {
            if (known) {
                SendGroup(*group);
                return;
            }
            if (bodySize < int(sizeof(SearchBody))) return;
            SearchBody search;
            std::memcpy(&search, body, sizeof(search));
            if (search.build != build_) {
                const auto refuse = Datagram<SearchBody>(LobbyKind::Refuse, kNoAid, 0, nullptr);
                SendTo(socket_, refuse.data(), refuse.size(), from);
                RT_LOGF("netplay", "lobby: %s has a different MKW100 build; refused\n", Describe(from).c_str());
                return;
            }
            Join(from, search);
            return;
        }
        case LobbyKind::Packet: {
            if (!known || header.aid >= kMaxAids || !group->members[header.aid] || header.aid == aid) return;
            std::vector<uint8_t> out(data, data + size);
            reinterpret_cast<LobbyHeader*>(out.data())->aid = aid;
            SendTo(socket_, out.data(), out.size(), group->members[header.aid]->address);
            return;
        }
        case LobbyKind::Leave:
            if (known) Remove(*group, aid, "left");
            return;
        case LobbyKind::Suspend:
            // The host's only: a newcomer's stock pages asked too (wfc25-late) and closed the room.
            if (known && aid == group->host && group->suspended != (header.flags != 0)) {
                group->suspended = header.flags != 0;
                RT_LOGF("netplay", "lobby: group %u %s\n", group->id, group->suspended ? "takes no new players" : "is open again");
                SendGroup(*group);  // its members' pages follow it (a newcomer's search page goes on to the vote)
            }
            return;
        default:
            return;
        }
    }

    void Join(const sockaddr_in& from, const SearchBody& search) {
        LobbyGroup* target = nullptr;
        for (auto& [id, g] : groups_) {
            if (g.mode == search.mode && !g.suspended && g.Players() + search.players <= kMaxAids) {
                target = &g;
                break;
            }
        }
        if (!target) {
            const uint32_t id = nextId_++;
            target = &groups_[id];
            target->id = id;
            target->mode = search.mode;
        }
        uint8_t aid = 0;
        while (aid < kMaxAids && target->members[aid]) ++aid;
        if (aid >= kMaxAids) return;
        auto member = std::make_unique<Member>();
        member->address = from;
        member->players = search.players ? search.players : 1;
        member->roomPort = search.roomPort;
        member->name.assign(search.name, strnlen(search.name, kLobbyNameBytes));
        member->heard = Clock::now();
        target->members[aid] = std::move(member);
        ++g_servedMembers;
        if (target->host == kNoAid) target->host = aid;
        RT_LOGF("netplay", "lobby: %s (%s) joins group %u (%s) as aid %u; host aid %u\n", target->members[aid]->name.c_str(),
                Describe(from).c_str(), target->id, search.mode == uint8_t(NetplayLobby::Mode::Regional) ? "regional" : "worldwide",
                aid, target->host);
        SendGroup(*target);
    }

    void Remove(LobbyGroup& group, uint8_t aid, const char* why) {
        RT_LOGF("netplay", "lobby: aid %u %s group %u\n", aid, why, group.id);
        group.members[aid].reset();
        --g_servedMembers;
        if (group.host == aid) {
            group.host = kNoAid;
            for (uint8_t a = 0; a < kMaxAids; ++a) {
                if (group.members[a]) {
                    group.host = a;
                    break;
                }
            }
        }
        if (group.Empty()) {
            groups_.erase(group.id);
            return;
        }
        SendGroup(group);
    }

    void DropQuiet(Clock::time_point now) {
        std::vector<std::pair<uint32_t, uint8_t>> quiet;
        for (auto& [id, g] : groups_)
            for (uint8_t a = 0; a < kMaxAids; ++a)
                if (g.members[a] && now - g.members[a]->heard > kGone) quiet.emplace_back(id, a);
        for (auto [id, a] : quiet) {
            auto it = groups_.find(id);
            if (it != groups_.end() && it->second.members[a]) Remove(it->second, a, "timed out of");
        }
    }

    void SendGroup(const LobbyGroup& group) {
        GroupBody body;
        body.id = group.id;
        body.hostAid = group.host;
        if (group.host < kMaxAids && group.members[group.host]) {
            body.hostAddress = group.members[group.host]->address.sin_addr.s_addr;
            body.hostRoomPort = group.members[group.host]->roomPort;
        }
        for (uint8_t a = 0; a < kMaxAids; ++a) {
            if (group.members[a]) {
                body.aids |= uint16_t(1u << a);
                body.players[a] = group.members[a]->players;
            }
        }
        for (uint8_t a = 0; a < kMaxAids; ++a) {
            if (!group.members[a]) continue;
            body.myAid = a;
            const auto out = Datagram(LobbyKind::Group, kNoAid, group.suspended ? 1 : 0, &body);
            SendTo(socket_, out.data(), out.size(), group.members[a]->address);
        }
    }

    Socket socket_ = kNoSocket;
    uint64_t build_ = 0;
    uint32_t nextId_ = 1;
    std::map<uint32_t, LobbyGroup> groups_;
};

// ---- the client (the game thread) ----

struct ClientState {
    Socket socket = kNoSocket;
    sockaddr_in lobby{};
    bool active = false;
    bool suspended = false;       // this game asked for it
    bool groupSuspended = false;  // the lobby says the group takes no new members
    bool toldSuspend = false;     // this game sent Suspend (the host repeats it with its pings)
    SearchBody search;
    NetplayLobby::Group group;
    Clock::time_point lastSent{};
};
ClientState g_client;

void SendToLobby(const std::vector<uint8_t>& datagram) {
    if (g_client.socket != kNoSocket) SendTo(g_client.socket, datagram.data(), datagram.size(), g_client.lobby);
}

// The keepalive: a game whose thread waits (a lockstep race waiting for a human, up to 60 s; play-test
// ww-play-c) does not Poll, and the lobby drops a member quiet for kGone. While this game is in a
// group, a thread of its own pings when the game thread has not for two ping periods.
std::atomic<bool> g_keepAlive{false};
std::atomic<int64_t> g_lastPing{0};  // Clock ticks of the last Ping or Search sent

void KeepAliveThread() {
    const int64_t late = std::chrono::duration_cast<Clock::duration>(kPingEvery * 2).count();
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (!g_keepAlive.load()) continue;
        const int64_t now = Clock::now().time_since_epoch().count();
        if (now - g_lastPing.load() < late) continue;
        g_lastPing.store(now);
        SendToLobby(Datagram<SearchBody>(LobbyKind::Ping, kNoAid, 0, nullptr));
    }
}

}  // namespace NetplayLobbyDetail

namespace NetplayLobby {
using namespace NetplayLobbyDetail;

bool Serve(uint16_t port, uint64_t build) {
    static std::unique_ptr<Server> server;
    if (server) return true;
    auto created = std::make_unique<Server>();
    if (!created->Start(port, build)) {
        RT_LOGF("netplay", "lobby: port %u could not be bound\n", unsigned(port));
        return false;
    }
    server = std::move(created);
    RT_LOGF("netplay", "lobby: serving on UDP port %u\n", unsigned(port));
    return true;
}

void Search(const std::string& host, uint16_t port, Mode mode, uint8_t localPlayers, uint64_t build, const std::string& name,
            uint16_t roomPort) {
    Leave();
    static std::once_flag keepAlive;
    std::call_once(keepAlive, [] { std::thread(KeepAliveThread).detach(); });
    if (!Resolve(host, port, g_client.lobby)) {
        RT_LOGF("netplay", "lobby: %s could not be resolved\n", host.c_str());
        return;
    }
    if (g_client.socket == kNoSocket) g_client.socket = OpenUdp(INADDR_ANY, 0);
    if (g_client.socket == kNoSocket) return;
    g_client.search = SearchBody{};
    g_client.search.build = build;
    g_client.search.mode = uint8_t(mode);
    g_client.search.players = localPlayers ? localPlayers : 1;
    g_client.search.roomPort = roomPort;
    std::strncpy(g_client.search.name, name.c_str(), kLobbyNameBytes - 1);
    g_client.group = Group{};
    g_client.active = true;
    g_client.suspended = false;
    g_client.groupSuspended = false;
    g_client.toldSuspend = false;
    g_client.lastSent = Clock::time_point{};
    RT_LOGF("netplay", "lobby: searching (%s) at %s:%u\n", mode == Mode::Regional ? "regional" : "worldwide", host.c_str(),
            unsigned(port));
}

void Leave() {
    if (!g_client.active) return;
    const auto out = Datagram<SearchBody>(LobbyKind::Leave, kNoAid, 0, nullptr);
    for (int i = 0; i < 3; ++i) SendToLobby(out);
    g_keepAlive.store(false);
    g_client.active = false;
    g_client.group = Group{};
    RT_LOGF("netplay", "lobby: left\n");
}

void Suspend(bool suspended) {
    g_client.suspended = suspended;
    g_client.toldSuspend = true;
    if (g_client.active) SendToLobby(Datagram<SearchBody>(LobbyKind::Suspend, kNoAid, suspended ? 1 : 0, nullptr));
}

void Poll(std::vector<Packet>& received) {
    if (!g_client.active || g_client.socket == kNoSocket) return;
    const auto now = Clock::now();
    const bool inGroup = g_client.group.id != 0;
    if (now - g_client.lastSent >= (inGroup ? std::chrono::duration_cast<Clock::duration>(kPingEvery) : kSearchEvery)) {
        g_client.lastSent = now;
        g_lastPing.store(now.time_since_epoch().count());
        SendToLobby(inGroup ? Datagram<SearchBody>(LobbyKind::Ping, kNoAid, 0, nullptr)
                            : Datagram(LobbyKind::Search, kNoAid, 0, &g_client.search));
        // The host's Suspend again: a lost one would leave the room open or closed for good.
        if (inGroup && g_client.toldSuspend && g_client.group.myAid == g_client.group.hostAid) {
            SendToLobby(Datagram<SearchBody>(LobbyKind::Suspend, kNoAid, g_client.suspended ? 1 : 0, nullptr));
        }
    }
    uint8_t buffer[kMaxDatagram + 64];
    sockaddr_in from{};
    for (int size; (size = Receive(g_client.socket, buffer, sizeof(buffer), from)) > 0;) {
        LobbyHeader header;
        if (!ParseLobby(buffer, size, header) || !SameAddress(from, g_client.lobby)) continue;
        if (header.kind == LobbyKind::Group && size >= int(sizeof(header) + sizeof(GroupBody))) {
            GroupBody body;
            std::memcpy(&body, buffer + sizeof(header), sizeof(body));
            Group next;
            next.id = body.id;
            next.myAid = body.myAid;
            next.hostAid = body.hostAid;
            next.aids = body.aids;
            std::memcpy(next.players, body.players, sizeof(next.players));
            if (body.hostAddress) {
                in_addr address{};
                address.s_addr = body.hostAddress;
                char text[INET_ADDRSTRLEN] = {};
                inet_ntop(AF_INET, &address, text, sizeof(text));
                next.hostAddress = text;
            }
            next.hostRoomPort = body.hostRoomPort;
            if (next.id != g_client.group.id || next.aids != g_client.group.aids || next.hostAid != g_client.group.hostAid) {
                RT_LOGF("netplay", "lobby: group %u, aid %u, host aid %u, aids 0x%03X\n", next.id, next.myAid, next.hostAid,
                        unsigned(next.aids));
            }
            g_client.group = next;
            g_client.groupSuspended = header.flags != 0;
        } else if (header.kind == LobbyKind::Packet && header.aid < kMaxAids) {
            received.push_back(Packet{header.aid, std::vector<uint8_t>(buffer + sizeof(header), buffer + size)});
        } else if (header.kind == LobbyKind::Refuse) {
            RT_LOGF("netplay", "lobby: refused: this game's MKW100 build differs from the lobby's\n");
            g_client.active = false;
            g_client.group = Group{};
        }
    }
    g_keepAlive.store(g_client.active && g_client.group.id != 0);
}

uint32_t ServedMembers() { return g_servedMembers.load(); }

bool Active() { return g_client.active; }
const Group& Current() { return g_client.group; }
// The lobby's word, or this game's own Suspend while it is the host (the lobby takes no other's).
bool Suspended() {
    const bool host = g_client.group.id != 0 && g_client.group.myAid == g_client.group.hostAid;
    return g_client.groupSuspended || (g_client.suspended && host);
}

void Send(uint8_t aid, const void* data, uint32_t size) {
    if (!g_client.active || g_client.group.id == 0 || size > kMaxDatagram) return;
    LobbyHeader header;
    header.kind = LobbyKind::Packet;
    header.aid = aid;
    std::vector<uint8_t> out(sizeof(header) + size);
    std::memcpy(out.data(), &header, sizeof(header));
    std::memcpy(out.data() + sizeof(header), data, size);
    SendToLobby(out);
}

} // namespace NetplayLobby
