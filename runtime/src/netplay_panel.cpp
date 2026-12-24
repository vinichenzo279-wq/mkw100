// The in-game online panel: see netplay_panel.h. The room itself (joining, the start, the races) is
// hle/netplay.cpp's; this file only draws it and passes the player's choices on. The last choices are
// kept in Config.toml's [netplay] section.

#include "netplay_panel.h"

#include "hle/netplay.h"
#include "hle/netplay_relay.h"
#include "local_vs.h"
#include "recomp_mod_loader.h"
#include "runtime_config.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace NetplayPanel {
namespace {

// Game ids (Pulsar's GameSource, MarioKartWii/System/Identifiers.hpp). Weight: 0 small, 1 medium,
// 2 large; vehicle id % 3 is its weight class, karts 0x00-0x11 and bikes 0x12-0x23.
constexpr std::array<const char*, 24> kCharacters{{
    "Mario", "Baby Peach", "Waluigi", "Bowser", "Baby Daisy", "Dry Bones", "Baby Mario", "Luigi",
    "Toad", "Donkey Kong", "Yoshi", "Wario", "Baby Luigi", "Toadette", "Koopa Troopa", "Daisy",
    "Peach", "Birdo", "Diddy Kong", "King Boo", "Bowser Jr.", "Dry Bowser", "Funky Kong", "Rosalina",
}};
constexpr std::array<uint8_t, 24> kCharacterWeight{{1, 0, 2, 2, 0, 0, 0, 1, 0, 2, 1, 2, 0, 0, 0, 1, 1, 1, 1, 2, 1, 2, 2, 2}};
constexpr std::array<const char*, 36> kVehicles{{
    "Standard Kart S", "Standard Kart M", "Standard Kart L", "Booster Seat", "Classic Dragster", "Offroader",
    "Mini Beast", "Wild Wing", "Flame Flyer", "Cheep Charger", "Super Blooper", "Piranha Prowler",
    "Tiny Titan", "Daytripper", "Jetsetter", "Blue Falcon", "Sprinter", "Honeycoupe",
    "Standard Bike S", "Standard Bike M", "Standard Bike L", "Bullet Bike", "Mach Bike", "Flame Runner",
    "Bit Bike", "Sugarscoot", "Wario Bike", "Quacker", "Zip Zip", "Shooting Star",
    "Magikruiser", "Sneakster", "Spear", "Jet Bubble", "Dolphin Dasher", "Phantom",
}};
struct Course {
    uint32_t id;
    const char* name;
};
// In cup order, as the game lists them.
constexpr std::array<Course, 32> kCourses{{
    {0x08, "Luigi Circuit"}, {0x01, "Moo Moo Meadows"}, {0x02, "Mushroom Gorge"}, {0x04, "Toad's Factory"},
    {0x00, "Mario Circuit"}, {0x05, "Coconut Mall"}, {0x06, "DK Summit"}, {0x07, "Wario's Gold Mine"},
    {0x09, "Daisy Circuit"}, {0x0F, "Koopa Cape"}, {0x0B, "Maple Treeway"}, {0x03, "Grumble Volcano"},
    {0x0E, "Dry Dry Ruins"}, {0x0A, "Moonview Highway"}, {0x0C, "Bowser's Castle"}, {0x0D, "Rainbow Road"},
    {0x10, "GCN Peach Beach"}, {0x14, "DS Yoshi Falls"}, {0x19, "SNES Ghost Valley 2"}, {0x1A, "N64 Mario Raceway"},
    {0x1B, "N64 Sherbet Land"}, {0x1F, "GBA Shy Guy Beach"}, {0x17, "DS Delfino Square"}, {0x12, "GCN Waluigi Stadium"},
    {0x15, "DS Desert Hills"}, {0x1E, "GBA Bowser Castle 3"}, {0x1D, "N64 DK's Jungle Parkway"}, {0x11, "GCN Mario Circuit"},
    {0x18, "SNES Mario Circuit 3"}, {0x16, "DS Peach Gardens"}, {0x13, "GCN DK Mountain"}, {0x1C, "N64 Bowser's Castle"},
}};
constexpr int kRandomCourse = -1;

bool g_open = false;
bool g_visible = false;
bool g_loaded = false;
std::array<char, 16> g_name{};
int g_character = 0x16;  // Funky Kong
int g_vehicle = 0x17;    // Flame Runner
int g_port = Netplay::kPanelDefaultPort;
bool g_thisPcOnly = false;
bool g_hostWatching = true;  // newcomers watch a race in progress (NetplayRelay::SetWatching)
std::array<char, 96> g_join{};
int g_courseIndex = 0;   // into kCourses, or kRandomCourse
int g_racers = 12;
int g_delay = 4;
int g_slowPercent = 0;   // the host's slow-player drop (NetplayRelay::SetSlowKick): 0 is off
int g_slowSeconds = 30;
std::vector<std::string> g_addresses;  // this PC's addresses, for the host to pass on
std::mt19937 g_random{std::random_device{}()};

void LoadChoices() {
    if (g_loaded) return;
    g_loaded = true;
    const auto& config = RuntimeConfigFile::Get();
    const std::string name = config.netplayName.value_or("Player");
    std::snprintf(g_name.data(), g_name.size(), "%s", name.c_str());
    if (config.netplayCharacter && *config.netplayCharacter < kCharacters.size()) g_character = int(*config.netplayCharacter);
    if (config.netplayVehicle && *config.netplayVehicle < kVehicles.size()) g_vehicle = int(*config.netplayVehicle);
    if (g_vehicle % 3 != kCharacterWeight[size_t(g_character)]) g_vehicle = g_vehicle - g_vehicle % 3 + kCharacterWeight[size_t(g_character)];
    if (config.netplayPort && *config.netplayPort >= 1024 && *config.netplayPort <= 65535) g_port = int(*config.netplayPort);
    g_thisPcOnly = config.netplayThisPcOnly.value_or(false);
    g_hostWatching = config.netplayWatching.value_or(true);
    std::snprintf(g_join.data(), g_join.size(), "%s", config.netplayJoin.value_or("").c_str());
    if (config.netplayCourse) {
        g_courseIndex = kRandomCourse;
        for (size_t i = 0; i < kCourses.size(); ++i) {
            if (kCourses[i].id == *config.netplayCourse) g_courseIndex = int(i);
        }
    }
    if (config.netplayRacers) g_racers = int(std::clamp<uint32_t>(*config.netplayRacers, 1, uint32_t(LocalVs::MaxRacers())));
    if (config.netplayDelay) g_delay = int(std::clamp<uint32_t>(*config.netplayDelay, 1, 10));
    if (config.netplaySlowPercent) g_slowPercent = int(std::min<uint32_t>(*config.netplaySlowPercent, 90));
    if (config.netplaySlowSeconds) g_slowSeconds = int(std::clamp<uint32_t>(*config.netplaySlowSeconds, 10, 120));
}

void SavePlayer() {
    RuntimeConfigFile::WriteSetting("netplay", "name", RuntimeConfigFile::FormatString(g_name.data()));
    RuntimeConfigFile::WriteSetting("netplay", "character", std::to_string(g_character));
    RuntimeConfigFile::WriteSetting("netplay", "vehicle", std::to_string(g_vehicle));
}

Netplay::PanelPlayer Player() {
    return Netplay::PanelPlayer{g_name.data(), uint32_t(g_character), uint32_t(g_vehicle)};
}

std::string RacerText(uint8_t character, uint8_t vehicle) {
    if (character >= kCharacters.size() || vehicle >= kVehicles.size()) return "host's choice";
    return std::string(kCharacters[character]) + " / " + kVehicles[vehicle];
}

void DrawPlayer(const Netplay::PanelState& state) {
    ImGui::TextUnformatted("You");
    ImGui::SetNextItemWidth(220);
    ImGui::InputText("Name", g_name.data(), g_name.size());
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo("Character", kCharacters[size_t(g_character)])) {
        for (int i = 0; i < int(kCharacters.size()); ++i) {
            if (ImGui::Selectable(kCharacters[size_t(i)], i == g_character)) {
                g_character = i;
                // The same vehicle model in the new weight class.
                g_vehicle = g_vehicle - g_vehicle % 3 + kCharacterWeight[size_t(i)];
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo("Kart or bike", kVehicles[size_t(g_vehicle)])) {
        for (int i = kCharacterWeight[size_t(g_character)]; i < int(kVehicles.size()); i += 3) {
            if (ImGui::Selectable(kVehicles[size_t(i)], i == g_vehicle)) g_vehicle = i;
        }
        ImGui::EndCombo();
    }
    if (state.welcomed) {
        if (ImGui::Button("Use for the next race")) {
            SavePlayer();
            Netplay::PanelSetPlayer(Player());
        }
    }
}

void DrawHostJoin() {
    if (!ImGui::BeginTabBar("netplay-mode")) return;
    if (ImGui::BeginTabItem("Host a room")) {
        ImGui::SetNextItemWidth(120);
        ImGui::InputInt("UDP port", &g_port, 0);
        g_port = std::clamp(g_port, 1024, 65535);
        ImGui::Checkbox("Only this PC (two game windows, for testing)", &g_thisPcOnly);
        ImGui::SetNextItemWidth(220);
        ImGui::SliderInt("Input delay (race frames)", &g_delay, 1, 10, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::TextDisabled("The least it is: the room raises it for players far away (their round trips).");
        ImGui::SetNextItemWidth(220);
        ImGui::SliderInt("Drop a player holding the race under", &g_slowPercent, 0, 90, g_slowPercent == 0 ? "never" : "%d%% speed",
                         ImGuiSliderFlags_AlwaysClamp);
        if (g_slowPercent > 0) {
            ImGui::SetNextItemWidth(220);
            ImGui::SliderInt("for (seconds)", &g_slowSeconds, 10, 120, "%d s", ImGuiSliderFlags_AlwaysClamp);
        }
        ImGui::TextDisabled("Every racer runs at the slowest game's speed. Your own game is never dropped.");
        ImGui::Checkbox("Newcomers watch the race in progress (else they wait for the next)", &g_hostWatching);
        if (ImGui::Button("Open the room", ImVec2(200, 0))) {
            SavePlayer();
            RuntimeConfigFile::WriteSetting("netplay", "port", std::to_string(g_port));
            RuntimeConfigFile::WriteSetting("netplay", "this_pc_only", g_thisPcOnly ? "true" : "false");
            RuntimeConfigFile::WriteSetting("netplay", "delay", std::to_string(g_delay));
            RuntimeConfigFile::WriteSetting("netplay", "slow_kick_percent", std::to_string(g_slowPercent));
            RuntimeConfigFile::WriteSetting("netplay", "slow_kick_seconds", std::to_string(g_slowSeconds));
            NetplayRelay::SetSlowKick(uint32_t(g_slowPercent), uint32_t(g_slowSeconds));
            RuntimeConfigFile::WriteSetting("netplay", "watching", g_hostWatching ? "true" : "false");
            NetplayRelay::SetWatching(g_hostWatching);
            Netplay::PanelHost(uint16_t(g_port), g_thisPcOnly, uint32_t(g_delay), Player());
        }
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 520);
        ImGui::TextUnformatted(
            "Others join with your address and this port. Over the internet use Tailscale or ZeroTier (their "
            "address), or forward this UDP port on your router (your public address). Windows may ask to let "
            "the game through its firewall: allow it.");
        ImGui::PopTextWrapPos();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Join a room")) {
        ImGui::SetNextItemWidth(260);
        ImGui::InputTextWithHint("Host's address", "100.64.0.2:7100", g_join.data(), g_join.size());
        if (ImGui::Button("Join", ImVec2(200, 0))) {
            SavePlayer();
            RuntimeConfigFile::WriteSetting("netplay", "join", RuntimeConfigFile::FormatString(g_join.data()));
            Netplay::PanelJoin(g_join.data(), Player());
        }
        ImGui::TextDisabled("HOST or HOST:PORT (port %u when left out). Same MKW100 build and pack as the host.",
                            unsigned(Netplay::kPanelDefaultPort));
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void DrawRoom(const Netplay::PanelState& state) {
    if (state.hosting) {
        ImGui::Text("Your room, UDP port %s", state.address.c_str());
        if (!g_addresses.empty()) {
            std::string list;
            for (const std::string& address : g_addresses) list += (list.empty() ? "" : ", ") + address;
            ImGui::TextWrapped("This PC's addresses: %s", list.c_str());
        }
    } else if (!state.welcomed) {
        ImGui::Text("Joining %s ...", state.address.c_str());
    } else {
        ImGui::Text("In the room at %s", state.address.c_str());
    }
    if (state.welcomed) {
        ImGui::Text("%zu in the room", state.members.size());
        const float height = std::min(300.0f, ImGui::GetTextLineHeightWithSpacing() * float(state.members.size() + 2));
        if (ImGui::BeginTable("netplay-room", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                              ImVec2(540, height))) {
            ImGui::TableSetupColumn("Player");
            ImGui::TableSetupColumn("Racer");
            ImGui::TableSetupColumn("Where");
            ImGui::TableHeadersRow();
            for (const Netplay::PanelMember& member : state.members) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%u %s%s", member.slot, member.name.c_str(), member.slot == state.slot ? " (you)" : "");
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(member.tool ? "test player" : RacerText(member.character, member.vehicle).c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(member.tool ? "" : member.inRoom ? "in the room" : "racing");
            }
            ImGui::EndTable();
        }
    }
    ImGui::Separator();
    if (state.hosting && state.welcomed) {
        ImGui::TextUnformatted("The race");
        const char* courseLabel = g_courseIndex == kRandomCourse ? "Random" : kCourses[size_t(g_courseIndex)].name;
        ImGui::SetNextItemWidth(260);
        if (ImGui::BeginCombo("Course", courseLabel)) {
            if (ImGui::Selectable("Random", g_courseIndex == kRandomCourse)) g_courseIndex = kRandomCourse;
            for (int i = 0; i < int(kCourses.size()); ++i) {
                if (i % 4 == 0) ImGui::Separator();
                if (ImGui::Selectable(kCourses[size_t(i)].name, i == g_courseIndex)) g_courseIndex = i;
            }
            ImGui::EndCombo();
        }
        const int humans = std::max(1, int(state.members.size()));
        const int most = LocalVs::MaxRacers();
        g_racers = std::clamp(g_racers, humans, most);
        ImGui::SetNextItemWidth(260);
        ImGui::SliderInt("Racers (players and CPUs)", &g_racers, humans, most, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetNextItemWidth(260);
        ImGui::SliderInt("Input delay (race frames)", &g_delay, 1, 10, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::TextDisabled("Laps, items and CPU difficulty: the Local VS menu (F10). Everyone races with yours.");
        bool everyone = true;
        for (const Netplay::PanelMember& member : state.members) everyone = everyone && (member.tool || member.inRoom);
        ImGui::BeginDisabled(!state.roomOpen || state.starting);
        if (ImGui::Button(state.starting ? "Starting ..." : "Start the race", ImVec2(200, 0))) {
            const uint32_t course = g_courseIndex == kRandomCourse ? kCourses[g_random() % kCourses.size()].id
                                                                    : kCourses[size_t(g_courseIndex)].id;
            RuntimeConfigFile::WriteSetting("netplay", "course", std::to_string(g_courseIndex == kRandomCourse ? 0xFF : course));
            RuntimeConfigFile::WriteSetting("netplay", "racers", std::to_string(g_racers));
            RuntimeConfigFile::WriteSetting("netplay", "delay", std::to_string(g_delay));
            Netplay::PanelStartRace(Netplay::PanelRace{course, uint32_t(g_racers), uint32_t(g_delay)});
        }
        ImGui::EndDisabled();
        if (!state.roomOpen) {
            ImGui::SameLine();
            ImGui::TextDisabled("waiting for everyone's last race to end");
        } else if (!everyone) {
            ImGui::SameLine();
            ImGui::TextDisabled("someone is still on the results pages");
        }
    } else if (state.welcomed) {
        ImGui::TextUnformatted(state.starting ? "The race is starting ..." : "Waiting for the host to start the race.");
    }
    ImGui::Spacing();
    if (ImGui::Button(state.hosting ? "Close the room" : "Leave the room", ImVec2(200, 0))) Netplay::PanelLeave();
}

} // namespace

void Open() {
    g_open = true;
    g_addresses = Netplay::LocalAddresses();
}

bool Visible() {
    return g_visible;
}

void Draw() {
    if (Netplay::PanelOpenRequested()) Open();
    const Netplay::PanelState state = Netplay::PanelSnapshot();
    // Hidden while a race of the room runs; it comes back with the room after the race.
    // (Not the online pages' race room: its vote pages take the controls, the panel would cover them.)
    if (state.inRoom && !state.wfc && !g_open) Open();
    g_visible = g_open && !state.racing && !state.wfc;
    if (state.racing && state.resultsLeft >= 0) {
        // The results pages' countdown (they take no input from here: the pages keep the controls).
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x * 0.5f, viewport->Pos.y + viewport->Size.y * 0.06f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.75f);
        const ImGuiWindowFlags overlay = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (ImGui::Begin("###netplay-results", nullptr, overlay)) {
            ImGui::Text("Back to the room in %d s", state.resultsLeft);
        }
        ImGui::End();
    }
    if (state.catchingUp && state.resultsLeft < 0) {
        // The watcher replays the race from its start to reach the racers, under the live view's own
        // waiting page ("Please wait", held until the replay is live): a line on how long it takes.
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x * 0.5f, viewport->Pos.y + viewport->Size.y * 0.06f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.75f);
        const ImGuiWindowFlags overlay = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (ImGui::Begin("###netplay-catching-up", nullptr, overlay)) {
            if (state.behindSeconds > 0)
                ImGui::Text("Joining the race in progress: about %d s", state.behindSeconds);
            else if (state.behindSeconds < 0)
                ImGui::TextUnformatted("Joining the race in progress (this PC replays it slowly)");
            else
                ImGui::TextUnformatted("Loading the race in progress");
        }
        ImGui::End();
    } else if (state.watching && state.resultsLeft < 0) {
        // A newcomer watching the room's race (it has no racer in it: the view is the host's racer).
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x * 0.5f, viewport->Pos.y + viewport->Size.y * 0.06f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.75f);
        const ImGuiWindowFlags overlay = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (ImGui::Begin("###netplay-watching", nullptr, overlay)) {
            ImGui::TextUnformatted("WATCHING - the room is racing. You join the next race.");
            ImGui::TextUnformatted("Live. A / B: switch racer");
        }
        ImGui::End();
    }
    if (Netplay::JoiningCover()) {
        // A friend room newcomer back from watching, on its way to the character page through the room
        // page (Netplay::JoiningCover): the screen stays black with a line, under any open window.
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImDrawList* list = ImGui::GetBackgroundDrawList(viewport);
        list->AddRectFilled(viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y),
                            IM_COL32(0, 0, 0, 255));
        const char* text = "Joining the room's next race...";
        const float size = viewport->Size.y * 0.04f;
        const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        list->AddText(ImGui::GetFont(), size,
                      ImVec2(viewport->Pos.x + (viewport->Size.x - extent.x) * 0.5f, viewport->Pos.y + (viewport->Size.y - extent.y) * 0.5f),
                      IM_COL32(235, 235, 235, 255), text);
    }
    if (!g_visible) return;
    LoadChoices();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x * 0.5f, viewport->Pos.y + viewport->Size.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.94f);
    bool keepOpen = true;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
    // Open in a room: only Leave closes it (the race starts from the main menu, under the panel).
    if (ImGui::Begin("Online (netplay)###netplay-panel", state.inRoom ? nullptr : &keepOpen, flags)) {
        DrawPlayer(state);
        ImGui::Separator();
        if (state.inRoom) DrawRoom(state);
        else if (RecompMod::HasGeckoCodes())
            ImGui::TextUnformatted("Online play is off in the game with your own Gecko codes.\nStart the game without them to play online.");
        else DrawHostJoin();
        static const std::string version = Netplay::BuildId();
        ImGui::TextDisabled("Online version %s (everyone in a room needs the same)", version.c_str());
        if (!state.error.empty()) {
            ImGui::Spacing();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 520);
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", state.error.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::End();
    if (!keepOpen) {
        g_open = false;
        g_visible = false;
    }
}

} // namespace NetplayPanel
