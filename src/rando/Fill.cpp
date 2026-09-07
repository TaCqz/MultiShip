#include "rando/Fill.h"
#include "rando/Graph.h"
#include "rando/Logic.h"
#include "rando/Search.h"
#include "rando/MetaData.h"

#include <algorithm>
#include <cstdio>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <memory>

namespace Fill {
namespace {
constexpr int RCM = (int)RC_MAX;
inline long long Key(int w, RandomizerCheck rc) { return (long long)w * RCM + (int)rc; }
struct PoolItemInternal { RandomizerGet item; int owner; };

// FEAT-5 restricted placement. A dungeon item (key/map/compass/boss-key/reward) under a
// non-anywhere mode may only be placed in locations of a given zone, in its own world.
// ZR_SONG_LOC (F-046) restricts a song to the song-teaching locations for the "Song Locations"
// shuffle mode. Unlike the dungeon-zone rules it is CROSS-WORLD (a song may land at any world's
// song location), so `allowed` special-cases it ahead of the own-world clause.
enum ZoneRule { ZR_NONE, ZR_OWN, ZR_ANY_DUNGEON, ZR_OVERWORLD, ZR_REWARD_LOC, ZR_SONG_LOC };
struct ItemRule { ZoneRule zr; uint8_t home; };  // home = the item's own DungeonZone

// F-046 Pass 3: the shop slots selected for shuffling this Generate (shopsanity per-shop count).
// Rebuilt from the seed + RSK_SHOPSANITY[_COUNT] at the start of each Fill::Generate (BuildShopSelection)
// and read by IsShuffled(LC_SHOP). A slot NOT in this set keeps its vanilla buy-item (self-placed in
// Generate so the client shows it as a normal shop item). Empty when shopsanity is Off.
std::unordered_set<int> gShopShuffledSlots;

// The five Frog Choir song-reward locations (F-046). They are LC_OTHER (so not pooled by
// default) and hold junk purple rupees vanilla; the Frog Song Rupees setting pools them.
bool IsFrogSongRupee(RandomizerCheck rc) {
    switch (rc) {
        case RC_ZR_FROGS_ZELDAS_LULLABY:
        case RC_ZR_FROGS_EPONAS_SONG:
        case RC_ZR_FROGS_SARIAS_SONG:
        case RC_ZR_FROGS_SUNS_SONG:
        case RC_ZR_FROGS_SONG_OF_TIME:
            return true;
        default:
            return false;
    }
}

// Whether a location is in the shuffled pool for the active settings. Default-on
// categories are always shuffled; settings-controlled categories (currently GS tokens
// via tokensanity) are added when their setting is on. Reads the global `ctx`, so it
// must be called after RegionTable_Init + settings overrides are applied.
bool IsShuffled(const LocMeta& L) {
    // Gerudo Fortress (Thieves' Hideout) small keys are categorized LC_OTHER but governed by
    // their own setting (the four carpenter locations are combat-gated, not key-gated, so they
    // pool cleanly). Shuffle them for any non-vanilla fortress-key mode. Checked before the
    // category switch since LC_OTHER otherwise returns false.
    if (L.vanilla == RG_GERUDO_FORTRESS_SMALL_KEY)
        return ctx->GetOption(RSK_GERUDO_KEYS).Get() != RO_GERUDO_KEYS_VANILLA;
    // Frog Choir song rewards (F-046): LC_OTHER junk, pooled only when the setting is on.
    // Checked before the category switch since LC_OTHER otherwise returns false.
    if (IsFrogSongRupee(L.rc))
        return ctx->GetOption(RSK_SHUFFLE_FROG_SONG_RUPEES).Get() != 0;
    switch (L.category) {
        case LC_STANDARD:
            // Four otherwise-standard locations are gated by item-specific toggles. With
            // the toggle off the vanilla item stays put (location not pooled); with it on
            // the location joins the pool like any other standard check. The vacated item
            // is collected in-world during verify, so an Off seed stays beatable. (The Gerudo
            // Membership Card lives at the combat-gated "Freed All Carpenters" location, which
            // is categorized LC_STANDARD; without this gate it would always shuffle.)
            if (L.vanilla == RG_KOKIRI_SWORD) return ctx->GetOption(RSK_SHUFFLE_KOKIRI_SWORD).Get() != 0;
            if (L.vanilla == RG_MASTER_SWORD) return ctx->GetOption(RSK_SHUFFLE_MASTER_SWORD).Get() != 0;
            if (L.vanilla == RG_WEIRD_EGG)    return ctx->GetOption(RSK_SHUFFLE_WEIRD_EGG).Get() != 0;
            if (L.vanilla == RG_GERUDO_MEMBERSHIP_CARD)
                return ctx->GetOption(RSK_SHUFFLE_GERUDO_MEMBERSHIP_CARD).Get() != 0;
            return true;
        case LC_BOSS_HEART:
            // Boss-heart containers (and the Lens-of-Truth / Ice-Arrows checks grouped
            // here) have no toggle in the menu — always pooled, like LC_STANDARD.
            return true;
        case LC_SONG:
            // Songs are pooled for any non-off mode. WHERE they may land is set by the song
            // itemRule below: Song Locations restricts each song to a song-teaching location
            // (cross-world) via ZR_SONG_LOC; Anywhere leaves them unrestricted (also cross-world,
            // and lets song locations hold non-song items). Off keeps each song on its vanilla
            // teaching location. (The unmodeled Dungeon Rewards mode is folded to Anywhere in
            // Generate; the curated UI never offers it.)
            return ctx->GetOption(RSK_SHUFFLE_SONGS).Get() != RO_SONG_SHUFFLE_OFF;
        case LC_OCARINA:
            // On/off toggle: pools both ocarina locations (Saria's gift + Ocarina of Time).
            return ctx->GetOption(RSK_SHUFFLE_OCARINA).Get() != 0;
        case LC_ADULT_TRADE:
            // On/off toggle: pools the adult-trade-quest checks. Off leaves the vanilla
            // trade sequence in place (the Claim Check is a normal LC_STANDARD check).
            return ctx->GetOption(RSK_SHUFFLE_ADULT_TRADE).Get() != 0;
        case LC_SKULL_TOKEN: {
            uint8_t mode = ctx->GetOption(RSK_SHUFFLE_TOKENS).Get();
            if (mode == RO_TOKENSANITY_ALL) return true;
            if (mode == RO_TOKENSANITY_DUNGEONS) return L.dungeon;
            if (mode == RO_TOKENSANITY_OVERWORLD) return !L.dungeon;
            return false;  // RO_TOKENSANITY_OFF
        }
        case LC_SCRUB:
            // Scrubsanity pools every deku-scrub location (One-Time is normalized to
            // All in Generate, so any non-off mode shuffles them all).
            return ctx->GetOption(RSK_SHUFFLE_SCRUBS).Get() != RO_SCRUBS_OFF;
        case LC_SHOP:
            // Shopsanity (F-046 Pass 3): only the per-shop selection built in Generate is pooled
            // (Specific Count = N slots per shop, Random = a per-shop random 1-7). A non-selected
            // slot keeps its vanilla buy-item (self-placed own-world in Generate). Off -> empty set.
            return gShopShuffledSlots.count((int)L.rc) != 0;
        case LC_COW:
            // Cowsanity is a plain on/off toggle (0 = off); every cow is pooled when on.
            return ctx->GetOption(RSK_SHUFFLE_COWS).Get() != 0;
        case LC_FISH:
            // Fishsanity has Loach/Pond/Overworld/Both modes; the clean-room fill pools
            // ALL fish for any non-off mode (Generate normalizes the shipped value to Both
            // so client + server agree). Fish are junk (RG_FISH) so this can't strand.
            return ctx->GetOption(RSK_FISHSANITY).Get() != RO_FISHSANITY_OFF;
        case LC_POT:
            // Pots/crates/freestanding have Dungeons/Overworld/All modes; the clean-room
            // fill pools ALL of each for any non-off mode (Generate normalizes the shipped
            // value to All). All of these hold junk vanilla items, so they can't strand.
            return ctx->GetOption(RSK_SHUFFLE_POTS).Get() != RO_SHUFFLE_POTS_OFF;
        case LC_CRATE:
            return ctx->GetOption(RSK_SHUFFLE_CRATES).Get() != RO_SHUFFLE_CRATES_OFF;
        case LC_FREESTANDING:
            return ctx->GetOption(RSK_SHUFFLE_FREESTANDING).Get() != RO_SHUFFLE_FREESTANDING_OFF;
        case LC_BEEHIVE:
            // Beehives are a plain on/off toggle (0 = off).
            return ctx->GetOption(RSK_SHUFFLE_BEEHIVES).Get() != 0;
        // FEAT-5 dungeon items. The location (chest) is shuffled for any non-vanilla mode;
        // Generate folds the unsupported sub-modes (Start-With, Ganon-BK LACS/100GS) to a
        // supported one first, so "!= vanilla" here means own/any/overworld/anywhere. WHERE
        // the matching key/reward item may land is constrained by the restricted fill below.
        case LC_SMALL_KEY:
            return ctx->GetOption(RSK_KEYSANITY).Get() != RO_DUNGEON_ITEM_LOC_VANILLA;
        case LC_BOSS_KEY:
            return ctx->GetOption(RSK_BOSS_KEYSANITY).Get() != RO_DUNGEON_ITEM_LOC_VANILLA;
        case LC_MAP:
        case LC_COMPASS:
            return ctx->GetOption(RSK_SHUFFLE_MAPANDCOMPASS).Get() != RO_DUNGEON_ITEM_LOC_VANILLA;
        case LC_GANON_BOSS_KEY:
            return ctx->GetOption(RSK_GANONS_BOSS_KEY).Get() != RO_GANON_BOSS_KEY_VANILLA;
        case LC_DUNGEON_REWARD:
            // RC_GANON's "reward" is the Triforce (the win), never a shuffled dungeon reward — keep
            // it out of the pool so it can't displace a real reward or land at a boss.
            if (L.vanilla == RG_TRIFORCE) return false;
            return ctx->GetOption(RSK_SHUFFLE_DUNGEON_REWARDS).Get() != RO_DUNGEON_REWARDS_VANILLA;
        default:
            return false;  // LC_OTHER + sanities not yet pooled by the engine
    }
}

// Forward sphere search over the finished placement: start each world from its default
// state, repeatedly collect items at reachable locations into their owner's inventory
// (placed shuffled item, or non-shuffled vanilla item in-world) until nothing new opens.
int VerifyReachable(const std::vector<Placement>& placements, int numWorlds,
                    std::vector<std::shared_ptr<Rando::Logic>>& worlds,
                    const std::unordered_map<int, RandomizerGet>& vanillaOf,
                    const std::unordered_set<int>& shuffledSet,
                    const std::vector<RandomizerGet>& startWith,
                    std::unordered_set<long long>& reachedOut) {
    for (auto& w : worlds) w->Reset();
    // Start-With dungeon items are held by every world from the beginning (granted at save init
    // on the client). They are not placed, so seed each world's inventory with them before the
    // forward sweep or their dungeons would read as unreachable. See Generate().
    for (auto& w : worlds)
        for (RandomizerGet rg : startWith) w->CollectItem(rg, true);
    std::unordered_map<long long, std::pair<RandomizerGet, int>> placed;
    for (const auto& p : placements) placed[Key(p.locWorld, p.loc)] = { p.item, p.itemWorld };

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
                if (it != placed.end()) {                       // a shuffled placement
                    worlds[it->second.second]->CollectItem(it->second.first, true);
                    progress = true;
                } else if (!shuffledSet.count((int)rc)) {        // non-shuffled vanilla (in-world)
                    auto v = vanillaOf.find((int)rc);
                    if (v != vanillaOf.end()) { worlds[w]->CollectItem(v->second, true); progress = true; }
                }
            }
        }
    }
    reachedOut = collected;
    int placedReached = 0;
    for (const auto& p : placements)
        if (collected.count(Key(p.locWorld, p.loc))) placedReached++;
    return placedReached;
}
} // namespace

Result Generate(uint64_t seed, int numWorlds, const std::vector<SettingOverride>& settingOverrides,
                const ProgressFn& progress) {
    auto report = [&](float f, const char* s) { if (progress) progress(f, s); };
    report(0.01f, "Building region graph...");
    RegionTable_Init();

    // Apply caller settings on top of the baked defaults (before any logic runs).
    for (const auto& ov : settingOverrides)
        if (ov.key < (uint16_t)RSK_MAX) ctx->SetOption((RandomizerSettingKey)ov.key, ov.value);

    // Normalize settings the engine can't fully generate to the value it actually uses, so
    // the settings shipped in the .multiship match the pool that was generated (the client
    // derives its checks from these — a mismatch would leave checks unplaced). Remove an
    // entry when the engine learns to pool it.
    //
    // FEAT-5 dungeon items (F-045): the engine supports Vanilla, the placement-zone modes
    // (Own/Any Dungeon, Overworld, Anywhere) via the restricted fill below, AND Start-With (the
    // item is removed from the pool, granted to its owner from the start so reachability assumes
    // it, and shipped as Start-With so the SoH client grants it at save init). The only modes it
    // cannot model are Ganon's-Boss-Key win-condition variants (LACS / 100 GS), so fold those to
    // Own Dungeon (the boss key stays inside Ganon's Castle) and ship that effective value.
    {
        uint8_t g = ctx->GetOption(RSK_GANONS_BOSS_KEY).Get();
        if (g >= RO_GANON_BOSS_KEY_LACS_VANILLA)  // LACS-* + 100 GS (values 6..12)
            ctx->SetOption(RSK_GANONS_BOSS_KEY, RO_GANON_BOSS_KEY_OWN_DUNGEON);
    }
    // Scrubsanity IS supported: collapse One-Time -> All (the engine pools all scrubs).
    if (ctx->GetOption(RSK_SHUFFLE_SCRUBS).Get() != RO_SCRUBS_OFF)
        ctx->SetOption(RSK_SHUFFLE_SCRUBS, RO_SCRUBS_ALL);
    // Shopsanity (F-046 Pass 3): the per-shop slot selection is resolved by BuildShopSelection()
    // below (Specific Count = RSK_SHOPSANITY_COUNT slots/shop; Random = a per-shop random 1-7), so
    // the mode + count ship verbatim (no fold). Prices stay vanilla (RSK_SHOPSANITY_PRICES fixed).
    // Fishsanity IS supported, but the engine pools every fish regardless of the
    // Loach/Pond/Overworld/Both sub-mode. Canonicalize any non-off mode to Both so the
    // shipped settings describe the pool the client receives.
    if (ctx->GetOption(RSK_FISHSANITY).Get() != RO_FISHSANITY_OFF)
        ctx->SetOption(RSK_FISHSANITY, RO_FISHSANITY_BOTH);
    // Pots/crates/freestanding are pooled in full for any non-off mode; canonicalize the
    // Dungeons/Overworld sub-modes to All so the shipped settings match the generated pool.
    if (ctx->GetOption(RSK_SHUFFLE_POTS).Get() != RO_SHUFFLE_POTS_OFF)
        ctx->SetOption(RSK_SHUFFLE_POTS, RO_SHUFFLE_POTS_ALL);
    if (ctx->GetOption(RSK_SHUFFLE_CRATES).Get() != RO_SHUFFLE_CRATES_OFF)
        ctx->SetOption(RSK_SHUFFLE_CRATES, RO_SHUFFLE_CRATES_ALL);
    if (ctx->GetOption(RSK_SHUFFLE_FREESTANDING).Get() != RO_SHUFFLE_FREESTANDING_OFF)
        ctx->SetOption(RSK_SHUFFLE_FREESTANDING, RO_SHUFFLE_FREESTANDING_ALL);
    // Cowsanity + beehives are plain toggles — no sub-mode to normalize.
    // Songs (F-046): Off keeps songs at their vanilla teaching locations. Song Locations shuffles
    // all songs among all song-teaching locations, cross-world (the ZR_SONG_LOC rule below); Anywhere
    // lets songs land at any shuffled location cross-world (and song locations hold other items).
    // Both supported modes need no normalization (the value already matches the pool). The
    // Dungeon-Rewards mode (songs on boss blue-warps) is not modeled and not offered by the curated
    // UI; fold it to Anywhere so a hand-crafted preset can't ship a value placement doesn't honor.
    if (ctx->GetOption(RSK_SHUFFLE_SONGS).Get() == RO_SONG_SHUFFLE_DUNGEON_REWARDS)
        ctx->SetOption(RSK_SHUFFLE_SONGS, RO_SONG_SHUFFLE_ANYWHERE);
    // Ocarina / adult-trade / weird-egg / kokiri-sword / master-sword are plain on/off
    // toggles now read directly in IsShuffled — the shipped value already matches the
    // pool either way, so they need no normalization (like cows/beehives).
    //
    // Mask Quest (F-044): the engine models masks as borrow events (market.cpp), not as
    // pooled item-locations, so it cannot honor "Shuffle" — there is nothing to shuffle the
    // masks into. The curated UI no longer offers Shuffle; fold it to Vanilla defensively so
    // a hand-crafted preset can't ship a value placement doesn't actually honor. Vanilla and
    // Completed need no normalization — the borrow-event logic reads RSK_MASK_QUEST directly.
    if (ctx->GetOption(RSK_MASK_QUEST).Get() == RO_MASK_QUEST_SHUFFLE)
        ctx->SetOption(RSK_MASK_QUEST, RO_MASK_QUEST_VANILLA);
    //
    // Starting Age: SoH's user-facing RSK_STARTING_AGE (Child/Adult/Random) is normally
    // resolved by FinalizeSettings into the concrete RSK_SELECTED_STARTING_AGE that the
    // world logic + the reachability search (Search::Run) actually read. The clean-room
    // engine has no FinalizeSettings, so resolve it here: Random picks deterministically
    // from the seed (independent of the per-attempt fill salt); Child/Adult pass straight
    // through (RO_AGE_CHILD/ADULT line up with the RSK_SELECTED_STARTING_AGE choice values).
    // An adult start implies the Door of Time is already open (the Master Sword has been
    // pulled) — the model needs that so the player can time-travel back to child, so force
    // it. Collapsing Random + forcing the door keeps the shipped settings truthful (they
    // describe the world the seed was actually generated for).
    {
        uint8_t age = ctx->GetOption(RSK_STARTING_AGE).Get();
        uint8_t selected;
        if (age == RO_AGE_ADULT)      selected = RO_AGE_ADULT;
        else if (age == RO_AGE_CHILD) selected = RO_AGE_CHILD;
        else {  // RO_AGE_RANDOM (or any out-of-range value) -> deterministic per-seed pick
            std::mt19937_64 ageRng(seed ^ 0x5DA1A9E3C7B2F00DULL);
            selected = (ageRng() & 1) ? RO_AGE_ADULT : RO_AGE_CHILD;
        }
        ctx->SetOption(RSK_SELECTED_STARTING_AGE, selected);
        ctx->SetOption(RSK_STARTING_AGE, selected);  // collapse Random so the shipped value is concrete
        if (selected == RO_AGE_ADULT)
            ctx->SetOption(RSK_DOOR_OF_TIME, RO_DOOROFTIME_OPEN);
    }

    // Ganon's Trials (F-043b). The world logic gates Ganon's Tower on every NON-skipped trial
    // being cleared (ganons_castle.cpp's RR_GANONS_TOWER_ENTRYWAY), but trials default to
    // all-skipped (Context::ResetToDefaults), so without this nothing requires them. Resolve the
    // required COUNT from the setting and mark that many trials required so placement assumes the
    // real gate (Light Arrows reachable, etc.). Skip -> 0; Set Number -> RSK_TRIAL_COUNT; Random
    // Number -> a deterministic per-seed count. Which SPECIFIC trials are required does not change
    // reachability (Medallion-locked trials is off), but we choose a deterministic seed-shuffled
    // subset so the seed is reproducible, and we collapse the setting to a concrete (Set Number,
    // resolved count) which the write-back ships — the client mirrors the same count.
    {
        uint8_t trialMode = ctx->GetOption(RSK_GANONS_TRIALS).Get();
        int count;
        if (trialMode == RO_GANONS_TRIALS_SKIP) {
            count = 0;
        } else if (trialMode == RO_GANONS_TRIALS_RANDOM_NUMBER) {
            std::mt19937_64 trialRng(seed ^ 0x71A1C0FFEE5EED01ULL);
            count = (int)(trialRng() % (uint64_t)(TK_MAX + 1));  // 0..6 inclusive
        } else {  // RO_GANONS_TRIALS_SET_NUMBER (or out-of-range) -> the count slider
            count = (int)ctx->GetOption(RSK_TRIAL_COUNT).Get();
        }
        if (count < 0) count = 0;
        if (count > TK_MAX) count = TK_MAX;
        // Require the first `count` trials in canonical TrialKey order (Light, Forest, Fire, ...).
        // The SoH client mirrors this EXACT selection (savefile.cpp Randomizer_MultiShipApplyTrials),
        // so both worlds require the trials the seed was generated for. This lockstep matters:
        // different trials need different items, and the fill only guarantees the items for the
        // trials it marks required — a divergent client subset could demand an unreachable item. A
        // seed-randomized subset would need a byte-identical portable shuffle on both builds;
        // first-N is the simplest selection that stays in lockstep without that fragility.
        for (int i = 0; i < TK_MAX; ++i) ctx->GetTrial((TrialKey)i)->required = (i < count);
        // Collapse to a concrete mode + count so the shipped settings describe the real gate.
        ctx->SetOption(RSK_GANONS_TRIALS, RO_GANONS_TRIALS_SET_NUMBER);
        ctx->SetOption(RSK_TRIAL_COUNT, (uint8_t)count);
    }

    std::vector<std::shared_ptr<Rando::Logic>> worlds;
    worlds.push_back(logic);
    for (int w = 1; w < numWorlds; ++w) worlds.push_back(NewWorldLogic());

    // F-046 Pass 3: resolve shopsanity into a concrete per-shop slot selection BEFORE the location
    // split below (IsShuffled(LC_SHOP) reads gShopShuffledSlots). Deterministic from the seed
    // (independent of the per-attempt fill RNG). The 8 shops each have 8 slots, contiguous in
    // kLocations order; Specific Count shuffles RSK_SHOPSANITY_COUNT of them per shop, Random a
    // per-shop random 1-7. Non-selected slots keep their vanilla buy-item (self-placed after the
    // fill, so the client shows them as normal shop items). shopSlotsAll drives that self-placement.
    std::vector<RandomizerCheck> shopSlotsAll;
    for (int i = 0; i < kLocationCount; ++i)
        if (kLocations[i].category == LC_SHOP && kLocations[i].vanilla != RG_NONE)
            shopSlotsAll.push_back(kLocations[i].rc);
    gShopShuffledSlots.clear();
    {
        uint8_t shopMode = ctx->GetOption(RSK_SHOPSANITY).Get();
        if (shopMode != RO_SHOPSANITY_OFF) {
            constexpr int kSlotsPerShop = 8;
            std::mt19937_64 shopRng(seed ^ 0x5405A1E7C0FFEE11ULL);  // distinct salt, seed-derived
            int specificCount = (int)ctx->GetOption(RSK_SHOPSANITY_COUNT).Get();  // enum value == the count
            if (specificCount < 0) specificCount = 0;
            if (specificCount > kSlotsPerShop) specificCount = kSlotsPerShop;
            for (size_t base = 0; base + kSlotsPerShop <= shopSlotsAll.size(); base += kSlotsPerShop) {
                int n = (shopMode == RO_SHOPSANITY_RANDOM)
                            ? (int)(shopRng() % (uint64_t)(kSlotsPerShop - 1)) + 1  // 1..7 per shop
                            : specificCount;
                std::vector<RandomizerCheck> slots(shopSlotsAll.begin() + base,
                                                   shopSlotsAll.begin() + base + kSlotsPerShop);
                std::shuffle(slots.begin(), slots.end(), shopRng);
                for (int k = 0; k < n && k < kSlotsPerShop; ++k) gShopShuffledSlots.insert((int)slots[k]);
            }
        }
    }

    // Location data.
    std::vector<RandomizerCheck> shuffledLocs, nonShuffledLocs;
    std::unordered_map<int, RandomizerGet> vanillaOf;
    std::unordered_set<int> shuffledSet, adv;
    for (int i = 0; i < kItemCount; ++i)
        if (kItems[i].advancement) adv.insert((int)kItems[i].rg);
    for (int i = 0; i < kLocationCount; ++i) {
        const auto& L = kLocations[i];
        if (L.rc == RC_UNKNOWN_CHECK || L.vanilla == RG_NONE) continue;
        vanillaOf[(int)L.rc] = L.vanilla;
        if (IsShuffled(L)) { shuffledLocs.push_back(L.rc); shuffledSet.insert((int)L.rc); }
        else               { nonShuffledLocs.push_back(L.rc); }
    }

    // FEAT-5: per-location dungeon zone + per-item placement restriction. A restricted
    // dungeon item may only land in locations of its allowed zone, in its own world; the
    // chest it vacates is a normal shuffled location that can receive anything.
    std::vector<uint8_t> locZone(RCM, (uint8_t)DZ_OVERWORLD);
    std::unordered_set<int> rewardLocSet;
    std::unordered_set<int> songLocSet;  // F-046: the song-teaching locations (ZR_SONG_LOC sink)
    for (int i = 0; i < kLocationCount; ++i) {
        const auto& L = kLocations[i];
        if ((int)L.rc < RCM) locZone[(int)L.rc] = L.zone;
        // RC_GANON (vanilla Triforce) is not a reward sink — exclude it so End-of-Dungeons rewards
        // only ever land at the 8 boss blue-warps + Rauru's Chamber of Sages (9 locs, 9 rewards).
        if (L.category == LC_DUNGEON_REWARD && L.vanilla != RG_TRIFORCE) rewardLocSet.insert((int)L.rc);
        if (L.category == LC_SONG) songLocSet.insert((int)L.rc);
    }
    auto dlocRule = [](uint8_t m) -> ZoneRule {
        switch (m) {
            case RO_DUNGEON_ITEM_LOC_OWN_DUNGEON: return ZR_OWN;
            case RO_DUNGEON_ITEM_LOC_ANY_DUNGEON: return ZR_ANY_DUNGEON;
            case RO_DUNGEON_ITEM_LOC_OVERWORLD:   return ZR_OVERWORLD;
            default:                              return ZR_NONE;  // Anywhere (Vanilla isn't pooled)
        }
    };
    auto gbkRule = [](uint8_t m) -> ZoneRule {
        switch (m) {
            case RO_GANON_BOSS_KEY_OWN_DUNGEON: return ZR_OWN;
            case RO_GANON_BOSS_KEY_ANY_DUNGEON: return ZR_ANY_DUNGEON;
            case RO_GANON_BOSS_KEY_OVERWORLD:   return ZR_OVERWORLD;
            default:                            return ZR_NONE;  // Anywhere
        }
    };
    auto rewardRule = [](uint8_t m) -> ZoneRule {
        switch (m) {
            case RO_DUNGEON_REWARDS_END_OF_DUNGEON: return ZR_REWARD_LOC;
            case RO_DUNGEON_REWARDS_OWN_DUNGEON:    return ZR_OWN;
            case RO_DUNGEON_REWARDS_ANY_DUNGEON:    return ZR_ANY_DUNGEON;
            case RO_DUNGEON_REWARDS_OVERWORLD:      return ZR_OVERWORLD;
            default:                                return ZR_NONE;  // Anywhere
        }
    };
    // Gerudo Fortress (Thieves' Hideout) small keys have their own four-mode setting (no Own
    // Dungeon — the fortress isn't a single dungeon zone). Vanilla isn't pooled.
    auto gerudoRule = [](uint8_t m) -> ZoneRule {
        switch (m) {
            case RO_GERUDO_KEYS_ANY_DUNGEON: return ZR_ANY_DUNGEON;
            case RO_GERUDO_KEYS_OVERWORLD:   return ZR_OVERWORLD;
            default:                         return ZR_NONE;  // Anywhere
        }
    };
    // Songs (F-046): Song Locations restricts each song to a song-teaching location; Anywhere
    // (and Off, which isn't pooled) leaves it unrestricted. ZR_SONG_LOC is CROSS-WORLD (see
    // `allowed`), so all songs from both worlds shuffle among all song locations from both worlds.
    auto songRule = [](uint8_t m) -> ZoneRule {
        return m == RO_SONG_SHUFFLE_SONG_LOCATIONS ? ZR_SONG_LOC : ZR_NONE;
    };
    uint8_t mKeys   = ctx->GetOption(RSK_KEYSANITY).Get();
    uint8_t mBoss   = ctx->GetOption(RSK_BOSS_KEYSANITY).Get();
    uint8_t mMC     = ctx->GetOption(RSK_SHUFFLE_MAPANDCOMPASS).Get();
    uint8_t mGBK    = ctx->GetOption(RSK_GANONS_BOSS_KEY).Get();
    uint8_t mRew    = ctx->GetOption(RSK_SHUFFLE_DUNGEON_REWARDS).Get();
    uint8_t mGerudo = ctx->GetOption(RSK_GERUDO_KEYS).Get();
    uint8_t mSongs  = ctx->GetOption(RSK_SHUFFLE_SONGS).Get();
    // Items granted from the start (Start-With modes). They are removed from the pool (their
    // vacated location is filled 1:1 with junk) and collected into every world's permanent
    // inventory so the fill's reachability assumes them; the value ships as Start-With so the
    // SoH client grants them at save init. Gerudo Fortress keys have no Start-With mode.
    std::unordered_set<int> startWith;
    std::unordered_map<int, ItemRule> itemRule;  // rg -> restriction (constrained items only)
    for (int i = 0; i < kLocationCount; ++i) {
        const auto& L = kLocations[i];
        ZoneRule zr = ZR_NONE;
        bool isStartWith = false;
        if (L.vanilla == RG_GERUDO_FORTRESS_SMALL_KEY) {
            zr = gerudoRule(mGerudo);
        } else switch (L.category) {
            case LC_SMALL_KEY:            isStartWith = (mKeys == RO_DUNGEON_ITEM_LOC_STARTWITH); zr = dlocRule(mKeys); break;
            case LC_BOSS_KEY:             isStartWith = (mBoss == RO_DUNGEON_ITEM_LOC_STARTWITH); zr = dlocRule(mBoss); break;
            case LC_MAP: case LC_COMPASS: isStartWith = (mMC   == RO_DUNGEON_ITEM_LOC_STARTWITH); zr = dlocRule(mMC);   break;
            case LC_GANON_BOSS_KEY:       isStartWith = (mGBK  == RO_GANON_BOSS_KEY_STARTWITH);    zr = gbkRule(mGBK);   break;
            case LC_DUNGEON_REWARD:       zr = rewardRule(mRew); break;
            case LC_SONG:                 zr = songRule(mSongs); break;
            default: continue;
        }
        if (isStartWith)         startWith.insert((int)L.vanilla);
        else if (zr != ZR_NONE)  itemRule[(int)L.vanilla] = { zr, L.zone };
    }

    // Skip Child Zelda grants Zelda's Letter at save init (the SoH client applies it from
    // RSK_SKIP_CHILD_ZELDA), so it must NOT also be shuffled into the pool — otherwise the letter is
    // double-sourced (granted at start AND placed at a location, as a playtest seed showed). Treat it
    // as a start-with item: collected into every world for logic (its Kakariko-gate access holds from
    // the start) and its vanilla slot filled with junk. RC_HC_ZELDAS_LETTER itself stays shuffled and
    // holds a pooled item, auto-collected at start via root.cpp's Skip-Child-Zelda root access.
    if (ctx->GetOption(RSK_SKIP_CHILD_ZELDA).Get() != 0) {
        startWith.insert((int)RG_ZELDAS_LETTER);
    }

    // Starting Items (F-048). Each enabled "start with" equipment/song that is otherwise a shuffled
    // placement is granted at save init by the SoH client (the shared start-state path), so it must be
    // removed from the pool (never double-sourced) and collected into every world from the start so the
    // fill's reachability assumes it (available from sphere 0). Only the swords (their LC_STANDARD
    // chest) and the twelve songs (their LC_SONG teaching location) need this — each occupies exactly
    // ONE location, so the remove-all startWith set removes exactly that single pool copy, which is
    // correct. The ocarina is progressive (two identical RG_PROGRESSIVE_OCARINA in the pool), so it is
    // handled by COUNT just below instead. Consumables (Deku Shield / sticks / nuts / beans), the
    // starting hearts and the starting GS-token count are grant-only start QUANTITIES the client
    // applies — they are NOT unique pool items (e.g. RG_DEKU_SHIELD is the vanilla content of several
    // chests), so they are never removed from the pool here. When the matching Tab 3 shuffle toggle is
    // Off the item isn't pooled anyway, so an entry here is a harmless no-op for placement (it still
    // seeds logic). The client grants every one of these idempotently via the once-guarded start path.
    static const struct { RandomizerSettingKey key; RandomizerGet item; } kStartItems[] = {
        { RSK_STARTING_KOKIRI_SWORD,       RG_KOKIRI_SWORD },
        { RSK_STARTING_MASTER_SWORD,       RG_MASTER_SWORD },
        { RSK_STARTING_ZELDAS_LULLABY,     RG_ZELDAS_LULLABY },
        { RSK_STARTING_EPONAS_SONG,        RG_EPONAS_SONG },
        { RSK_STARTING_SARIAS_SONG,        RG_SARIAS_SONG },
        { RSK_STARTING_SUNS_SONG,          RG_SUNS_SONG },
        { RSK_STARTING_SONG_OF_TIME,       RG_SONG_OF_TIME },
        { RSK_STARTING_SONG_OF_STORMS,     RG_SONG_OF_STORMS },
        { RSK_STARTING_MINUET_OF_FOREST,   RG_MINUET_OF_FOREST },
        { RSK_STARTING_BOLERO_OF_FIRE,     RG_BOLERO_OF_FIRE },
        { RSK_STARTING_SERENADE_OF_WATER,  RG_SERENADE_OF_WATER },
        { RSK_STARTING_REQUIEM_OF_SPIRIT,  RG_REQUIEM_OF_SPIRIT },
        { RSK_STARTING_NOCTURNE_OF_SHADOW, RG_NOCTURNE_OF_SHADOW },
        { RSK_STARTING_PRELUDE_OF_LIGHT,   RG_PRELUDE_OF_LIGHT },
    };
    for (const auto& si : kStartItems)
        if (ctx->GetOption(si.key).Get() != 0) startWith.insert((int)si.item);

    // Starting Ocarina (F-048). Both ocarina locations hold RG_PROGRESSIVE_OCARINA, so "Fairy Ocarina"
    // grants ONE progressive ocarina (remove one pool copy, leaving the second still findable) and
    // "Ocarina of Time" grants TWO (remove both). This is a COUNT, so it can't use the remove-all
    // startWith set: the pool loop below junks the first `startOcarinas` ocarina slots per world, and
    // startWithList collects that many into each world's start inventory (CollectItem is progressive).
    int startOcarinas = 0;
    {
        uint8_t oc = ctx->GetOption(RSK_STARTING_OCARINA).Get();
        if (oc == RO_STARTING_OCARINA_FAIRY)     startOcarinas = 1;
        else if (oc == RO_STARTING_OCARINA_TIME) startOcarinas = 2;
    }

    // Starting GS Tokens (F-048). ONLY a pool edit under Token Shuffle: with tokensanity on, each
    // shuffled GS location contributes an RG_GOLD_SKULLTULA_TOKEN to the pool, so starting with N of
    // them must remove N from the pool (leaving the rest to find — otherwise all 100 are still placed
    // and the count overshoots the cap) and seed N into every world so the token-gated checks (the
    // Skulltula House rewards, gated on GoldSkulltulasCount) still assume them. Same count mechanism as
    // the ocarina; the pool loop caps the removal at the number of shuffled GS locations. With
    // tokensanity Off the GS tokens are not pooled (the locations give tokens in-world), so the count
    // is a pure client start quantity and no pool edit is made.
    int startTokens = 0;
    if (ctx->GetOption(RSK_SHUFFLE_TOKENS).Get() != RO_TOKENSANITY_OFF)
        startTokens = (int)ctx->GetOption(RSK_STARTING_SKULLTULA_TOKEN).Get();

    // Key Rings (F-045). A key-ring replaces a dungeon's individual small keys with a single
    // item that grants ALL of that dungeon's keys (Logic::CollectItem maps RG_*_KEY_RING to a
    // small-key count of 10). Only dungeons whose small keys are actually shuffled are eligible
    // (a ring "has no effect" under Vanilla / Start-With keys); Gerudo Fortress is eligible only
    // with non-vanilla fortress keys AND Normal carpenters. The selected dungeons are resolved
    // deterministically from the seed (independent of the per-attempt fill RNG) so the pool is
    // stable; the pool loop below then emits one ring (+ junk for the redundant slots) per
    // selected dungeon, and the ring inherits its small key's placement zone.
    struct KeyringDungeon { RandomizerGet smallKey; RandomizerGet ring; bool gerudoFortress; };
    static const KeyringDungeon kKeyringDungeons[] = {
        { RG_FOREST_TEMPLE_SMALL_KEY,          RG_FOREST_TEMPLE_KEY_RING,          false },
        { RG_FIRE_TEMPLE_SMALL_KEY,            RG_FIRE_TEMPLE_KEY_RING,            false },
        { RG_WATER_TEMPLE_SMALL_KEY,           RG_WATER_TEMPLE_KEY_RING,           false },
        { RG_SPIRIT_TEMPLE_SMALL_KEY,          RG_SPIRIT_TEMPLE_KEY_RING,          false },
        { RG_SHADOW_TEMPLE_SMALL_KEY,          RG_SHADOW_TEMPLE_KEY_RING,          false },
        { RG_BOTTOM_OF_THE_WELL_SMALL_KEY,     RG_BOTTOM_OF_THE_WELL_KEY_RING,     false },
        { RG_GERUDO_TRAINING_GROUND_SMALL_KEY, RG_GERUDO_TRAINING_GROUND_KEY_RING, false },
        { RG_GANONS_CASTLE_SMALL_KEY,          RG_GANONS_CASTLE_KEY_RING,          false },
        { RG_GERUDO_FORTRESS_SMALL_KEY,        RG_GERUDO_FORTRESS_KEY_RING,        true  },
    };
    const bool keysShuffled = (mKeys != RO_DUNGEON_ITEM_LOC_VANILLA &&
                               mKeys != RO_DUNGEON_ITEM_LOC_STARTWITH);
    const bool gerudoShuffled = (mGerudo != RO_GERUDO_KEYS_VANILLA);
    const bool carpentersNormal = ctx->GetOption(RSK_GERUDO_FORTRESS).Is(RO_GF_CARPENTERS_NORMAL);
    std::unordered_map<int, int> keyringItemOf;  // smallKeyRG -> ringRG for selected dungeons
    {
        std::vector<int> eligible;
        for (int i = 0; i < (int)(sizeof(kKeyringDungeons) / sizeof(kKeyringDungeons[0])); ++i) {
            const auto& d = kKeyringDungeons[i];
            bool ok = d.gerudoFortress ? (gerudoShuffled && carpentersNormal) : keysShuffled;
            if (ok) eligible.push_back(i);
        }
        uint8_t krMode = ctx->GetOption(RSK_KEYRINGS).Get();
        int krCount = 0;
        if (krMode != RO_KEYRINGS_OFF && !eligible.empty()) {
            std::mt19937_64 krRng(seed ^ 0x9C0FFEE5B16B00B5ULL);  // distinct salt, seed-derived
            std::shuffle(eligible.begin(), eligible.end(), krRng);
            if (krMode == RO_KEYRINGS_RANDOM)
                krCount = (int)(krRng() % (uint64_t)(eligible.size() + 1));  // 0..all eligible
            else                                                              // Count (or Selection)
                krCount = (int)ctx->GetOption(RSK_KEYRINGS_RANDOM_COUNT).Get();
            if (krCount < 0) krCount = 0;
            if (krCount > (int)eligible.size()) krCount = (int)eligible.size();
            for (int i = 0; i < krCount; ++i) {
                const auto& d = kKeyringDungeons[eligible[i]];
                keyringItemOf[(int)d.smallKey] = (int)d.ring;
            }
        }
        // A ring inherits the placement zone of the small key it replaces (none under Anywhere).
        for (const auto& kv : keyringItemOf) {
            auto it = itemRule.find(kv.first);
            if (it != itemRule.end()) itemRule[kv.second] = it->second;
        }
        // Ship a concrete, reproducible selection size; collapse non-Off modes to Count. The
        // client derives the actual rings from the placed RG_*_KEY_RING items, not from these.
        ctx->SetOption(RSK_KEYRINGS_RANDOM_COUNT, (uint8_t)krCount);
        if (krMode != RO_KEYRINGS_OFF) ctx->SetOption(RSK_KEYRINGS, RO_KEYRINGS_COUNT);
    }
    // Stable, deterministic order for the per-world start-of-fill grant (CollectItem is
    // order-independent, but a fixed order keeps the fill reproducible across std-lib builds).
    std::vector<RandomizerGet> startWithList;
    for (int v : startWith) startWithList.push_back((RandomizerGet)v);
    std::sort(startWithList.begin(), startWithList.end());
    // F-048: the starting ocarina(s) are progressive, so they are NOT in the remove-all startWith set;
    // append one copy per granted level (Fairy = 1, Ocarina of Time = 2) so every world collects them
    // at the start of the fill and in VerifyReachable (CollectItem advances Fairy -> Ocarina of Time).
    // The pool loop removes exactly this many pool copies. Appended after the sort — order-independent
    // for CollectItem, and always the same order, so the fill stays reproducible.
    for (int i = 0; i < startOcarinas; ++i) startWithList.push_back(RG_PROGRESSIVE_OCARINA);
    // F-048: seed the starting GS tokens so token-gated checks assume them (see startTokens above).
    // The pool loop removed this many token items, so logic collects (shuffled GS - startTokens) more
    // for the same total. CollectItem(RG_GOLD_SKULLTULA_TOKEN) bumps gsTokens by one each call.
    for (int i = 0; i < startTokens; ++i) startWithList.push_back(RG_GOLD_SKULLTULA_TOKEN);
    auto ruleFor = [&](RandomizerGet rg) -> const ItemRule* {
        auto it = itemRule.find((int)rg);
        return it == itemRule.end() ? nullptr : &it->second;
    };
    auto allowed = [&](int w, RandomizerCheck rc, const ItemRule* ir, int owner) -> bool {
        if (!ir) return true;            // unrestricted (free item, or Anywhere mode)
        // Songs (Song Locations mode) are location-restricted but CROSS-WORLD: any world's song may
        // land at any world's song-teaching location (Zelda's Lullaby where Epona's Song is taught;
        // P1's Saria's Song at P2's Serenade location). Checked BEFORE the own-world clause the
        // dungeon-zone rules use. All songs are advancement + ranked first in `tightness`, so they
        // claim every song location before anything else can — giving a songs<->song-locations
        // bijection (song locations only ever hold songs; songs only ever land at song locations).
        if (ir->zr == ZR_SONG_LOC) return songLocSet.count((int)rc) != 0;
        if (w != owner) return false;    // dungeon/reward rules keep their item in its own world
        uint8_t z = locZone[(int)rc];
        switch (ir->zr) {
            case ZR_OWN:         return z == ir->home;
            case ZR_ANY_DUNGEON: return z != (uint8_t)DZ_OVERWORLD;
            case ZR_OVERWORLD:   return z == (uint8_t)DZ_OVERWORLD;
            case ZR_REWARD_LOC:  return rewardLocSet.count((int)rc) != 0;
            default:             return true;
        }
    };

    // Assumed fill can occasionally strand progression (assumed-fill candidate search
    // assumes all unplaced items, so some seeds form placement cycles). Like SoH/AP, we
    // retry with a salted RNG until beatable. Same input seed => same result (the salt
    // sequence is deterministic).
    Result res;
    res.seed = seed;
    // Capture the exact settings generation runs under, so the .multiship can ship
    // them to clients (their world must match these, not their local rando menu).
    {
        const auto& opts = ctx->GetAllOptions();
        res.settings.assign(opts.begin(), opts.end());
    }
    // Expose the per-world start-of-fill grant so the F-053 hint generator can replay the
    // seed's true reachability (these items are held from sphere 0 but never placed).
    res.startWith = startWithList;

    // F-046 Pass 3: assign a deterministic price to every shuffled shop slot BEFORE the fill
    // runs, so the affordability gate (a shop rule's GetCheckPrice() <= GetWalletCapacity())
    // shapes placement — progression can't land behind a price no reachable wallet can afford.
    // Price is derived from a PER-CHECK seeded RNG, so it's independent of the slot set's
    // (unordered) iteration order and stable across runs/platforms. Weighted toward affordable,
    // multiples of 5, mirroring OoTR-style shopsanity: most on the base/adult wallet, a minority
    // needing the giant wallet. Captured into res.shopPrices to ship to the client (which shows +
    // charges the same cost). Empty when shopsanity is Off (gShopShuffledSlots empty).
    ResetShopPrices();
    res.shopPrices.clear();
    {
        std::vector<int> pricedSlots(gShopShuffledSlots.begin(), gShopShuffledSlots.end());
        std::sort(pricedSlots.begin(), pricedSlots.end());  // deterministic ship order
        for (int check : pricedSlots) {
            std::mt19937_64 pr(seed ^ 0x9E3779B97F4A7C15ULL ^ ((uint64_t)(uint32_t)check * 0x100000001B3ULL));
            uint64_t tier = pr() % 100;
            int units;  // final price = units * 5
            if (tier < 50)      units = (int)(pr() % 20);       // 0..95    (base wallet, 99)
            else if (tier < 85) units = 20 + (int)(pr() % 21);  // 100..200 (adult wallet, 200)
            else                units = 41 + (int)(pr() % 20);  // 205..300 (giant wallet, 500)
            uint16_t price = (uint16_t)(units * 5);
            SetShopPrice(check, price);
            res.shopPrices.push_back({ (uint16_t)check, price });
        }
    }

    constexpr int kMaxAttempts = 40;
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        char stage[96];
        std::snprintf(stage, sizeof(stage), "Attempt %d - preparing item pool...", attempt + 1);
        report(0.04f, stage);
        for (auto& w : worlds) w->Reset();
        // Start-With dungeon items: held by every world from the start (not placed). Collect them
        // now so they persist through the whole fill (the pool below never re-adds them, so the
        // assumed-fill removals can't strip them).
        for (auto& w : worlds)
            for (RandomizerGet rg : startWithList) w->CollectItem(rg, true);
        std::mt19937_64 rng(seed + (uint64_t)attempt * 0x9E3779B97F4A7C15ULL);

        std::vector<PoolItemInternal> progression, junk;
        for (int w = 0; w < numWorlds; ++w) {
            std::unordered_set<int> ringEmitted;  // small-key RG whose ring is already in this world's pool
            int ocarinasToRemove = startOcarinas;  // F-048: junk this many pool ocarinas per world
            int tokensToRemove = startTokens;      // F-048: junk this many pool GS tokens per world
            for (RandomizerCheck rc : shuffledLocs) {
                RandomizerGet it = vanillaOf[(int)rc];
                if (startWith.count((int)it)) {        // granted at start -> slot gets junk instead
                    junk.push_back({ RG_RECOVERY_HEART, w });
                    continue;
                }
                if (it == RG_PROGRESSIVE_OCARINA && ocarinasToRemove > 0) {  // F-048 starting ocarina
                    --ocarinasToRemove;                 // remove only as many copies as we granted
                    junk.push_back({ RG_RECOVERY_HEART, w });
                    continue;
                }
                if (it == RG_GOLD_SKULLTULA_TOKEN && tokensToRemove > 0) {   // F-048 starting GS tokens
                    --tokensToRemove;                   // remove only as many as we start with (cap = # GS locs)
                    junk.push_back({ RG_RECOVERY_HEART, w });
                    continue;
                }
                auto kr = keyringItemOf.find((int)it);  // a keyring dungeon's small key
                if (kr != keyringItemOf.end()) {
                    if (ringEmitted.insert((int)it).second)
                        progression.push_back({ (RandomizerGet)kr->second, w });  // the single key ring
                    else
                        junk.push_back({ RG_RECOVERY_HEART, w });                 // redundant key -> junk
                    continue;
                }
                (adv.count((int)it) ? progression : junk).push_back({ it, w });
            }
        }
        // Assumed inventory per world = ALL its shuffled progression (removed as placed).
        for (const auto& p : progression) worlds[p.owner]->CollectItem(p.item, true);

        std::vector<char> empty(numWorlds * RCM, 0);
        for (int w = 0; w < numWorlds; ++w)
            for (RandomizerCheck rc : shuffledLocs) empty[Key(w, rc)] = 1;

        std::vector<Placement> placements;
        std::unordered_map<long long, std::pair<RandomizerGet, int>> placedSoFar;

        // Within the scarce reward-loc zone the spiritual stones (Kokiri Emerald / Goron Ruby /
        // Zora Sapphire) must be placed BEFORE the medallions. With a closed Door of Time the stones
        // gate adult access (temple_of_time.cpp opens the door only at StoneCount()==3), so for the
        // End-of-Dungeons reward shuffle each stone must land at one of the three CHILD-dungeon boss
        // rewards (Queen Gohma / King Dodongo / Barinade) — the only reward locations reachable as
        // child, and there are exactly three. A medallion is never an adult-access gate, so if one
        // claimed a child reward loc first a stone would strand behind an adult dungeon; the assumed
        // fill would then lean on the 40-attempt retry to recover, which can EXHAUST and ship a
        // LOCKED seed (measured: ~37 of 40 attempts even when it does succeed). Ordering stones
        // first lets them take the child reward locs deterministically. Harmless for every other
        // Door-of-Time mode (the stones just take reward locs first, all reachable) and for the
        // other reward zones (Own/Any-Dungeon/Overworld/Anywhere have abundant child locations).
        auto isStone = [](RandomizerGet rg) {
            return rg == RG_KOKIRI_EMERALD || rg == RG_GORON_RUBY || rg == RG_ZORA_SAPPHIRE;
        };
        // Constraint tightness (fewer legal slots = smaller = place earlier so the scarce zones
        // aren't starved): stone rewards, then other rewards, then own-dungeon, then any/ow.
        auto tightness = [&](RandomizerGet rg) -> int {
            const ItemRule* ir = ruleFor(rg);
            if (!ir) return 5;
            switch (ir->zr) {
                case ZR_REWARD_LOC:  return isStone(rg) ? 0 : 1;  // stones before medallions
                // Songs fill their own scarce, exactly-sized zone (all songs into all song
                // locations, cross-world — 24 into 24 for two worlds) that unrestricted items also
                // compete for, so place them first to guarantee the bijection.
                case ZR_SONG_LOC:    return 1;
                case ZR_OWN:         return 2;
                case ZR_ANY_DUNGEON: return 3;
                case ZR_OVERWORLD:   return 4;
                default:             return 5;
            }
        };
        auto byTightness = [&](const PoolItemInternal& a, const PoolItemInternal& b) {
            return tightness(a.item) < tightness(b.item);
        };

        size_t placedIdx = 0;
        const size_t progTotal = progression.size();
        // Assumed fill of one progression item: forward-sweep already-placed (cross-world to
        // owner) + non-shuffled vanilla into inventory, gather reachable empty slots the item
        // is allowed in, pick one; snapshot/restore around the sweep.
        auto placeItem = [&](const PoolItemInternal& p) {
            if ((placedIdx & 7) == 0) {
                std::snprintf(stage, sizeof(stage), "Attempt %d - placing items (%zu/%zu)",
                              attempt + 1, placedIdx, progTotal);
                report(progTotal ? 0.05f + 0.85f * ((float)placedIdx / (float)progTotal) : 0.05f, stage);
            }
            ++placedIdx;
            worlds[p.owner]->CollectItem(p.item, false);   // remove from assumed inventory

            std::vector<Rando::SaveContext> snap(numWorlds);
            for (int w = 0; w < numWorlds; ++w) snap[w] = *worlds[w]->GetSaveContext();

            std::unordered_set<long long> swept;
            bool prog = true;
            while (prog) {
                prog = false;
                for (int w = 0; w < numWorlds; ++w) {
                    logic = worlds[w];
                    for (RandomizerCheck rc : Search::ReachableLocations()) {
                        long long k = Key(w, rc);
                        if (!swept.insert(k).second) continue;
                        auto it = placedSoFar.find(k);
                        if (it != placedSoFar.end()) {
                            worlds[it->second.second]->CollectItem(it->second.first, true); prog = true;
                        } else if (!shuffledSet.count((int)rc)) {
                            auto v = vanillaOf.find((int)rc);
                            if (v != vanillaOf.end()) { worlds[w]->CollectItem(v->second, true); prog = true; }
                        }
                    }
                }
            }

            const ItemRule* ir = ruleFor(p.item);
            std::vector<std::pair<int, RandomizerCheck>> cands;
            for (int w = 0; w < numWorlds; ++w) {
                logic = worlds[w];
                for (RandomizerCheck rc : Search::ReachableLocations())
                    if (empty[Key(w, rc)] && shuffledSet.count((int)rc) && allowed(w, rc, ir, p.owner))
                        cands.push_back({ w, rc });
            }
            for (int w = 0; w < numWorlds; ++w) *worlds[w]->GetSaveContext() = snap[w];  // restore

            // Fallback: no reachable allowed slot -> any empty allowed slot (a restricted
            // item must still respect its zone so the shipped setting stays truthful).
            if (cands.empty())
                for (int w = 0; w < numWorlds; ++w)
                    for (RandomizerCheck rc : shuffledLocs)
                        if (empty[Key(w, rc)] && allowed(w, rc, ir, p.owner)) cands.push_back({ w, rc });
            if (cands.empty()) return;  // no legal slot (rare) -> leave unplaced; a retry catches the strand
            auto pick = cands[rng() % cands.size()];
            empty[Key(pick.first, pick.second)] = 0;
            placements.push_back({ pick.second, pick.first, p.item, p.owner });
            placedSoFar[Key(pick.first, pick.second)] = { p.item, p.owner };
        };

        // Restricted progression first (tightest constraint first: rewards before keys, so
        // the scarce reward-locs aren't taken by an own-dungeon key/map), then free.
        std::shuffle(progression.begin(), progression.end(), rng);
        std::vector<PoolItemInternal> restrictedProg, freeProg;
        for (const auto& p : progression) (ruleFor(p.item) ? restrictedProg : freeProg).push_back(p);
        std::stable_sort(restrictedProg.begin(), restrictedProg.end(), byTightness);
        for (const auto& p : restrictedProg) placeItem(p);

        // Reserve restricted junk (e.g. own-dungeon maps/compasses) AFTER restricted
        // progression (reward-locs etc. already claimed) but BEFORE free items (so they
        // can't steal its zone). Junk needs no reachability. Each restricted item's own
        // vacated chest is a slot in its zone, so a legal slot always exists.
        std::shuffle(junk.begin(), junk.end(), rng);
        std::vector<PoolItemInternal> freeJunk, restrictedJunk;
        for (const auto& j : junk) (ruleFor(j.item) ? restrictedJunk : freeJunk).push_back(j);
        std::stable_sort(restrictedJunk.begin(), restrictedJunk.end(), byTightness);
        for (const auto& j : restrictedJunk) {
            const ItemRule* ir = ruleFor(j.item);
            std::vector<std::pair<int, RandomizerCheck>> slots;
            for (int w = 0; w < numWorlds; ++w)
                for (RandomizerCheck rc : shuffledLocs)
                    if (empty[Key(w, rc)] && allowed(w, rc, ir, j.owner)) slots.push_back({ w, rc });
            if (slots.empty()) continue;  // no room in zone (shouldn't happen for balanced pools)
            auto pick = slots[rng() % slots.size()];
            empty[Key(pick.first, pick.second)] = 0;
            placements.push_back({ pick.second, pick.first, j.item, j.owner });
        }

        // Free progression via assumed fill (restricted items already placed/removed).
        for (const auto& p : freeProg) placeItem(p);

        // Free junk fill: drop into any remaining empty slot.
        size_t ji = 0;
        for (int w = 0; w < numWorlds && ji < freeJunk.size(); ++w)
            for (RandomizerCheck rc : shuffledLocs) {
                if (!empty[Key(w, rc)]) continue;
                if (ji >= freeJunk.size()) break;
                placements.push_back({ rc, w, freeJunk[ji].item, freeJunk[ji].owner });
                empty[Key(w, rc)] = 0;
                ++ji;
            }

        // verify: every ADVANCEMENT item reachable? (unreachable junk is harmless)
        std::snprintf(stage, sizeof(stage), "Attempt %d - verifying reachability...", attempt + 1);
        report(0.92f, stage);
        std::unordered_set<long long> reachedKeys;
        int reached = VerifyReachable(placements, numWorlds, worlds, vanillaOf, shuffledSet,
                                      startWithList, reachedKeys);
        int stranded = 0;
        for (const auto& pl : placements)
            if (adv.count((int)pl.item) && !reachedKeys.count(Key(pl.locWorld, pl.loc))) stranded++;

        if (stranded == 0 || attempt == kMaxAttempts - 1) {
            res.placements = std::move(placements);
            res.reached = reached;
            res.unreachedAdvancement = stranded;
            res.beatable = (stranded == 0);
            res.attempts = attempt + 1;
            for (const auto& pl : res.placements) if (pl.itemWorld != pl.locWorld) res.crossWorld++;
            break;
        }
    }
    // F-046 Pass 3: the NON-selected shop slots are self-placed with their vanilla buy-item in
    // Generator (AFTER the ice-trap step, so vanilla shop stock is never turned into a trap — a
    // SELECTED slot's pooled junk still can be, which is intended shopsanity behavior).
    report(0.98f, "Finalizing...");
    return res;
}

std::vector<int> ShopShuffledSlotsForTest() {
    return std::vector<int>(gShopShuffledSlots.begin(), gShopShuffledSlots.end());
}

} // namespace Fill
