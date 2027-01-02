// mkw100: a limit of one's own for each kind of item, "Most of each item" in F10 (Items, Advanced).
//
// [local_vs] item_limits = "banana:500,bomb:0" and --item-limits= (this run only, it comes first): how many of a kind there may be in the
// race at once, on the road, behind a kart, in a hand and coming in the roulette, as the game counts them. 0 is none. A kind that is not
// named stays as it is. Offline, the base game, from the next race. With nothing set nothing here changes anything.
//
// The number is the kind's limit in Item::ObjProperties, before the game works out its pools from it (item_limits.cpp). The four that hit
// many or everybody keep the places for dropped ones on top (LandingItems::Extra), which no box fills, and lose the one that only a human
// racer may use: the number is for everybody then. The chaos options that ask for more of a kind (only one item, blue shells, Bob-ombs)
// ask in vain for one with a number of its own.
//
// Everything of a pool is made as the race loads, and nothing in the game checks whether there is memory for it: a race that runs out
// crashes while it loads. So what is asked for is cut to what has room (item_limit_numbers.h). And what is made before the items has to
// know of them: the clip infos (without one an item writes to address 0), the scene's groups and lists, and with 12 racers and fewer the
// race heap's fallback, which is only there past 12 otherwise (race_heap.cpp).

#include "hle/item_own_limits.h"

#include "guest_abi/wide_bytes.h"
#include "hle/base_skins.h"
#include "hle/chaos.h"
#include "hle/landing_items.h"
#include "hle/mod_build.h"
#include "hle/netplay.h"
#include "item_limit_numbers.h"
#include "local_vs.h"
#include "memory.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "runtime_product.h"
#include "save_state.h"
#include "settings_menu.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ItemOwnLimits {
namespace {

using ItemLimitNumbers::Limits;
using ItemLimitNumbers::kKind;
using ItemLimitNumbers::kKinds;

constexpr uint32_t kPropertiesSize = 0x74, kLimit = 0x4, kPool = 0xC, kBoxes = 0x10;  // Item::ObjProperties: +0x10 is what a box may fill of the pool
constexpr uint32_t kRacers = 0x24, kMode = 0xB70, kBattleType = 0xB78;                // Racedata: the race's count, mode (3 a battle) and battle type (0 balloons)

std::mutex g_lock;  // F10 draws on another thread than the race
std::optional<Limits> g_thisRun;  // --item-limits
bool g_unsaved = false;

// This race's, from its set-up on: asked for, and what there is room for.
bool g_on = false, g_cut = false, g_onlyLess = false;
Limits g_wanted = ItemLimitNumbers::AllNormal(), g_planned = ItemLimitNumbers::AllNormal();
uint32_t g_more = 0;
// What the race's Item::Manager was made with.
Limits g_own = ItemLimitNumbers::AllNormal();
int32_t g_moreOut = 0;
MKW_SAVE_STATE(g_on, g_cut, g_onlyLess, g_wanted, g_planned, g_more, g_own, g_moreOut);

// The F10 setting, read from Config.toml the first time. With g_lock held.
Limits& Setting() {
    static Limits setting = [] {
        const std::string text = RuntimeConfigFile::Get().localVsItemLimits.value_or("");
        const auto limits = ItemLimitNumbers::Parse(text);
        if (!limits) RT_LOGF("item-limits", "Config.toml: item_limits = \"%s\" is not understood, every item has its usual limit\n", text.c_str());
        return limits.value_or(ItemLimitNumbers::AllNormal());
    }();
    return setting;
}

// Retro Rewind and Item Fever have item code of their own.
bool BaseGame() {
    const ModBuild::Kind kind = ModBuild::Current();
    return (kind == ModBuild::Kind::None || kind == ModBuild::Kind::GeckoCodes) && !RuntimeProduct::IsRetroRewind();
}

bool CustomCharacters() { return BaseSkins::Everybody() || BaseSkins::SkinsChosen(); }

// A start for more than 4,096 racers has the second arena, and no other can hold so many.
uint64_t RoomFor(uint32_t racers, bool balloons) {
    return ItemLimitNumbers::Room(racers, Memory::HasExtraRam2() || racers > 4096, balloons, CustomCharacters());
}

std::string Grouped(uint32_t number) {  // 10,240
    std::string text = std::to_string(number);
    if (number >= 1000) text.insert(text.size() - 3, ",");
    return text;
}

} // namespace

int Of(uint32_t object) { return object < kKinds ? g_own[object] : ItemLimitNumbers::kNormal; }
uint32_t More() { return g_more; }
int32_t MoreOut() { return g_moreOut; }

void OnInitRace(uint32_t racedata) {
    g_on = g_cut = g_onlyLess = false;
    g_wanted = g_planned = ItemLimitNumbers::AllNormal();
    g_more = 0;
    if (racedata == 0 || Netplay::Active() || !Chaos::OfflineRace() || !BaseGame()) return;
    {
        std::lock_guard lock(g_lock);
        g_wanted = g_thisRun ? *g_thisRun : Setting();
    }
    if (g_wanted == ItemLimitNumbers::AllNormal()) return;
    const uint32_t racers = WideBytes::Read(racedata + kRacers);
    const bool balloons = Memory::Read32(racedata + kMode) == 3 && Memory::Read32(racedata + kBattleType) == 0;
    const ItemLimitNumbers::Plan plan = ItemLimitNumbers::MakePlan(g_wanted, racers, RoomFor(racers, balloons));
    g_on = true;
    g_planned = plan.limits;
    g_more = plan.more;
    g_cut = plan.cut;
    // Their models have the room of four in ten items there (item_limits.cpp): not even one kind for another.
    g_onlyLess = CustomCharacters() && racers > 4096;
}

void BeforeCapacities(uint32_t properties) {
    g_own = ItemLimitNumbers::AllNormal();
    g_moreOut = 0;
    if (!g_on) return;
    std::string text;
    for (uint32_t i = 0; i < kKinds; ++i) {
        if (g_planned[i] < 0) continue;
        const uint32_t at = properties + i * kPropertiesSize + kLimit, today = Memory::Read32(at);
        const uint32_t dropped = ItemLimitNumbers::IsField(i) ? LandingItems::Extra() : 0, usual = today - std::min(today, dropped);
        const uint32_t own = g_onlyLess ? std::min(uint32_t(g_planned[i]), usual) : uint32_t(g_planned[i]);
        g_cut = g_cut || own < uint32_t(g_planned[i]);
        g_own[i] = int(own);
        Memory::Write32(at, own == 0 ? 0 : own + dropped);
        if (own > usual) g_moreOut += int32_t(own - usual);
        text += std::string(text.empty() ? "" : ", ") + kKind[i].key + " " + std::to_string(own) + " (usually " + std::to_string(usual);
        if (g_wanted[i] != g_own[i]) text += ", " + std::to_string(g_wanted[i]) + " asked for";
        text += ")";
    }
    RT_LOGF("item-limits", "most of each item in this race: %s; %u more objects than usual%s\n", text.c_str(), g_more,
            g_cut ? "; cut to the most this race can have" : "");
}

void AfterCapacities(uint32_t properties) {
    for (uint32_t i = 0; i < kKinds; ++i) {
        if (g_own[i] < 0) continue;
        const uint32_t kind = properties + i * kPropertiesSize;
        // Never fewer objects than with 12 racers: some items are made without asking the limit (the chaos options, the item cycler).
        Memory::Write32(kind + kPool, std::max(Memory::Read32(kind + kPool), ItemLimitNumbers::Pool(i, 0)));
        // The game adds two to this for a triple item, so 0 would still let item rain bring two of them.
        if (g_own[i] == 0) Memory::Write32(kind + kBoxes, 0);
    }
}

bool ParseArgument(std::string_view arg) {
    constexpr std::string_view kStart = "--item-limits=";
    if (!arg.starts_with(kStart)) return false;
    const std::string_view text = arg.substr(kStart.size());
    const auto limits = text.empty() ? std::nullopt : ItemLimitNumbers::Parse(text);
    if (!limits) {
        throw std::invalid_argument("--item-limits expects item:number,... with 0 to 30000, for example banana:500,bomb:0. Items: green, red, banana, mushroom, star, "
                                    "blueshell, lightning, fakebox, mega, bomb, blooper, pow, golden, bullet, cloud");
    }
    std::lock_guard lock(g_lock);
    g_thisRun = limits;
    return true;
}

// F10, Items, "Most of each item" (settings_menu.h).
namespace {

void Save() {
    if (!g_unsaved) return;
    std::string text;
    {
        std::lock_guard lock(g_lock);
        text = ItemLimitNumbers::Text(Setting());
    }
    RuntimeConfigFile::WriteSetting("local_vs", "item_limits", RuntimeConfigFile::FormatString(text));
    g_unsaved = false;
}

void Draw(float) {
    if (!ImGui::IsAnyItemActive()) Save();  // not at every key while a number is typed
    Limits limits;
    bool thisRun = false;
    {
        std::lock_guard lock(g_lock);
        limits = Setting();
        thisRun = g_thisRun.has_value();
    }
    const uint32_t racers = uint32_t(std::max(LocalVs::WantedCount(), 1));
    ImGui::TextUnformatted("How many of an item there may be at once, on the road and in hands. Over that the boxes give something else. 0 = none. Offline, from the next race.");
    ImGui::TextUnformatted("More of an item is not the same as more often: how often the boxes give it is set in \"Item odds\".");
    ImGui::Text("Grey: the usual number with the %s racers you have set.", Grouped(racers).c_str());
    if (thisRun) ImGui::TextUnformatted("This run was started with numbers of its own (--item-limits): those count until you close the game.");
    bool changed = false;
    ImGui::BeginDisabled(limits == ItemLimitNumbers::AllNormal());
    if (ImGui::Button("Back to normal")) {
        limits = ItemLimitNumbers::AllNormal();
        changed = true;
    }
    ImGui::EndDisabled();
    const ItemLimitNumbers::Plan plan = ItemLimitNumbers::MakePlan(limits, racers, RoomFor(racers, false));
    ImGui::PushTextWrapPos(-1.0f);  // text in a table's columns does not wrap
    if (ImGui::BeginTable("limits", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("Item");
        ImGui::TableSetupColumn("Normal");
        ImGui::TableSetupColumn("Most at once");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < kKinds; ++i) {
            const uint32_t usual = ItemLimitNumbers::Usual(i, racers);
            // Past 12 racers each human racer has a place of their own for these four (item_limits.cpp).
            const std::string normally = Grouped(usual) + (ItemLimitNumbers::IsField(i) && racers > 12 ? " and 1 for you" : "");
            ImGui::PushID(int(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(kKind[i].name);
            ImGui::TableNextColumn();
            bool normal = limits[i] < 0;
            if (ImGui::Checkbox("##normal", &normal)) {
                limits[i] = normal ? ItemLimitNumbers::kNormal : int(usual);
                changed = true;
            }
            ImGui::TableNextColumn();
            if (limits[i] < 0) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", normally.c_str());
            } else {
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.85f, 0.3f, 1.0f));
                if (ImGui::InputInt("##most", &limits[i], 10, 100)) {
                    const int least = i == ItemLimitNumbers::kMushroom ? ItemLimitNumbers::kLeastMushrooms : 0;
                    limits[i] = std::clamp(limits[i], least, int(std::max(usual, ItemLimitNumbers::kMostUseful)));
                    changed = true;
                }
                ImGui::PopStyleColor();
                ImGui::SameLine();
                ImGui::TextDisabled("(normally %s)", normally.c_str());
                if (plan.limits[i] >= 0 && plan.limits[i] < limits[i]) {
                    ImGui::SameLine();
                    if (uint32_t(plan.limits[i]) > usual) ImGui::Text("With this many racers only %s fit.", Grouped(uint32_t(plan.limits[i])).c_str());
                    else ImGui::TextUnformatted("With this many racers there is no room for more.");
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopTextWrapPos();
    ImGui::TextUnformatted("Triple shells, bananas and mushrooms can go two over the number.");
    ImGui::Text("Mushrooms: %d or more. They are what a box gives when there is no room for anything else.", ItemLimitNumbers::kLeastMushrooms);
    if (changed) {
        std::lock_guard lock(g_lock);
        Setting() = limits;
        g_unsaved = true;
    }
}

} // namespace

void BindSettings() {
    SettingsMenu::Bind("local_vs.item_limits", {.shown = BaseGame,
                                                .changed = [] {
                                                    std::lock_guard lock(g_lock);
                                                    return Setting() != ItemLimitNumbers::AllNormal();
                                                },
                                                .reset = [] {
                                                    {
                                                        std::lock_guard lock(g_lock);
                                                        Setting() = ItemLimitNumbers::AllNormal();
                                                    }
                                                    g_unsaved = true;
                                                    Save();
                                                },
                                                .draw = Draw,
                                                .leave = Save});
}

} // namespace ItemOwnLimits
