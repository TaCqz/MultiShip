#include "rando/HintData.h"

#include <array>

namespace HintData {
namespace {

struct CheckArea { RandomizerCheck rc; RandomizerCheckArea area; };

// The vendored table (see HintData.h). One row per location, matching the client exactly.
const CheckArea kCheckAreas[] = {
#include "rando/HintAreaTable.inc"
};

// Flat RC -> area lookup, built once. RC is a dense enum (< RC_MAX), so a direct array is the
// fast, allocation-free choice; anything not in the table stays RCAREA_INVALID.
const std::array<uint8_t, RC_MAX>& AreaLut() {
    static const std::array<uint8_t, RC_MAX> lut = [] {
        std::array<uint8_t, RC_MAX> a{};
        a.fill((uint8_t)RCAREA_INVALID);
        for (const auto& e : kCheckAreas)
            if ((int)e.rc >= 0 && (int)e.rc < (int)RC_MAX) a[(size_t)e.rc] = (uint8_t)e.area;
        return a;
    }();
    return lut;
}

// The 41 gossip stones (client StaticData::gossipStoneCheckToHint keys). Fixed order so the
// per-world stone assignment is deterministic and reproducible across std-lib builds.
const std::vector<RandomizerCheck> kGossipStones = {
    RC_COLOSSUS_GOSSIP_STONE,               RC_DMC_GOSSIP_STONE,
    RC_DMC_UPPER_GROTTO_GOSSIP_STONE,       RC_DMT_GOSSIP_STONE,
    RC_DMT_STORMS_GROTTO_GOSSIP_STONE,      RC_DODONGOS_CAVERN_GOSSIP_STONE,
    RC_ZF_FAIRY_GOSSIP_STONE,               RC_GC_MAZE_GOSSIP_STONE,
    RC_GC_MEDIGORON_GOSSIP_STONE,           RC_GV_GOSSIP_STONE,
    RC_GRAVEYARD_GOSSIP_STONE,              RC_HC_MALON_GOSSIP_STONE,
    RC_HC_ROCK_WALL_GOSSIP_STONE,           RC_HC_STORMS_GROTTO_GOSSIP_STONE,
    RC_HF_COW_GROTTO_GOSSIP_STONE,          RC_HF_NEAR_MARKET_GROTTO_GOSSIP_STONE,
    RC_HF_OPEN_GROTTO_GOSSIP_STONE,         RC_HF_SOUTHEAST_GROTTO_GOSSIP_STONE,
    RC_ZF_JABU_GOSSIP_STONE,                RC_KF_DEKU_TREE_LEFT_GOSSIP_STONE,
    RC_KF_DEKU_TREE_RIGHT_GOSSIP_STONE,     RC_KF_GOSSIP_STONE,
    RC_KF_STORMS_GROTTO_GOSSIP_STONE,       RC_KAK_OPEN_GROTTO_GOSSIP_STONE,
    RC_LH_LAB_GOSSIP_STONE,                 RC_LH_SOUTHEAST_GOSSIP_STONE,
    RC_LH_SOUTHWEST_GOSSIP_STONE,           RC_LW_GOSSIP_STONE,
    RC_LW_NEAR_SHORTCUTS_GROTTO_GOSSIP_STONE, RC_SFM_MAZE_LOWER_GOSSIP_STONE,
    RC_SFM_MAZE_UPPER_GOSSIP_STONE,         RC_SFM_SARIA_GOSSIP_STONE,
    RC_TOT_LEFT_CENTER_GOSSIP_STONE,        RC_TOT_LEFTMOST_GOSSIP_STONE,
    RC_TOT_RIGHT_CENTER_GOSSIP_STONE,       RC_TOT_RIGHTMOST_GOSSIP_STONE,
    RC_ZD_GOSSIP_STONE,                     RC_ZR_NEAR_DOMAIN_GOSSIP_STONE,
    RC_ZR_NEAR_GROTTOS_GOSSIP_STONE,        RC_ZR_OPEN_GROTTO_GOSSIP_STONE,
};

} // namespace

RandomizerCheckArea AreaOf(RandomizerCheck rc) {
    if ((int)rc < 0 || (int)rc >= (int)RC_MAX) return RCAREA_INVALID;
    return (RandomizerCheckArea)AreaLut()[(size_t)rc];
}

const std::vector<RandomizerCheck>& GossipStones() { return kGossipStones; }

} // namespace HintData
