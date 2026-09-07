// SeedFile — the STABLE, VERSIONED MultiShip multiworld seed contract.
//
// `SeedData` is the single in-memory result struct the generator produces, the
// .multiship writer/reader persists, and (in a later ticket) the server->client
// wire payload carries. It is the PERSISTENT contract that lets the client show
// the correct item at each check AND label cross-world items by their owner. It is
// designed to survive a server restart: everything needed to rebuild a session is
// in the file (seed id, settings, full placement table with owners, player names).
//
// The .multiship is NOT a SoH save; it's the table the server hands to / loads for
// a session. The companion .txt spoiler is the human-readable view.
//
// Binary layout (v5):
//   "MSHP"  | version:u32 | seed:u64 | seedId:str | numWorlds:u8
//   per world: player name:str
//   placementCount:u32 | per placement: locWorld:u8, loc:u16, ownerWorld:u8, item:u16
//   settingCount:u16    | per setting:   rskKey:u16, value:u16
//   shopPriceCount:u16  | per price:     check:u16, price:u16      (v4+; shopsanity slots)
//   gossipHintCount:u16 | per hint:      stoneWorld:u8, stone:u16, type:u8, area:u16,
//                                        check:u16, item:u16, world:u8, itemWorld:u8, arg:u16
//                                        (v5+; F-053 gossip-stone hints)
// (str = u8 length prefix + bytes). v4 files load with an empty gossip-hint table; v3 files
// also load with an empty shop-price table; v2 files (reset-baseline empties) still load.
#pragma once
#include "randomizerEnums.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SeedFile {

// Current on-disk / wire schema version. Bump when the layout changes.
constexpr uint32_t kVersion = 5;

// One routed placement: location `loc` in world `locWorld` holds `item`, which is
// OWNED by `ownerWorld` (delivered to that player). ownerWorld == locWorld means a
// own-world item the client grants locally; otherwise it routes cross-world.
struct Placement {
    RandomizerCheck loc = RC_UNKNOWN_CHECK;
    int locWorld = 0;
    RandomizerGet item = RG_NONE;
    int ownerWorld = 0;
};

// One curated setting exactly as chosen in the Create UI: the base SoH
// RandomizerSettingKey and its option value. `value` is the BASE option index
// (Opt::value from CuratedSettings), verbatim — not a remapped subset index — so the
// client can apply it without translation. `key`'s enum NAME is SettingKeyName(key).
struct Setting {
    uint16_t key = 0;    // RandomizerSettingKey enum value
    uint16_t value = 0;  // base SoH option index
};

// One shuffled shop slot's price (F-046 Pass 3 shopsanity). `check` is a RandomizerCheck;
// `price` is the rupee cost. Prices are per-check (world-agnostic — a slot costs the same in
// every world), generated at fill time so both the reachability logic and the client agree.
struct ShopPrice {
    uint16_t check = 0;  // RandomizerCheck enum value
    uint16_t price = 0;  // rupee cost
};

// The kind of a gossip-stone hint (F-053). Maps to the client's HintType when the client
// rebuilds the Rando::Hint object for rendering; the payload fields used depend on the kind.
enum GossipHintType : uint8_t {
    GHT_JUNK = 0,       // filler/joke; `arg` = junk-text index (0..70 -> RHT_JUNK01+arg)
    GHT_WOTH = 1,       // `area`/`world`: this area is on the way of the hero
    GHT_FOOLISH = 2,    // `area`/`world`: this area is barren (nothing required)
    GHT_ITEM = 3,       // `check`/`world` (locWorld) holds `item` (owned by `itemWorld`)
    GHT_ITEM_AREA = 4,  // `item` (owned by `itemWorld`) can be found in `area`/`world`
    GHT_TRIAL = 5,      // `arg` = number of Ganon's trials required
};

// One gossip-stone hint: the shipped, per-stone hint content. The engine classifies +
// assigns; the client turns each into a Rando::Hint (reusing the F-051 template plumbing) and
// renders it on the stone, owner-labelling anything whose world != stoneWorld. Only the fields
// relevant to `type` are meaningful (see GossipHintType); the rest are left at their defaults.
struct GossipHint {
    uint8_t stoneWorld = 0;                     // which world's gossip-stone set this hint is on
    RandomizerCheck stone = RC_UNKNOWN_CHECK;   // the gossip stone (RC_*_GOSSIP_STONE)
    uint8_t type = GHT_JUNK;                    // GossipHintType
    RandomizerCheckArea area = RCAREA_INVALID;  // WOTH / FOOLISH / ITEM_AREA target area
    RandomizerCheck check = RC_UNKNOWN_CHECK;   // ITEM target location
    RandomizerGet item = RG_NONE;               // ITEM / ITEM_AREA target item
    uint8_t world = 0;                          // world the area/location is in (owner-label ref)
    uint8_t itemWorld = 0;                      // world that owns `item` (ITEM / ITEM_AREA)
    uint16_t arg = 0;                           // JUNK text index / TRIAL required count
};

// The full multiworld seed contract. The generator fills it; WriteMultiship persists
// it; ReadMultiship reconstructs it. Round-trips byte-for-byte through write/read.
struct SeedData {
    uint32_t version = kVersion;
    uint64_t seed = 0;                  // numeric RNG seed (the determinism source)
    std::string seedId;                // human-readable id derived from `seed`
    int numWorlds = 0;
    std::vector<std::string> players;  // one name per world
    std::vector<Placement> placements; // per-world routed placement table
    std::vector<Setting> settings;     // curated settings (RSK key -> option index)
    std::vector<ShopPrice> shopPrices; // shuffled shop slot prices (shopsanity; empty if off)
    std::vector<GossipHint> gossipHints; // per-gossip-stone hints (F-053; empty if No Hints)
};

// The loader fills the very same contract it was written from.
using Loaded = SeedData;

// RandomizerSettingKey enum value -> its enum NAME (e.g. "RSK_STARTING_AGE").
// Returns "RSK_NONE" for out-of-range keys. Stable preset/spoiler/label key.
const char* SettingKeyName(uint16_t key);

// Binary .multiship. Returns false + fills err on failure.
bool WriteMultiship(const std::string& path, const SeedData& data, std::string& err);
bool ReadMultiship(const std::string& path, SeedData& out, std::string& err);

// Serialize SeedData to the EXACT v3 byte layout WriteMultiship persists to disk,
// returned as an in-memory byte buffer for the server->client wire. Both this and
// WriteMultiship go through the same serializer, so the wire bytes are byte-for-byte
// identical to the .multiship file (file == wire, no drift). The transport may
// re-encode this buffer (e.g. base64) to survive a text / NUL-delimited channel; the
// DECODED bytes are what match the file. See docs/multiship-wire-v3.md.
std::string SerializeToBytes(const SeedData& data);

// Human-readable spoiler log: seed id, players, settings (by name), and every
// placement grouped by the world its location belongs to, labelled with the owner.
bool WriteSpoiler(const std::string& path, const SeedData& data, std::string& err);

} // namespace SeedFile
