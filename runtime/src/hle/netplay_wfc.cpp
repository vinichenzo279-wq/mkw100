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

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <cstdint>
#include <cstdlib>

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

}  // namespace NetplayWfcImpl


bool Netplay::WfcMenus() {
    static const bool on = NetplayWfcImpl::Flag("MKW100_NETPLAY_WFC");
    return on;
}

void Netplay::WfcFrame(CpuContext* ctx) {
    using namespace NetplayWfcImpl;
    if (!WfcMenus()) return;
    uint32_t section = 0, page = 0;
    Where(section, page);
    TestFrame(ctx, section);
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
