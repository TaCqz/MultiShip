// F-053 verification: OoTR-style gossip-stone hint generation end-to-end in the generator.
// The three gossip settings (RSK_GOSSIP_STONE_HINTS / RSK_HINT_CLARITY / RSK_HINT_DISTRIBUTION)
// are honored, and the generator ships a v5 per-gossip-stone hint block. Asserts (non-zero exit
// on any failure):
//
//   1. No Hints => empty gossip-hint block (vanilla gossip text in-game).
//   2. Useless => every stone is a junk hint (no WOTH / foolish / item hints).
//   3. Balanced / Strong / Very Strong => real WOTH + foolish + item hints appear, and the
//      non-junk hint count scales up with the tier (Useless 0 < Balanced <= Strong; Very Strong > 0).
//   4. CLASSIFICATION MATCHES REACHABILITY: for every shipped WOTH hint, withholding that area's
//      contents makes Ganon unreachable in some world (the area really is required); for every
//      foolish hint, the goal is still reachable (the area really is barren). WOTH / foolish areas
//      are disjoint. (Re-checked via HintGen::GoalReachableWithoutArea.)
//   5. Cross-world aware: some hint references the other world's area/location/item (owner-labelled
//      by the client).
//   6. Determinism: same (seed, settings) => byte-identical hint block.
//   7. The v5 seed round-trips through WriteMultiship/ReadMultiship, and an older (v4) file still
//      loads (with an empty gossip-hint block).
//
// Standalone: the engine is dependency-free, so this links only multiship_rando.
#include "rando/Generator.h"
#include "rando/HintGen.h"
#include "rando/SeedFile.h"
#include "rando/randomizerEnums.h"

#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool cond, const char* what) {
    std::printf("  [%s] %s\n", cond ? "OK" : "FAIL", what);
    if (!cond) ++failures;
}

Generator::Options optsFor(uint16_t gsMode, uint16_t clarity, uint16_t dist) {
    Generator::Options o;
    o.seed = 0xF00D53ULL;  // F-053
    o.players = { "Mori", "TaCqz" };
    o.settings = {
        { (uint16_t)RSK_GOSSIP_STONE_HINTS, gsMode },
        { (uint16_t)RSK_HINT_CLARITY, clarity },
        { (uint16_t)RSK_HINT_DISTRIBUTION, dist },
    };
    return o;
}

struct Counts { int junk = 0, woth = 0, foolish = 0, item = 0, itemArea = 0, trial = 0, total = 0; };
Counts countHints(const SeedFile::SeedData& sd) {
    Counts c;
    for (const auto& h : sd.gossipHints) {
        ++c.total;
        switch (h.type) {
            case SeedFile::GHT_JUNK:      ++c.junk; break;
            case SeedFile::GHT_WOTH:      ++c.woth; break;
            case SeedFile::GHT_FOOLISH:   ++c.foolish; break;
            case SeedFile::GHT_ITEM:      ++c.item; break;
            case SeedFile::GHT_ITEM_AREA: ++c.itemArea; break;
            case SeedFile::GHT_TRIAL:     ++c.trial; break;
        }
    }
    return c;
}
int nonJunk(const Counts& c) { return c.total - c.junk; }

bool sameHints(const std::vector<SeedFile::GossipHint>& a, const std::vector<SeedFile::GossipHint>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i]; const auto& y = b[i];
        if (x.stoneWorld != y.stoneWorld || x.stone != y.stone || x.type != y.type || x.area != y.area ||
            x.check != y.check || x.item != y.item || x.world != y.world || x.itemWorld != y.itemWorld ||
            x.arg != y.arg)
            return false;
    }
    return true;
}

// Re-verify each WOTH/foolish hint against the reachability replay (must run right after Generate,
// while the global ctx still holds this seed's settings). Returns false on any mismatch.
bool verifyClassification(const Generator::Output& out, int numWorlds) {
    int checkedWoth = 0, checkedFoolish = 0;
    for (const auto& h : out.seed.gossipHints) {
        if (h.type == SeedFile::GHT_WOTH) {
            bool reachable = HintGen::GoalReachableWithoutArea(out.seed.seed, numWorlds, out.seed.placements,
                                                              out.startWith, h.area, h.world);
            if (reachable) { std::printf("    WOTH area#%d w%d NOT required!\n", (int)h.area, h.world); return false; }
            ++checkedWoth;
        } else if (h.type == SeedFile::GHT_FOOLISH) {
            bool reachable = HintGen::GoalReachableWithoutArea(out.seed.seed, numWorlds, out.seed.placements,
                                                              out.startWith, h.area, h.world);
            if (!reachable) { std::printf("    FOOLISH area#%d w%d actually required!\n", (int)h.area, h.world); return false; }
            ++checkedFoolish;
        }
    }
    std::printf("    (re-verified %d WOTH + %d foolish hints against reachability)\n", checkedWoth, checkedFoolish);
    return true;
}

bool hasCrossWorld(const SeedFile::SeedData& sd) {
    for (const auto& h : sd.gossipHints) {
        if (h.type == SeedFile::GHT_WOTH || h.type == SeedFile::GHT_FOOLISH || h.type == SeedFile::GHT_ITEM_AREA) {
            if (h.world != h.stoneWorld) return true;
        }
        if (h.type == SeedFile::GHT_ITEM || h.type == SeedFile::GHT_ITEM_AREA) {
            if (h.itemWorld != h.stoneWorld) return true;
        }
    }
    return false;
}

// Hand-built minimal v4 file (no players/placements/settings/prices) to prove older seeds still load.
void writeMinimalV4(const char* path) {
    std::FILE* f = std::fopen(path, "wb");
    auto u8 = [&](uint8_t v) { std::fwrite(&v, 1, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u64 = [&](uint64_t v) { std::fwrite(&v, 8, 1, f); };
    std::fwrite("MSHP", 1, 4, f);
    u32(4);        // version
    u64(0);        // seed
    u8(0);         // seedId length 0 (v3+)
    u8(0);         // numWorlds 0
    u32(0);        // placementCount
    u16(0);        // settingCount (v3+)
    u16(0);        // shopPriceCount (v4+)
    std::fclose(f);
}

} // namespace

int main() {
    const int nW = 2;

    std::printf("=== No Hints => empty block ===\n");
    Generator::Output none = Generator::Generate(optsFor(RO_GOSSIP_STONES_NONE, RO_HINT_CLARITY_CLEAR, RO_HINT_DIST_BALANCED));
    check(none.beatable, "No Hints seed jointly beatable");
    check(none.seed.gossipHints.empty(), "No Hints => no gossip hints shipped");
    check(none.gossipHints == 0, "reported gossip-hint count is 0");

    std::printf("=== Useless => all junk ===\n");
    Generator::Output useless = Generator::Generate(optsFor(RO_GOSSIP_STONES_NEED_NOTHING, RO_HINT_CLARITY_CLEAR, RO_HINT_DIST_USELESS));
    Counts cUseless = countHints(useless.seed);
    std::printf("  useless: total=%d junk=%d woth=%d foolish=%d item=%d itemArea=%d\n",
                cUseless.total, cUseless.junk, cUseless.woth, cUseless.foolish, cUseless.item, cUseless.itemArea);
    check(cUseless.total > 0, "Useless still populates stones");
    check(nonJunk(cUseless) == 0, "Useless => every hint is junk (no WOTH/foolish/item)");

    std::printf("=== Balanced ===\n");
    Generator::Output bal = Generator::Generate(optsFor(RO_GOSSIP_STONES_NEED_NOTHING, RO_HINT_CLARITY_CLEAR, RO_HINT_DIST_BALANCED));
    Counts cBal = countHints(bal.seed);
    std::printf("  balanced: total=%d junk=%d woth=%d foolish=%d item=%d itemArea=%d trial=%d\n",
                cBal.total, cBal.junk, cBal.woth, cBal.foolish, cBal.item, cBal.itemArea, cBal.trial);
    check(cBal.woth > 0, "Balanced emits WOTH hints");
    check(cBal.foolish > 0, "Balanced emits foolish hints");
    check(cBal.item + cBal.itemArea > 0, "Balanced emits item-location / item-area hints");
    check(verifyClassification(bal, nW), "Balanced WOTH/foolish match the reachability replay");
    check(hasCrossWorld(bal.seed), "Balanced has at least one cross-world hint");

    std::printf("=== Strong ===\n");
    Generator::Output strong = Generator::Generate(optsFor(RO_GOSSIP_STONES_NEED_STONE, RO_HINT_CLARITY_AMBIGUOUS, RO_HINT_DIST_STRONG));
    Counts cStrong = countHints(strong.seed);
    std::printf("  strong: total=%d junk=%d woth=%d foolish=%d item=%d itemArea=%d\n",
                cStrong.total, cStrong.junk, cStrong.woth, cStrong.foolish, cStrong.item, cStrong.itemArea);
    check(cStrong.woth > 0 && cStrong.foolish > 0, "Strong emits WOTH + foolish hints");
    check(nonJunk(cStrong) >= nonJunk(cBal), "Strong has at least as many non-junk hints as Balanced");
    check(verifyClassification(strong, nW), "Strong WOTH/foolish match the reachability replay");

    std::printf("=== Very Strong ===\n");
    Generator::Output vs = Generator::Generate(optsFor(RO_GOSSIP_STONES_NEED_TRUTH, RO_HINT_CLARITY_OBSCURE, RO_HINT_DIST_VERY_STRONG));
    Counts cVs = countHints(vs.seed);
    std::printf("  very strong: total=%d junk=%d woth=%d foolish=%d item=%d itemArea=%d\n",
                cVs.total, cVs.junk, cVs.woth, cVs.foolish, cVs.item, cVs.itemArea);
    check(nonJunk(cVs) > 0, "Very Strong emits non-junk hints");
    check(verifyClassification(vs, nW), "Very Strong WOTH/foolish match the reachability replay");

    std::printf("=== Determinism ===\n");
    Generator::Output d1 = Generator::Generate(optsFor(RO_GOSSIP_STONES_NEED_NOTHING, RO_HINT_CLARITY_CLEAR, RO_HINT_DIST_STRONG));
    Generator::Output d2 = Generator::Generate(optsFor(RO_GOSSIP_STONES_NEED_NOTHING, RO_HINT_CLARITY_CLEAR, RO_HINT_DIST_STRONG));
    check(sameHints(d1.seed.gossipHints, d2.seed.gossipHints), "same settings => identical gossip hints");

    std::printf("=== v5 round-trip + v4 back-compat ===\n");
    const char* v5path = "hints_v5_roundtrip.multiship";
    std::string err;
    check(SeedFile::WriteMultiship(v5path, bal.seed, err), "v5 write ok");
    SeedFile::SeedData reloaded;
    check(SeedFile::ReadMultiship(v5path, reloaded, err), "v5 read ok");
    check((int)reloaded.version == (int)SeedFile::kVersion, "reloaded version is current (v5)");
    check(sameHints(bal.seed.gossipHints, reloaded.gossipHints), "gossip hints survive the v5 round-trip");
    check(SeedFile::SerializeToBytes(bal.seed).size() > 0, "SerializeToBytes non-empty");

    const char* v4path = "hints_v4_compat.multiship";
    writeMinimalV4(v4path);
    SeedFile::SeedData old;
    check(SeedFile::ReadMultiship(v4path, old, err), "older v4 file still loads");
    check(old.version == 4, "v4 file reports version 4");
    check(old.gossipHints.empty(), "v4 file yields an empty gossip-hint block");
    std::remove(v5path);
    std::remove(v4path);

    std::printf("\n%s (%d failure(s))\n", failures == 0 ? "ALL PASS" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
