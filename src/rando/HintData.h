// HintData — the vendored, client-matching data the gossip-stone hint generator (HintGen)
// needs: the authoritative RandomizerCheck -> RandomizerCheckArea map and the canonical
// gossip-stone list. Both are lifted verbatim from the ShipwreckCombo client so the engine's
// hint-area grouping is byte-identical to the client's in-game area rendering — a foolish/WOTH
// hint the engine emits for area X names exactly the checks the client's tracker groups under X
// (otherwise a "foolish" hint could lie about a check the player actually needs).
//
//   * AreaOf: extracted by tools/extract_areas.py from location_list.cpp + Shuffle*.cpp
//     (explicit RCAREA else GetAreaFromScene(scene)) -> src/rando/HintAreaTable.inc.
//   * GossipStones: the 41 StaticData::gossipStoneCheckToHint keys.
#pragma once
#include "randomizerEnums.h"
#include <vector>

namespace HintData {

// The hint area a check belongs to (matches the client's Location::GetArea()). Returns
// RCAREA_INVALID for checks with no area (only RC_UNKNOWN_CHECK and other non-locations).
RandomizerCheckArea AreaOf(RandomizerCheck rc);

// The 41 gossip stones that can carry a hint, in a fixed canonical order (the client's
// gossipStoneCheckToHint keys). The client maps each back to its RH_*_GOSSIP_STONE slot.
const std::vector<RandomizerCheck>& GossipStones();

} // namespace HintData
