// The game's own online pages (the main menu's Nintendo WFC button, section 0x55) on MKW100's own
// netplay instead of Nintendo WFC. The stock pages only talk to RKNet::Controller (0x809C20D8); DWC
// and GameSpy sit under it, and nothing of them can run here (docs/mkw100/online-research.md). So the
// pages stay and the controller's network side is replaced, step by step (docs/mkw100/netplay.md,
// "Plan: the game's own online menus").
//
// Step 1, the login: Pages::WFCConnect calls RKNet::Controller::Init, which starts MainNetworkLoop on
// the controller's task thread, and waits until CanExchangeFriendData (connection state idle or room).
// The stock MainLoop logs in through DWC (ConnectToWFC); here it reports the login at once. Leaving
// the online pages (ScheduleShutdown) logs out at once too.
//
// Off unless MKW100_NETPLAY_WFC=1: until the online pages reach a room, the Nintendo WFC button keeps
// opening the online panel (netplay_panel.cpp).

#include "netplay.h"
#include "netplay_lobby.h"
#include "netplay_protocol.h"

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" void OS__GetTime_HLE(CpuContext* ctx);  // os_time.cpp

namespace NetplayWfcImpl {

constexpr uint32_t kController = 0x809C20D8;       // RKNet::Controller*
constexpr uint32_t kControllerState = 0x28;        // ConnectionState
constexpr uint32_t kControllerShutdown = 0x2755;   // bool: shut down on the next main loop
constexpr uint32_t kControllerVr = 0x2764, kControllerBr = 0x2768;
constexpr uint32_t kStateShutdown = 0, kStateIdle = 5;
constexpr uint32_t kSectionMgr = 0x809C1E38;       // SectionMgr*: the current section at +0
constexpr uint32_t kSectionActivePages = 0x354, kSectionLayerCount = 0x37C;  // Section
constexpr uint32_t kPageId = 0x4;                  // Page
constexpr uint32_t kSectionWifi = 0x55;            // SECTION_P1_WIFI
constexpr uint32_t kSaveManager = 0x809BD748;      // RKSYS::Mgr* (SaveDataManager)
constexpr uint32_t kSaveManagerBusy = 0x25000;     // bool: a load or save runs
constexpr uint32_t kSectionParams = 0x98;          // SectionMgr: SectionParams*
constexpr uint32_t kLocalPlayerMiis = 0x238;       // SectionParams: MiiGroup localPlayerMiis
constexpr uint32_t kMiiGroupMiis = 0x4;            // MiiGroup: Mii** (one per slot, 0 when empty)
constexpr uint32_t kPageDataStatement = 0x85;      // PAGE_WFC_DATA_STATEMENT
constexpr uint32_t kDataStatementNext = 0x578;     // WFCDataStatement: PushButton nextButton
constexpr uint32_t kPageAllowData = 0x86;          // PAGE_WFC_DATA_ALLOW
constexpr uint32_t kAllowDataNext = 0x58C;         // WFCAllowData: PushButton nextButton
constexpr uint32_t kButtonId = 0x240;              // PushButton: s32 id
constexpr uint32_t kPageWfcMain = 0x8B;            // PAGE_WFC_MAIN (Worldwide / Regional / Friends)
constexpr uint32_t kWfcMainWorldwide = 0x230;      // WFCMainMenu: PushButton worldwideButton
constexpr uint32_t kPageWfcModeSelect = 0x8C;      // PAGE_WFC_MODE_SELECT (VS / Battle)
constexpr uint32_t kWfcModeVs = 0x208;             // WFCModeSelect: PushButton vsButton

// RKNet::Controller, the room side (the stock MainLoop's room branch, mirrored by the room pump).
constexpr uint32_t kControllerRoomType = 0xE8;     // 1 VS worldwide, 2 VS regional, 3/4 battle, 5+ friends
constexpr uint32_t kControllerAction = 0xEC;       // 1 leave the room, 2 suspend matching, 3 resume
constexpr uint32_t kControllerSubs = 0x38, kSubSize = 0x58;
constexpr uint32_t kControllerCurrentSub = 0x291C;
constexpr uint32_t kControllerLastSendAid = 0x360;  // u8, 0xFF when the search starts
constexpr uint32_t kStateRoom = 6;
// ControllerSub
constexpr uint32_t kSubConnectionCount = 0x8, kSubPlayerCount = 0xC, kSubAvailableAids = 0x10;
constexpr uint32_t kSubDirectAids = 0x14, kSubGroupId = 0x18, kSubLocalPlayers = 0x20, kSubLocalAid = 0x21;
constexpr uint32_t kSubHostAid = 0x22, kSubUserData = 0x23, kSubSuspended = 0x53;
constexpr uint32_t kUserHandler = 0x809C2108, kRh1Handler = 0x809C2118, kAidMask = 0x809C1F50;
constexpr uint32_t kSelectHandler = 0x809C2100;    // RKNet::SELECTHandler*
constexpr uint32_t kSelectOwnCharacter = 28, kSelectOwnVehicle = 29;  // its send packet: local player 0's racer
constexpr uint32_t kSelectCourse = 60;             // s8: the vote's course, -1 until it is decided
constexpr uint32_t kSectionWfcVote = 0x58;

bool GuestRam(uint32_t address) {
    return (address >= 0x80000000u && address < 0x81800000u) || (address >= 0x90000000u && address < 0x98000000u);
}

bool Flag(const char* name) {
    const char* value = std::getenv(name);
    return value && value[0] && value[0] != '0';
}

uint32_t Controller() {
    const uint32_t controller = Memory::Read32(kController);
    return GuestRam(controller) ? controller : 0;
}

// The current section's id and its top page's id (0xFFFFFFFF: none).
void Where(uint32_t& section, uint32_t& page) {
    section = page = 0xFFFFFFFFu;
    const uint32_t mgr = Memory::Read32(kSectionMgr);
    if (!GuestRam(mgr)) return;
    const uint32_t current = Memory::Read32(mgr);
    if (!GuestRam(current)) return;
    section = Memory::Read32(current);
    const uint32_t layers = Memory::Read32(current + kSectionLayerCount);
    if (layers == 0 || layers > 11) return;
    const uint32_t top = Memory::Read32(current + kSectionActivePages + (layers - 1) * 4);
    if (GuestRam(top)) page = Memory::Read32(top + kPageId);
}

// MKW100_NETPLAY_WFC_TEST=1 (tests): once the main menu has settled, go to the online pages as the
// Nintendo WFC button does.
// The section's top page (0 when none).
uint32_t TopPage() {
    const uint32_t mgr = Memory::Read32(kSectionMgr);
    const uint32_t current = GuestRam(mgr) ? Memory::Read32(mgr) : 0;
    if (!GuestRam(current)) return 0;
    const uint32_t layers = Memory::Read32(current + kSectionLayerCount);
    if (layers == 0 || layers > 11) return 0;
    const uint32_t top = Memory::Read32(current + kSectionActivePages + (layers - 1) * 4);
    return GuestRam(top) ? top : 0;
}

// The test presses Next on the first-time pages (the data statement, twice, then "allow sending
// data"), as a player does once.
void TestPressDataStatement(CpuContext* ctx) {
    static uint32_t shown = 0;
    const uint32_t page = TopPage();
    const uint32_t id = page ? Memory::Read32(page + kPageId) : 0;
    if (id != kPageDataStatement && id != kPageAllowData) {
        shown = 0;
        return;
    }
    if (++shown % 120 != 0) return;
    const uint32_t button = page + (id == kPageDataStatement ? kDataStatementNext : kAllowDataNext);
    RT_LOGF("netplay", "wfc test: page 0x%02X's Next button (id %d) is pressed\n", id, int(Memory::Read32(button + kButtonId)));
    const CpuContext saved = *ctx;
    ctx->gpr[3] = page;
    ctx->gpr[4] = button;
    ctx->gpr[5] = 0;
    if (id == kPageDataStatement)
        MKW_GUEST_NEXT(80648404)(ctx);  // Pages::WFCDataStatement::OnButtonClick(page, button, hudSlot)
    else
        MKW_GUEST_NEXT(80648AFC)(ctx);  // Pages::WFCAllowData::OnButtonClick(page, button, hudSlot)
    *ctx = saved;
}

void ServeLobbyOnce();

void TestFrame(CpuContext* ctx, uint32_t section) {
    static const bool test = Flag("MKW100_NETPLAY_WFC_TEST");
    static uint32_t settled = 0;
    static bool sent = false;
    if (test && sent) TestPressDataStatement(ctx);
    if (!test || sent) return;
    const uint32_t mgr = Memory::Read32(kSectionMgr);
    if (!GuestRam(mgr) || section < 0x3F || section > 0x43 || Memory::Read32(mgr + 0x30) != 0) {
        settled = 0;
        return;
    }
    if (++settled < 300) return;
    // MKW100_NETPLAY_WFC_TEST_WAIT=1 (the play-test's bot, which serves the lobby): go online only
    // once a player searches, so the player's game hosts the room and the bot joins it.
    static const bool wait = Flag("MKW100_NETPLAY_WFC_TEST_WAIT");
    if (wait && NetplayLobby::ServedMembers() == 0) {
        ServeLobbyOnce();
        if (settled % 600 == 300) RT_LOGF("netplay", "wfc test: waiting for a player to search\n");
        return;
    }
    sent = true;
    RT_LOGF("netplay", "wfc test: the main menu goes to the online pages (section 0x55)\n");
    const CpuContext saved = *ctx;
    // The license page puts the license's Mii in SectionParams::localPlayerMiis; --boot-menu skips
    // that page. The online section's driver models need that Mii (without one, the Mii head's
    // model callback writes over OS memory at 0x800000D4): a default Mii stands in.
    const uint32_t params = Memory::Read32(mgr + kSectionParams);
    const uint32_t miis = GuestRam(params) ? Memory::Read32(params + kLocalPlayerMiis + kMiiGroupMiis) : 0;
    if (GuestRam(miis) && !GuestRam(Memory::Read32(miis))) {
        RT_LOGF("netplay", "wfc test: no license Mii (the license page was skipped); a default Mii stands in\n");
        ctx->gpr[3] = params + kLocalPlayerMiis;
        ctx->gpr[4] = 0;
        ctx->gpr[5] = 0;
        MKW_GUEST_NEXT(805FA748)(ctx);  // MiiGroup::LoadDefaultMii(group, idx, 0)
    }
    // SetNextSection and RequestSceneChange, as a page's button does (BootRace::StartMenuRace).
    ctx->gpr[3] = mgr;
    ctx->gpr[4] = kSectionWifi;
    ctx->gpr[5] = 0;
    MKW_GUEST_NEXT(80635A3C)(ctx);
    ctx->gpr[3] = mgr;
    ctx->gpr[4] = 0;
    ctx->gpr[5] = 0xFF;
    MKW_GUEST_NEXT(80635AC8)(ctx);
    *ctx = saved;
}

// The test, in the online pages: Worldwide on the WFC main page, then VS on the mode page (each
// once, a second after the page shows).
void TestPressWorldwide(CpuContext* ctx) {
    static uint32_t shownPage = 0, frames = 0;
    static bool pressedMain = false, pressedMode = false;
    const uint32_t page = TopPage();
    const uint32_t id = page ? Memory::Read32(page + kPageId) : 0;
    if (id != shownPage) {
        shownPage = id;
        frames = 0;
    }
    if (++frames != 60) return;
    const CpuContext saved = *ctx;
    if (id == kPageWfcMain && !pressedMain) {
        pressedMain = true;
        RT_LOGF("netplay", "wfc test: Worldwide is pressed\n");
        ctx->gpr[3] = page;
        ctx->gpr[4] = page + kWfcMainWorldwide;
        ctx->gpr[5] = 0;
        MKW_GUEST_NEXT(8064BCE8)(ctx);  // Pages::WFCMainMenu::OnWorldwideButtonClick(page, button, hudSlot)
    } else if (id == kPageWfcModeSelect && !pressedMode) {
        pressedMode = true;
        RT_LOGF("netplay", "wfc test: VS is pressed\n");
        ctx->gpr[3] = page;
        ctx->gpr[4] = page + kWfcModeVs;
        ctx->gpr[5] = 0;
        MKW_GUEST_NEXT(8064C610)(ctx);  // Pages::WFCModeSelect::OnModeButtonClick(page, button, hudSlot)
    }
    *ctx = saved;
}

// ---- the room pump ----
//
// The stock MainLoop (the network task) ran the room on DWC: in state 5 with a room type set it
// started the matching (ConnectToAnybodyAsync) and went to state 6; in state 6 it handled the
// controller's action (leave, suspend, resume), refreshed the current ControllerSub from DWC
// (UpdateSubsAndVR), and sent the RACE packets (CombineSplitSendPackets, TrySendNextRACEPacket,
// DWC_SendUnreliable) and the USER packet. Here the lobby (netplay_lobby.cpp) stands for DWC and the
// same steps run once per frame on the game thread (the network task ended at the login).

uint32_t g_recvBuffer = 0;  // a guest buffer for received packets (ProcessRACEPacket copies them)
constexpr uint32_t kRecvBufferBytes = 0x800;
uint16_t g_lastAids = 0;
uint32_t g_lastGroup = 0;
bool g_openForNewcomers = false;  // the host reopened the lobby's room during a race (RaceRoomFrame)

std::string LobbyHost(uint16_t& port) {
    std::string host = "127.0.0.1";
    port = NetplayLobby::kDefaultPort;
    const char* text = std::getenv("MKW100_NETPLAY_LOBBY");
    if (text && text[0]) NetplayWire::ParseHostPort(text, host, port);
    return host;
}

// The first of the race room ports of a lobby this game serves (MKW100_NETPLAY_ROOM_PORT).
uint16_t RoomPort() {
    const char* text = std::getenv("MKW100_NETPLAY_ROOM_PORT");
    const int port = text ? std::atoi(text) : 0;
    return uint16_t(port > 0 && port < 65536 ? port : NetplayLobby::kDefaultRoomPort);
}

void ServeLobbyOnce() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    const char* text = std::getenv("MKW100_NETPLAY_LOBBY_SERVE");
    if (!text || !text[0]) return;
    const int port = std::atoi(text);
    NetplayLobby::Serve(uint16_t(port > 0 && port < 65536 ? port : NetplayLobby::kDefaultPort), RoomPort());
}

uint32_t CurrentSub(uint32_t controller) {
    const uint32_t index = Memory::Read32(controller + kControllerCurrentSub);
    return controller + kControllerSubs + (index & 1) * kSubSize;
}

// A member left the group: what the stock ConnectionClosedCallback does for its aid.
void PlayerLeft(CpuContext* ctx, uint32_t controller, uint8_t aid) {
    RT_LOGF("netplay", "wfc: aid %u left the room\n", aid);
    ctx->gpr[3] = controller;
    ctx->gpr[4] = aid;
    MKW_GUEST_NEXT(80658990)(ctx);  // RKNet::Controller::ProcessPlayerDisconnect(controller, aid)
    ctx->gpr[3] = Memory::Read32(kUserHandler);
    ctx->gpr[4] = aid;
    if (GuestRam(ctx->gpr[3])) MKW_GUEST_NEXT(80662B00)(ctx);  // RKNet::USERHandler::ProcessPlayerDisconnect
    ctx->gpr[3] = Memory::Read32(kRh1Handler);
    ctx->gpr[4] = aid;
    if (GuestRam(ctx->gpr[3])) MKW_GUEST_NEXT(8066410C)(ctx);  // RKNet::RH1Handler::Reset(handler, aid)
    const uint32_t mask = Memory::Read32(kAidMask);
    if (GuestRam(mask)) Memory::Write32(mask + 4, Memory::Read32(mask + 4) & ~(1u << aid));
}

// UpdateSubsAndVR, from the lobby's group.
void UpdateSub(uint32_t controller) {
    const uint32_t sub = CurrentSub(controller);
    const NetplayLobby::Group& group = NetplayLobby::Current();
    Memory::Write8(sub + kSubSuspended, NetplayLobby::Suspended() ? 1 : 0);
    if (group.id == 0 || group.aids == 0) {
        Memory::Write32(sub + kSubConnectionCount, 0);
        Memory::Write32(sub + kSubPlayerCount, 0);
        Memory::Write32(sub + kSubAvailableAids, 0);
        Memory::Write32(sub + kSubDirectAids, 0);
        Memory::Write32(sub + kSubGroupId, 0);
        Memory::Write8(sub + kSubLocalAid, NetplayLobby::kNoAid);
        Memory::Write8(sub + kSubHostAid, NetplayLobby::kNoAid);
        for (uint32_t i = 0; i < NetplayLobby::kMaxAids * 4; ++i) Memory::Write8(sub + kSubUserData + i, 0);
        return;
    }
    uint32_t connections = 0, players = 0;
    for (uint32_t aid = 0; aid < NetplayLobby::kMaxAids; ++aid) {
        const bool here = (group.aids >> aid) & 1;
        uint8_t atConsole = 0;
        if (here) {
            ++connections;
            atConsole = aid == group.myAid ? Memory::Read8(sub + kSubLocalPlayers) : group.players[aid];
            players += atConsole;
        }
        Memory::Write8(sub + kSubUserData + aid * 4, atConsole);
        for (uint32_t i = 1; i < 4; ++i) Memory::Write8(sub + kSubUserData + aid * 4 + i, 0);
    }
    Memory::Write32(sub + kSubConnectionCount, connections);
    Memory::Write32(sub + kSubPlayerCount, players);
    Memory::Write32(sub + kSubAvailableAids, group.aids);
    Memory::Write32(sub + kSubDirectAids, group.aids & ~(1u << group.myAid));
    Memory::Write32(sub + kSubGroupId, group.id);
    Memory::Write8(sub + kSubLocalAid, group.myAid);
    Memory::Write8(sub + kSubHostAid, group.hostAid);
}

void RoomPump(CpuContext* ctx) {
    const uint32_t controller = Controller();
    if (!controller) return;
    const uint32_t state = Memory::Read32(controller + kControllerState);
    const uint32_t roomType = Memory::Read32(controller + kControllerRoomType);
    const CpuContext saved = *ctx;
    if (state == kStateIdle && roomType >= 1 && roomType <= 4) {
        // ConnectToAnybodyAsync: the lobby's search.
        Memory::Write8(controller + kControllerLastSendAid, 0xFF);
        // The search's start time (the sub's first 8 bytes): RH1Handler::Update has the host close
        // the room (action 2, suspend matching) 40 s after it, or at 6 players.
        OS__GetTime_HLE(ctx);  // OSGetTime -> r3:r4
        const uint32_t sub = CurrentSub(controller);
        Memory::Write32(sub + 0, ctx->gpr[3]);
        Memory::Write32(sub + 4, ctx->gpr[4]);
        *ctx = saved;
        uint16_t port = 0;
        const std::string host = LobbyHost(port);
        const uint8_t localPlayers = Memory::Read8(CurrentSub(controller) + kSubLocalPlayers);
        NetplayLobby::Search(host, port, NetplayLobby::Mode(roomType),  // VS and battle groups apart
                             localPlayers, Netplay::BuildHash(), Netplay::PackHash(), Netplay::PlayerName());
        g_lastAids = 0;
        g_lastGroup = 0;
        Memory::Write32(controller + kControllerState, kStateRoom);
        RT_LOGF("netplay", "wfc: room type %u: searching through the lobby\n", roomType);
        return;
    }
    if (state == kStateShutdown && NetplayLobby::Active()) {
        // The game logged out (a results page's Quit after a room race): out of the lobby's room too.
        RT_LOGF("netplay", "wfc: logged out; leaving the lobby's room\n");
        NetplayLobby::Leave();
        return;
    }
    if (state != kStateRoom || !NetplayLobby::Active()) return;
    switch (Memory::Read32(controller + kControllerAction)) {
    case 1:  // leave the room
        NetplayLobby::Leave();
        Memory::Write8(controller + 0x25E9, 2);
        Memory::Write8(controller + 0x25EA, 0);
        Memory::Write8(controller + 0x25EB, 0);
        Memory::Write8(controller + 0x25E8, 0xFF);
        ctx->gpr[3] = controller;
        MKW_GUEST_NEXT(80658D3C)(ctx);  // RKNet::Controller::InitSubs
        Memory::Write32(controller + kControllerState, kStateIdle);
        Memory::Write32(controller + kControllerRoomType, 0);
        Memory::Write32(controller + kControllerAction, 0);
        *ctx = saved;
        RT_LOGF("netplay", "wfc: left the room\n");
        return;
    case 2:
        // The stock host closes the room 40 s after its search; while a room race runs it stays open
        // for newcomers (RaceRoomFrame), who join at the next vote.
        if (!g_openForNewcomers) NetplayLobby::Suspend(true);
        Memory::Write32(controller + kControllerAction, 0);
        break;
    case 3:
        NetplayLobby::Suspend(false);
        Memory::Write32(controller + kControllerAction, 0);
        break;
    default:
        break;
    }
    static std::vector<NetplayLobby::Packet> received;
    received.clear();
    NetplayLobby::Poll(received);
    const NetplayLobby::Group& group = NetplayLobby::Current();
    if (group.id != g_lastGroup || group.aids != g_lastAids) {
        if (group.id == g_lastGroup) {
            for (uint8_t aid = 0; aid < NetplayLobby::kMaxAids; ++aid)
                if (((g_lastAids >> aid) & 1) && !((group.aids >> aid) & 1)) PlayerLeft(ctx, controller, aid);
        }
        RT_LOGF("netplay", "wfc: room group %u: aid %u of aids 0x%03X (host aid %u)\n", group.id, group.myAid,
                unsigned(group.aids), group.hostAid);
        g_lastGroup = group.id;
        g_lastAids = group.aids;
    }
    if (!received.empty() && !g_recvBuffer) {
        ctx->gpr[3] = controller;
        ctx->gpr[4] = kRecvBufferBytes;
        ctx->gpr[5] = 32;
        MKW_GUEST_NEXT(8065832C)(ctx);  // RKNet::Controller::Alloc(controller, size, align)
        g_recvBuffer = GuestRam(ctx->gpr[3]) ? ctx->gpr[3] : 0;
        if (!g_recvBuffer) RT_LOGF("netplay", "wfc: no guest buffer for received packets\n");
    }
    for (const auto& packet : received) {
        if (!g_recvBuffer || packet.bytes.empty() || packet.bytes.size() > kRecvBufferBytes) continue;
        if (!((group.aids >> packet.aid) & 1)) continue;
        for (size_t i = 0; i < packet.bytes.size(); ++i) Memory::Write8(g_recvBuffer + uint32_t(i), packet.bytes[i]);
        ctx->gpr[3] = packet.aid;
        ctx->gpr[4] = g_recvBuffer;
        ctx->gpr[5] = uint32_t(packet.bytes.size());
        MKW_GUEST_NEXT(806585F4)(ctx);  // RKNet::Controller::UserRecvCallback(aid, packet, size)
    }
    UpdateSub(controller);
    ctx->gpr[3] = controller;
    MKW_GUEST_NEXT(80657AB0)(ctx);  // RKNet::Controller::CombineSplitSendPackets
    ctx->gpr[3] = controller;
    MKW_GUEST_NEXT(80657E30)(ctx);  // RKNet::Controller::TrySendNextRACEPacket (DWC_SendUnreliable below)
    ctx->gpr[3] = Memory::Read32(kUserHandler);
    if (GuestRam(ctx->gpr[3])) MKW_GUEST_NEXT(806629C0)(ctx);  // RKNet::USERHandler::Update
    *ctx = saved;
}

// ---- the room's races (step 4) ----
//
// Once the lobby's room closes (the host suspended matching), its games join the group's race room,
// which the lobby runs at its own address (netplay_lobby.cpp), the host's game for slot 0. In the vote
// section the host waits for the vote's course and for every member of the lobby's room to be in the
// race room, then starts the race (Netplay::WfcRoomStart); every game races it from the vote section
// (netplay.cpp) and comes back to the vote after it. When the host leaves, the race room closes and
// the lobby opens a new one on another port for the group's next host: the games join that one.
void RaceRoomFrame(uint32_t section) {
    static bool linked = false, started = false, sawUndecided = false;
    static uint32_t linkedGroup = 0, linkedPort = 0, lastSection = 0, sentRacer = 0xFFFF;
    const NetplayLobby::Group& group = NetplayLobby::Current();
    if (linked && (!NetplayLobby::Active() || group.id != linkedGroup)) {
        RT_LOGF("netplay", "wfc: the lobby's room is gone; leaving the race room\n");
        Netplay::PanelLeave();
        linked = false;
        sentRacer = 0xFFFF;
    }
    if (linked && group.hostRoomPort != 0 && group.hostRoomPort != linkedPort) {
        RT_LOGF("netplay", "wfc: the race room moved to port %u (a new host); joining it\n", unsigned(group.hostRoomPort));
        linked = false;
        started = false;
        sentRacer = 0xFFFF;
    }
    if (!NetplayLobby::Active() || group.id == 0) return;
    // The whole group, past this game's view of it (12 players at most; netplay_lobby.cpp).
    const uint32_t members = group.totalMembers;
    const uint32_t handler = Memory::Read32(kSelectHandler);
    if (!linked && members >= 2 && NetplayLobby::Suspended() && GuestRam(handler)) {
        Netplay::PanelPlayer player;
        player.name = Netplay::PlayerName();
        player.character = Memory::Read8(handler + kSelectOwnCharacter);
        player.vehicle = Memory::Read8(handler + kSelectOwnVehicle);
        if (group.hostAddress.empty() || group.hostRoomPort == 0) return;
        const std::string address = group.hostAddress + ":" + std::to_string(group.hostRoomPort);
        const bool host = group.myAid == group.hostAid;
        RT_LOGF("netplay", "wfc: the room closed with %u games; joining its race room at %s%s\n", members, address.c_str(),
                host ? " as its host" : "");
        Netplay::WfcRoomJoin(address, player, host);
        linked = true;
        linkedGroup = group.id;
        linkedPort = group.hostRoomPort;
    }
    // The racer: the vote page puts this game's choice in SELECTHandler's send packet as it opens
    // (Pages::Vote::BeforeEntranceAnimations -> SetPlayerData); before that the packet holds none
    // (play-test ww-play-b raced the default racers). Each new choice goes to the race room.
    if (linked && section == kSectionWfcVote && GuestRam(handler)) {
        const uint32_t character = Memory::Read8(handler + kSelectOwnCharacter);
        const uint32_t vehicle = Memory::Read8(handler + kSelectOwnVehicle);
        const uint32_t racer = character << 8 | vehicle;
        if (character <= 0x2F && vehicle <= 0x23 && racer != sentRacer) {
            sentRacer = racer;
            Netplay::PanelPlayer player;
            player.name = Netplay::PlayerName();
            player.character = character;
            player.vehicle = vehicle;
            RT_LOGF("netplay", "wfc: racing as character 0x%02X, vehicle 0x%02X\n", character, vehicle);
            Netplay::PanelSetPlayer(player);
        }
    }
    // Newcomers between races: while a room race runs (from its start to its results' end) the host
    // reopens the lobby's room, as the stock host reopens matching once a race starts. A newcomer
    // waits on its search page; when the race is over the host closes the room again, the newcomer's
    // search page sees it closed and goes to the vote with everyone, and joins the race room (open by
    // then), so the host's start waits for it.
    const bool open = linked && group.myAid == group.hostAid && Netplay::MenuRace() &&
                      group.totalPlayers < NetplayLobby::kMaxGroupPlayers;
    if (open != g_openForNewcomers) {
        g_openForNewcomers = open;
        NetplayLobby::Suspend(!open);
        RT_LOGF("netplay", "wfc: %s\n", open ? "the race is on; the room takes newcomers for the next race"
                                             : "the room takes no newcomers (vote)");
    }
    if (section != lastSection) {
        lastSection = section;
        started = false;
        sawUndecided = false;
    }
    if (!linked || section != kSectionWfcVote || group.myAid != group.hostAid || started || !GuestRam(handler)) return;
    // The course of this vote: a course still decided from the last one is not it.
    const int8_t course = int8_t(Memory::Read8(handler + kSelectCourse));
    static std::chrono::steady_clock::time_point decidedAt;
    if (course < 0) {
        sawUndecided = true;
        decidedAt = {};
    }
    if (course < 0 || !sawUndecided) return;
    // The roulette plays out first: the race starts once the host's vote page asks for the race
    // (Netplay::WfcVoteDone), or 20 s after the course was decided if it never does.
    const auto now = std::chrono::steady_clock::now();
    if (decidedAt == std::chrono::steady_clock::time_point{}) decidedAt = now;
    if (!Netplay::WfcVoteDone() && now - decidedAt < std::chrono::seconds(20)) return;
    const Netplay::PanelState room = Netplay::PanelSnapshot();
    // Every player of the lobby's room in the race room (its slots: a game's, or a test tool's many).
    if (!room.welcomed || !room.roomOpen || room.starting || Netplay::WfcRoomMembers() < group.totalPlayers) return;
    started = true;
    RT_LOGF("netplay", "wfc: the vote chose course 0x%02X; starting the room's race (%u racers)\n", unsigned(course),
            Netplay::kWorldwideRacers);
    Netplay::WfcRoomStart(uint32_t(course), Netplay::kWorldwideRacers);
}

}  // namespace NetplayWfcImpl


int Netplay::WfcTestPad() {
    using namespace NetplayWfcImpl;
    static const bool test = Flag("MKW100_NETPLAY_WFC_TEST");
    if (!test || !WfcMenus()) return -1;
    const uint32_t page = TopPage();
    const uint32_t id = page ? Memory::Read32(page + kPageId) : 0;
    static uint32_t reads = 0;
    if (id < 0x6B || id > 0x6F) {
        reads = 0;
        return 0;
    }
    ++reads;
    return reads >= 60 && reads % 60 < 6 ? 1 : 0;  // a second on the page, then a tap each second
}

bool Netplay::WfcMenus() {
    static const bool on = NetplayWfcImpl::Flag("MKW100_NETPLAY_WFC");
    return on;
}

void NetplayWfcShowCountDown(CpuContext* ctx);  // below, with the countdown page

void Netplay::WfcFrame(CpuContext* ctx) {
    using namespace NetplayWfcImpl;
    if (!WfcMenus()) return;
    NetplayWfcShowCountDown(ctx);
    uint32_t section = 0, page = 0;
    Where(section, page);
    TestFrame(ctx, section);
    static const bool test = Flag("MKW100_NETPLAY_WFC_TEST");
    if (test) TestPressWorldwide(ctx);
    ServeLobbyOnce();
    RoomPump(ctx);
    RaceRoomFrame(section);
    // Each change of section, top page or connection state, in the log (few: menus only).
    static uint32_t lastSection = 0xFFFFFFFEu, lastPage = 0xFFFFFFFEu, lastState = 0xFFFFFFFEu, lastBusy = 0xFFFFFFFEu;
    const uint32_t controller = Controller();
    const uint32_t state = controller ? Memory::Read32(controller + kControllerState) : 0xFFFFFFFFu;
    const uint32_t save = Memory::Read32(kSaveManager);
    const uint32_t busy = GuestRam(save) ? Memory::Read8(save + kSaveManagerBusy) : 0xFFFFFFFFu;
    if (section != lastSection || page != lastPage || state != lastState || busy != lastBusy) {
        RT_LOGF("netplay", "wfc: section 0x%02X, page 0x%02X, connection state %d, save busy %d\n", section, page,
                int(state), int(busy));
        lastSection = section;
        lastPage = page;
        lastState = state;
        lastBusy = busy;
    }
}

// RKNet::Controller::MainLoop (the network task's body, reached from MainNetworkLoop): logged in at
// once, no DWC. The task then ends; the pages read the state, not the task.
extern "C" void Netplay_WfcMainLoop_80657504(CpuContext* ctx) {
    using namespace NetplayWfcImpl;
    if (!Netplay::WfcMenus()) {
        MKW_GUEST_NEXT(80657504)(ctx);
        return;
    }
    const uint32_t controller = Controller();
    if (!controller) return;
    Memory::Write32(controller + kControllerVr, 5000);
    Memory::Write32(controller + kControllerBr, 5000);
    Memory::Write32(controller + kControllerState, kStateIdle);
    RT_LOGF("netplay", "wfc: logged in (MKW100's own online, no Nintendo WFC)\n");
}
REGISTER_NATIVE_WRAPPER_AS(0x80657504, Netplay_WfcMainLoop_80657504, "Netplay_WfcMainLoop_80657504");

// RKNet::Controller::ScheduleShutdown: the stock main loop would log out on its next pass; this one
// has ended, so the logout happens here.
extern "C" void Netplay_WfcScheduleShutdown_806561a8(CpuContext* ctx) {
    using namespace NetplayWfcImpl;
    MKW_GUEST_NEXT(806561A8)(ctx);
    if (!Netplay::WfcMenus()) return;
    const uint32_t controller = Controller();
    if (!controller || Memory::Read32(controller + kControllerState) == kStateShutdown) return;
    Memory::Write8(controller + kControllerShutdown, 0);
    Memory::Write32(controller + kControllerState, kStateShutdown);
    RT_LOGF("netplay", "wfc: logged out\n");
}
REGISTER_NATIVE_WRAPPER_AS(0x806561A8, Netplay_WfcScheduleShutdown_806561a8, "Netplay_WfcScheduleShutdown_806561a8");

// ServerMgr request 0x80672E14 (WFCConnect::AfterControlUpdate, right after the login): it sends
// the player's Mii and profile to Nintendo's servers (SAKE) and the page waits for it. With no such
// server the request failed, ServerMgr reported the error (RKNet::Controller error, connection
// state 7) and the game went to the "disconnected" error page. MKW100's online sends nothing
// there: "no request" (0), and the page goes on.
extern "C" void Netplay_WfcServerProfileRequest_80672e14(CpuContext* ctx) {
    if (!Netplay::WfcMenus()) {
        MKW_GUEST_NEXT(80672E14)(ctx);
        return;
    }
    static bool logged = false;
    if (!logged) {
        logged = true;
        RT_LOGF("netplay", "wfc: the profile upload to Nintendo's servers is skipped\n");
    }
    ctx->gpr[3] = 0;
}
REGISTER_NATIVE_WRAPPER_AS(0x80672E14, Netplay_WfcServerProfileRequest_80672e14, "Netplay_WfcServerProfileRequest_80672e14");

// DWC_SendUnreliable(aid, buffer, size): the room's RACE packets go through the lobby.
extern "C" void Netplay_WfcSendUnreliable_800e8654(CpuContext* ctx) {
    using namespace NetplayWfcImpl;
    if (!Netplay::WfcMenus()) {
        MKW_GUEST_NEXT(800E8654)(ctx);
        return;
    }
    const uint8_t aid = uint8_t(ctx->gpr[3]);
    const uint32_t buffer = ctx->gpr[4];
    const uint32_t size = ctx->gpr[5];
    if (!GuestRam(buffer) || size == 0 || size > NetplayWire::kMaxDatagram) {
        ctx->gpr[3] = 0;
        return;
    }
    static std::vector<uint8_t> bytes;
    bytes.resize(size);
    for (uint32_t i = 0; i < size; ++i) bytes[i] = Memory::Read8(buffer + i);
    NetplayLobby::Send(aid, bytes.data(), size);
    ctx->gpr[3] = 1;
}
REGISTER_NATIVE_WRAPPER_AS(0x800E8654, Netplay_WfcSendUnreliable_800e8654, "Netplay_WfcSendUnreliable_800e8654");

// Pages::SELECTStageMgr::SetModeTypes writes the stock online race into Racedata (online VS mode, the
// RKNet players); the vote pages need it while they run (wfc8-modes: skipping it always crashed the
// vote page). Once the room's own race was set up (BootRace::StartMenuRace) a later call would turn
// that race into an online VS race of 14 players (wfc7-hold, the joiner's race 2: GMDataOnlineVS
// crashed), so from then on it is skipped.
// The results' countdown. Worldwide shows the race end menu (WWRaceEnd 0x46, its quit question
// WWRaceEndQuit 0x47) with a countdown page over it (WWRaceEndCountDown 0x45: a
// CountDownTimerControl showing the page's Countdown {float seconds; bool running; s32 shown} at
// +0x1D0). The room's races end in the offline results instead, whose last page (0x22, next race or
// quit) times out after Netplay's results time: the countdown page goes over that one and shows the
// time left. Its OnActivate hands its Countdown to pages 0x46 and 0x47 (+0xB1C, +0x8B8), which the
// offline section has not: with them missing it would write at 0xB1C, so that part is done here.
namespace {
constexpr uint32_t kSectionPagesAt = 0x8;  // Section: Page* pages[id] at +0x8 + id * 4
constexpr uint32_t kPageCountDown = 0x45, kPageRaceEnd = 0x46, kPageRaceEndQuit = 0x47, kPageResultsMenu = 0x22;
constexpr uint32_t kCountDown = 0x1D0;      // WWRaceEndCountDown: Countdown
constexpr uint32_t kCountDownRunning = kCountDown + 4, kCountDownShown = kCountDown + 8;
constexpr uint32_t kCountDownPageTimer = 0x1DC;  // WWRaceEndCountDown +0x1DC, -1 on activation

uint32_t PageOf(uint32_t section, uint32_t id) {
    return section ? Memory::Read32(section + kSectionPagesAt + id * 4) : 0;
}

uint32_t CurrentSection() {
    const uint32_t mgr = Memory::Read32(NetplayWfcImpl::kSectionMgr);
    return mgr ? Memory::Read32(mgr) : 0;
}

bool OwnCountDown(uint32_t section) {
    return PageOf(section, kPageRaceEnd) == 0 || PageOf(section, kPageRaceEndQuit) == 0;
}
}  // namespace

void Netplay::WfcSectionPages(CpuContext* ctx, uint32_t section) {
    if (!Netplay::WfcRoom() || PageOf(section, kPageResultsMenu) == 0 || PageOf(section, kPageCountDown) != 0) return;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = section;
    ctx->gpr[4] = kPageCountDown;
    InvokeIndirectCpu(MKW_GADDR(80622D08), ctx);  // Section::CreateAndInitPage
    *ctx = saved;
    RT_LOGF("netplay", "wfc: the room race's section has the results countdown\n");
}

// The results menu's activation only asks for the countdown; NetplayWfcShowCountDown adds it a frame
// later, once the menu is the section's top layer (not from inside the section's own layer change).
bool g_countDownWanted = false;

void Netplay::WfcPageActivated(CpuContext*, uint32_t page) {
    if (Memory::Read32(page + 4) != kPageResultsMenu || !Netplay::WfcRoom() || !Netplay::MenuRace()) return;
    g_countDownWanted = true;
}

// Once a frame (WfcFrame, outside the section's update): the countdown over the results menu once it
// is the top layer (Section: Page* layers[] at +0x354, their count at +0x37C).
void NetplayWfcShowCountDown(CpuContext* ctx) {
    if (!g_countDownWanted) return;
    const uint32_t section = CurrentSection();
    const uint32_t countDown = PageOf(section, kPageCountDown);
    const uint32_t layers = section ? Memory::Read32(section + 0x37C) : 0;
    if (!Netplay::MenuRace() || countDown == 0 || Netplay::ResultsSecondsLeft() < 0.0f) {
        g_countDownWanted = false;
        return;
    }
    if (layers == 0 || layers >= 10) return;  // ten layers at most
    if (Memory::Read32(section + 0x354 + (layers - 1) * 4) != PageOf(section, kPageResultsMenu)) return;
    g_countDownWanted = false;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = section;
    ctx->gpr[4] = kPageCountDown;
    ctx->gpr[5] = 0;
    InvokeIndirectCpu(MKW_GADDR(80622DA0), ctx);  // Section::AddPageLayer
    *ctx = saved;
    // The countdown goes under the menu, as Worldwide's (its race end menu is pushed over it): the top
    // layer (the last one, Section::GetTopLayerPage) takes the input, and with the countdown on top the
    // menu's next race and quit buttons did nothing (wfc22-countdown: every race timed out).
    const uint32_t count = Memory::Read32(section + 0x37C);
    const uint32_t top = section + 0x354 + (count - 1) * 4;
    if (count == layers + 1 && Memory::Read32(top) == countDown) {
        Memory::Write32(top, Memory::Read32(top - 4));
        Memory::Write32(top - 4, countDown);
    }
    RT_LOGF("netplay", "wfc: results countdown shown, %.0f s left, %u layers, top page 0x%X\n",
            double(Netplay::ResultsSecondsLeft()), count, Memory::Read32(Memory::Read32(top) + 4));
}

// WWRaceEndCountDown::OnActivate.
extern "C" void Netplay_CountDownActivate_8064d994(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (!OwnCountDown(CurrentSection())) {
        MKW_GUEST_NEXT(8064D994)(ctx);
        return;
    }
    Memory::Write32(page + kCountDownPageTimer, 0xFFFFFFFFu);
    Memory::WriteFloat32(page + kCountDown, std::max(Netplay::ResultsSecondsLeft(), 0.0f));
    Memory::Write8(page + kCountDownRunning, 1);
    Memory::Write32(page + kCountDownShown, 0xFFFFFFFFu);
    // The game's OnActivate ends by pushing the race end menu (vtable +0x24 with page 70, 0x46), which
    // this section has not: an empty layer, and the next Section::Update called through it
    // (wfc21-diag: 4 layers, the last one null). The results menu is already under the countdown.
}
REGISTER_NATIVE_WRAPPER_AS(0x8064D994, Netplay_CountDownActivate_8064d994, "Netplay_CountDownActivate_8064d994");

// WWRaceEndCountDown::BeforeControlUpdate: the Countdown counts 1/60 s a call; it follows the
// results' own clock instead (frame skip, and the time already gone on the leaderboards).
extern "C" void Netplay_CountDownUpdate_8064db00(CpuContext* ctx) {
    const float left = Netplay::ResultsSecondsLeft();
    if (left >= 0.0f && OwnCountDown(CurrentSection())) {
        Memory::WriteFloat32(ctx->gpr[3] + kCountDown, left + 1.0f / 60.0f);
    }
    MKW_GUEST_NEXT(8064DB00)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8064DB00, Netplay_CountDownUpdate_8064db00, "Netplay_CountDownUpdate_8064db00");

extern "C" void Netplay_WfcSetModeTypes_80651854(CpuContext* ctx) {
    if (Netplay::WfcRoom() && Netplay::MenuRace()) {
        RT_LOGF("netplay", "wfc: the vote's stock race setup is skipped (the room's race is set up)\n");
        return;
    }
    MKW_GUEST_NEXT(80651854)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80651854, Netplay_WfcSetModeTypes_80651854, "Netplay_WfcSetModeTypes_80651854");
