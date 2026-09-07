#include "rando/Generator.h"

#include "rando/Context.h"   // `ctx` — read effective (normalized) settings back after Fill
#include "rando/Fill.h"
#include "rando/HintGen.h"   // F-053 gossip-stone hint generator
#include "rando/MetaData.h"

#include <algorithm>
#include <cstdio>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Generator {
namespace {

// splitmix64 — cheap, well-distributed avalanche mix. Used to derive the seed id and
// the ice-trap salt from the numeric seed so both are deterministic functions of it.
uint64_t Mix(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

// 64 short, distinct, easy-to-say words -> 3 picks index cleanly with 6 bits each.
const char* const kWords[64] = {
    "amber", "anvil", "arrow", "azure", "basil", "birch", "blaze", "brook",
    "cedar", "clay",  "cliff", "cobra", "comet", "coral", "crane", "delta",
    "drift", "ember", "fable", "fern",  "flint", "frost", "glade", "grove",
    "hazel", "heron", "ivory", "jade",  "kelp",  "lark",  "lily",  "lotus",
    "lunar", "maple", "marsh", "mint",  "moss",  "nova",  "oak",   "onyx",
    "otter", "petal", "pine",  "quartz","raven", "reed",  "river", "rose",
    "sage",  "shale", "slate", "snow",  "spark", "storm", "tide",  "thorn",
    "topaz", "umber", "vale",  "willow","wren",  "yarn",  "zephyr","zinc",
};

bool IsJunkItem(const std::unordered_map<int, bool>& advOf, RandomizerGet item) {
    auto it = advOf.find((int)item);
    return it != advOf.end() && !it->second;  // known + not advancement
}

// THE honored-settings allowlist — single source of truth (see Generator.h / the
// docs/multiship-honored-settings.md doc). EMPTY during the foundation phase: every
// curated setting stays at the engine default for placement. Per-setting tickets (F-043+)
// append an RSK key here once the matching setting is honored end-to-end. Mutable only via
// SetHonoredSettingsForTest (test seam); production never writes it.
std::vector<uint16_t> gHonoredSettings = {
    // F-043 (a) — the "area access" flag group. Each of these branches reachability/placement
    // in the restored engine (root.cpp, kokiri_forest.cpp, temple_of_time.cpp, zoras_domain.cpp,
    // zoras_river.cpp, zoras_fountain.cpp, gerudo_valley.cpp, thieves_hideout.cpp) AND is now
    // enforced in the SoH client's world state (savefile.cpp Randomizer_ApplyAreaAccessWorldState
    // plus the IS_MULTISHIP-gated VB / actor-update reads of the live Context). They are honored
    // end-to-end, so placement may safely assume them.
    (uint16_t)RSK_FOREST,
    (uint16_t)RSK_KAK_GATE,
    (uint16_t)RSK_DOOR_OF_TIME,
    (uint16_t)RSK_ZORAS_FOUNTAIN,
    (uint16_t)RSK_SLEEPING_WATERFALL,
    (uint16_t)RSK_JABU_OPEN,
    (uint16_t)RSK_GERUDO_FORTRESS,
    // F-043 (b) — Rainbow Bridge + Ganon's Trials. The engine gates Ganon access on these
    // (Logic::CanBuildRainbowBridge reads RSK_RAINBOW_BRIDGE + the count keys; the Fill trial
    // resolution above marks RSK_TRIAL_COUNT trials required from RSK_GANONS_TRIALS), and the SoH
    // client enforces them in-game (the rainbow-bridge eligibility VB + the per-trial barrier
    // baked from the same count). The two count keys are shipped as hidden curated settings so
    // they reach both the engine and the client.
    (uint16_t)RSK_RAINBOW_BRIDGE,
    (uint16_t)RSK_RAINBOW_BRIDGE_STONE_COUNT,
    (uint16_t)RSK_RAINBOW_BRIDGE_MEDALLION_COUNT,
    (uint16_t)RSK_GANONS_TRIALS,
    (uint16_t)RSK_TRIAL_COUNT,
    // F-044 — Tab 1 section 1.1 "Logic" (start-state + child-era settings). Each is honored
    // end-to-end: the restored engine reads it (root.cpp gates Skip-Epona / Skip-Child-Zelda
    // access and the adult-start Master Sword location; Logic.cpp + market.cpp gate the Mask
    // Quest borrow events; Fill.cpp resolves Starting Age -> Selected Starting Age and forces
    // Door of Time open for an adult start) AND the SoH client enforces it at save init via the
    // shared MultiShip start-state grant path (age + Master Sword, full-wallet rupees, Zelda's
    // Letter, completed masks) plus the live entrance/logic reads (Skip Child Stealth, Epona).
    // RSK_SELECTED_STARTING_AGE is shipped (it is the value the client actually applies); it is
    // a hidden curated setting so it is present in sd.settings for the write-back to overwrite.
    // Full Wallets has no placement effect (the engine does not model shop affordability —
    // GetCheckPrice is 0), so it is shipped for the client only; it is harmless on the allowlist.
    (uint16_t)RSK_STARTING_AGE,
    (uint16_t)RSK_SELECTED_STARTING_AGE,
    (uint16_t)RSK_FULL_WALLETS,
    (uint16_t)RSK_SKIP_CHILD_ZELDA,
    (uint16_t)RSK_MASK_QUEST,
    (uint16_t)RSK_SKIP_CHILD_STEALTH,
    (uint16_t)RSK_SKIP_EPONA_RACE,
    // F-045 — Tab 2 dungeon items + key rings + Ganon's Boss Key. The restored engine's
    // FEAT-5 restricted fill (Fill.cpp) places each dungeon item in its allowed zone for every
    // mode (Own / Any Dungeon / Overworld / Anywhere), folds the win-condition Ganon-BK variants
    // to Own Dungeon, grants Start-With items at save init (shipped as Start-With), and resolves
    // key rings into a deterministic per-dungeon selection. The SoH client delivers each placed
    // dungeon item to the correct dungeon, gates the doors / Ganon on the right key, and grants
    // Start-With items via the shared start-state path — so placement may safely assume these.
    // RSK_KEYRINGS_RANDOM_COUNT is shipped (hidden curated setting) so the Count-mode selection
    // size reaches Fill via an override and round-trips into the output.
    (uint16_t)RSK_SHUFFLE_MAPANDCOMPASS,
    (uint16_t)RSK_KEYSANITY,
    (uint16_t)RSK_BOSS_KEYSANITY,
    (uint16_t)RSK_GANONS_BOSS_KEY,
    (uint16_t)RSK_GERUDO_KEYS,
    (uint16_t)RSK_KEYRINGS,
    (uint16_t)RSK_KEYRINGS_RANDOM_COUNT,
    // Shuffle Dungeon Rewards (End of Dungeons). The 9 spiritual stones + medallions are shuffled
    // among the 9 dungeon-clear locations (the 8 boss blue-warps + Rauru's Chamber of Sages),
    // own-world (Fill's ZR_REWARD_LOC restriction). End-of-Dungeons DISABLES Link's Pocket (the
    // F-041 starting reward is skipped below), matching SoH (settings.cpp). The SoH client
    // suppresses the vanilla boss/Rauru reward give and delivers the placed reward via the F-040
    // flag-collection flow at each blue warp / the first adult transition.
    (uint16_t)RSK_SHUFFLE_DUNGEON_REWARDS,
    // F-046 Pass 1 — Tab 3 "Shuffle Items". Each is honored end-to-end: the restored engine pools
    // the matching locations in Fill.cpp::IsShuffled — the sword / weird-egg / ocarina / adult-trade
    // toggles, the Gerudo Membership Card gate, the Frog Song Rupees (five LC_OTHER junk locations),
    // and song shuffle (Song Locations shuffles all songs among all song-teaching locations
    // CROSS-WORLD, a bijection, via the new ZR_SONG_LOC rule; Anywhere is a free cross-world shuffle
    // that also lets song locations hold other items). The SoH client delivers each placed item
    // through the F-040 flow and suppresses the vanilla NPC / song give. NOT here: Bombchu Drops
    // is a pure client gameplay toggle (no placement effect, shipped verbatim), and the two wallet
    // shuffles need item-pool injection the engine has no path for (they are hidden in the curated UI).
    (uint16_t)RSK_SHUFFLE_SONGS,
    (uint16_t)RSK_SHUFFLE_KOKIRI_SWORD,
    (uint16_t)RSK_SHUFFLE_MASTER_SWORD,
    (uint16_t)RSK_SHUFFLE_OCARINA,
    (uint16_t)RSK_SHUFFLE_WEIRD_EGG,
    (uint16_t)RSK_SHUFFLE_GERUDO_MEMBERSHIP_CARD,
    (uint16_t)RSK_SHUFFLE_FROG_SONG_RUPEES,
    (uint16_t)RSK_SHUFFLE_ADULT_TRADE,
    // F-046 Pass 2 — Token Shuffle (tokensanity). Fill.cpp::IsShuffled already pools GS tokens per
    // mode (Dungeons = dungeon GS, Overworld = overworld GS, All = every GS) via each location's
    // `dungeon` flag; no normalization is needed (the value ships per-mode verbatim). The SoH client
    // suppresses the vanilla token-count give (VB_GIVE_ITEM_SKULL_TOKEN) when tokensanity is on and
    // delivers each placed item through the F-040 flag flow — activating the GS cross-world routing
    // deferred in F-040 and the over-head token animation staged (inert) in F-041.
    (uint16_t)RSK_SHUFFLE_TOKENS,
    // F-046 Pass 3 — Shop Shuffle (shopsanity). Fill.cpp's BuildShopSelection resolves a per-shop
    // slot selection (Specific Count = RSK_SHOPSANITY_COUNT slots/shop; Random = a per-shop random
    // 1-7); the selected slots are pooled (cross-world) and the rest keep their vanilla buy-item
    // (self-placed own-world). Prices stay Vanilla (RSK_SHOPSANITY_PRICES fixed, hidden). The SoH
    // client honors shopsanity in the shop actors (En_Ossan / EnGirlA) exactly like rando + shows an
    // owner label on foreign slots; delivery on purchase rides the F-040 flag flow.
    (uint16_t)RSK_SHOPSANITY,
    (uint16_t)RSK_SHOPSANITY_COUNT,
    // F-047 — Tab 4 "Traps". The three ice-trap quantity settings drive how many junk
    // placements the finishing step below reseeds as ice traps (base + additional + a
    // percent of the remaining junk), mirroring SoH's item_pool.cpp. They do NOT branch the
    // Fill placement (ice traps only ever overwrite junk, after the fill), so honoring them
    // is safe: the write-back ships each value verbatim, and the generator reads them back
    // from `ctx` to compute the count. The SoH client renders a foreign / server-delivered
    // ice trap with the same seed-derived disguise (model + troll text) the owner would show,
    // so a cross-world trap is not spoiled by its raw model.
    (uint16_t)RSK_BASE_ICE_TRAPS,
    (uint16_t)RSK_ADDITIONAL_ICE_TRAPS,
    (uint16_t)RSK_ICE_TRAP_PERCENT,
    // F-048 — Tab 5 "Starting Items" (the last gameplay-affecting curated batch). Each is honored
    // end-to-end: the SoH client grants every enabled starting item ONCE at save init via the shared
    // start-state path (Randomizer_MultiShipApplyStartState, guarded by the persisted start-state
    // marker), and the engine removes the pool-relevant ones so they aren't double-placed. Two kinds:
    //   * Pool-affecting (swords, ocarina, the 12 songs): Fill.cpp adds each enabled one to the
    //     start-with set (ocarina by count) — removed from the pool AND collected into every world so
    //     reachability treats it as available from sphere 0. Honoring them is what lets placement
    //     assume the grant (otherwise a check gated behind a granted song could read unreachable).
    //   * Grant-only quantities (Deku Shield / sticks / nuts / beans, Starting Hearts, Starting GS
    //     tokens): no pool edit. They are honored so the effective value ships to the client AND so the
    //     two the engine's LOGIC reads stay in lockstep with it — RSK_STARTING_HEARTS sets BaseHearts
    //     (EffectiveHealth; more hearts is strictly more lenient) and RSK_STARTING_BEANS feeds the
    //     bean-plot access rule (with Skip Planting Beans). The rest are inert for placement.
    // The Link's Pocket + Link's Pocket Reward settings are intentionally NOT here — they are fixed /
    // hidden and already owned by F-041 (the starting reward) / F-049; F-048 must not touch them.
    (uint16_t)RSK_STARTING_KOKIRI_SWORD,
    (uint16_t)RSK_STARTING_MASTER_SWORD,
    (uint16_t)RSK_STARTING_DEKU_SHIELD,
    (uint16_t)RSK_STARTING_OCARINA,
    (uint16_t)RSK_STARTING_STICKS,
    (uint16_t)RSK_STARTING_NUTS,
    (uint16_t)RSK_STARTING_BEANS,
    (uint16_t)RSK_STARTING_SKULLTULA_TOKEN,
    (uint16_t)RSK_STARTING_HEARTS,
    (uint16_t)RSK_STARTING_ZELDAS_LULLABY,
    (uint16_t)RSK_STARTING_EPONAS_SONG,
    (uint16_t)RSK_STARTING_SARIAS_SONG,
    (uint16_t)RSK_STARTING_SUNS_SONG,
    (uint16_t)RSK_STARTING_SONG_OF_TIME,
    (uint16_t)RSK_STARTING_SONG_OF_STORMS,
    (uint16_t)RSK_STARTING_MINUET_OF_FOREST,
    (uint16_t)RSK_STARTING_BOLERO_OF_FIRE,
    (uint16_t)RSK_STARTING_SERENADE_OF_WATER,
    (uint16_t)RSK_STARTING_REQUIEM_OF_SPIRIT,
    (uint16_t)RSK_STARTING_NOCTURNE_OF_SHADOW,
    (uint16_t)RSK_STARTING_PRELUDE_OF_LIGHT,
    // F-053 — Gossip Stone Hints. The three gossip settings do NOT branch placement (hints are
    // derived from the finished seed, after the fill), but they must reach the engine's Context so
    // the hint generator reads the chosen reveal condition / clarity / distribution, and ship as the
    // effective value so the SoH client applies the same three settings. Honoring them is safe (no
    // placement effect, like Full Wallets): the override sets ctx, HintGen reads ctx, the write-back
    // ships the value verbatim. Reveal condition (Need Nothing / Stone of Agony / Mask of Truth) is a
    // pure client gate; clarity is applied by the client at render time (it owns the text tables).
    (uint16_t)RSK_GOSSIP_STONE_HINTS,
    (uint16_t)RSK_HINT_CLARITY,
    (uint16_t)RSK_HINT_DISTRIBUTION,
};

} // namespace

const std::vector<uint16_t>& HonoredSettings() { return gHonoredSettings; }
void SetHonoredSettingsForTest(const std::vector<uint16_t>& keys) { gHonoredSettings = keys; }

std::string MakeSeedId(uint64_t seed) {
    uint64_t h = Mix(seed ^ 0xA5A5A5A5DEADBEEFULL);
    const char* w0 = kWords[h & 63];
    h = Mix(h);
    const char* w1 = kWords[h & 63];
    h = Mix(h);
    const char* w2 = kWords[h & 63];
    unsigned suffix = (unsigned)(Mix(seed) & 0xFFFFu);  // 4 hex digits, collision insurance
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s-%s-%s-%04x", w0, w1, w2, suffix);
    return std::string(buf);
}

Output Generate(const Options& opts, const ProgressFn& progress) {
    Output out;
    const int numWorlds = (int)opts.players.size();

    // 1. Translate the curated settings into engine overrides, but ONLY for keys on the
    //    central honored-settings allowlist (HonoredSettings); every other setting stays at
    //    the engine's baked default for placement. This is the divergence guard: a seed's
    //    placement never assumes a world-state the client doesn't enforce yet. The allowlist
    //    is EMPTY in the foundation phase, so `overrides` is empty and this is pure baseline.
    std::vector<Fill::SettingOverride> overrides;
    const std::vector<uint16_t>& honored = HonoredSettings();
    for (const auto& s : opts.settings)
        if (std::find(honored.begin(), honored.end(), s.key) != honored.end())
            overrides.push_back({ s.key, (uint8_t)s.value });

    // 2. Run the restored assumed-fill under those overrides (baked defaults for everything
    //    not overridden): a jointly-beatable 2-world placement where any world's check can
    //    hold any world's item. VerifyReachable inside Fill confirms every progression item
    //    is reachable across both worlds before it returns beatable. Fill drives `progress`
    //    across [~0.01, ~0.98]; we add the finishing stages below.
    Fill::Result r = Fill::Generate(opts.seed, numWorlds, overrides, progress);

    out.beatable = r.beatable;
    out.attempts = r.attempts;
    out.crossWorld = r.crossWorld;
    out.startWith = r.startWith;  // for the F-053 hint smoke's reachability re-check

    // 3. Assemble the contract. ownerWorld == the world that owns the item (Fill's
    //    itemWorld); the server routes it there, the client labels it by that player.
    SeedFile::SeedData& sd = out.seed;
    sd.version = SeedFile::kVersion;
    sd.seed = opts.seed;
    sd.seedId = MakeSeedId(opts.seed);
    sd.numWorlds = numWorlds;
    sd.players = opts.players;
    sd.settings = opts.settings;  // curated settings pass straight through to the output

    // Lockstep guard (F-043): for every HONORED key, ship the EFFECTIVE value the engine
    // actually generated under, not the raw curated input. Fill applies normalizations to
    // `ctx` (e.g. an adult start forces Door of Time open; Starting-Age Random folds to a
    // concrete value), so the value the client must enforce in-game can differ from what the
    // user picked. The SoH client populates its live Context from these shipped settings, so
    // they MUST equal what placement assumed — otherwise the world and the logic diverge. Only
    // honored keys are rewritten (their whole path is enforced end-to-end); every unhonored
    // key still passes through verbatim. Safe to read `ctx` here: Fill::Generate ran it through
    // RegionTable_Init + overrides + normalizations and never resets it per attempt, so it now
    // holds the effective options for this seed.
    for (auto& s : sd.settings)
        if (s.key < (uint16_t)RSK_MAX &&
            std::find(honored.begin(), honored.end(), s.key) != honored.end())
            s.value = ctx->GetOption((RandomizerSettingKey)s.key).Get();

    sd.placements.reserve(r.placements.size());
    for (const auto& p : r.placements)
        sd.placements.push_back({ p.loc, p.locWorld, p.item, p.itemWorld });

    // F-046 Pass 3: ship the shuffled shop slots' prices (empty when shopsanity is off) so the
    // client shows + charges the exact cost the affordability logic generated under.
    sd.shopPrices.reserve(r.shopPrices.size());
    for (const auto& sp : r.shopPrices)
        sd.shopPrices.push_back({ sp.first, sp.second });

    // 4. Season leftover junk with ice traps. The COUNT is computed from the three curated
    //    ice-trap settings (F-047), mirroring SoH's item_pool.cpp semantics:
    //      * Base Ice Traps (on): 1 fixed trap, +1 if Gerudo Training Ground is not Master
    //        Quest, +4 if Ganon's Castle is not Master Quest. MultiShip has no Master-Quest
    //        dungeons (all vanilla), so base == 6 when the toggle is on, 0 when off.
    //      * Additional Ice Traps: added on top of the base ("fixed" traps).
    //      * Ice Trap Percent: after the fixed traps, each REMAINING junk slot independently
    //        rolls that percent chance of also becoming an ice trap (100 => all remaining).
    //    We only ever rewrite JUNK placements (never progression, never an existing ice trap),
    //    so joint beatability is preserved regardless of the count. Selection AND the percent
    //    rolls are deterministic functions of the seed: collect junk slots in placement order,
    //    shuffle with a seed-derived RNG, then convert the first `fixed + rolled` of them. The
    //    settings are read from `ctx` (they are honored, so an override sets them; otherwise
    //    they hold the baked default — Base Ice Traps On, matching SoH).
    if (progress) progress(0.99f, "Seasoning junk with ice traps...");
    std::unordered_map<int, bool> advOf;
    for (int i = 0; i < kItemCount; ++i) advOf[(int)kItems[i].rg] = kItems[i].advancement;

    // Neutralize the vanilla ice traps the fill shuffled in. MetaData's location table carries
    // RG_ICE_TRAP as the vanilla item at the six non-Master-Quest ice-trap chests (1 Spirit
    // Temple + 1 Gerudo Training Ground + 4 Ganon's Castle), all LC_STANDARD, so they always
    // enter the pool. Reset them to filler so the baseline is ZERO ice traps and the three
    // curated settings fully determine the count (SoH's item_pool.cpp: with Base Ice Traps off
    // the vanilla ice traps become ordinary junk). They rejoin the seasonable junk below —
    // RG_RECOVERY_HEART is the fill's own junk filler (non-advancement, so IsJunkItem counts it).
    for (auto& p : sd.placements)
        if (p.item == RG_ICE_TRAP) p.item = RG_RECOVERY_HEART;

    std::vector<size_t> junkSlots;
    for (size_t i = 0; i < sd.placements.size(); ++i)
        if (IsJunkItem(advOf, sd.placements[i].item))
            junkSlots.push_back(i);

    std::mt19937_64 trapRng(Mix(opts.seed ^ 0x1CE7A91F00DULL));
    std::shuffle(junkSlots.begin(), junkSlots.end(), trapRng);

    const int junkCount = (int)junkSlots.size();
    // Fixed traps: base (per the SoH tooltip) + additional, clamped to the junk available.
    int fixed = 0;
    if (ctx->GetOption(RSK_BASE_ICE_TRAPS).Is(RO_GENERIC_ON)) {
        fixed += 1;
        if (ctx->GetDungeon(Rando::GERUDO_TRAINING_GROUND)->IsVanilla()) fixed += 1;
        if (ctx->GetDungeon(Rando::GANONS_CASTLE)->IsVanilla())          fixed += 4;
    }
    fixed += (int)ctx->GetOption(RSK_ADDITIONAL_ICE_TRAPS).Get();
    fixed = std::min(std::max(0, fixed), junkCount);

    // Percent traps: each remaining junk slot rolls against the percent (SoH's
    // Random(0,101) < percent, i.e. a value in [0,100]; percent==100 converts them all).
    const int percent = (int)ctx->GetOption(RSK_ICE_TRAP_PERCENT).Get();
    int extra = 0;
    const int remaining = junkCount - fixed;
    if (remaining > 0 && percent > 0) {
        if (percent >= 100) {
            extra = remaining;
        } else {
            std::uniform_int_distribution<int> roll(0, 100);
            for (int i = 0; i < remaining; ++i)
                if (roll(trapRng) < percent) ++extra;
        }
    }

    const int n = std::min(junkCount, fixed + extra);
    for (int i = 0; i < n; ++i) sd.placements[junkSlots[i]].item = RG_ICE_TRAP;
    out.iceTraps = n;

    // 5. Link's Pocket starting dungeon reward (F-041). Every world starts with exactly one
    //    "free" medallion / spiritual stone, granted by the client at save init.
    if (ctx->GetOption(RSK_SHUFFLE_DUNGEON_REWARDS).Get() == RO_DUNGEON_REWARDS_END_OF_DUNGEON) {
        // End-of-Dungeons: Rauru's Chamber-of-Sages gift is the "free" pocket reward (vanilla, the
        // Light Medallion is handed over on the first adult transition without clearing a dungeon).
        // Fill placed one reward at RC_GIFT_FROM_RAURU per world (own-world, via ZR_REWARD_LOC); just
        // re-home it to RC_LINKS_POCKET so the client grants it at save init and the in-game Rauru
        // gives nothing (its now-empty location is skipped by the delivery flow, which ignores a
        // check whose placed item is NONE). The other eight rewards stay at the boss blue-warps, so
        // all nine reward types are present once per world (1 free pocket + 8 earned) with no double.
        for (int w = 0; w < numWorlds; ++w)
            for (auto& p : sd.placements)
                if (p.locWorld == w && p.loc == RC_GIFT_FROM_RAURU) {
                    p.loc = RC_LINKS_POCKET;
                    break;
                }
    } else {
        // Vanilla dungeon rewards: the bosses keep their vanilla rewards, so synthesize one starting
        // reward per world deterministically (no Fill reward placement exists to re-home). The nine
        // rewards are contiguous in RandomizerGet (three stones then six medallions). Appended AFTER
        // the ice-trap step so the junk-slot selection above is byte-for-byte unchanged.
        const int rewardBase = (int)RG_KOKIRI_EMERALD;
        const int rewardCount = (int)RG_LIGHT_MEDALLION - rewardBase + 1;  // 9
        for (int w = 0; w < numWorlds; ++w) {
            // Distinct salt per world, mixed from the seed -> deterministic + stable across runs.
            uint64_t h = Mix(opts.seed ^ (0x10CCE7B19E3779F9ULL + (uint64_t)w * 0x9E3779B97F4A7C15ULL));
            RandomizerGet reward = (RandomizerGet)(rewardBase + (int)(h % (uint64_t)rewardCount));
            // { loc, locWorld, item, ownerWorld } — owned + granted locally by world w's player.
            sd.placements.push_back({ RC_LINKS_POCKET, w, reward, w });
        }
    }

    // 6. Shopsanity self-placement (F-046 Pass 3). Fill placed only the SELECTED shop slots (a
    //    shuffled item, which the ice-trap step above may have turned into a shopsanity ice trap).
    //    Every OTHER shop slot needs an explicit placement of its OWN vanilla buy-item (own-world),
    //    done HERE — after ice traps — so vanilla shop stock is never trapped. The SoH client maps a
    //    placed RG_BUY_* back to its vanilla shop param, rendering it as a normal shop item; a slot
    //    with no placement would render broken. Own-world + junk: no beatability / cross-world change.
    if (ctx->GetOption(RSK_SHOPSANITY).Get() != RO_SHOPSANITY_OFF) {
        const long long span = (long long)RC_MAX;
        std::unordered_set<long long> placedKey;
        for (const auto& p : sd.placements)
            placedKey.insert((long long)p.locWorld * span + (long long)p.loc);
        for (int i = 0; i < kLocationCount; ++i) {
            const auto& L = kLocations[i];
            if (L.category != LC_SHOP || L.vanilla == RG_NONE) continue;
            for (int w = 0; w < numWorlds; ++w)
                if (!placedKey.count((long long)w * span + (long long)L.rc))
                    sd.placements.push_back({ L.rc, w, L.vanilla, w });  // un-shuffled slot -> vanilla
        }
    }

    // 7. Gossip-stone hints (F-053). Runs LAST so it classifies the FINISHED seed (ice traps,
    //    Link's Pocket reward, and shop backfill all present). Replays reachability over the final
    //    placement to derive WOTH / foolish areas + item hints, then distributes them across each
    //    world's gossip stones scaled by RSK_HINT_DISTRIBUTION. Deterministic in the seed; empty
    //    when Gossip Stone Hints is No Hints. `r.startWith` seeds the replay with the items every
    //    world holds from the start (so reachability matches what the player actually has).
    if (progress) progress(0.995f, "Generating gossip-stone hints...");
    sd.gossipHints = HintGen::Generate(opts.seed, numWorlds, sd.placements, r.startWith);
    out.gossipHints = (int)sd.gossipHints.size();

    return out;
}

} // namespace Generator
