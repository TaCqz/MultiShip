// F-046 Pass 2 verification: Token Shuffle (tokensanity, RSK_SHUFFLE_TOKENS) end-to-end in the
// generator. RSK_SHUFFLE_TOKENS is on the honored-settings allowlist; Fill::IsShuffled pools GS
// token locations per mode using each location's `dungeon` flag. Asserts, non-zero exit on failure:
//
//   1. OFF pools no GS token (they stay at their vanilla locations, collected in-world).
//   2. DUNGEONS / OVERWORLD / ALL each pool the right set: every shuffled GS location vacates its
//      RG_GOLD_SKULLTULA_TOKEN into the pool, so counting placed tokens counts the shuffled GS
//      locations. The three modes PARTITION (All == Dungeons + Overworld), All == 100 GS x 2 worlds,
//      and Dungeons != Overworld (disjoint sets).
//   3. Tokens shuffle CROSS-WORLD (a placed token owned by the other world), stay jointly beatable,
//      ship the per-mode value unchanged, and generate deterministically.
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

int countToken(const SeedFile::SeedData& sd) {
    int n = 0;
    for (const auto& p : sd.placements)
        if (p.item == RG_GOLD_SKULLTULA_TOKEN) ++n;
    return n;
}

int countTokenCrossWorld(const SeedFile::SeedData& sd) {
    int n = 0;
    for (const auto& p : sd.placements)
        if (p.item == RG_GOLD_SKULLTULA_TOKEN && p.locWorld != p.ownerWorld) ++n;
    return n;
}

Generator::Options optsFor(uint16_t mode) {
    Generator::Options o;
    o.seed = 0xC0FFEEULL;
    o.players = { "Mori", "TaCqz" };
    o.settings = { { (uint16_t)RSK_SHUFFLE_TOKENS, mode } };
    return o;
}

} // namespace

int main() {
    std::printf("=== Token Shuffle per mode ===\n");
    Generator::Output off  = Generator::Generate(optsFor(RO_TOKENSANITY_OFF));
    Generator::Output dung = Generator::Generate(optsFor(RO_TOKENSANITY_DUNGEONS));
    Generator::Output ow   = Generator::Generate(optsFor(RO_TOKENSANITY_OVERWORLD));
    Generator::Output all  = Generator::Generate(optsFor(RO_TOKENSANITY_ALL));

    const int nOff = countToken(off.seed), nDung = countToken(dung.seed);
    const int nOw = countToken(ow.seed), nAll = countToken(all.seed);
    std::printf("  pooled GS tokens: off=%d dungeons=%d overworld=%d all=%d\n", nOff, nDung, nOw, nAll);

    check(off.beatable && dung.beatable && ow.beatable && all.beatable, "every token mode is jointly beatable");

    check(nOff == 0, "Off pools no GS token (stay vanilla)");
    check(nDung > 0, "Dungeons pools the dungeon GS tokens");
    check(nOw > 0, "Overworld pools the overworld GS tokens");
    check(nDung != nOw, "Dungeons and Overworld pool different (disjoint) sets");
    check(nAll == nDung + nOw, "All == Dungeons + Overworld (the modes partition the GS tokens)");
    check(nAll == 200, "All pools every GS token (100 per world x 2 worlds)");

    check(countTokenCrossWorld(all.seed) > 0, "GS tokens shuffle across worlds (cross-world)");

    check(shipped(off.seed, RSK_SHUFFLE_TOKENS) == RO_TOKENSANITY_OFF, "shipped Off");
    check(shipped(dung.seed, RSK_SHUFFLE_TOKENS) == RO_TOKENSANITY_DUNGEONS, "shipped Dungeons (per-mode, not folded)");
    check(shipped(ow.seed, RSK_SHUFFLE_TOKENS) == RO_TOKENSANITY_OVERWORLD, "shipped Overworld (per-mode)");
    check(shipped(all.seed, RSK_SHUFFLE_TOKENS) == RO_TOKENSANITY_ALL, "shipped All");

    Generator::Output all2 = Generator::Generate(optsFor(RO_TOKENSANITY_ALL));
    check(SamePlacements(all.seed, all2.seed), "All-tokens seed is deterministic");

    std::printf("\n%s (%d failure(s))\n", failures == 0 ? "ALL PASS" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
