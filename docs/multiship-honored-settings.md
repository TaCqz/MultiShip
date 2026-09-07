# MultiShip — gCtx reset + the honored-settings allowlist (F-042)

The precondition for the per-setting phase (F-043+). Two engine-side guarantees so that,
once curated settings start branching placement, generation stays **clean** (no state
leaks between seeds) and **safe** (a seed never assumes a world-state the client doesn't
enforce yet). Neither changes the v3 output today — the allowlist is empty, so generation
is byte-for-byte the foundation baseline (`docs/multiship-generator-foundation.md`).

## 1. gCtx reset — clean state every generation

The clean-room engine keeps its settings in a **singleton** `Rando::Context`
(`gCtx` in `src/rando/RegionGraph.cpp`), created once and reused for every
`Fill::Generate` call in the process. `RegionTable_Init` rebuilds the region graph,
`grottoEvents`, and resets each world's `Logic` every call — but it used to leave `gCtx`
untouched after the first creation. So any `ctx->SetOption(...)` from a prior generation
survived into the next one:

- the per-seed **overrides** (once the allowlist is non-empty), and
- the **normalizations** `Fill::Generate` always applies (e.g. resolving Starting Age
  Random → Child/Adult, folding songs/shops/scrubs to the value the engine can honor).

Harmless while everything ran at baseline (a second generation re-applied the identical
no-op normalizations), but a real cross-seed leak the moment settings branch placement:
generating seed A with setting X on, then seed B with X off, would silently generate B
with X *still on*.

**Fix.** `RegionTable_Init` now calls `gCtx->ResetToDefaults()` on every init
(`src/rando/Context.h`). `ResetToDefaults` zeroes the whole options array (plus the
Master-Quest dungeon flags and trial flags) and then re-applies `ApplyDefaultSettings`.
Zeroing first is essential: `ApplyDefaultSettings` only *writes the non-zero defaults* (it
assumes a freshly constructed, zeroed array), so without the zero pass a key a prior seed
set non-zero would survive the "reset". On the very first call this is a no-op (the
constructor already applied defaults); on every later call it re-baselines the singleton.

Net effect: each `Generator::Generate` / `Fill::Generate` starts from the exact baked
defaults, independent of any generation that ran before it in the same process.

## 2. The honored-settings allowlist — the divergence guard

Curated settings reach the engine as `Fill::SettingOverride`s, but only for keys on a
single central allowlist. **`Generator::HonoredSettings()`** (`src/rando/Generator.cpp`)
is the one source of truth: a list of `RandomizerSettingKey` values whose curated option
is fed into `Fill::Generate` as a real override. Every curated setting **not** on the list
is still written to the v3 output verbatim (so labels/spoiler/UI stay truthful) but is held
at the engine's baked default **for placement**.

Why a gate at all? This is the **divergence trap**. The engine can technically branch on
far more settings than the SoH client currently enforces end-to-end (delivery, save
application, area access, etc.). If a seed's *placement* assumed a world-state the client
doesn't actually set up, the seed could be unbeatable or desync. The allowlist makes the
honored set explicit and conservative: a setting only branches placement once its whole
path is implemented.

`HonoredSettings()` is **empty** in the foundation phase, so `Generator::Generate` builds
an empty override list and placement is the pure baseline.

### How to extend it (the per-setting workflow, F-043+)

Each per-setting ticket flips exactly one entry onto the allowlist once the client honors
it end-to-end:

1. Confirm the engine already models the setting in `Fill::IsShuffled` / the restricted
   fill / the logic (most pool toggles and dungeon-item modes already are), and that
   `Fill::Generate`'s normalization block maps any sub-modes the engine can't fully model
   to the value it does use — so the shipped setting matches the generated pool.
2. Implement the SoH client side (apply the setting, deliver/grant correctly).
3. Add the `RSK_*` key to the `gHonoredSettings` initializer in `src/rando/Generator.cpp`.
4. Extend a smoke test to assert the seed is correct + beatable with that setting on.

That's the only edit needed here — the override plumbing (`opts.settings` → filter by
`HonoredSettings()` → `Fill::SettingOverride`) is already in place.

### Currently honored

The allowlist is no longer empty. As of the per-setting phase it holds:

- **F-043 — Area Access (9):** `RSK_FOREST`, `RSK_KAK_GATE`, `RSK_DOOR_OF_TIME`,
  `RSK_ZORAS_FOUNTAIN`, `RSK_SLEEPING_WATERFALL`, `RSK_JABU_OPEN`, `RSK_GERUDO_FORTRESS`,
  `RSK_RAINBOW_BRIDGE` (+ `RSK_RAINBOW_BRIDGE_STONE_COUNT`,
  `RSK_RAINBOW_BRIDGE_MEDALLION_COUNT`), `RSK_GANONS_TRIALS` (+ `RSK_TRIAL_COUNT`).
- **F-044 — Tab 1 §1.1 "Logic" (7):** `RSK_STARTING_AGE` (+ `RSK_SELECTED_STARTING_AGE`),
  `RSK_FULL_WALLETS`, `RSK_SKIP_CHILD_ZELDA`, `RSK_MASK_QUEST`, `RSK_SKIP_CHILD_STEALTH`,
  `RSK_SKIP_EPONA_RACE`.
- **F-045 — Tab 2 Dungeon Items + Key Rings + Dungeon Rewards (8):** `RSK_SHUFFLE_MAPANDCOMPASS`,
  `RSK_KEYSANITY`, `RSK_BOSS_KEYSANITY`, `RSK_GANONS_BOSS_KEY`, `RSK_GERUDO_KEYS`,
  `RSK_KEYRINGS` (+ `RSK_KEYRINGS_RANDOM_COUNT`), `RSK_SHUFFLE_DUNGEON_REWARDS`.
- **F-046 Pass 1 — Tab 3 "Shuffle Items" (8):** `RSK_SHUFFLE_SONGS`, `RSK_SHUFFLE_KOKIRI_SWORD`,
  `RSK_SHUFFLE_MASTER_SWORD`, `RSK_SHUFFLE_OCARINA`, `RSK_SHUFFLE_WEIRD_EGG`,
  `RSK_SHUFFLE_GERUDO_MEMBERSHIP_CARD`, `RSK_SHUFFLE_FROG_SONG_RUPEES`, `RSK_SHUFFLE_ADULT_TRADE`.
  (Not honored: `RSK_ENABLE_BOMBCHU_DROPS` — a client-only gameplay toggle with no placement
  effect, shipped verbatim; `RSK_SHUFFLE_CHILD_WALLET` / `RSK_INCLUDE_TYCOON_WALLET` — hidden in
  the curated UI, they need item-pool injection the engine has no path for.)
- **F-046 Pass 2 — Tab 3 Token Shuffle (1):** `RSK_SHUFFLE_TOKENS` (Off / Dungeons / Overworld /
  All).
- **F-046 Pass 3 — Tab 3 Shop Shuffle (2):** `RSK_SHOPSANITY` (Off / Specific Count / Random) +
  `RSK_SHOPSANITY_COUNT` (0-7, the Specific-Count per-shop slot count). Shuffled slots get
  **randomized prices** with real affordability logic (Bug-3 fix); `RSK_SHOPSANITY_PRICES` itself
  stays fixed + hidden (the engine generates its own price table, it doesn't read that setting).
- **F-047 — Tab 4 Traps (3):** `RSK_BASE_ICE_TRAPS` (On/Off), `RSK_ADDITIONAL_ICE_TRAPS` (0-100) and
  `RSK_ICE_TRAP_PERCENT` (0-100). Unlike every other honored setting these do **not** branch the Fill
  placement — ice traps only ever overwrite JUNK, in the finishing step *after* the fill — so honoring
  them is safe by construction (beatability can't change). The generator reads the effective values
  back from `ctx` and computes the count, mirroring SoH's `item_pool.cpp`: neutralize the six vanilla
  ice traps the fill shuffled in (their `LC_STANDARD` chests carry `RG_ICE_TRAP`) so the baseline is
  zero, then re-add `base + additional + percent-of-remaining-junk`, where `base = 1 + Gerudo Training
  Ground + Ganon's Castle = 6` when On (both always vanilla — MultiShip has no Master-Quest dungeons).
  Off ⇒ no ice traps. `RSK_BASE_ICE_TRAPS` also gains a baked default of **On** in `Context.h` to match
  SoH. Guarded by `smoke_ice_traps`.
- **F-048 — Tab 5 Starting Items (21):** the equipment (`RSK_STARTING_KOKIRI_SWORD`,
  `RSK_STARTING_MASTER_SWORD`, `RSK_STARTING_DEKU_SHIELD`, `RSK_STARTING_OCARINA`), consumables
  (`RSK_STARTING_STICKS`, `RSK_STARTING_NUTS`, `RSK_STARTING_BEANS`), quantities
  (`RSK_STARTING_SKULLTULA_TOKEN`, `RSK_STARTING_HEARTS`) and all twelve songs
  (`RSK_STARTING_ZELDAS_LULLABY`, `_EPONAS_SONG`, `_SARIAS_SONG`, `_SUNS_SONG`, `_SONG_OF_TIME`,
  `_SONG_OF_STORMS`, `_MINUET_OF_FOREST`, `_BOLERO_OF_FIRE`, `_SERENADE_OF_WATER`,
  `_REQUIEM_OF_SPIRIT`, `_NOCTURNE_OF_SHADOW`, `_PRELUDE_OF_LIGHT`). The last gameplay-affecting curated
  batch. Guarded by `smoke_starting_items`. (`RSK_LINKS_POCKET` + `RSK_LINKS_POCKET_REWARD` are fixed /
  hidden and owned by F-041 / F-049 — F-048 does not touch them.)
- **F-053 — Gossip Stone Hints (3):** `RSK_GOSSIP_STONE_HINTS` (No Hints / Need Nothing / Stone of
  Agony / Mask of Truth), `RSK_HINT_DISTRIBUTION` (Useless / Balanced / Strong / Very Strong) and
  `RSK_HINT_CLARITY` (Obscure / Ambiguous / Clear). These do **not** branch placement — the hint
  generator (`HintGen`, run last in `Generator::Generate`) derives hints from the FINISHED seed via
  the reachability replay, and ships them in the v5 per-gossip-stone block. Honoring them just routes
  the chosen values to `ctx` (so `HintGen` reads the reveal condition + distribution) and ships them
  as effective (so the client applies the same three: the reveal gate + clarity are client-side).
  Guarded by `smoke_hints`. See [`multiship-hints.md`](multiship-hints.md).

F-045 notes (placement modes + the new pool work):

- **Placement modes** (Own Dungeon / Any Dungeon / Overworld / Anywhere) were already modelled
  by `Fill.cpp`'s FEAT-5 restricted fill; F-045 just adds the keys to the allowlist + the
  effective write-back. The baked defaults in `Context.h` for the three location-mode settings
  are set to **Vanilla** explicitly (they would otherwise be `0` == Start-With), so the empty-
  override baseline keeps vanilla dungeon items exactly as before.
- **Start-With** is now real (it previously folded to Vanilla): the item is removed from the pool
  (its vacated location is filled 1:1 with junk), collected into every world's permanent
  inventory so the fill's reachability assumes it, and shipped as Start-With so the SoH client
  grants it at save init via the shared start-state path.
- **Ganon's Boss Key** uses its own option set; the LACS / 100-GS win-condition variants (which
  the engine can't model) fold to **Own Dungeon** and ship that effective value.
- **Gerudo Fortress keys** (`RSK_GERUDO_KEYS`, four modes, no Own Dungeon) govern the four
  Thieves' Hideout carpenter locations — categorized `LC_OTHER` but combat-gated, so they pool
  cleanly for any non-vanilla mode (special-cased by vanilla item in `Fill::IsShuffled` + the
  item-rule loop).
- **Key Rings** is the only genuinely new engine work. `RSK_KEYRINGS` (Off / Random / Count)
  resolves deterministically (from the seed, independent of the per-attempt RNG) to a set of
  eligible dungeons — those whose small keys are actually shuffled (a ring is pointless under
  Vanilla / Start-With keys; Gerudo Fortress is eligible only with non-vanilla fortress keys +
  Normal carpenters). For each selected dungeon the pool gets **one `RG_*_KEY_RING`** (which
  `Logic::CollectItem` already treats as 10 small keys) **plus junk** for the redundant key
  slots — a 1:1 substitution, so the placement count is unchanged. The ring inherits the
  placement zone of the small key it replaces. `RSK_KEYRINGS_RANDOM_COUNT` (Count-mode size) is
  shipped so the selection size round-trips; the client derives the actual rings from the placed
  `RG_*_KEY_RING` items, not from the setting.
- **Shuffle Dungeon Rewards** (`RSK_SHUFFLE_DUNGEON_REWARDS`, End-of-Dungeons only) shuffles the
  9 spiritual stones + medallions among the 9 dungeon-clear locations (8 boss blue-warps + Rauru),
  own-world, via `Fill.cpp`'s `ZR_REWARD_LOC`. The Rauru placement is re-homed to Link's Pocket
  (the "free" pocket reward) in `Generator.cpp` after the fill; the client suppresses the vanilla
  boss/Rauru gives and delivers each placed reward via the F-040 flag-collection flow.
  - **Closed-Door-of-Time guarantee.** With a closed Door of Time the three spiritual stones gate
    adult access (`temple_of_time.cpp` opens the door only at `StoneCount()==3`), so every stone
    must be obtainable as child — i.e. at one of the three CHILD-dungeon boss rewards (Queen Gohma
    / King Dodongo / Barinade), the only child-reachable reward locs (exactly three). Because all
    nine rewards share `ZR_REWARD_LOC`, the fill orders the **stones before the medallions** (a
    medallion is never an adult-access gate) so the stones claim the child locs deterministically;
    otherwise a medallion could steal a child loc and strand a stone behind an adult dungeon,
    leaning on the 40-attempt retry to recover (measured pre-fix: ~37/40 attempts, occasionally
    exhausting into a LOCKED seed). Guarded by `smoke_dot_closed_rewards`.

F-046 Pass 1 notes (Tab 3 "Shuffle Items"):

- **Item toggles** (Kokiri Sword, Master Sword, Weird Egg, Ocarina, Adult Trade) were already
  modelled by `Fill::IsShuffled` — each pools its location(s) when the toggle is on. F-046 just
  adds the keys to the allowlist + the effective write-back. The SoH client suppresses each
  vanilla NPC/event give (`MultiShipIsShuffleItemVB` in `hook_handlers.cpp`, gated per setting) so
  the placed item — delivered via the F-040 flag/RC-queue flow — isn't doubled.
- **Gerudo Membership Card** lives at `RC_TH_FREED_CARPENTERS`, categorized `LC_STANDARD`, so it
  was **always shuffled** regardless of its setting (a latent bug). `Fill::IsShuffled` now gates it
  on `RSK_SHUFFLE_GERUDO_MEMBERSHIP_CARD` like the sword/egg toggles.
- **Frog Song Rupees** are five `LC_OTHER` junk locations (`RC_ZR_FROGS_*`, purple rupees) that
  were never pooled; `Fill::IsShuffled` now pools them when `RSK_SHUFFLE_FROG_SONG_RUPEES` is on
  (special-cased by RC, like the Gerudo Fortress keys).
- **Songs** now honor **two distinct modes** (the engine previously folded any non-off mode to
  Anywhere). **Song Locations** shuffles all songs among all song-teaching locations **cross-world**
  as a **bijection** (every song at a song loc, every song loc holds a song — e.g. P1's Saria's Song
  at P2's Serenade location) via the new `ZR_SONG_LOC` rule: `allowed` special-cases it ahead of the
  own-world clause the dungeon-zone rules use, and because all songs are advancement + ranked first
  in `tightness` (24 songs → 24 song locs for two worlds, exactly-filling) they claim every song loc
  before anything else can. **Anywhere** is a free cross-world shuffle that also lets song locations
  hold non-song items. The unmodelled **Dungeon Rewards** mode (not offered by the UI) folds to
  Anywhere. The SoH client needs no song-specific multiworld code — delivery + cross-world routing
  ride the F-040 flow; it only suppresses the vanilla song give at the single `VB_GIVE_ITEM_SONG`
  chokepoint (in the TimeSavers hook) when songs are shuffled.
- **Master Sword × adult start** (client): with the sword shuffled, an adult start does NOT get
  the Master Sword for free — the item placed at `RC_TOT_MASTER_SWORD` is granted (if ours) or
  routed (if foreign) by an owner-aware start auto-collect (`MultiShip_AutoCollectStartCheck`).
  The same mechanism handles **Skip Child Zelda × song shuffle** (the skipped `RC_SONG_FROM_IMPA`).
- **Bombchu Drops** and the two **wallet** toggles have no placement effect (see the honored list
  above): Bombchu is a client drop-table toggle read from the synced setting; the wallets are
  hidden pending engine pool injection.

F-046 Pass 2 notes (Token Shuffle):

- **Engine** was already complete — `Fill::IsShuffled`'s `LC_SKULL_TOKEN` case pools GS tokens per
  mode from each location's `dungeon` flag (Dungeons = the 44 dungeon GS, Overworld = the 56
  overworld GS, All = every one). No normalization (the value ships per-mode). Pass 2 = allowlist +
  the `smoke_tokens` regression (Off pools none, the modes partition 100 GS, All == 200 for two
  worlds, cross-world, beatable, deterministic).
- **Client** is minimal because the collect + deliver + count + animation infrastructure already
  exists. A GS token's `gsTokens++` lives *inside* `Item_Give(ITEM_SKULL_TOKEN)` (z_parameter.c),
  which `VB_GIVE_ITEM_SKULL_TOKEN` gates; the token actor sets the GS flag *unconditionally*, which
  drives `RandomizerOnFlagSetHandler` → RC-queue → the placed item (owner-aware via F-040). So the
  ONLY new client code is (a) adding `VB_GIVE_ITEM_SKULL_TOKEN` to `MultiShipIsShuffleItemVB` (gated
  on tokensanity ≠ Off) to suppress the vanilla token give — which is exactly what prevents the
  double-count — and (b) copying `RSK_SHUFFLE_TOKENS` into the Context (so that VB and the flag
  handler's tokensanity-off early-return read the synced value). The F-041 over-head animation (own
  token silent, foreign token animates) and the F-040 cross-world routing then activate for free.

F-046 Pass 3 notes (Shop Shuffle / shopsanity, per-shop count):

- **Per-shop selection (engine).** `Fill::BuildShopSelection` resolves shopsanity into a concrete
  set of shuffled slots BEFORE the location split (the 8 shops each have 8 slots, contiguous in
  `kLocations`): **Specific Count** picks `RSK_SHOPSANITY_COUNT` slots per shop, **Random** a
  per-shop random 1-7, deterministically from the seed. `IsShuffled(LC_SHOP)` reads that set, so
  only the selected slots are pooled (cross-world). Off selects nothing.
- **Vanilla self-placement.** A non-selected slot must still have a placement or the client renders
  it broken, so `Generator::Generate` self-places each un-selected shop slot with its OWN vanilla
  buy-item (own-world) — done AFTER the ice-trap step, so vanilla shop stock is never turned into a
  trap (a SELECTED slot's pooled junk still can be, which is intended shopsanity behavior). The SoH
  client maps a placed `RG_BUY_*` back to its vanilla shop param (`randomizerGetToEnGirlShopItem`),
  showing it as normal stock. So every shop slot ends up placed (all 8 per shop, both worlds).
- **Prices** stay Vanilla (`RSK_SHOPSANITY_PRICES` fixed + hidden); the engine models no shop
  affordability (`GetCheckPrice` = 0), so a progression item behind a shop purchase is assumed free
  in logic — the standard shopsanity caveat, unchanged here.
- **Client** treats a MultiShip game as randomizer FOR SHOP LOGIC ONLY when shopsanity is on, via a
  `SHOP_RANDO` macro (`z_en_girla.c` + `z_en_ossan.c`) that replaces the shop-shuffle `IS_RANDO`
  gates (slot setup, init, draw, price, sell, tunic child-buy). Off keeps MultiShip shops fully
  vanilla. The shop item NAME + a foreign-owner label come from `BuildMerchantMessage` (its
  `RegisterShipInitFunc("IS_RANDO")` runs for MultiShip because `ShipInit::Init("IS_RANDO")` is
  called unconditionally at OnLoadGame; the hook then fires on the synced `RSK_SHOPSANITY`).
  Purchase delivery rides the F-040 flag flow (the buy sets the shop `RAND_INF`, which queues the
  placed item — own delivered, foreign routed). Guarded by `smoke_shops`.

F-044 notes (the write-back + normalization details that matter):

- **Starting Age** is already modelled — `Fill.cpp` resolves `RSK_STARTING_AGE`
  (Child/Adult/Random) into `RSK_SELECTED_STARTING_AGE` (root.cpp / Logic.cpp read it) and
  forces Door of Time open for an adult start. `RSK_SELECTED_STARTING_AGE` is a **hidden
  curated setting** so it is present in `sd.settings` for the overwrite-only write-back to
  ship the *resolved* value — that is the value the SoH client applies (linkAge/spawn/Master
  Sword).
- **Full Wallets** has **no placement effect**: the engine does not model shop affordability
  (`GetCheckPrice()` returns 0, so `price <= walletCap` is always true). It is honored
  (shipped) only so the client grants the rupees; it is harmless on the allowlist.
- **Skip Child Zelda / Skip Epona Race** are pure reachability reads (`root.cpp` makes the
  Letter/Song-From-Impa/Malon checks root-reachable and frees Epona). No pool edit was
  needed beyond shipping — the seed stays beatable under each (asserted in the smoke).
- **Skip Child Stealth** has no reachability effect (Zelda is reachable either way); it is
  shipped for the client's entrance remap only.
- **Mask Quest** is honored for **Vanilla + Completed** only. The engine models masks as
  borrow *events* (`market.cpp`) with **no mask item-locations**, so it cannot pool masks for
  "Shuffle"; the curated UI drops that option and `Fill.cpp` folds a stray `Shuffle` value to
  `Vanilla` defensively.

F-048 notes (Tab 5 "Starting Items"):

- **Two kinds of starting item.** *Pool-affecting* items — the swords, the ocarina, the twelve songs,
  and (under Token Shuffle) the GS-token count — are, when also shuffled, a real placement, so
  `Fill.cpp` must remove the enabled ones from the pool (else they would be double-sourced) and treat
  them as owned from the start so reachability assumes them. *Grant-only* items — Deku Shield, stick/nut
  ammo, magic beans, Starting Hearts — are pure start state with no placement effect.
- **Engine (pool removal).** The swords (one `LC_STANDARD` chest each) and the twelve songs (one
  `LC_SONG` teaching location each) each occupy exactly ONE location, so each enabled one is added to
  the existing **start-with set** (the F-045 mechanism: its vacated slot is filled 1:1 with junk, and
  it is collected into every world before the fill so logic has it from sphere 0). The **ocarina** and
  the **GS-token count** are COUNT-based instead (the remove-all set would over-remove): a per-world
  counter in the pool loop junks the first N matching items and N copies are appended to `startWithList`
  so logic collects them. Ocarina: *Fairy* removes one `RG_PROGRESSIVE_OCARINA` (the second is still
  findable), *Ocarina of Time* both. **GS tokens (only under tokensanity):** with Token Shuffle on,
  each shuffled GS location contributes an `RG_GOLD_SKULLTULA_TOKEN` to the pool, so starting with N
  removes N of them (capped at the number of shuffled GS locations) — leaving the rest to find — and
  seeds N into every world so the token-gated Skulltula House rewards (`GoldSkulltulasCount`) still
  assume them. Without this the seed still shipped all 100 tokens (a playtest-caught bug); e.g. start
  82 in tokensanity-All now ships 18 GS tokens + 82 junk per world, total 200→36.
- **Engine (grant-only).** Deku Shield / stick-nut ammo / magic beans / Starting Hearts make no pool
  edit, and the GS-token count makes none when tokensanity is Off (the GS give tokens in-world). They
  are honored so the effective value ships to the client, and — for the two the engine's LOGIC reads —
  so its reachability stays in lockstep with the client: `RSK_STARTING_HEARTS` sets `BaseHearts`
  (`Logic::EffectiveHealth`; more hearts is strictly more lenient, never a stricter gate) and
  `RSK_STARTING_BEANS` feeds the bean-plot access rule (only with Skip Planting Beans, which the curated
  UI doesn't offer). The rest are inert for placement.
- **Client.** The shared save-init path `Randomizer_MultiShipApplyStartState` (guarded once by the
  persisted start-state marker) gains an F-048 block mirroring the vanilla `SetStartingItems` + the
  beans block of `Randomizer_InitSaveFile` (neither runs for a `QUEST_MULTISHIP` file). No parallel
  grant path is added; the settings are copied into the live Context by
  `MultiShip_CopyHonoredSettingsToContext` first (an unpopulated Context reads 0 == none/off, so the
  copy is required). **Master Sword** may be granted by BOTH the F-044 adult-start block and this F-048
  block, so the F-048 grant is guarded on `CHECK_OWNED_EQUIP` to fire at most once; **Zelda's Lullaby**
  is shared with Skip Child Zelda but `Item_Give` of a song is an idempotent flag set, so no double.
- **Determinism / beatability.** Smoke-verified: a started sword/song is absent from the placement
  table yet the seed stays jointly beatable (the strongest case — starting all twelve songs empties
  the song pool and still solves, proving the grant seeds logic); the ocarina removes exactly one/both
  copies; under tokensanity-All starting 82 GS tokens drops the placed tokens 200→36 (18 per world) and
  stays beatable, while tokensanity-Off keeps the count a pure quantity (no GS tokens pooled); grant-only
  settings ship verbatim and leave the pool set intact (Deku Shield's chests keep shuffling);
  everything-on is deterministic.

## Smoke test

`MultiShipOverridesSmoke` (CMake target; `ctest -R overrides_smoke`,
`src/rando/_test/smoke_overrides.cpp`) asserts:

1. **Determinism (empty allowlist)** — generating twice with identical inputs yields
   identical placements + seed id (reinforces `foundation_smoke`).
2. **Override plumbing** — with a **temporary** probe key (`RSK_SHUFFLE_COWS`, which pools
   the 9 junk cow checks per world) placed on the allowlist via the
   `Generator::SetHonoredSettingsForTest` test seam, the placement table changes (354 →
   372 placements for the test seed) and the seed stays jointly beatable. This proves the
   curated value actually reaches the engine's pool/placement.
3. **Determinism (with the override)** — generating twice under the probe is identical too.
4. **No cross-seed leak (the gCtx reset)** — after restoring the empty allowlist, the exact
   baseline is reproduced. Without the `RegionTable_Init` reset this assertion fails (the
   probe's `RSK_SHUFFLE_COWS=On` survives in the singleton and the final seed still pools
   cows) — verified by temporarily disabling the reset.

`SetHonoredSettingsForTest` is a test-only seam (declared in `Generator.h`, never called by
production). The production allowlist stays empty until a per-setting ticket adds a key.
