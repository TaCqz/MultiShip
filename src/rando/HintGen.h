// HintGen — the MultiShip OoTR-style gossip-stone hint generator (F-053).
//
// Given a FINISHED 2-world placement, it replays the engine's own reachability / sphere search
// over the final seed to classify hint content, then distributes hints across each world's
// gossip stones scaled by RSK_HINT_DISTRIBUTION, exactly mirroring SoH's hint distribution
// tiers (Useless / Balanced / Strong / Very Strong):
//   * Way-of-the-Hero (WOTH): an area whose contents are REQUIRED to beat both worlds (removing
//     them makes Ganon unreachable in some world).
//   * Foolish / Barren: an area whose contents are never required AND holds no major item.
//   * Item-location ('sometimes'/'always') + item->area ('named item'/'random'): specific hints.
//   * Junk / trial filler.
// Hints are CROSS-WORLD aware — a hint may point at either world's area/location/item, tagged
// with the world so the client can owner-label it. Assignment to stones is deterministic in
// (seed, placements, settings).
//
// Reads the global `ctx` (settings) and the already-built region graph (RegionTable_Init must
// have run — it has, inside Fill::Generate, which the caller runs first). Returns empty when
// Gossip Stone Hints is No Hints.
#pragma once
#include "rando/SeedFile.h"

#include <cstdint>
#include <vector>

namespace HintGen {

// Generate the per-gossip-stone hints. `placements` is the FINAL routed table (post ice-traps /
// Link's Pocket / shop backfill); `startWith` is Fill::Result::startWith (items every world holds
// from the start). numWorlds == placements' world count.
std::vector<SeedFile::GossipHint> Generate(uint64_t seed, int numWorlds,
                                           const std::vector<SeedFile::Placement>& placements,
                                           const std::vector<RandomizerGet>& startWith);

// TEST SEAM (not called by production): re-run the reachability replay the generator used to
// classify hints and report whether the goal (Ganon reachable in EVERY world) still holds after
// WITHHOLDING every placed item in (area, world). A shipped WOTH hint must yield false (its area
// is required); a shipped foolish hint must yield true (its area is barren). Reads the global ctx,
// so call it right after Generator::Generate for the same seed (before generating another).
bool GoalReachableWithoutArea(uint64_t seed, int numWorlds,
                              const std::vector<SeedFile::Placement>& placements,
                              const std::vector<RandomizerGet>& startWith,
                              RandomizerCheckArea area, int world);

} // namespace HintGen
