// Clean-room port of the bits of Rando::Context the logic needs: settings (baked to
// the reference defaults), tricks (off), dungeon mode (vanilla), trials (skipped).
#pragma once

#include "randomizerEnums.h"
#include <array>
#include <cstdint>

namespace Rando {

// Mirrors option.h's OptionValue: ctx->GetOption(RSK_X).Is(RO_Y) / .IsNot(RO_Y).
class OptionValue {
  public:
    OptionValue() = default;
    explicit OptionValue(uint8_t v) : mVal(v) {}
    uint8_t Get() const { return mVal; }
    bool Is(uint32_t other) const { return mVal == other; }
    bool IsNot(uint32_t other) const { return !Is(other); }
    explicit operator bool() const { return mVal != 0; }
  private:
    uint8_t mVal = 0;
};
using Option = OptionValue;   // SoH logic refers to the value type as `Option`

typedef enum {
    DEKU_TREE, DODONGOS_CAVERN, JABU_JABUS_BELLY, FOREST_TEMPLE, FIRE_TEMPLE,
    WATER_TEMPLE, SPIRIT_TEMPLE, SHADOW_TEMPLE, BOTTOM_OF_THE_WELL, ICE_CAVERN,
    GERUDO_TRAINING_GROUND, GANONS_CASTLE
} DungeonKey;

class DungeonInfo {
  public:
    bool masterQuest = false;        // default settings: all vanilla
    bool IsMQ() const { return masterQuest; }
    bool IsVanilla() const { return !masterQuest; }
};

// TrialKey (TK_*) comes from the vendored RandomizerMiscEnums.h.
class Trial {
  public:
    bool required = false;           // Skip Ganon's Trials: Yes -> none required
    bool IsRequired() const { return required; }
    bool IsSkipped() const { return !required; }
};

class Context {
  public:
    Context() { ResetToDefaults(); }

    // Re-baseline EVERY setting to its baked default, discarding any SetOption changes a
    // prior generation left behind. RegionTable_Init calls this on each init so option
    // overrides + the settings normalizations Fill applies cannot leak between seeds
    // generated in one process (F-042). NOTE: ApplyDefaultSettings only WRITES the
    // non-zero defaults (it assumes a freshly zeroed array, as on construction), so we
    // must zero everything first; otherwise a key a prior seed set non-zero (e.g. an
    // override, or a normalized songs/shops/age value) would survive. Dungeons (Master
    // Quest) and trials are reset too so no engine state outlives a single generation.
    void ResetToDefaults() {
        options.fill(0);
        dungeons.fill(DungeonInfo{});
        trials.fill(Trial{});
        ApplyDefaultSettings();
    }

    OptionValue GetOption(RandomizerSettingKey key) const {
        return OptionValue(options[(size_t)key]);
    }
    OptionValue GetTrickOption(RandomizerTrick) const { return OptionValue(0); }  // tricks off
    // Reference seed: Ganon's Castle Boss Key = LACS dungeon rewards.
    uint8_t LACSCondition() const { return RO_LACS_REWARDS; }
    DungeonInfo* GetDungeon(DungeonKey key) { return &dungeons[(size_t)key]; }
    Trial* GetTrial(TrialKey key) { return &trials[(size_t)key]; }

    void SetOption(RandomizerSettingKey key, uint8_t value) { options[(size_t)key] = value; }

    // The full per-RSK settings vector used for this seed (RSK_MAX entries). Sent to
    // clients so their world exactly matches the settings generation ran under.
    const std::array<uint8_t, RSK_MAX>& GetAllOptions() const { return options; }

    // Baked to the reference (AP) spoiler == SoH defaults. Options default to 0 (the
    // "off/closed/vanilla/child" RO_ values); only the ones that differ are set here.
    void ApplyDefaultSettings() {
        options[(size_t)RSK_FOREST]              = RO_CLOSED_FOREST_OFF;
        options[(size_t)RSK_KAK_GATE]            = RO_KAK_GATE_OPEN;
        options[(size_t)RSK_DOOR_OF_TIME]        = RO_DOOROFTIME_OPEN;   // gates adult access
        options[(size_t)RSK_ZORAS_FOUNTAIN]      = RO_ZF_CLOSED_CHILD;
        options[(size_t)RSK_SLEEPING_WATERFALL]  = RO_WATERFALL_CLOSED;
        options[(size_t)RSK_GERUDO_FORTRESS]     = RO_GF_CARPENTERS_FAST;
        options[(size_t)RSK_SELECTED_STARTING_AGE] = RO_AGE_CHILD;
        options[(size_t)RSK_RAINBOW_BRIDGE]      = RO_BRIDGE_GREG;
        // Dungeon items (F-045). These keys default to 0 otherwise, which is
        // RO_DUNGEON_ITEM_LOC_STARTWITH for the location-mode settings — the baseline must be
        // Vanilla (vanilla dungeon items, the documented foundation state), so set it explicitly.
        // Ganon's Boss Key / Gerudo Fortress keys / Key Rings already baseline to 0 (Vanilla /
        // Vanilla / Off respectively), so no entry is needed for them.
        options[(size_t)RSK_SHUFFLE_MAPANDCOMPASS] = RO_DUNGEON_ITEM_LOC_VANILLA;
        options[(size_t)RSK_KEYSANITY]             = RO_DUNGEON_ITEM_LOC_VANILLA;
        options[(size_t)RSK_BOSS_KEYSANITY]        = RO_DUNGEON_ITEM_LOC_VANILLA;
        // Ice traps (F-047). SoH defaults Base Ice Traps to On (settings.cpp); match it so
        // the baseline seed still seasons its junk (1 + Gerudo Training Ground + Ganon's
        // Castle = 6 traps) when no ice-trap setting is supplied. Additional / Percent
        // default to 0 (no entry needed).
        options[(size_t)RSK_BASE_ICE_TRAPS]        = RO_GENERIC_ON;
        // Count-based end-game gates (SoH settings.cpp defaults). These keys default to 0
        // otherwise, which would make any count-based bridge/LACS mode satisfiable from the
        // start state (0 items >= 0) — a trivially-beatable seed. Logic::CanBuildRainbowBridge
        // and CanTriggerLACS read these counts, so a non-zero default imposes a real gate.
        options[(size_t)RSK_RAINBOW_BRIDGE_STONE_COUNT]     = 3;
        options[(size_t)RSK_RAINBOW_BRIDGE_MEDALLION_COUNT] = 6;
        options[(size_t)RSK_RAINBOW_BRIDGE_REWARD_COUNT]    = 9;
        options[(size_t)RSK_RAINBOW_BRIDGE_DUNGEON_COUNT]   = 8;
        options[(size_t)RSK_RAINBOW_BRIDGE_TOKEN_COUNT]     = 100;
        options[(size_t)RSK_LACS_STONE_COUNT]              = 3;
        options[(size_t)RSK_LACS_MEDALLION_COUNT]          = 6;
        options[(size_t)RSK_LACS_REWARD_COUNT]             = 9;
        options[(size_t)RSK_LACS_DUNGEON_COUNT]            = 8;
        options[(size_t)RSK_LACS_TOKEN_COUNT]              = 100;
        // TODO(parity): verify every remaining RSK against the spoiler.
    }

  private:
    std::array<uint8_t, RSK_MAX> options{};
    std::array<DungeonInfo, 12> dungeons{};
    std::array<Trial, 6> trials{};
};

} // namespace Rando

extern Rando::Context* ctx;
