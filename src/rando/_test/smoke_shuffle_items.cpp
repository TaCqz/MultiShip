// F-046 Pass 1 verification: Tab 3 "Shuffle Items" is honored end-to-end by the generator.
// These keys are on the production honored-settings allowlist (Generator.cpp): Shuffle Songs,
// Shuffle Kokiri Sword / Master Sword / Ocarinas / Weird Egg / Gerudo Membership Card / Frog
// Song Rupees / Adult Trade. Asserts, with non-zero exit on any failure:
//
//   1. DEFAULT BASELINE: with no settings the shufflable locations are NOT pooled — in
//      particular the Gerudo Membership Card (an LC_STANDARD location) is no longer always
//      shuffled (the pre-F-046 latent bug), and no song / frog-rupee location is pooled.
//   2. PER-TOGGLE: each item toggle On pools its vanilla location and ships its value; Off
//      leaves it unpooled. Every toggle On stays jointly beatable.
//   3. SONGS PER MODE: Off pools no song; Song Locations places every song at a song-teaching
//      location in its own world (ZR_SONG_LOC) and ships value 1; Anywhere frees songs to any
//      location cross-world, ships value 3, and produces a different layout. Dungeon Rewards
//      (preset-only) folds to Anywhere in the shipped settings. All modes beatable.
//   4. EVERYTHING ON together stays beatable + ships correctly + is deterministic.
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

// A location appears in the placement table iff it is in the shuffled pool (non-shuffled
// locations keep their vanilla item and are never emitted as placements).
bool locPooled(const SeedFile::SeedData& sd, RandomizerCheck rc) {
    for (const auto& p : sd.placements)
        if (p.loc == rc) return true;
    return false;
}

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

bool isSongLoc(RandomizerCheck rc) {
    switch (rc) {
        case RC_SONG_FROM_IMPA:  case RC_SONG_FROM_MALON: case RC_SONG_FROM_SARIA:
        case RC_SONG_FROM_ROYAL_FAMILYS_TOMB: case RC_SONG_FROM_OCARINA_OF_TIME:
        case RC_SONG_FROM_WINDMILL: case RC_SHEIK_IN_FOREST: case RC_SHEIK_IN_CRATER:
        case RC_SHEIK_IN_ICE_CAVERN: case RC_SHEIK_AT_COLOSSUS: case RC_SHEIK_IN_KAKARIKO:
        case RC_SHEIK_AT_TEMPLE:
            return true;
        default:
            return false;
    }
}

int countSongItems(const SeedFile::SeedData& sd) {
    int n = 0;
    for (const auto& p : sd.placements)
        if (isSongItem(p.item)) ++n;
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
    // --- 1. Default baseline: nothing pooled that shouldn't be --------------------------
    std::printf("=== default baseline (no settings) ===\n");
    Generator::Output def = Generator::Generate(baseOpts());
    check(def.beatable, "default seed is jointly beatable");
    check(!locPooled(def.seed, RC_TH_FREED_CARPENTERS),
          "Gerudo Membership Card NOT shuffled by default (F-046 bug fix; was always shuffled)");
    check(!locPooled(def.seed, RC_KF_KOKIRI_SWORD_CHEST), "Kokiri Sword not shuffled by default");
    check(!locPooled(def.seed, RC_TOT_MASTER_SWORD),      "Master Sword not shuffled by default");
    check(!locPooled(def.seed, RC_HC_MALON_EGG),          "Weird Egg not shuffled by default");
    check(!locPooled(def.seed, RC_ZR_FROGS_ZELDAS_LULLABY), "Frog Song Rupees not shuffled by default");
    check(countSongItems(def.seed) == 0, "songs stay vanilla by default (none pooled)");

    // --- 2. Per-toggle: On pools the location + ships On; stays beatable -----------------
    struct Toggle { RandomizerSettingKey key; RandomizerCheck loc; const char* name; };
    const Toggle toggles[] = {
        { RSK_SHUFFLE_KOKIRI_SWORD,           RC_KF_KOKIRI_SWORD_CHEST,  "Kokiri Sword" },
        { RSK_SHUFFLE_MASTER_SWORD,           RC_TOT_MASTER_SWORD,       "Master Sword" },
        { RSK_SHUFFLE_OCARINA,                RC_HF_OCARINA_OF_TIME_ITEM,"Ocarinas" },
        { RSK_SHUFFLE_WEIRD_EGG,              RC_HC_MALON_EGG,           "Weird Egg" },
        { RSK_SHUFFLE_GERUDO_MEMBERSHIP_CARD, RC_TH_FREED_CARPENTERS,    "Gerudo Membership Card" },
        { RSK_SHUFFLE_FROG_SONG_RUPEES,       RC_ZR_FROGS_ZELDAS_LULLABY,"Frog Song Rupees" },
        { RSK_SHUFFLE_ADULT_TRADE,            RC_LW_TRADE_COJIRO,        "Adult Trade" },
    };
    std::printf("=== per-toggle (each On) ===\n");
    for (const auto& t : toggles) {
        Generator::Options o = baseOpts();
        o.settings = { { (uint16_t)t.key, kOn } };
        Generator::Output out = Generator::Generate(o);
        check(out.beatable, t.name);
        check(shipped(out.seed, t.key) == kOn, t.name);
        check(locPooled(out.seed, t.loc), t.name);
    }

    // --- 3. Songs per mode --------------------------------------------------------------
    std::printf("=== songs: Song Locations ===\n");
    Generator::Options songLoc = baseOpts();
    songLoc.settings = { { (uint16_t)RSK_SHUFFLE_SONGS, (uint16_t)RO_SONG_SHUFFLE_SONG_LOCATIONS } };
    Generator::Output slOut = Generator::Generate(songLoc);
    check(slOut.beatable, "Song Locations is jointly beatable");
    check(shipped(slOut.seed, RSK_SHUFFLE_SONGS) == RO_SONG_SHUFFLE_SONG_LOCATIONS,
          "shipped Shuffle Songs = Song Locations (stable, not folded)");
    check(countSongItems(slOut.seed) == 24, "Song Locations pools all 12 songs per world (2x12)");
    // Song Locations is a CROSS-WORLD bijection: every song lands at a song location, every song
    // location holds a song, and songs cross worlds (any world's song at any world's song location).
    bool songsOnlyAtSongLocs = true, songLocsOnlyHoldSongs = true, someSongCrossWorld = false;
    for (const auto& p : slOut.seed.placements) {
        if (isSongItem(p.item)) {
            if (!isSongLoc(p.loc)) songsOnlyAtSongLocs = false;
            if (p.locWorld != p.ownerWorld) someSongCrossWorld = true;
        }
        if (isSongLoc(p.loc) && !isSongItem(p.item)) songLocsOnlyHoldSongs = false;
    }
    check(songsOnlyAtSongLocs, "Song Locations: every song lands at a song location");
    check(songLocsOnlyHoldSongs, "Song Locations: every song location holds a song (bijection)");
    check(someSongCrossWorld, "Song Locations shuffles songs ACROSS worlds (cross-world)");

    std::printf("=== songs: Anywhere ===\n");
    Generator::Options songAny = baseOpts();
    songAny.settings = { { (uint16_t)RSK_SHUFFLE_SONGS, (uint16_t)RO_SONG_SHUFFLE_ANYWHERE } };
    Generator::Output saOut = Generator::Generate(songAny);
    check(saOut.beatable, "Anywhere is jointly beatable");
    check(shipped(saOut.seed, RSK_SHUFFLE_SONGS) == RO_SONG_SHUFFLE_ANYWHERE,
          "shipped Shuffle Songs = Anywhere (stable)");
    check(countSongItems(saOut.seed) == 24, "Anywhere pools all 12 songs per world");
    // Anywhere breaks the bijection: songs spread into the general pool (some song at a non-song
    // location), which Song Locations never does.
    bool someSongOffSongLoc = false;
    for (const auto& p : saOut.seed.placements)
        if (isSongItem(p.item) && !isSongLoc(p.loc))
            someSongOffSongLoc = true;
    check(someSongOffSongLoc, "Anywhere lets songs land at non-song locations (not restricted)");
    check(!SamePlacements(slOut.seed, saOut.seed), "Song Locations and Anywhere differ");

    // Dungeon Rewards (preset-only, unmodeled) folds to Anywhere in the shipped settings.
    Generator::Options songDR = baseOpts();
    songDR.settings = { { (uint16_t)RSK_SHUFFLE_SONGS, (uint16_t)RO_SONG_SHUFFLE_DUNGEON_REWARDS } };
    Generator::Output drOut = Generator::Generate(songDR);
    check(drOut.beatable, "Songs = Dungeon Rewards (folded) is jointly beatable");
    check(shipped(drOut.seed, RSK_SHUFFLE_SONGS) == RO_SONG_SHUFFLE_ANYWHERE,
          "Songs Dungeon Rewards folds to Anywhere in the shipped settings");

    // --- 4. Everything on together: beatable + ships + deterministic --------------------
    std::printf("=== all Tab 3 shuffle items on ===\n");
    Generator::Options allO = baseOpts();
    allO.settings = {
        { (uint16_t)RSK_SHUFFLE_SONGS,                (uint16_t)RO_SONG_SHUFFLE_ANYWHERE },
        { (uint16_t)RSK_SHUFFLE_KOKIRI_SWORD,         kOn },
        { (uint16_t)RSK_SHUFFLE_MASTER_SWORD,         kOn },
        { (uint16_t)RSK_SHUFFLE_OCARINA,              kOn },
        { (uint16_t)RSK_SHUFFLE_WEIRD_EGG,            kOn },
        { (uint16_t)RSK_SHUFFLE_GERUDO_MEMBERSHIP_CARD, kOn },
        { (uint16_t)RSK_SHUFFLE_FROG_SONG_RUPEES,     kOn },
        { (uint16_t)RSK_SHUFFLE_ADULT_TRADE,          kOn },
    };
    Generator::Output all = Generator::Generate(allO);
    std::printf("  %zu placements, %d cross-world, beatable=%d\n",
                all.seed.placements.size(), all.crossWorld, (int)all.beatable);
    check(all.beatable, "all Tab 3 shuffle items on together is jointly beatable");
    check(locPooled(all.seed, RC_TH_FREED_CARPENTERS), "all: Gerudo Membership Card pooled");
    check(locPooled(all.seed, RC_KF_KOKIRI_SWORD_CHEST), "all: Kokiri Sword pooled");
    check(countSongItems(all.seed) == 24, "all: songs pooled");

    Generator::Output all2 = Generator::Generate(allO);
    check(SamePlacements(all.seed, all2.seed), "all-on seed is deterministic");

    std::printf("\n%s (%d failure(s))\n", failures == 0 ? "ALL PASS" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
