#include "rando/HintGen.h"

#include "rando/Context.h"    // ctx (settings), logic (via Logic.h)
#include "rando/Graph.h"      // NewWorldLogic, areaTable
#include "rando/HintData.h"   // AreaOf, GossipStones
#include "rando/Logic.h"      // Rando::Logic, extern logic
#include "rando/MetaData.h"   // kLocations, kItems
#include "rando/Search.h"     // Search::ReachableLocations

#include <algorithm>
#include <array>
#include <memory>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using SeedFile::GossipHint;
using SeedFile::Placement;

namespace HintGen {
namespace {

constexpr int RCM = (int)RC_MAX;
inline long long Key(int w, RandomizerCheck rc) { return (long long)w * RCM + (int)rc; }

// splitmix-style per-world salt so each world's stone assignment is an independent, reproducible
// deterministic stream (Date.now()/random are unavailable — everything derives from `seed`).
uint64_t WorldSalt(uint64_t seed, int world) {
    uint64_t x = seed ^ (0x11E5713EA9F05C0DULL + (uint64_t)world * 0x9E3779B97F4A7C15ULL);
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

// --- item metadata ---
bool Advancement(const std::unordered_map<int, bool>& adv, RandomizerGet rg) {
    auto it = adv.find((int)rg);
    return it != adv.end() && it->second;
}

// OoTR-style "major item" filter (approximation of Item::IsMajorItem for the Named-Item pool and
// the foolish "no good loot here" guard). Small keys / key rings / boss keys are treated as
// non-major so a dungeon holding only its own keys can still read foolish when the reachability
// test proves it barren; tokens count only when they gate the bridge; dungeon rewards count
// unless End-of-Dungeons ties them to clears. Maps/compasses are already non-advancement.
bool IsMajorItem(const std::unordered_map<int, bool>& adv, RandomizerGet rg) {
    if (!Advancement(adv, rg)) return false;
    if (rg == RG_GOLD_SKULLTULA_TOKEN)
        return ctx->GetOption(RSK_RAINBOW_BRIDGE).Is(RO_BRIDGE_TOKENS);
    if (rg >= RG_FOREST_TEMPLE_BOSS_KEY && rg <= RG_GANONS_CASTLE_BOSS_KEY) return false;
    if (rg >= RG_FOREST_TEMPLE_SMALL_KEY && rg <= RG_GANONS_CASTLE_SMALL_KEY) return false;
    if (rg >= RG_FOREST_TEMPLE_KEY_RING && rg <= RG_TREASURE_GAME_KEY_RING) return false;
    if (rg >= RG_KOKIRI_EMERALD && rg <= RG_LIGHT_MEDALLION)
        return ctx->GetOption(RSK_SHUFFLE_DUNGEON_REWARDS).Get() != RO_DUNGEON_REWARDS_END_OF_DUNGEON;
    return true;
}

bool IsDungeonArea(RandomizerCheckArea a) {
    return a >= RCAREA_DEKU_TREE && a <= RCAREA_GANONS_CASTLE;
}

// --- reachability replay over the FINAL seed ---
// Mirrors Fill::VerifyReachable but (a) pre-grants the Link's Pocket reward + start-with items to
// their owner and (b) can WITHHOLD a set of (world,loc) placements — the basis of the WOTH /
// foolish tests ("remove this area's contents, is Ganon still reachable?"). Returns the set of
// reached (world,loc) keys; the caller checks RC_GANON per world for the goal.
struct Reach {
    int numWorlds = 0;
    std::vector<std::shared_ptr<Rando::Logic>> worlds;
    std::unordered_map<long long, std::pair<RandomizerGet, int>> placed;  // (w,loc) -> (item, owner)
    std::unordered_set<int> placedLocSet;                                 // shuffled locs
    std::unordered_map<int, RandomizerGet> vanillaOf;
    std::vector<RandomizerGet> startWith;
    std::vector<std::pair<int, RandomizerGet>> pocket;                    // (ownerWorld, item)

    std::unordered_set<long long> Collect(const std::unordered_set<long long>& exclude) {
        for (auto& w : worlds) w->Reset();
        for (auto& w : worlds)
            for (RandomizerGet rg : startWith) w->CollectItem(rg, true);
        for (auto& pg : pocket) worlds[pg.first]->CollectItem(pg.second, true);

        std::unordered_set<long long> collected;
        bool progress = true;
        while (progress) {
            progress = false;
            for (int w = 0; w < numWorlds; ++w) {
                logic = worlds[w];
                for (RandomizerCheck rc : Search::ReachableLocations()) {
                    long long k = Key(w, rc);
                    if (!collected.insert(k).second) continue;
                    auto it = placed.find(k);
                    if (it != placed.end()) {
                        if (exclude.count(k)) continue;                 // withheld for a WOTH/foolish test
                        worlds[it->second.second]->CollectItem(it->second.first, true);
                        progress = true;
                    } else if (!placedLocSet.count((int)rc)) {          // non-shuffled vanilla in-world
                        auto v = vanillaOf.find((int)rc);
                        if (v != vanillaOf.end()) { worlds[w]->CollectItem(v->second, true); progress = true; }
                    }
                }
            }
        }
        return collected;
    }

    bool GoalReached(const std::unordered_set<long long>& collected) const {
        for (int w = 0; w < numWorlds; ++w)
            if (!collected.count(Key(w, RC_GANON))) return false;
        return true;
    }
};

// Build the reachability context from the final placements. Link's Pocket rewards are start grants
// (never a real location), so they go in `pocket`, not the sphere-collected `placed`.
Reach BuildReach(int numWorlds, const std::vector<Placement>& placements,
                 const std::vector<RandomizerGet>& startWith) {
    Reach R;
    R.numWorlds = numWorlds;
    for (int w = 0; w < numWorlds; ++w) R.worlds.push_back(NewWorldLogic());
    for (int i = 0; i < kLocationCount; ++i) R.vanillaOf[(int)kLocations[i].rc] = kLocations[i].vanilla;
    R.startWith = startWith;
    for (const auto& p : placements) {
        if (p.loc == RC_LINKS_POCKET) { R.pocket.push_back({ p.ownerWorld, p.item }); continue; }
        R.placed[Key(p.locWorld, p.loc)] = { p.item, p.ownerWorld };
        R.placedLocSet.insert((int)p.loc);
    }
    return R;
}

// --- the OoTR hint-distribution tiers (verbatim weights from SoH hints.cpp hintSettingTable) ---
enum Cat { CW = 0, CF, CSONG, COW, CDUN, CNAMED, CRAND, CAT_N };
struct Row { uint8_t weight, copies, dungeonLimit; };
struct Tier { uint8_t alwaysCopies, trialCopies, junkWeight; Row rows[CAT_N]; };

// Index by RSK_HINT_DISTRIBUTION (Useless/Balanced/Strong/Very Strong). dungeonLimit is only
// consulted for WOTH/FOOLISH (how many dungeon AREAS that category may hint); others use 40 (no cap).
const Tier kTiers[4] = {
    // Useless: no always/trial, junk only -> every stone becomes junk.
    { 0, 0, 1, { {0,0,0},{0,0,0},{0,0,0},{0,0,0},{0,0,0},{0,0,0},{0,0,0} } },
    // Balanced: the default spread.
    { 1, 1, 6, { {7,1,2},{4,1,1},{2,1,40},{4,1,40},{3,1,40},{10,1,40},{12,1,40} } },
    // Strong: more + doubled WOTH, no junk.
    { 2, 1, 0, { {12,2,2},{12,1,1},{4,1,40},{6,1,40},{6,1,40},{8,1,40},{8,1,40} } },
    // Very strong: strongest, no Random type.
    { 2, 1, 0, { {15,2,40},{15,1,40},{2,1,40},{7,1,40},{7,1,40},{5,1,40},{0,0,40} } },
};

// The 12 SoH conditionalAlwaysHints locations (filtered to those actually placed this seed).
const RandomizerCheck kAlwaysChecks[] = {
    RC_MARKET_10_BIG_POES, RC_DEKU_THEATER_MASK_OF_TRUTH, RC_SONG_FROM_OCARINA_OF_TIME,
    RC_HF_OCARINA_OF_TIME_ITEM, RC_SHEIK_IN_KAKARIKO, RC_DMT_TRADE_CLAIM_CHECK,
    RC_KAK_30_GOLD_SKULLTULA_REWARD, RC_KAK_40_GOLD_SKULLTULA_REWARD, RC_KAK_50_GOLD_SKULLTULA_REWARD,
    RC_ZR_FROGS_OCARINA_GAME, RC_KF_LINKS_HOUSE_COW, RC_KAK_100_GOLD_SKULLTULA_REWARD,
};

} // namespace

std::vector<GossipHint> HintGen::Generate(uint64_t seed, int numWorlds,
                                          const std::vector<Placement>& placements,
                                          const std::vector<RandomizerGet>& startWith) {
    std::vector<GossipHint> out;
    const uint8_t gsMode = ctx->GetOption(RSK_GOSSIP_STONE_HINTS).Get();
    if (gsMode == RO_GOSSIP_STONES_NONE) return out;  // No Hints -> vanilla gossip text (empty block)

    const int dist = std::min<int>(3, ctx->GetOption(RSK_HINT_DISTRIBUTION).Get());
    const Tier& tier = kTiers[dist];

    // Item / location metadata lookups.
    std::unordered_map<int, bool> adv;
    std::unordered_map<int, LocCategory> locCat;
    std::unordered_map<int, bool> locDungeon;
    for (int i = 0; i < kItemCount; ++i) adv[(int)kItems[i].rg] = kItems[i].advancement;
    for (int i = 0; i < kLocationCount; ++i) {
        const auto& L = kLocations[i];
        locCat[(int)L.rc] = L.category;
        locDungeon[(int)L.rc] = L.dungeon;
    }

    Reach R = BuildReach(numWorlds, placements, startWith);

    // Baseline: the seed as played. If the goal isn't reachable (should never happen for a
    // beatable seed), bail out of WOTH/foolish — item/junk hints can still be emitted.
    std::unordered_set<long long> baseline = R.Collect({});
    const bool goalOk = R.GoalReached(baseline);

    // --- classify every (area, world) as WOTH / foolish / neither via one reachability test each ---
    // Group each world's placed locations by hint area (deterministic order: area then world).
    std::vector<std::vector<std::vector<RandomizerCheck>>> areaLocs(  // [world][area] -> locs
        numWorlds, std::vector<std::vector<RandomizerCheck>>((int)RCAREA_INVALID + 1));
    for (const auto& p : placements) {
        if (p.loc == RC_LINKS_POCKET) continue;  // virtual grant, not part of any area's contents
        RandomizerCheckArea a = HintData::AreaOf(p.loc);
        if (a == RCAREA_INVALID) continue;
        areaLocs[p.locWorld][(int)a].push_back(p.loc);
    }

    std::vector<std::pair<RandomizerCheckArea, int>> wothAreas, foolishAreas;  // (area, world)
    if (goalOk) {
        for (int a = 0; a < (int)RCAREA_INVALID; ++a) {
            for (int w = 0; w < numWorlds; ++w) {
                const auto& locs = areaLocs[w][a];
                if (locs.empty()) continue;
                std::unordered_set<long long> exclude;
                bool hasMajor = false;
                for (RandomizerCheck loc : locs) {
                    exclude.insert(Key(w, loc));
                    auto it = R.placed.find(Key(w, loc));
                    if (it != R.placed.end() && IsMajorItem(adv, it->second.first)) hasMajor = true;
                }
                std::unordered_set<long long> col = R.Collect(exclude);
                if (!R.GoalReached(col)) {
                    wothAreas.push_back({ (RandomizerCheckArea)a, w });  // contents required
                } else if (!hasMajor) {
                    foolishAreas.push_back({ (RandomizerCheckArea)a, w });  // barren + no good loot
                }
            }
        }
    }

    // --- item-location + item->area pools (global; both worlds' placements) ---
    std::vector<GossipHint> songPool, owPool, dunPool, namedPool, randPool;
    std::vector<std::vector<GossipHint>> alwaysPool(numWorlds);  // per-world (always hints stay local)
    auto itemHint = [&](const Placement& p) {
        GossipHint h; h.type = SeedFile::GHT_ITEM; h.check = p.loc; h.world = (uint8_t)p.locWorld;
        h.item = p.item; h.itemWorld = (uint8_t)p.ownerWorld; return h;
    };
    auto itemAreaHint = [&](const Placement& p) {
        GossipHint h; h.type = SeedFile::GHT_ITEM_AREA; h.item = p.item; h.itemWorld = (uint8_t)p.ownerWorld;
        h.area = HintData::AreaOf(p.loc); h.world = (uint8_t)p.locWorld; return h;
    };
    std::unordered_set<int> alwaysSet;
    for (RandomizerCheck rc : kAlwaysChecks) alwaysSet.insert((int)rc);
    for (const auto& p : placements) {
        if (p.loc == RC_LINKS_POCKET) continue;
        const bool advItem = Advancement(adv, p.item);
        LocCategory cat = locCat.count((int)p.loc) ? locCat[(int)p.loc] : LC_OTHER;
        if (alwaysSet.count((int)p.loc)) alwaysPool[p.locWorld].push_back(itemHint(p));
        if (cat == LC_SONG) songPool.push_back(itemHint(p));
        else if (advItem && locDungeon[(int)p.loc]) dunPool.push_back(itemHint(p));
        else if (advItem && HintData::AreaOf(p.loc) != RCAREA_INVALID) owPool.push_back(itemHint(p));
        if (advItem && HintData::AreaOf(p.loc) != RCAREA_INVALID) {
            randPool.push_back(itemAreaHint(p));
            if (IsMajorItem(adv, p.item)) namedPool.push_back(itemAreaHint(p));
        }
    }

    // Required Ganon's trials (for the trial hint).
    int requiredTrials = 0;
    for (int t = 0; t < (int)TK_MAX; ++t)
        if (ctx->GetTrial((TrialKey)t)->IsRequired()) ++requiredTrials;

    const std::vector<RandomizerCheck>& stones = HintData::GossipStones();

    // --- per-world distribution over that world's reachable gossip stones ---
    for (int w = 0; w < numWorlds; ++w) {
        std::mt19937_64 rng(WorldSalt(seed, w));

        // Only place on stones reachable in this world (an unreachable stone can't be read).
        std::vector<RandomizerCheck> emptyStones;
        for (RandomizerCheck s : stones)
            if (!goalOk || baseline.count(Key(w, s))) emptyStones.push_back(s);
        std::shuffle(emptyStones.begin(), emptyStones.end(), rng);
        size_t cursor = 0;
        auto place = [&](GossipHint h, int copies) {
            int n = std::min<int>(copies < 1 ? 1 : copies, (int)(emptyStones.size() - cursor));
            for (int c = 0; c < n; ++c) {
                h.stoneWorld = (uint8_t)w;
                h.stone = emptyStones[cursor++];
                out.push_back(h);
            }
        };

        // Per-world shuffled copies of the global pools (drawn without replacement within a world).
        auto shuffledCopy = [&](std::vector<GossipHint> v) { std::shuffle(v.begin(), v.end(), rng); return v; };
        std::vector<GossipHint> song = shuffledCopy(songPool), ow = shuffledCopy(owPool),
                                dun = shuffledCopy(dunPool), named = shuffledCopy(namedPool),
                                rnd = shuffledCopy(randPool);
        std::vector<std::pair<RandomizerCheckArea, int>> woth = wothAreas, fool = foolishAreas;
        std::shuffle(woth.begin(), woth.end(), rng);
        std::shuffle(fool.begin(), fool.end(), rng);

        // 1) Always hints — every placed always-location, guaranteed (OoTR alwaysCopies).
        if (tier.alwaysCopies > 0) {
            std::vector<GossipHint> always = shuffledCopy(alwaysPool[w]);
            for (auto& h : always) { if (cursor >= emptyStones.size()) break; place(h, tier.alwaysCopies); }
        }

        // 2) Trial hint — how many trials are required (only when some are).
        if (tier.trialCopies > 0 && requiredTrials > 0 && cursor < emptyStones.size()) {
            GossipHint h; h.type = SeedFile::GHT_TRIAL; h.arg = (uint16_t)requiredTrials;
            place(h, tier.trialCopies);
        }

        // 3) Weighted loop. Draw a category by weight; place one hint of it; disable on exhaustion.
        int weights[CAT_N + 1];  // +1 = junk
        for (int c = 0; c < CAT_N; ++c) weights[c] = tier.rows[c].weight;
        weights[CAT_N] = tier.junkWeight;
        int dungeonUsed[CAT_N] = { 0 };  // per-category dungeon-area count (WOTH / FOOLISH cap)

        // Pop the next area eligible under the dungeon-limit; false if none remain.
        auto popArea = [&](std::vector<std::pair<RandomizerCheckArea, int>>& pool, int cat,
                           RandomizerCheckArea& area, int& areaWorld) -> bool {
            for (size_t i = 0; i < pool.size(); ++i) {
                bool dun = IsDungeonArea(pool[i].first);
                if (dun && dungeonUsed[cat] >= tier.rows[cat].dungeonLimit) continue;
                area = pool[i].first; areaWorld = pool[i].second;
                if (dun) ++dungeonUsed[cat];
                pool.erase(pool.begin() + i);
                return true;
            }
            return false;
        };

        while (cursor < emptyStones.size()) {
            int total = 0;
            for (int c = 0; c <= CAT_N; ++c) total += weights[c];
            if (total <= 0) break;  // nothing weighted left -> junk fill below
            int roll = (int)(rng() % (uint64_t)total), pick = 0, acc = 0;
            for (int c = 0; c <= CAT_N; ++c) { acc += weights[c]; if (roll < acc) { pick = c; break; } }

            bool ok = false;
            GossipHint h;
            switch (pick) {
                case CW: case CF: {
                    RandomizerCheckArea area; int aw;
                    if (popArea(pick == CW ? woth : fool, pick, area, aw)) {
                        h.type = (pick == CW) ? SeedFile::GHT_WOTH : SeedFile::GHT_FOOLISH;
                        h.area = area; h.world = (uint8_t)aw; ok = true;
                    }
                    break;
                }
                case CSONG:  if (!song.empty())  { h = song.back();  song.pop_back();  ok = true; } break;
                case COW:    if (!ow.empty())    { h = ow.back();    ow.pop_back();    ok = true; } break;
                case CDUN:   if (!dun.empty())   { h = dun.back();   dun.pop_back();   ok = true; } break;
                case CNAMED: if (!named.empty()) { h = named.back(); named.pop_back(); ok = true; } break;
                case CRAND:  if (!rnd.empty())   { h = rnd.back();   rnd.pop_back();   ok = true; } break;
                default: {  // junk
                    h.type = SeedFile::GHT_JUNK; h.arg = (uint16_t)(rng() % 71); ok = true; break;
                }
            }
            if (ok) place(h, pick < CAT_N ? tier.rows[pick].copies : 1);
            else weights[pick] = 0;  // this category is exhausted
        }

        // 4) Any stone still empty -> junk (OoTR fills leftovers regardless of junk weight).
        while (cursor < emptyStones.size()) {
            GossipHint h; h.type = SeedFile::GHT_JUNK; h.arg = (uint16_t)(rng() % 71);
            place(h, 1);
        }
    }

    return out;
}

bool HintGen::GoalReachableWithoutArea(uint64_t seed, int numWorlds,
                                       const std::vector<Placement>& placements,
                                       const std::vector<RandomizerGet>& startWith,
                                       RandomizerCheckArea area, int world) {
    (void)seed;  // reachability is a deterministic function of placements + settings, not the seed
    Reach R = BuildReach(numWorlds, placements, startWith);
    std::unordered_set<long long> exclude;
    for (const auto& p : placements)
        if (p.locWorld == world && p.loc != RC_LINKS_POCKET && HintData::AreaOf(p.loc) == area)
            exclude.insert(Key(world, p.loc));
    return R.GoalReached(R.Collect(exclude));
}

} // namespace HintGen
