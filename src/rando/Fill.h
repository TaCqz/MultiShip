// Fill.h — deterministic multiworld assumed-fill. Distributes the combined item pool
// of all worlds across all worlds' locations (true mix: a world's location can hold
// another world's item), guaranteeing every progression item is reachable in logic.
#pragma once
#include "randomizerEnums.h"
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace Fill {

struct Placement {
    RandomizerCheck loc;     // the location (a check in world `locWorld`)
    int locWorld;            // which world the location belongs to
    RandomizerGet item;      // the item placed there
    int itemWorld;           // which world OWNS the item (delivered to this player)
};

struct Result {
    std::vector<Placement> placements;
    bool beatable = false;       // every placed location reachable via sphere search
    int reached = 0;             // locations reachable in verification (sphere search)
    int reachableFullInv = 0;    // placed locations reachable with the full inventory
    int unreachedAdvancement = 0;// progression items not reachable (must be 0 to be beatable)
    int crossWorld = 0;          // placements where itemWorld != locWorld
    int attempts = 0;            // fill attempts taken (retries on stranded progression)
    uint64_t seed = 0;
    std::vector<uint8_t> settings; // per-RSK option values generation ran under (RSK_MAX entries)
    // Items every world holds from the start (Start-With dungeon items, Skip-Child-Zelda letter,
    // F-048 starting equipment/songs, progressive-ocarina/GS-token counts). Not placed, so the
    // hint generator (F-053) must seed them to replay the seed's real reachability. Same content
    // + order as the per-world start grant the fill runs under.
    std::vector<RandomizerGet> startWith;
    // F-046 Pass 3 shopsanity: (RandomizerCheck, price) for every shuffled shop slot the
    // fill ran under. Prices are per-check (world-agnostic) and drive the affordability
    // gate; shipped in the seed so the client shows + charges the same cost. Empty when
    // shopsanity is Off.
    std::vector<std::pair<uint16_t, uint16_t>> shopPrices;
};

// Optional progress reporting. Called from the same thread as Generate(), with a
// fraction in [0,1] and a short human-readable stage label. Stage strings are
// transient — copy them if you need to keep them.
using ProgressFn = std::function<void(float frac, const char* stage)>;

// A single settings override applied on top of the engine's baked defaults.
struct SettingOverride {
    uint16_t key;    // RandomizerSettingKey
    uint8_t value;   // RO_* option value
};

// Same seed + same settings -> same generation. numWorlds defaults to 2 (extensible).
// `settingOverrides` tweak the baked default settings before generation (and are
// captured into Result.settings, so they flow to clients). `progress` may be null.
Result Generate(uint64_t seed, int numWorlds = 2,
                const std::vector<SettingOverride>& settingOverrides = {},
                const ProgressFn& progress = nullptr);

// Test-only: the shop slots (RandomizerCheck values) selected for shuffling by the LAST Generate
// call (F-046 Pass 3 shopsanity per-shop count). Empty when shopsanity was Off. Production never
// calls this; smoke_shops uses it to assert the exact per-shop selection.
std::vector<int> ShopShuffledSlotsForTest();

} // namespace Fill
