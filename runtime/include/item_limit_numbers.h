#pragma once

// mkw100: the numbers behind "Most of each item" (hle/item_own_limits.h): the kinds, the text in Config.toml and --item-limits=, and how
// much of what somebody asks for has room in a race. Nothing of the game in here: tests/item_limit_numbers_tests.cpp.

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace ItemLimitNumbers {

// By ItemObjId. stock: the game's own limit, for 12 racers. needs: how many of it one item has at most (triple items). bytes: of one
// object with its models, sound, clip info and places in the scene's lists. These are ESTIMATES round the 3 KB an item takes on average
// (item_limits.cpp); a race with --item-limits=<kind>:5000 and one without show the real ones ("[race-heap] race start").
struct Kind { const char* key; const char* name; uint32_t stock, needs, bytes; };
inline constexpr size_t kKinds = 15;
inline constexpr std::array<Kind, kKinds> kKind{{
    {"green", "Green Shells", 12, 3, 4096}, {"red", "Red Shells", 8, 3, 4096}, {"banana", "Bananas", 16, 3, 4096},
    {"mushroom", "Mushrooms", 12, 3, 4096}, {"star", "Stars", 3, 1, 4096}, {"blueshell", "Blue Shells", 1, 1, 8192},
    {"lightning", "Lightning", 1, 1, 4096}, {"fakebox", "Fake Item Boxes", 6, 1, 6144}, {"mega", "Mega Mushrooms", 2, 1, 4096},
    {"bomb", "Bob-ombs", 3, 1, 8192}, {"blooper", "Bloopers", 1, 1, 4096}, {"pow", "POW Blocks", 1, 1, 4096},
    {"golden", "Golden Mushrooms", 2, 1, 4096}, {"bullet", "Bullet Bills", 1, 1, 4096}, {"cloud", "Thunder Clouds", 1, 1, 6144}}};
inline constexpr size_t kMushroom = 3;

// These hit many or everybody. Their usual limit does not grow with the field.
constexpr bool IsField(size_t kind) { return kind == 5 || kind == 6 || kind == 10 || kind == 11; }

using Limits = std::array<int, kKinds>;
inline constexpr int kNormal = -1;  // as it is without the setting
inline constexpr int kMostTyped = 30000;  // an object's number in its kind is a signed 16 bit one in the game
// Every object costs a little each frame, in use or not: nobody gets more than this of a kind, or than usual if that is more.
inline constexpr uint32_t kMostUseful = 5000;
// What a box gives when there is no room for anything else, so this kind cannot go below the game's own number.
inline constexpr int kLeastMushrooms = 12;
inline constexpr uint32_t kMostObjects = 60000;  // of all kinds: the game counts them in 16 bits

constexpr Limits AllNormal() {
    Limits limits{};
    for (int& limit : limits) limit = kNormal;
    return limits;
}

// "banana:500,bomb:0". An empty text is all normal. nullopt: not such a text.
inline std::optional<Limits> Parse(std::string_view rest) {
    Limits limits = AllNormal();
    while (!rest.empty()) {
        const size_t comma = rest.find(',');
        const std::string_view one = rest.substr(0, comma);
        rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
        const size_t colon = one.find(':');
        if (colon == std::string_view::npos) return std::nullopt;
        const auto kind = std::find_if(kKind.begin(), kKind.end(), [&](const Kind& k) { return one.substr(0, colon) == k.key; });
        const std::string_view number = one.substr(colon + 1);
        uint32_t most = 0;
        const auto read = std::from_chars(number.data(), number.data() + number.size(), most);
        if (kind == kKind.end() || number.empty() || read.ec != std::errc{} || read.ptr != number.data() + number.size() || most > uint32_t(kMostTyped)) return std::nullopt;
        limits[size_t(kind - kKind.begin())] = int(most);
    }
    return limits;
}

inline std::string Text(const Limits& limits) {
    std::string text;
    for (size_t i = 0; i < kKinds; ++i)
        if (limits[i] >= 0) text += (text.empty() ? "" : ",") + std::string(kKind[i].key) + ":" + std::to_string(limits[i]);
    return text;
}

// A limit of the game past 12 racers, scaled with the field and rounded up. share: of a hundred.
constexpr uint32_t Scaled(uint32_t stock, uint32_t racers, uint32_t share = 100) { return (stock * racers * share / 100 + 11) / 12; }
// What a race of so many has without the setting, without the places that only one racer may use and without the chaos options.
constexpr uint32_t Usual(size_t kind, uint32_t racers) { return racers <= 12 || IsField(kind) ? kKind[kind].stock : Scaled(kKind[kind].stock, racers); }
// The objects made for a limit: as the game works it out, and never fewer than with 12 racers, also where a limit is lower.
constexpr uint32_t Pool(size_t kind, uint32_t limit) { return std::max(limit, kKind[kind].stock) - 1 + kKind[kind].needs; }

// Free bytes for more objects in a race of so many racers, with some left for what differs from course to course. From the notes in
// docs/mkw100/racers-1024.md: about 365 MiB less 78 KB a racer, 512 MiB more in a game started for more than 4,096 (Memory::HasExtraRam2),
// and 120 KB a racer with balloons. Custom characters take more, nobody measured how much, so they leave less for items, and none past 4,096.
inline uint64_t Room(uint32_t racers, bool large, bool balloons, bool skins) {
    if (skins && racers > 4096) return 0;
    constexpr int64_t kKiB = 1024, kMiB = 1024 * kKiB;
    const int64_t all = (large ? 365 + 512 : 365) * kMiB, used = int64_t(racers) * (balloons ? 120 : 78) * kKiB;
    const int64_t kept = (skins ? 160 : 40) * kMiB + int64_t(racers) * 6 * kKiB;
    return uint64_t(std::max<int64_t>(all - used - kept, 0));
}

struct Plan {
    Limits limits = AllNormal();  // what the race gets
    bool cut = false;             // less than what was asked for
    uint32_t more = 0;            // objects beyond the usual number, all kinds together
    int64_t bytes = 0;            // what they take, less than 0 with fewer objects than usual
};

// What is over goes from all raised kinds alike: each gets the same share of what it was to have on top of its usual number.
inline Plan MakePlan(const Limits& wanted, uint32_t racers, uint64_t room) {
    Plan plan;
    std::array<uint32_t, kKinds> usual{};
    uint64_t objects = 0, added = 0, addedBytes = 0, freed = 0, freedBytes = 0;
    for (size_t i = 0; i < kKinds; ++i) {
        usual[i] = Usual(i, racers);
        objects += Pool(i, usual[i]);
        if (wanted[i] < 0) continue;
        uint32_t limit = std::min(uint32_t(wanted[i]), std::max(usual[i], kMostUseful));
        if (i == kMushroom) limit = std::max(limit, uint32_t(kLeastMushrooms));
        plan.limits[i] = int(limit);
        const uint32_t pool = Pool(i, limit), before = Pool(i, usual[i]);
        (pool > before ? added : freed) += pool > before ? pool - before : before - pool;
        (pool > before ? addedBytes : freedBytes) += uint64_t(pool > before ? pool - before : before - pool) * kKind[i].bytes;
    }
    const uint64_t places = kMostObjects + freed > objects ? kMostObjects + freed - objects : 0;
    constexpr uint64_t kWhole = 1 << 16;
    uint64_t part = kWhole;
    if (addedBytes > room + freedBytes) part = (room + freedBytes) * kWhole / addedBytes;
    if (added > places) part = std::min(part, places * kWhole / added);
    if (part < kWhole) {
        added = addedBytes = 0;
        for (size_t i = 0; i < kKinds; ++i) {
            if (plan.limits[i] < 0 || uint32_t(plan.limits[i]) <= usual[i]) continue;
            const uint32_t limit = usual[i] + uint32_t((uint32_t(plan.limits[i]) - usual[i]) * part / kWhole);
            plan.limits[i] = int(limit);
            added += Pool(i, limit) - Pool(i, usual[i]);
            addedBytes += uint64_t(Pool(i, limit) - Pool(i, usual[i])) * kKind[i].bytes;
        }
    }
    for (size_t i = 0; i < kKinds; ++i) plan.cut = plan.cut || (wanted[i] >= 0 && plan.limits[i] < wanted[i]);
    plan.more = uint32_t(added > freed ? added - freed : 0);
    plan.bytes = int64_t(addedBytes) - int64_t(freedBytes);
    return plan;
}

} // namespace ItemLimitNumbers
