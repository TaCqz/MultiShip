// F-047 verification: Tab 4 "Traps" ice-trap quantity settings end-to-end in the generator.
// RSK_BASE_ICE_TRAPS / RSK_ADDITIONAL_ICE_TRAPS / RSK_ICE_TRAP_PERCENT are honored; the
// finishing step reseeds junk placements into ice traps with a count computed from them,
// mirroring SoH's item_pool.cpp. Asserts (non-zero exit on any failure):
//
//   1. OFF (base off, additional 0, percent 0) => zero ice traps.
//   2. BASE ON alone => 6 (1 fixed + Gerudo Training Ground + Ganon's Castle, both vanilla
//      here since MultiShip has no Master-Quest dungeons).
//   3. ADDITIONAL drives the count 1:1 (base off), and stacks on top of the base.
//   4. PERCENT is monotonic (0 < 50 < 100) and 100 converts EVERY remaining junk slot,
//      independent of base/additional (the ice-trap settings don't branch the fill, so the
//      junk count is fixed for the seed).
//   5. Every configuration stays jointly beatable (only junk is ever reseeded), the three
//      values ship verbatim (write-back), and generation is deterministic.
//
// Standalone: the engine is dependency-free, so this links only multiship_rando.
#include "rando/Generator.h"
#include "rando/SeedFile.h"
#include "rando/randomizerEnums.h"

#include <cstdio>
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

int countIceTraps(const SeedFile::SeedData& sd) {
    int n = 0;
    for (const auto& p : sd.placements)
        if (p.item == RG_ICE_TRAP) ++n;
    return n;
}

// All three ice-trap settings are set explicitly so each case is independent of the baked
// default (Base Ice Traps On). The seed + players match the other smokes.
Generator::Options optsFor(uint16_t base, uint16_t additional, uint16_t percent) {
    Generator::Options o;
    o.seed = 0xC0FFEEULL;
    o.players = { "Mori", "TaCqz" };
    o.settings = {
        { (uint16_t)RSK_BASE_ICE_TRAPS, base },
        { (uint16_t)RSK_ADDITIONAL_ICE_TRAPS, additional },
        { (uint16_t)RSK_ICE_TRAP_PERCENT, percent },
    };
    return o;
}

} // namespace

int main() {
    std::printf("=== Ice traps: Off ===\n");
    Generator::Output off = Generator::Generate(optsFor(RO_GENERIC_OFF, 0, 0));
    check(off.beatable, "Off is jointly beatable");
    check(off.iceTraps == 0, "Off (base off, additional 0, percent 0) => no ice traps");
    check(countIceTraps(off.seed) == off.iceTraps, "Off: RG_ICE_TRAP placements match the reported count");

    std::printf("=== Ice traps: Base only ===\n");
    Generator::Output base = Generator::Generate(optsFor(RO_GENERIC_ON, 0, 0));
    check(base.beatable, "Base is jointly beatable");
    check(base.iceTraps == 6, "Base Ice Traps On alone => 6 (1 + Gerudo Training Ground + Ganon's Castle)");
    check(countIceTraps(base.seed) == 6, "Base: 6 RG_ICE_TRAP placements written");

    std::printf("=== Ice traps: Additional ===\n");
    Generator::Output add10 = Generator::Generate(optsFor(RO_GENERIC_OFF, 10, 0));
    Generator::Output add25 = Generator::Generate(optsFor(RO_GENERIC_OFF, 25, 0));
    check(add10.iceTraps == 10, "Additional 10 (base off) => 10 ice traps");
    check(add25.iceTraps == 25, "Additional 25 (base off) => 25 ice traps");
    check(add25.iceTraps > add10.iceTraps, "more Additional => more ice traps");
    Generator::Output baseAdd = Generator::Generate(optsFor(RO_GENERIC_ON, 10, 0));
    check(baseAdd.iceTraps == 16, "Base(6) + Additional(10) stack => 16 ice traps");

    std::printf("=== Ice traps: Percent ===\n");
    Generator::Output p0   = Generator::Generate(optsFor(RO_GENERIC_OFF, 0, 0));
    Generator::Output p50  = Generator::Generate(optsFor(RO_GENERIC_OFF, 0, 50));
    Generator::Output p100 = Generator::Generate(optsFor(RO_GENERIC_OFF, 0, 100));
    std::printf("  percent sweep (base off): 0%%=%d 50%%=%d 100%%=%d (100%% == total junk slots)\n",
                p0.iceTraps, p50.iceTraps, p100.iceTraps);
    check(p0.iceTraps == 0, "Percent 0 (base off) => no ice traps");
    check(p50.iceTraps > 0 && p50.iceTraps < p100.iceTraps, "Percent 50 is between 0 and all-junk");
    check(p100.beatable, "Percent 100 stays jointly beatable (only junk is reseeded)");
    check(countIceTraps(p100.seed) == p100.iceTraps, "Percent 100: placements match the reported count");
    // Percent 100 converts EVERY junk slot; the junk count is fixed for the seed (ice-trap
    // settings don't branch the fill), so base/additional cannot change the all-junk total.
    Generator::Output p100b = Generator::Generate(optsFor(RO_GENERIC_ON, 50, 100));
    check(p100.iceTraps == p100b.iceTraps, "Percent 100 => all junk, independent of base/additional");
    check(p100.iceTraps > base.iceTraps, "Percent 100 traps far more than the base 6");

    std::printf("=== Ice traps: shipped values + determinism ===\n");
    check(shipped(base.seed, RSK_BASE_ICE_TRAPS) == RO_GENERIC_ON, "Base Ice Traps shipped On");
    check(shipped(off.seed, RSK_BASE_ICE_TRAPS) == RO_GENERIC_OFF, "Base Ice Traps shipped Off");
    check(shipped(add25.seed, RSK_ADDITIONAL_ICE_TRAPS) == 25, "Additional shipped verbatim");
    check(shipped(p50.seed, RSK_ICE_TRAP_PERCENT) == 50, "Percent shipped verbatim");

    Generator::Output d1 = Generator::Generate(optsFor(RO_GENERIC_ON, 7, 30));
    Generator::Output d2 = Generator::Generate(optsFor(RO_GENERIC_ON, 7, 30));
    check(d1.iceTraps == d2.iceTraps, "same settings => same ice-trap count");
    check(SamePlacements(d1.seed, d2.seed), "same settings => identical placements");

    std::printf("\n%s (%d failure(s))\n", failures == 0 ? "ALL PASS" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
