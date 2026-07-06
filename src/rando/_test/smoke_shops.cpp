// F-046 Pass 3 verification: Shop Shuffle (shopsanity, RSK_SHOPSANITY + RSK_SHOPSANITY_COUNT) with
// per-shop count selection. Asserts, non-zero exit on failure:
//
//   1. OFF: no shop slot is selected or placed (shops stay fully vanilla, no self-placement).
//   2. SPECIFIC COUNT N: exactly N of each shop's 8 slots are selected (selection == N * 8 shops),
//      and EVERY shop slot is placed (selected slots hold a pooled item; the rest self-place their
//      OWN vanilla buy-item, own-world) so the client can render all 8 slots per shop.
//   3. RANDOM: each shop picks a per-shop random 1-7, so the selection total is in [8, 56], and
//      every slot is still placed.
//   4. Selected slots can hold cross-world items; every mode is beatable; the mode + count ship
//      per-mode (no fold); generation is deterministic.
//
// Uses Fill::ShopShuffledSlotsForTest() (the exact selection from the last Generate) + kLocations
// (the shop-slot set + vanilla buy-items). Standalone: links only multiship_rando.
#include "rando/Generator.h"
#include "rando/SeedFile.h"
#include "rando/Fill.h"
#include "rando/MetaData.h"
#include "rando/randomizerEnums.h"

#include <cstdio>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

int failures = 0;
void check(bool cond, const char* what) {
    std::printf("  [%s] %s\n", cond ? "OK" : "FAIL", what);
    if (!cond) ++failures;
}

bool SamePlacements(const SeedFile::SeedData& a, const SeedFile::SeedData& b) {
    if (a.placements.size() != b.placements.size()) return false;
    for (size_t i = 0; i < a.placements.size(); ++i) {
        const auto& x = a.placements[i];
        const auto& y = b.placements[i];
        if (x.loc != y.loc || x.locWorld != y.locWorld || x.item != y.item || x.ownerWorld != y.ownerWorld)
            return false;
    }
    return true;
}

int shipped(const SeedFile::SeedData& sd, RandomizerSettingKey key) {
    for (const auto& s : sd.settings)
        if (s.key == (uint16_t)key) return (int)s.value;
    return -1;
}

std::unordered_set<int> gShopSlots;        // every LC_SHOP RandomizerCheck
std::unordered_map<int, int> gShopVanilla; // RC -> its vanilla RG_BUY_* item
void initShopData() {
    for (int i = 0; i < kLocationCount; ++i)
        if (kLocations[i].category == LC_SHOP && kLocations[i].vanilla != RG_NONE) {
            gShopSlots.insert((int)kLocations[i].rc);
            gShopVanilla[(int)kLocations[i].rc] = (int)kLocations[i].vanilla;
        }
}

int countShopPlacements(const SeedFile::SeedData& sd) {
    int n = 0;
    for (const auto& p : sd.placements)
        if (gShopSlots.count((int)p.loc)) ++n;
    return n;
}

Generator::Options optsFor(uint16_t mode, uint16_t count) {
    Generator::Options o;
    o.seed = 0xC0FFEEULL;
    o.players = { "Mori", "TaCqz" };
    o.settings = { { (uint16_t)RSK_SHOPSANITY, mode }, { (uint16_t)RSK_SHOPSANITY_COUNT, count } };
    return o;
}

} // namespace

int main() {
    initShopData();
    std::printf("=== Shop Shuffle ===\n  %zu shop slots in the engine\n", gShopSlots.size());
    check(gShopSlots.size() == 64, "engine has 64 shop slots (8 shops x 8)");

    // 1. Off
    Generator::Output off = Generator::Generate(optsFor(RO_SHOPSANITY_OFF, 4));
    std::vector<int> offSel = Fill::ShopShuffledSlotsForTest();
    check(off.beatable, "Off is jointly beatable");
    check(offSel.empty(), "Off selects no shop slot");
    check(countShopPlacements(off.seed) == 0, "Off places no shop slot (shops fully vanilla)");
    check(shipped(off.seed, RSK_SHOPSANITY) == RO_SHOPSANITY_OFF, "Off shipped");

    // 2. Specific Count 3
    Generator::Output c3 = Generator::Generate(optsFor(RO_SHOPSANITY_SPECIFIC_COUNT, 3));
    std::vector<int> c3selVec = Fill::ShopShuffledSlotsForTest();
    std::unordered_set<int> c3sel(c3selVec.begin(), c3selVec.end());
    check(c3.beatable, "Specific Count 3 is jointly beatable");
    check(c3sel.size() == 3 * 8, "Specific Count 3 selects 3 slots x 8 shops = 24");
    check(countShopPlacements(c3.seed) == 64 * 2, "all 64 shop slots placed per world (2 worlds = 128)");
    check(shipped(c3.seed, RSK_SHOPSANITY) == RO_SHOPSANITY_SPECIFIC_COUNT, "Specific Count shipped (not folded)");
    check(shipped(c3.seed, RSK_SHOPSANITY_COUNT) == 3, "count 3 shipped");
    int selPlaced = 0, selCrossWorld = 0, selfVanilla = 0;
    for (const auto& p : c3.seed.placements) {
        if (!gShopSlots.count((int)p.loc)) continue;
        if (c3sel.count((int)p.loc)) {
            ++selPlaced;
            if (p.locWorld != p.ownerWorld) ++selCrossWorld;
        } else if ((int)p.item == gShopVanilla[(int)p.loc] && p.locWorld == p.ownerWorld) {
            ++selfVanilla;
        }
    }
    check(selPlaced == 24 * 2, "every selected slot is placed (both worlds)");
    check(selfVanilla == (8 - 3) * 8 * 2, "non-selected slots self-place their own vanilla buy-item, own-world");
    check(selCrossWorld > 0, "selected shop slots can hold cross-world items");

    // 3. Specific Count 7 (max)
    Generator::Output c7 = Generator::Generate(optsFor(RO_SHOPSANITY_SPECIFIC_COUNT, 7));
    check(c7.beatable, "Specific Count 7 is jointly beatable");
    check(Fill::ShopShuffledSlotsForTest().size() == 7 * 8, "Specific Count 7 selects 56");

    // 4. Random (per-shop 1-7)
    Generator::Output rnd = Generator::Generate(optsFor(RO_SHOPSANITY_RANDOM, 4));
    std::vector<int> rndSel = Fill::ShopShuffledSlotsForTest();
    std::printf("  random selection total: %zu (expect 8..56)\n", rndSel.size());
    check(rnd.beatable, "Random is jointly beatable");
    check(rndSel.size() >= 8 && rndSel.size() <= 56, "Random selects a per-shop 1-7 (total in [8,56])");
    check(countShopPlacements(rnd.seed) == 64 * 2, "Random: every shop slot still placed");
    check(shipped(rnd.seed, RSK_SHOPSANITY) == RO_SHOPSANITY_RANDOM, "Random shipped (not folded)");

    // 5. Determinism
    Generator::Output c3b = Generator::Generate(optsFor(RO_SHOPSANITY_SPECIFIC_COUNT, 3));
    check(SamePlacements(c3.seed, c3b.seed), "Specific Count seed is deterministic");

    // 6. Prices (F-046 Pass 3 Bug 3). A shuffled slot gets a per-check price the fill runs its
    //    affordability gate under and ships to the client; non-selected slots ship none (vanilla).
    check(off.seed.shopPrices.empty(), "Off ships no shop prices");
    std::printf("  Specific Count 3 shipped %zu shop prices\n", c3.seed.shopPrices.size());
    check(c3.seed.shopPrices.size() == c3sel.size(), "one price per selected slot (24)");

    std::unordered_map<int, int> c3price;
    bool allMult5 = true, allInRange = true, onlySelected = true;
    int aboveBase = 0, maxPrice = 0;
    for (const auto& sp : c3.seed.shopPrices) {
        c3price[(int)sp.check] = (int)sp.price;
        if (sp.price % 5 != 0) allMult5 = false;
        if (sp.price > 500) allInRange = false;          // never exceeds the giant-wallet cap
        if (!c3sel.count((int)sp.check)) onlySelected = false;
        if (sp.price > 99) ++aboveBase;                  // needs more than the base wallet
        if ((int)sp.price > maxPrice) maxPrice = (int)sp.price;
    }
    check(allMult5, "every price is a multiple of 5");
    check(allInRange, "every price is within the giant-wallet cap (<= 500)");
    check(onlySelected, "prices are shipped only for selected slots");
    check((int)c3price.size() == (int)c3.seed.shopPrices.size(), "no duplicate priced slots");
    std::printf("  %d/%zu priced slots cost > 99 (max %d)\n", aboveBase, c3.seed.shopPrices.size(), maxPrice);
    check(aboveBase > 0, "the spread reaches beyond the base wallet (affordability logic exercised)");

    // Prices are deterministic (per-check seeded), so the re-run matches slot-for-slot.
    bool samePrices = c3b.seed.shopPrices.size() == c3.seed.shopPrices.size();
    for (const auto& sp : c3b.seed.shopPrices)
        if (c3price.find((int)sp.check) == c3price.end() || c3price[(int)sp.check] != (int)sp.price)
            samePrices = false;
    check(samePrices, "shop prices are deterministic");

    // Round-trip through the seed file: prices survive write/read unchanged.
    {
        SeedFile::SeedData rt;
        std::string err;
        std::string bytes = SeedFile::SerializeToBytes(c3.seed);
        // Write to a temp file + read back (exercises the real file path + version gate).
        const char* tmp = "smoke_shops_roundtrip.multiship";
        bool wrote = SeedFile::WriteMultiship(tmp, c3.seed, err);
        bool readb = wrote && SeedFile::ReadMultiship(tmp, rt, err);
        std::remove(tmp);
        check(readb, "seed file round-trips (v4)");
        bool priceMatch = readb && rt.shopPrices.size() == c3.seed.shopPrices.size();
        if (readb)
            for (const auto& sp : rt.shopPrices)
                if (c3price.find((int)sp.check) == c3price.end() || c3price[(int)sp.check] != (int)sp.price)
                    priceMatch = false;
        check(priceMatch, "shop prices survive the seed-file round-trip");
        check(!bytes.empty(), "wire serialization is non-empty");
    }

    // 7. Prices must not strand progression across seeds. The affordability gate
    //    (GetCheckPrice() <= GetWalletCapacity()) runs during the fill, so a too-aggressive price
    //    distribution could lock a seed; sweep several seeds at a mid count to confirm it doesn't.
    int beatableSeeds = 0, sweep = 0;
    for (uint64_t s = 1; s <= 6; ++s) {
        Generator::Options o = optsFor(RO_SHOPSANITY_SPECIFIC_COUNT, 5);
        o.seed = s * 0x1000193ULL + 0xABCDULL;
        ++sweep;
        if (Generator::Generate(o).beatable) ++beatableSeeds;
    }
    std::printf("  price-sweep: %d/%d seeds beatable at Specific Count 5\n", beatableSeeds, sweep);
    check(beatableSeeds == sweep, "every swept seed stays beatable with real shop prices");

    // 8. Full Wallets + shopsanity: GetWalletCapacity returns max from the start, so the price gate
    //    is always satisfied — the combo must still generate + stay beatable (exercises that path).
    {
        Generator::Options o = optsFor(RO_SHOPSANITY_SPECIFIC_COUNT, 6);
        o.settings.push_back({ (uint16_t)RSK_FULL_WALLETS, RO_GENERIC_ON });
        o.seed = 0xFACADEULL;
        check(Generator::Generate(o).beatable, "Full Wallets + shopsanity stays beatable");
    }

    std::printf("\n%s (%d failure(s))\n", failures == 0 ? "ALL PASS" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
