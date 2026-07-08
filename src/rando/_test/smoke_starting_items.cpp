// F-048 verification: Tab 5 "Starting Items" is honored end-to-end by the generator. These keys are
// on the production honored-settings allowlist (Generator.cpp). The engine's job is twofold:
//
//   * Pool-affecting starting items (swords, ocarina, the 12 songs): when enabled AND their Tab 3
//     shuffle is on they are otherwise a shuffled placement, so the fill must REMOVE them from the
//     pool (granted at save init by the client instead) and treat them as available from sphere 0 in
//     logic — the seed must stay jointly beatable with the item never placed.
//   * Grant-only quantities (Deku Shield / sticks / nuts / beans, Starting Hearts, Starting GS
//     tokens): no pool edit. They ship verbatim; the seed stays beatable.
//
// Asserts, with non-zero exit on any failure:
//   1. DEFAULT BASELINE: no starting item is set, and with the Tab 3 shuffles on the swords / ocarinas
//      / songs ARE in the pool (the control the removals are measured against).
//   2. SWORD: start-with Kokiri/Master Sword (+ shuffle on) removes that sword from the pool, ships
//      On, stays beatable. Off leaves it pooled.
//   3. SONGS: start-with one song (+ songs Anywhere) removes exactly that song (both worlds) from the
//      pool; Song Locations (bijection) also removes it and stays beatable; starting ALL songs empties
//      the song pool yet stays beatable (proves the grant seeds logic — else song-gated checks strand).
//   4. OCARINA: Fairy removes ONE progressive ocarina per world (4 -> 2), Ocarina of Time removes both
//      (4 -> 0); both beatable.
//   5. GRANT-ONLY: Starting Hearts / GS tokens / consumables ship their value and stay beatable
//      without changing which pool items exist.
//   6. EVERYTHING ON together (all start items + the Tab 3 shuffles) is beatable, ships correctly, and
//      is deterministic.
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
        if (x.loc != y.loc || x.locWorld != y.locWorld || x.item != y.item ||
            x.ownerWorld != y.ownerWorld)
            return false;
    }
    return true;
}

int shipped(const SeedFile::SeedData& sd, RandomizerSettingKey key) {
    for (const auto& s : sd.settings)
        if (s.key == (uint16_t)key) return (int)s.value;
    return -1;
}

// How many placements hand out this exact item (across both worlds). An item removed from the pool
// (start-with) appears zero times; a normally-pooled item appears once per source location per world.
int countItem(const SeedFile::SeedData& sd, RandomizerGet rg) {
    int n = 0;
    for (const auto& p : sd.placements)
        if (p.item == (uint16_t)rg) ++n;
    return n;
}
bool itemInPool(const SeedFile::SeedData& sd, RandomizerGet rg) { return countItem(sd, rg) > 0; }

bool isSongItem(RandomizerGet rg) {
    switch (rg) {
        case RG_ZELDAS_LULLABY: case RG_EPONAS_SONG:     case RG_SARIAS_SONG:
        case RG_SUNS_SONG:      case RG_SONG_OF_TIME:    case RG_SONG_OF_STORMS:
        case RG_MINUET_OF_FOREST: case RG_BOLERO_OF_FIRE: case RG_SERENADE_OF_WATER:
        case RG_REQUIEM_OF_SPIRIT: case RG_NOCTURNE_OF_SHADOW: case RG_PRELUDE_OF_LIGHT:
            return true;
        default:
            return false;
    }
}

int countSongItems(const SeedFile::SeedData& sd) {
    int n = 0;
    for (const auto& p : sd.placements)
        if (isSongItem((RandomizerGet)p.item)) ++n;
    return n;
}

Generator::Options baseOpts() {
    Generator::Options o;
    o.seed = 0xC0FFEEULL;
    o.players = { "Mori", "TaCqz" };
    return o;
}

constexpr uint16_t kOn = 1;
constexpr uint16_t kOff = 0;

} // namespace

int main() {
    // --- 1. Default baseline + the control: Tab 3 shuffles on pool the swords/ocarina/songs --------
    std::printf("=== baseline: Tab 3 shuffles on -> swords/ocarina/songs are pooled (control) ===\n");
    Generator::Options ctrl = baseOpts();
    ctrl.settings = {
        { (uint16_t)RSK_SHUFFLE_KOKIRI_SWORD, kOn },
        { (uint16_t)RSK_SHUFFLE_MASTER_SWORD, kOn },
        { (uint16_t)RSK_SHUFFLE_OCARINA,      kOn },
        { (uint16_t)RSK_SHUFFLE_SONGS,        (uint16_t)RO_SONG_SHUFFLE_ANYWHERE },
    };
    Generator::Output ctrlOut = Generator::Generate(ctrl);
    check(ctrlOut.beatable, "control (shuffles on, no start-with) is jointly beatable");
    check(itemInPool(ctrlOut.seed, RG_KOKIRI_SWORD), "control: Kokiri Sword IS in the pool");
    check(itemInPool(ctrlOut.seed, RG_MASTER_SWORD), "control: Master Sword IS in the pool");
    check(countItem(ctrlOut.seed, RG_PROGRESSIVE_OCARINA) == 4,
          "control: 4 progressive ocarinas in the pool (2 locations x 2 worlds)");
    check(countSongItems(ctrlOut.seed) == 24, "control: 24 songs in the pool (12 x 2 worlds)");

    // --- 2. Swords: start-with (+ shuffle on) removes them from the pool -----------------------------
    std::printf("=== start with Kokiri / Master Sword ===\n");
    struct SwordCase { RandomizerSettingKey startKey, shuffleKey; RandomizerGet item; const char* name; };
    const SwordCase swords[] = {
        { RSK_STARTING_KOKIRI_SWORD, RSK_SHUFFLE_KOKIRI_SWORD, RG_KOKIRI_SWORD, "Kokiri Sword" },
        { RSK_STARTING_MASTER_SWORD, RSK_SHUFFLE_MASTER_SWORD, RG_MASTER_SWORD, "Master Sword" },
    };
    for (const auto& s : swords) {
        Generator::Options o = baseOpts();
        o.settings = { { (uint16_t)s.startKey, kOn }, { (uint16_t)s.shuffleKey, kOn } };
        Generator::Output out = Generator::Generate(o);
        check(out.beatable, s.name);
        check(shipped(out.seed, s.startKey) == kOn, s.name);
        check(!itemInPool(out.seed, s.item), s.name);  // granted at start -> removed from pool
    }

    // --- 3. Songs -----------------------------------------------------------------------------------
    std::printf("=== start with one song (songs Anywhere) removes just that song ===\n");
    Generator::Options oneSong = baseOpts();
    oneSong.settings = {
        { (uint16_t)RSK_SHUFFLE_SONGS,          (uint16_t)RO_SONG_SHUFFLE_ANYWHERE },
        { (uint16_t)RSK_STARTING_ZELDAS_LULLABY, kOn },
    };
    Generator::Output oneSongOut = Generator::Generate(oneSong);
    check(oneSongOut.beatable, "start with Zelda's Lullaby (Anywhere) is jointly beatable");
    check(shipped(oneSongOut.seed, RSK_STARTING_ZELDAS_LULLABY) == kOn, "ships start Zelda's Lullaby");
    check(!itemInPool(oneSongOut.seed, RG_ZELDAS_LULLABY), "Zelda's Lullaby removed from the pool");
    check(countSongItems(oneSongOut.seed) == 22, "exactly the started song (both worlds) is gone (24 -> 22)");

    std::printf("=== start with one song (songs Song Locations / bijection) ===\n");
    Generator::Options oneSongSL = baseOpts();
    oneSongSL.settings = {
        { (uint16_t)RSK_SHUFFLE_SONGS,          (uint16_t)RO_SONG_SHUFFLE_SONG_LOCATIONS },
        { (uint16_t)RSK_STARTING_SONG_OF_TIME,   kOn },
    };
    Generator::Output oneSongSLOut = Generator::Generate(oneSongSL);
    check(oneSongSLOut.beatable, "start with Song of Time (Song Locations) is jointly beatable");
    check(!itemInPool(oneSongSLOut.seed, RG_SONG_OF_TIME), "Song of Time removed from the song pool");
    check(countSongItems(oneSongSLOut.seed) == 22, "Song Locations: only the started song is gone");

    std::printf("=== start with ALL songs (songs Anywhere) empties the song pool, still beatable ===\n");
    Generator::Options allSongs = baseOpts();
    allSongs.settings = {
        { (uint16_t)RSK_SHUFFLE_SONGS,             (uint16_t)RO_SONG_SHUFFLE_ANYWHERE },
        { (uint16_t)RSK_STARTING_ZELDAS_LULLABY,   kOn },
        { (uint16_t)RSK_STARTING_EPONAS_SONG,      kOn },
        { (uint16_t)RSK_STARTING_SARIAS_SONG,      kOn },
        { (uint16_t)RSK_STARTING_SUNS_SONG,        kOn },
        { (uint16_t)RSK_STARTING_SONG_OF_TIME,     kOn },
        { (uint16_t)RSK_STARTING_SONG_OF_STORMS,   kOn },
        { (uint16_t)RSK_STARTING_MINUET_OF_FOREST, kOn },
        { (uint16_t)RSK_STARTING_BOLERO_OF_FIRE,   kOn },
        { (uint16_t)RSK_STARTING_SERENADE_OF_WATER,kOn },
        { (uint16_t)RSK_STARTING_REQUIEM_OF_SPIRIT,kOn },
        { (uint16_t)RSK_STARTING_NOCTURNE_OF_SHADOW,kOn },
        { (uint16_t)RSK_STARTING_PRELUDE_OF_LIGHT, kOn },
    };
    Generator::Output allSongsOut = Generator::Generate(allSongs);
    check(allSongsOut.beatable,
          "all 12 songs granted at start (Anywhere) is jointly beatable (grant seeds logic)");
    check(countSongItems(allSongsOut.seed) == 0, "no song is placed when all songs are started");

    // --- 4. Ocarina: Fairy removes one progressive ocarina per world, OoT removes both --------------
    std::printf("=== start with Fairy Ocarina (ocarina shuffled) ===\n");
    Generator::Options fairy = baseOpts();
    fairy.settings = {
        { (uint16_t)RSK_SHUFFLE_OCARINA,  kOn },
        { (uint16_t)RSK_STARTING_OCARINA, (uint16_t)RO_STARTING_OCARINA_FAIRY },
    };
    Generator::Output fairyOut = Generator::Generate(fairy);
    check(fairyOut.beatable, "start with Fairy Ocarina is jointly beatable");
    check(shipped(fairyOut.seed, RSK_STARTING_OCARINA) == RO_STARTING_OCARINA_FAIRY, "ships Fairy Ocarina");
    check(countItem(fairyOut.seed, RG_PROGRESSIVE_OCARINA) == 2,
          "Fairy removes ONE progressive ocarina per world (4 -> 2, second still findable)");

    std::printf("=== start with Ocarina of Time (ocarina shuffled) ===\n");
    Generator::Options oot = baseOpts();
    oot.settings = {
        { (uint16_t)RSK_SHUFFLE_OCARINA,  kOn },
        { (uint16_t)RSK_STARTING_OCARINA, (uint16_t)RO_STARTING_OCARINA_TIME },
    };
    Generator::Output ootOut = Generator::Generate(oot);
    check(ootOut.beatable, "start with Ocarina of Time is jointly beatable");
    check(countItem(ootOut.seed, RG_PROGRESSIVE_OCARINA) == 0,
          "Ocarina of Time removes BOTH progressive ocarinas per world (4 -> 0)");

    // --- 4b. Starting GS tokens UNDER Token Shuffle are a pool edit (regression: playtest showed all
    //         100 still placed) -- remove N per world + seed N into logic; Off leaves them unpooled ---
    std::printf("=== start with GS tokens (tokensanity All) removes them from the pool ===\n");
    Generator::Options tokCtrl = baseOpts();
    tokCtrl.settings = { { (uint16_t)RSK_SHUFFLE_TOKENS, (uint16_t)RO_TOKENSANITY_ALL } };
    Generator::Output tokCtrlOut = Generator::Generate(tokCtrl);
    check(tokCtrlOut.beatable, "tokensanity All (no start tokens) is jointly beatable");
    check(countItem(tokCtrlOut.seed, RG_GOLD_SKULLTULA_TOKEN) == 200,
          "control: tokensanity All pools 100 GS tokens per world (2x100)");

    Generator::Options tok82 = baseOpts();
    tok82.settings = {
        { (uint16_t)RSK_SHUFFLE_TOKENS,           (uint16_t)RO_TOKENSANITY_ALL },
        { (uint16_t)RSK_STARTING_SKULLTULA_TOKEN, 82 },
    };
    Generator::Output tok82Out = Generator::Generate(tok82);
    check(tok82Out.beatable, "tokensanity All + start with 82 tokens is jointly beatable");
    check(shipped(tok82Out.seed, RSK_STARTING_SKULLTULA_TOKEN) == 82, "ships start GS token count 82");
    check(countItem(tok82Out.seed, RG_GOLD_SKULLTULA_TOKEN) == 200 - 82 * 2,
          "start with 82 removes 82 GS tokens PER WORLD (200 -> 36); the rest become junk");

    // Tokensanity OFF: the GS-token count is a pure start quantity, never a pool edit (unpooled).
    Generator::Options tokOff = baseOpts();
    tokOff.settings = { { (uint16_t)RSK_STARTING_SKULLTULA_TOKEN, 82 } };  // tokensanity Off (default)
    Generator::Output tokOffOut = Generator::Generate(tokOff);
    check(tokOffOut.beatable, "start with 82 tokens + tokensanity Off is jointly beatable");
    check(countItem(tokOffOut.seed, RG_GOLD_SKULLTULA_TOKEN) == 0,
          "tokensanity Off: GS tokens are never pooled (count is a pure start quantity)");

    // --- 5. Grant-only quantities: ship their value, stay beatable, don't touch the pool set --------
    std::printf("=== grant-only: hearts / GS tokens / consumables ===\n");
    Generator::Options grantOnly = baseOpts();
    grantOnly.settings = {
        { (uint16_t)RSK_STARTING_HEARTS,          10 },   // 11 hearts (index + 1)
        { (uint16_t)RSK_STARTING_SKULLTULA_TOKEN, 25 },
        { (uint16_t)RSK_STARTING_DEKU_SHIELD,     kOn },
        { (uint16_t)RSK_STARTING_STICKS,          kOn },
        { (uint16_t)RSK_STARTING_NUTS,            kOn },
        { (uint16_t)RSK_STARTING_BEANS,           kOn },
    };
    Generator::Output grantOut = Generator::Generate(grantOnly);
    check(grantOut.beatable, "grant-only starting items is jointly beatable");
    check(shipped(grantOut.seed, RSK_STARTING_HEARTS) == 10, "ships Starting Hearts value");
    check(shipped(grantOut.seed, RSK_STARTING_SKULLTULA_TOKEN) == 25, "ships Starting GS token count");
    check(shipped(grantOut.seed, RSK_STARTING_BEANS) == kOn, "ships Starting Beans");
    // Deku Shield is grant-only: its several vanilla chests must still shuffle their Deku Shields into
    // the pool (unlike the swords, which are removed). This is the guard against putting it in start-with.
    check(itemInPool(grantOut.seed, RG_DEKU_SHIELD),
          "Deku Shield stays in the pool (grant-only; its chests are NOT emptied)");

    // --- 6. Everything on together: beatable + ships + deterministic --------------------------------
    std::printf("=== everything on (all start items + Tab 3 shuffles) ===\n");
    Generator::Options allO = baseOpts();
    allO.settings = allSongs.settings;  // all 12 songs + songs Anywhere
    allO.settings.push_back({ (uint16_t)RSK_SHUFFLE_KOKIRI_SWORD, kOn });
    allO.settings.push_back({ (uint16_t)RSK_SHUFFLE_MASTER_SWORD, kOn });
    allO.settings.push_back({ (uint16_t)RSK_SHUFFLE_OCARINA,      kOn });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_KOKIRI_SWORD, kOn });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_MASTER_SWORD, kOn });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_OCARINA, (uint16_t)RO_STARTING_OCARINA_TIME });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_DEKU_SHIELD, kOn });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_STICKS, kOn });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_NUTS, kOn });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_BEANS, kOn });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_SKULLTULA_TOKEN, 50 });
    allO.settings.push_back({ (uint16_t)RSK_STARTING_HEARTS, 19 });  // 20 hearts
    Generator::Output all = Generator::Generate(allO);
    std::printf("  %zu placements, %d cross-world, beatable=%d\n",
                all.seed.placements.size(), all.crossWorld, (int)all.beatable);
    check(all.beatable, "everything on together is jointly beatable");
    check(countSongItems(all.seed) == 0, "all: no song placed (all started)");
    check(!itemInPool(all.seed, RG_KOKIRI_SWORD), "all: Kokiri Sword removed");
    check(!itemInPool(all.seed, RG_MASTER_SWORD), "all: Master Sword removed");
    check(countItem(all.seed, RG_PROGRESSIVE_OCARINA) == 0, "all: both ocarinas removed (OoT start)");
    check(itemInPool(all.seed, RG_DEKU_SHIELD), "all: Deku Shield still pooled (grant-only)");

    Generator::Output all2 = Generator::Generate(allO);
    check(SamePlacements(all.seed, all2.seed), "everything-on seed is deterministic");

    std::printf("\n%s (%d failure(s))\n", failures == 0 ? "ALL PASS" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
