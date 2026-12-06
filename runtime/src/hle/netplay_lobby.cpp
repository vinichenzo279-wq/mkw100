// mkw100 online lobby: see netplay_lobby.h.
//
// Wire: every datagram starts with Header (little-endian, as everything in MKW100's netplay).
//   Search  client -> lobby  SearchBody; repeated every 500 ms until a Group arrives (flags: a test
//                            tool's fake member, any build, up to kMaxGroupPlayers players)
//   Group   lobby -> client  GroupBody, the receiver's own view (aids 0-11), the group's totals and
//                            its race room's port (at the lobby's address); on every change and every
//                            second
//   Packet  both ways        a room packet; aid = where it goes (to the lobby) or where it came from
//   Leave   client -> lobby
//   Suspend client -> lobby  flags 1: the group takes no new members (its vote started), 0: again
//   Ping    client -> lobby  every second while in a group (a member quiet for kGone is dropped)
//   Refuse  lobby -> client  (unused since version 3: games of another build or pack get groups of
//                            their own)

#include "netplay_lobby.h"

#include "netplay_protocol.h"
#include "netplay_relay.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace NetplayLobbyDetail {

using namespace NetplayWire;
using NetplayLobby::kMaxAids;
using NetplayLobby::kMaxGroupPlayers;
using NetplayLobby::kMaxMembers;
using NetplayLobby::kNoAid;
using Clock = std::chrono::steady_clock;

std::atomic<uint32_t> g_servedMembers{0};

constexpr uint32_t kLobbyMagic = 0x4C574B4Du;  // "MKWL"
constexpr uint8_t kLobbyVersion = 3;  // 2: views past 12 players, test tools; 3: the lobby runs the rooms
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
    uint64_t build = 0;  // the game's build (the relay's): groups hold one build each
    uint8_t mode = 0;
    uint8_t players = 1;
    uint16_t reserved = 0;  // version 2: the host's room port (the host ran the race room)
    uint8_t flags = 0;  // kSearchTool
    uint8_t pad[3] = {};
    char name[kLobbyNameBytes] = {};
    uint64_t pack = 0;  // hash of the pack's name (the relay's): groups hold one pack each
};
static_assert(sizeof(SearchBody) == 40);

struct GroupBody {
    uint32_t id = 0;
    uint8_t myAid = kNoAid;
    uint8_t hostAid = kNoAid;
    uint16_t aids = 0;
    uint8_t players[kMaxAids] = {};
    uint32_t hostAddress = 0;  // the race room's address, network byte order; 0: the lobby's own
    uint16_t hostRoomPort = 0;  // the race room's UDP port (0: none yet)
    uint8_t totalPlayers = 0;  // the whole group, past the view
    uint8_t totalMembers = 0;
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
//
// Past 12 players. The stock pages and RKNet know 12 aids and 12 players a room; a group here keeps
// up to kMaxGroupPlayers, and every game sees its own part of it, its view: itself, the host, then
// the group's earliest other members, as long as they fit in 12 players (MKW100_NETPLAY_LOBBY_VIEW
// on the lobby's game: fewer, for tests). A view numbers its members with aids of its own, which
// stay while the member stays in it (as DWC's aids do). A room packet goes from the sender's view
// to the receiver's (its aid there), and only to a receiver that sees the sender. A later member
// sees the earliest ones, who don't see it: the packets they send the host (the host: its first
// other member) are copied to every member that sees them but that they don't see, so its pages get
// the host's vote and the others' USER data. Its own packets reach only those that see it. Test
// tools' fake members (netplay_hub.py --lobby) count in the group but are in no view.

constexpr uint8_t kNoMember = 0xFF;
constexpr uint8_t kSearchTool = 1;  // SearchBody.flags: a test tool's fake member

struct Member {
    sockaddr_in address{};
    uint8_t players = 1;
    bool tool = false;
    std::string name;
    Clock::time_point heard{};
    std::array<uint8_t, kMaxAids> view{};  // this member's aids: aid -> member index (kNoMember: free)
    Member() { view.fill(kNoMember); }
    uint8_t AidOf(uint8_t member) const {
        for (uint8_t a = 0; a < kMaxAids; ++a)
            if (view[a] == member) return a;
        return kNoAid;
    }
};
struct LobbyGroup {
    uint32_t id = 0;
    uint8_t mode = 0;
    uint64_t build = 0, pack = 0;  // its games' (set by the first game; tools join any group)
    NetplayRelay::Room* room = nullptr;  // its race room, on roomPort of the lobby's own address
    uint16_t roomPort = 0;
    bool suspended = false;
    uint8_t host = kNoMember;  // member index: the earliest game (never a tool)
    std::vector<std::unique_ptr<Member>> members = std::vector<std::unique_ptr<Member>>(kMaxMembers);
    uint32_t Players() const {
        uint32_t total = 0;
        for (const auto& m : members) total += m ? m->players : 0;
        return total;
    }
    uint32_t Count() const {
        uint32_t count = 0;
        for (const auto& m : members) count += m ? 1 : 0;
        return count;
    }
    bool Empty() const { return Count() == 0; }
    bool HasGame() const {
        for (const auto& m : members)
            if (m && !m->tool) return true;
        return false;
    }
};

// The most players a view shows: 12, the stock pages' room.
uint32_t ViewPlayers() {
    static const uint32_t players = [] {
        const char* text = std::getenv("MKW100_NETPLAY_LOBBY_VIEW");
        const int value = text ? std::atoi(text) : 0;
        return value >= 1 && value <= int(kMaxAids) ? uint32_t(value) : kMaxAids;
    }();
    return players;
}

class Server {
public:
    bool Start(uint16_t port, uint16_t firstRoomPort, uint16_t roomPorts) {
        socket_ = OpenUdp(INADDR_ANY, port);
        if (socket_ == kNoSocket) return false;
        firstRoomPort_ = firstRoomPort;
        roomPorts_ = std::max<uint16_t>(roomPorts, 1);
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
                for (auto& [id, group] : groups_) {
                    ReplaceClosedRoom(group);
                    SendGroup(group);
                }
            }
        }
    }

    bool Find(const sockaddr_in& from, LobbyGroup*& group, uint8_t& member) {
        for (auto& [id, g] : groups_) {
            for (size_t i = 0; i < g.members.size(); ++i) {
                if (g.members[i] && SameAddress(g.members[i]->address, from)) {
                    group = &g;
                    member = uint8_t(i);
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
        uint8_t member = kNoMember;
        const bool known = Find(from, group, member);
        if (known) group->members[member]->heard = Clock::now();
        switch (header.kind) {
        case LobbyKind::Search: {
            if (known) {
                SendGroup(*group);
                return;
            }
            if (bodySize < int(sizeof(SearchBody))) return;
            SearchBody search;
            std::memcpy(&search, body, sizeof(search));
            const bool tool = (search.flags & kSearchTool) != 0;
            Join(from, search, tool);
            return;
        }
        case LobbyKind::Packet:
            if (known && !group->members[member]->tool) Forward(*group, member, header.aid, data, size);
            return;
        case LobbyKind::Leave:
            if (known) Remove(*group, member, "left");
            return;
        case LobbyKind::Suspend:
            // The host's only: a newcomer's stock pages asked too (wfc25-late) and closed the room.
            if (known && member == group->host && group->suspended != (header.flags != 0)) {
                group->suspended = header.flags != 0;
                RT_LOGF("netplay", "lobby: group %u %s\n", group->id, group->suspended ? "takes no new players" : "is open again");
                SendGroup(*group);  // its members' pages follow it (a newcomer's search page goes on to the vote)
            }
            return;
        default:
            return;
        }
    }

    // The member that a sender's packets are copied from, for the members it doesn't see: the host,
    // whom every view has (the host itself: its first other member).
    static uint8_t CopiedFrom(const LobbyGroup& g, uint8_t sender) {
        if (sender != g.host) return g.host;
        for (uint8_t a = 0; a < kMaxAids; ++a) {
            const uint8_t m = g.members[sender]->view[a];
            if (m != kNoMember && m != sender) return m;
        }
        return kNoMember;
    }

    void Forward(LobbyGroup& g, uint8_t from, uint8_t aid, const uint8_t* data, int size) {
        if (aid >= kMaxAids) return;
        const Member& sender = *g.members[from];
        const uint8_t to = sender.view[aid];
        if (to == kNoMember || to == from || !g.members[to]) return;
        std::vector<uint8_t> out(data, data + size);
        const auto deliver = [&](uint8_t receiver) {
            const Member& m = *g.members[receiver];
            const uint8_t seen = m.AidOf(from);
            if (seen == kNoAid) return;  // the receiver doesn't see the sender
            reinterpret_cast<LobbyHeader*>(out.data())->aid = seen;
            SendTo(socket_, out.data(), out.size(), m.address);
        };
        deliver(to);
        if (to != CopiedFrom(g, from)) return;
        for (size_t i = 0; i < g.members.size(); ++i) {
            const uint8_t other = uint8_t(i);
            if (other == from || other == to || !g.members[other] || g.members[other]->tool) continue;
            if (sender.AidOf(other) != kNoAid) continue;  // the sender sends it its own
            deliver(other);
        }
    }

    // Every game's view after the group changed (see above). Aids stay with their members; a member
    // that drops out of a view frees its aid, a new one takes the lowest free aid.
    static void UpdateViews(LobbyGroup& g) {
        const uint32_t limit = ViewPlayers();
        for (size_t i = 0; i < g.members.size(); ++i) {
            Member* viewer = g.members[i].get();
            if (!viewer || viewer->tool) continue;
            std::vector<bool> want(g.members.size(), false);
            uint32_t players = 0;
            const auto add = [&](size_t m) {
                if (m >= g.members.size() || !g.members[m] || g.members[m]->tool || want[m]) return;
                if (m != i && players + g.members[m]->players > limit) return;
                want[m] = true;
                players += g.members[m]->players;
            };
            add(i);
            add(g.host);
            for (size_t m = 0; m < g.members.size(); ++m) add(m);
            for (uint8_t a = 0; a < kMaxAids; ++a)
                if (viewer->view[a] != kNoMember && !want[viewer->view[a]]) viewer->view[a] = kNoMember;
            for (size_t m = 0; m < g.members.size(); ++m) {
                if (!want[m] || viewer->AidOf(uint8_t(m)) != kNoAid) continue;
                for (uint8_t a = 0; a < kMaxAids; ++a) {
                    if (viewer->view[a] == kNoMember) {
                        viewer->view[a] = uint8_t(m);
                        break;
                    }
                }
            }
        }
    }

    static uint8_t FirstGame(const LobbyGroup& g) {
        for (size_t i = 0; i < g.members.size(); ++i)
            if (g.members[i] && !g.members[i]->tool) return uint8_t(i);
        return kNoMember;
    }

    void Join(const sockaddr_in& from, const SearchBody& search, bool tool) {
        const uint32_t players = tool ? std::clamp<uint32_t>(search.players, 1, kMaxGroupPlayers)
                                      : std::clamp<uint32_t>(search.players, 1, 4);
        LobbyGroup* target = nullptr;
        for (auto& [id, g] : groups_) {
            const bool sameGame = tool || !g.HasGame() || (g.build == search.build && g.pack == search.pack);
            if (g.mode == search.mode && sameGame && !g.suspended && g.Players() + players <= kMaxGroupPlayers &&
                g.Count() < kMaxMembers) {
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
        uint8_t index = 0;
        while (index < kMaxMembers && target->members[index]) ++index;
        if (index >= kMaxMembers) return;
        auto member = std::make_unique<Member>();
        member->address = from;
        member->players = uint8_t(players);
        member->tool = tool;
        member->name.assign(search.name, strnlen(search.name, kLobbyNameBytes));
        member->heard = Clock::now();
        target->members[index] = std::move(member);
        ++g_servedMembers;
        if (target->host == kNoMember) target->host = FirstGame(*target);
        if (!tool && !target->room) {
            target->build = search.build;
            target->pack = search.pack;
            OpenRoom(*target);
        }
        UpdateViews(*target);
        RT_LOGF("netplay", "lobby: %s (%s) joins group %u (%s) as member %u%s, %u players in it; host member %u\n",
                target->members[index]->name.c_str(), Describe(from).c_str(), target->id,
                search.mode == uint8_t(NetplayLobby::Mode::Regional) ? "regional" : "worldwide", index,
                tool ? " (a test tool's fake players)" : "", target->Players(), target->host);
        SendGroup(*target);
    }

    void Remove(LobbyGroup& group, uint8_t member, const char* why) {
        RT_LOGF("netplay", "lobby: member %u %s group %u\n", member, why, group.id);
        group.members[member].reset();
        --g_servedMembers;
        if (group.host == member) group.host = FirstGame(group);
        if (group.Empty()) {
            CloseRoom(group);
            groups_.erase(group.id);
            return;
        }
        UpdateViews(group);
        SendGroup(group);
    }

    void DropQuiet(Clock::time_point now) {
        std::vector<std::pair<uint32_t, uint8_t>> quiet;
        for (auto& [id, g] : groups_)
            for (size_t i = 0; i < g.members.size(); ++i)
                if (g.members[i] && now - g.members[i]->heard > kGone) quiet.emplace_back(id, uint8_t(i));
        for (auto [id, m] : quiet) {
            auto it = groups_.find(id);
            if (it != groups_.end() && it->second.members[m]) Remove(it->second, m, "timed out of");
        }
    }

    // Each member's own view of the group (a tool's: none, only the host's room and the totals).
    void SendGroup(const LobbyGroup& group) {
        GroupBody base;
        base.id = group.id;
        base.hostRoomPort = group.roomPort;  // at the lobby's own address (hostAddress 0)
        base.totalPlayers = uint8_t(std::min<uint32_t>(group.Players(), 255));
        base.totalMembers = uint8_t(std::min<uint32_t>(group.Count(), 255));
        for (size_t i = 0; i < group.members.size(); ++i) {
            const Member* m = group.members[i].get();
            if (!m) continue;
            GroupBody body = base;
            if (!m->tool) {
                body.myAid = m->AidOf(uint8_t(i));
                body.hostAid = group.host != kNoMember ? m->AidOf(group.host) : kNoAid;
                for (uint8_t a = 0; a < kMaxAids; ++a) {
                    if (m->view[a] == kNoMember) continue;
                    body.aids |= uint16_t(1u << a);
                    body.players[a] = group.members[m->view[a]]->players;
                }
            }
            const auto out = Datagram(LobbyKind::Group, kNoAid, group.suspended ? 1 : 0, &body);
            SendTo(socket_, out.data(), out.size(), m->address);
        }
    }

    // ---- the race rooms ----
    //
    // Every group gets its race room here, a relay (netplay_relay.cpp) on a port of the lobby's own
    // address from firstRoomPort_ on: every game, the host's included, only sends to the lobby's PC
    // or server, so no player needs a reachable port. The host's game joins it for slot 0 and starts
    // the races; when it leaves, the relay closes the room for everyone, and the group gets a new room
    // (on the next port, so its games see it is a new one) for its next host.
    void OpenRoom(LobbyGroup& group) {
        for (uint16_t tried = 0; tried < roomPorts_; ++tried) {
            const uint16_t port = uint16_t(firstRoomPort_ + nextRoom_ % roomPorts_);
            nextRoom_ = uint16_t((nextRoom_ + 1) % roomPorts_);
            bool used = false;
            for (const auto& [id, g] : groups_) used = used || (g.room && g.roomPort == port);
            if (used) continue;
            NetplayRelay::Options options;
            options.bindHost = "0.0.0.0";
            options.port = port;
            options.delay = kRoomDelay;
            options.build = group.build;
            options.pack = group.pack;
            options.packName = "the room's";
            options.lobbyRoom = true;
            group.room = NetplayRelay::OpenRoom(options);
            if (!group.room) continue;  // the port is taken on this PC
            group.roomPort = port;
            RT_LOGF("netplay", "lobby: group %u's race room is on UDP port %u\n", group.id, unsigned(port));
            return;
        }
        RT_LOGF("netplay", "lobby: no free race room port (%u from %u) for group %u\n", unsigned(roomPorts_),
                unsigned(firstRoomPort_), group.id);
    }

    void CloseRoom(LobbyGroup& group) {
        if (!group.room) return;
        NetplayRelay::CloseRoom(group.room);
        group.room = nullptr;
        group.roomPort = 0;
    }

    void ReplaceClosedRoom(LobbyGroup& group) {
        if (group.room ? !NetplayRelay::RoomClosed(group.room) : !group.HasGame()) return;
        if (group.room) RT_LOGF("netplay", "lobby: group %u's race room closed (its host left)\n", group.id);
        CloseRoom(group);
        if (group.HasGame()) OpenRoom(group);
    }

    static constexpr uint32_t kRoomDelay = 4;  // Netplay::kWfcRoomDelay; the host's Start sets the race's
    Socket socket_ = kNoSocket;
    uint16_t firstRoomPort_ = 0, roomPorts_ = 1, nextRoom_ = 0;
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
    std::string lobbyHost;  // as this game was given it: the race rooms are there too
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

bool Serve(uint16_t port, uint16_t firstRoomPort, uint16_t roomPorts) {
    static std::unique_ptr<Server> server;
    if (server) return true;
    auto created = std::make_unique<Server>();
    if (!created->Start(port, firstRoomPort, roomPorts)) {
        RT_LOGF("netplay", "lobby: port %u could not be bound\n", unsigned(port));
        return false;
    }
    server = std::move(created);
    RT_LOGF("netplay", "lobby: serving on UDP port %u, race rooms on %u-%u\n", unsigned(port), unsigned(firstRoomPort),
            unsigned(firstRoomPort + std::max<uint16_t>(roomPorts, 1) - 1));
    return true;
}

void Search(const std::string& host, uint16_t port, Mode mode, uint8_t localPlayers, uint64_t build, uint64_t pack,
            const std::string& name) {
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
    g_client.search.pack = pack;
    g_client.lobbyHost = host;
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
            } else if (body.hostRoomPort) {
                next.hostAddress = g_client.lobbyHost;  // the lobby runs the room
            }
            next.hostRoomPort = body.hostRoomPort;
            next.totalPlayers = body.totalPlayers;
            next.totalMembers = body.totalMembers;
            if (next.id != g_client.group.id || next.aids != g_client.group.aids || next.hostAid != g_client.group.hostAid ||
                next.totalPlayers != g_client.group.totalPlayers) {
                RT_LOGF("netplay", "lobby: group %u, aid %u, host aid %u, aids 0x%03X; %u players in %u games\n", next.id,
                        next.myAid, next.hostAid, unsigned(next.aids), unsigned(next.totalPlayers), unsigned(next.totalMembers));
            }
            g_client.group = next;
            g_client.groupSuspended = header.flags != 0;
        } else if (header.kind == LobbyKind::Packet && header.aid < kMaxAids) {
            received.push_back(Packet{header.aid, std::vector<uint8_t>(buffer + sizeof(header), buffer + size)});
        } else if (header.kind == LobbyKind::Refuse) {
            RT_LOGF("netplay", "lobby: refused\n");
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
