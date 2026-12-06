#pragma once

#include <cstdint>
#include <string>
#include <vector>

// mkw100 online lobby (docs/mkw100/netplay.md, "Plan: the game's own online menus", step 2): what
// Nintendo WFC's matchmaking and DWC's transport did for the game's own online pages.
//
// A game that searches (Worldwide or Regional) asks the lobby for a group; the lobby puts it in the
// open group of that kind (a new one when there is none or it is full). A group holds up to
// kMaxGroupPlayers; each game sees its own view of it, at most 12 players (the stock pages' room),
// with aids 0-11 of its own (netplay_lobby.cpp). Every member gets its view (its aids, the host's
// aid, the players at each console) and the group's totals whenever it changes and every second. The
// game's own room packets (RACE packets: USER, SELECT, RH1, ...) go aid to aid through the lobby,
// which is all the stock pages need: they show the found players, run the vote and choose the
// course themselves.
//
// The lobby also runs every group's race room (step 4's lockstep races): a relay
// (netplay_relay.cpp) on a UDP port of its own address, from a range of room ports. Every game, the
// host's included, sends only to the lobby's address, so no player needs a reachable port.
//
// The lobby runs in one game (MKW100_NETPLAY_LOBBY_SERVE=PORT, or the bot of a play-test) on its own
// thread, or alone on a server (runtime/netplay-server). Games find it at MKW100_NETPLAY_LOBBY=HOST:PORT
// (127.0.0.1:7200). Games of another build or pack get groups of their own.
namespace NetplayLobby {

constexpr uint16_t kDefaultPort = 7200;
constexpr uint32_t kMaxAids = 12;           // a game's view: the stock pages' 12 aids (and 12 players)
constexpr uint32_t kMaxGroupPlayers = 24;   // a Worldwide group: Netplay::kWorldwideRacers
constexpr uint32_t kMaxMembers = 100;       // games (and test tools) in a group
constexpr uint8_t kNoAid = 0xFF;

// The controller's room type: 1 VS worldwide, 2 VS regional, 3 battle worldwide, 4 battle regional.
enum class Mode : uint8_t { Worldwide = 1, Regional = 2, BattleWorldwide = 3, BattleRegional = 4 };

constexpr uint16_t kDefaultRoomPort = 7110;  // the first race room port
constexpr uint16_t kDefaultRoomPorts = 16;     // race room ports from there (a room a group)

// Server: binds 0.0.0.0:port and starts the lobby thread; the groups' race rooms take ports
// firstRoomPort to firstRoomPort + roomPorts - 1. False when the port can't be bound.
bool Serve(uint16_t port, uint16_t firstRoomPort = kDefaultRoomPort, uint16_t roomPorts = kDefaultRoomPorts);
// The games in the served lobby's groups (0 when this game serves none). Any thread.
uint32_t ServedMembers();

// Client (the game thread only).
struct Group {
    uint32_t id = 0;         // 0: not in a group (yet)
    uint8_t myAid = kNoAid;
    uint8_t hostAid = kNoAid;
    uint16_t aids = 0;       // bit per aid in the group, this game's included
    uint8_t players[kMaxAids] = {};  // players at each aid's console
    std::string hostAddress;  // the race room's address: the lobby's, as this game was given it
    uint16_t hostRoomPort = 0;  // the race room's UDP port (0: none yet)
    uint8_t totalPlayers = 0;   // the whole group's players, past this game's view
    uint8_t totalMembers = 0;   // the whole group's games (and test tools' fake members)
};
struct Packet {
    uint8_t aid;  // the sender
    std::vector<uint8_t> bytes;
};
// Starts asking the lobby at host:port for a group of this mode (repeats until it answers).
// build and pack: the relay's hashes of this game's exe and pack name (groups hold one of each).
void Search(const std::string& host, uint16_t port, Mode mode, uint8_t localPlayers, uint64_t build, uint64_t pack,
            const std::string& name);
// Leaves the group (and the search).
void Leave();
// No new members for the group (the host's vote started), or again.
void Suspend(bool suspended);
// Once per frame: reads the lobby's datagrams, keeps the group up to date and queues packets.
void Poll(std::vector<Packet>& received);
bool Active();               // searching or in a group
const Group& Current();
bool Suspended();
// A room packet to the game at aid (through the lobby).
void Send(uint8_t aid, const void* data, uint32_t size);

} // namespace NetplayLobby
