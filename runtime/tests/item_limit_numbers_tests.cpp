#include "item_limit_numbers.h"

#include <cstdint>
#include <iostream>
#include <string>

namespace {

using namespace ItemLimitNumbers;

int g_failed = 0;
void Check(bool ok, const char* what) {
    if (ok) return;
    std::cerr << "FAILED: " << what << '\n';
    ++g_failed;
}

Limits Of(const char* text) { return Parse(text).value_or(AllNormal()); }

void Texts() {
    Check(Parse("") == AllNormal(), "an empty text is all normal");
    const auto both = Parse("banana:500,bomb:0");
    Check(both && (*both)[2] == 500 && (*both)[9] == 0 && (*both)[0] == kNormal, "banana:500,bomb:0");
    Check(both && Text(*both) == "banana:500,bomb:0", "the text again");
    Check(Text(AllNormal()).empty(), "all normal is an empty text");
    Check(Of("cloud:3,green:30000")[14] == 3 && Of("cloud:3,green:30000")[0] == 30000, "the first and the last kind");
    for (const char* wrong : {"banana", "banana:", "banana:-1", "banana:30001", "banana:5x", "banana:1:2", "banana: 5", "apple:5", ":5", ",", "banana:5,,bomb:1", "banana:99999999999"})
        Check(!Parse(wrong), wrong);
}

void UsualNumbers() {
    for (size_t i = 0; i < kKinds; ++i) {
        Check(Usual(i, 12) == kKind[i].stock && Usual(i, 2) == kKind[i].stock, "12 racers and fewer have the game's own numbers");
        // The sum as item_limits.cpp had it before it came here.
        for (const uint32_t racers : {13u, 24u, 100u, 255u, 1000u, 1024u, 2500u, 4096u, 10240u})
            for (const uint32_t share : {60u, 100u})
                Check(Scaled(kKind[i].stock, racers, share) == (kKind[i].stock * racers * share / 100 + 12 - 1) / 12, "scaled as before");
        Check(!IsField(i) || Usual(i, 10240) == 1, "what hits everybody does not grow");
    }
    Check(Usual(2, 100) == 134 && Usual(2, 1000) == 1334, "bananas");
    Check(Pool(2, 16) == 18 && Pool(9, 3) == 3 && Pool(9, 0) == 3 && Pool(2, 1000) == 1002, "objects made for a limit");
}

uint64_t Objects(const Limits& limits, uint32_t racers) {
    uint64_t sum = 0;
    for (size_t i = 0; i < kKinds; ++i) sum += Pool(i, limits[i] < 0 ? Usual(i, racers) : uint32_t(limits[i]));
    return sum;
}

void Plans() {
    const Plan none = MakePlan(AllNormal(), 1000, Room(1000, false, false, false));
    Check(none.limits == AllNormal() && none.more == 0 && none.bytes == 0 && !none.cut, "nothing asked for");

    const Plan few = MakePlan(Of("banana:1000"), 12, Room(12, false, false, false));
    Check(few.limits[2] == 1000 && few.more == 984 && !few.cut, "1,000 bananas with 12 racers");

    const Plan less = MakePlan(Of("bomb:0,star:0,lightning:0"), 100, Room(100, false, false, false));
    Check(less.limits[9] == 0 && less.limits[4] == 0 && less.limits[6] == 0 && less.more == 0 && less.bytes < 0 && !less.cut, "fewer");

    const Plan mushrooms = MakePlan(Of("mushroom:0"), 100, Room(100, false, false, false));
    Check(mushrooms.limits[3] == kLeastMushrooms && !mushrooms.cut, "there are always some mushrooms");

    const Plan most = MakePlan(Of("banana:30000"), 100, Room(100, false, false, false));
    Check(most.limits[2] == int(kMostUseful) && most.cut, "never more than is of use");

    const Plan full = MakePlan(Of("banana:30000"), 10240, Room(10240, true, false, false));
    Check(Room(10240, true, false, false) == 0 && full.limits[2] == int(Usual(2, 10240)) && full.more == 0 && !full.bytes, "the largest race has no room");
    const Plan swapped = MakePlan(Of("bomb:0,bullet:3000"), 10240, 0);
    Check(swapped.limits[9] == 0 && swapped.limits[13] > int(Usual(13, 10240)) && swapped.bytes <= 0, "but one kind can have what another gives up");

    Check(Room(4096, false, false, false) == 0 && Room(5120, true, false, false) > 0, "a start for more than 4,096 has more memory");
    Check(Room(5000, true, false, true) == 0 && Room(1000, false, false, true) < Room(1000, false, false, false), "custom characters");

    // Everything at once, everywhere: never over the room, never over the number of objects, and what was raised stays at or over its usual number.
    for (const uint32_t racers : {1u, 2u, 12u, 13u, 100u, 255u, 1000u, 2048u, 2500u, 4096u, 5120u, 8192u, 10240u}) {
        for (const bool large : {false, true}) {
            if (racers > 4096 && !large) continue;
            Limits all{};
            all.fill(kMostTyped);
            const uint64_t room = Room(racers, large, false, false);
            const Plan plan = MakePlan(all, racers, room);
            Check(plan.bytes >= 0 && uint64_t(plan.bytes) <= room, "fits into memory");
            Check(Objects(plan.limits, racers) <= kMostObjects, "not too many objects");
            Check(Objects(plan.limits, racers) == Objects(AllNormal(), racers) + plan.more, "the objects added up");
            for (size_t i = 0; i < kKinds; ++i) Check(plan.limits[i] >= int(Usual(i, racers)) && Pool(i, uint32_t(plan.limits[i])) < 32768, "raised is not lowered");
        }
    }
}

} // namespace

int main() {
    Texts();
    UsualNumbers();
    Plans();
    return g_failed == 0 ? 0 : 1;
}
