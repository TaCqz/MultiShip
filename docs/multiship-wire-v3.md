# MultiShip wire protocol — 'Start Multiworld Save' + v3 SeedData (F-035 Part A)

This is the server→client contract for handing a player the multiworld seed. It is the
authoritative spec the SoH client (ShipwreckCombo, Part B — a separate repo) implements
the matching request + deserializer against.

Scope of Part A: **transport + world lock only.** No generator changes, no `.multiship`
format change. The bytes shipped over the wire are produced by the SAME serializer that
writes the `.multiship` file (`SeedFile::SerializeToBytes`, sharing `SerializeSeed` with
`WriteMultiship`), so **file == wire, byte for byte**.

> **Schema version note.** The current schema is **v5** (F-053 added a per-gossip-stone hint
> table). This doc describes v5; earlier layouts are unchanged, each new version only appends a
> trailing block (v4 = shopsanity prices, v5 = gossip hints). The client accepts v2–v5 (older
> versions load with the newer trailing blocks empty); the wire only ever emits the current
> version.

## Transport (unchanged)

Same as the rest of the MultiShip relay: a raw TCP connection carrying **NUL-delimited
(`'\0'`) JSON packets** (SDL2_net, mirroring the SoH `Network` client). Each packet is one
UTF-8 JSON object terminated by a single `'\0'`.

Because the v3 SeedData is **raw binary and contains `'\0'` bytes**, it cannot ride the
NUL-delimited channel directly. So the seed bytes are **base64-encoded** (RFC 4648, `+`/`/`
alphabet, `=` padding) into a JSON string field. The client base64-decodes that field back
to the byte-identical v3 bytes, then runs the v3 deserializer below. (Base64 is a transport
envelope only — it is NOT part of the seed format.)

## Messages

### 0. Server → Client: seed info (non-locking, informational)

Pushed **unsolicited** by the server right after a client connects (and re-pushed to all
connected clients whenever a seed is loaded/replaced via `SetSeed`). It carries only the
world-name list so the client can validate the player's chosen name *before* claiming a
world. It does **not** lock anything and does **not** carry the placements/settings.

```json
{ "type": "multiworld_seed_info", "seedId": "heron-snow-oak-d0fa", "players": ["Player 1", "Player 2"] }
```

- `players` — index = 0-based world id. The client greys out 'Start Multiworld Save'
  unless the entered name is in this list.
- Not sent if no seed is loaded yet.

### 1. Client → Server: request to claim a world

```json
{ "type": "start_multiworld_save", "playerName": "Player 1" }
```

- `playerName` — the world the client wants, matched **by name** against the loaded seed's
  player list. If omitted/empty, the server falls back to the name from the connection
  handshake (`userName`). Names are sanitized server-side (printable, ≤32 chars).

### 2. Server → Client: granted (world locked + seed pushed)

```json
{
  "type": "multiworld_seed",
  "version": 5,
  "worldId": 0,
  "playerName": "Player 1",
  "data": "<base64 of the byte-identical SeedData>"
}
```

- `worldId` — the player's **0-based world index** (its position in the seed's player list).
  Convenience field; the same value is also derivable from the decoded blob.
- `version` — mirrors `SeedFile::kVersion` (currently `5`). The decoded blob also carries it.
- `data` — base64. Decode → the exact `.multiship` bytes → deserialize per the layout below.

On a granted request the server **locks** that player's world to the requesting connection.

### 3. Server → Client: denied

```json
{ "type": "multiworld_seed_denied", "playerName": "Player 1", "reason": "locked" }
```

`reason` is one of:

| reason          | meaning                                                              |
|-----------------|----------------------------------------------------------------------|
| `locked`        | that player/world is already locked to a **different** client        |
| `unknown_name`  | no player by that name exists in the loaded seed                     |
| `no_seed`       | the server has no seed loaded yet                                    |

A request from the connection that **already holds** the lock is granted again (idempotent
re-send), not denied.

### 4. Client → Server: check collected (F-040, live cross-world item flow)

Emitted by the SoH client when the player collects a check **in their own world whose item
belongs to a DIFFERENT world**. The server is expected to route that item to its owner's
player. (Items the player collects that are their OWN are granted locally by the client and
are **not** reported.) The client sends this exactly once per check — it tracks collected
checks in its save, so reloads and reconnects never re-report.

```json
{
  "type": "hook",
  "hook": { "type": "OnCheckCollected", "check": 123, "world": 0 },
  "id": 2752345123,
  "userName": "Player 1"
}
```

- `check` — the `RandomizerCheck` enum value of the collected location (in the sender's world).
- `world` — the sender's **0-based world index** (the world the location is in).
- `userName` — auto-stamped on every client packet (the sending player's name).
- `id` — a random u32 the client tags every packet with; echoed in result packets.

**Server handling (F-040 Part B, implemented):** on receipt the server looks up the placement at
`(locWorld == world, loc == check)` in the loaded seed, finds its `ownerWorld` + item, appends the
item to that owner's per-recipient **delivery queue** (assigning the next monotonic `seq`), and — if
the owner is connected — pushes it immediately (msg 5). It is **deduped by `(world, check)`**, so a
replayed report (e.g. on reconnect) never double-routes. State is in-memory per session; durable
persistence/reconcile is the later F-039.

### 5. Server → Client: routed item delivery (F-040 Part B)

The server delivers a routed (or queued) item to its owner by reusing the **F-030 tracked give**
shape — the client already drains these through its crash-safe delivery queue and persists the
applied high-water mark (`multishipReceivedSeq`).

```json
{ "type": "command", "command": "give_item randomizer RG_KOKIRI_SWORD", "multiship": true, "seq": 0,
  "check": 123, "collectorWorld": 0 }
```

- `command` — `give_item randomizer RG_<TOKEN>` (the client resolves the `RG_` token via `StringToEnum`).
- `multiship: true` + `seq` (unsigned) — marks it as a **tracked** stream delivery: the client dedups
  against its persisted `multishipReceivedSeq` and advances it on grant. `seq` is **per recipient
  world**, dense from 0, matching that save's single high-water mark.
- `check` + `collectorWorld` (F-047) — the originating check + the world that collected it. Additive;
  the client only reads them for an **ice trap** (`RG_ICE_TRAP`), to re-derive the disguise (model +
  troll name) the collecting world showed — deterministic from `(seed, check)` over that world's item
  pool — so a cross-world ice trap isn't spoiled by its raw model. Ignored for every other item; a give
  without them still delivers (the ice trap just shows its raw model, as before).
- A give **without** `multiship`/`seq` is an untracked manual send (the debug "Send Item" tool) — same
  command shape, but it never touches the seq stream.

### 6. Catch-up via the OnLoadGame handshake (F-040 Part B)

The client already reports, on every load, the highest tracked delivery it has applied:

```json
{ "type": "hook", "hook": { "type": "OnLoadGame", "fileNum": 0, "questId": 4, "receivedSeq": 3 }, "userName": "Player 2" }
```

On this, the server resolves the connection's world (by `userName`) and **replays every queued
delivery for that world with `seq >= receivedSeq`** as msg 5 unicasts. This is what delivers items
that were routed to a player while it was offline / playing a different save: collect a foreign item
on world A → it's queued for world B → load world B's save → the handshake fires → the queued items
arrive. A fresh save reports `receivedSeq: 0`, so it receives the full backlog.

## World lock semantics (in-memory; durable persistence is F-039)

- "Lock in" = assign the player's world index by name and reserve it so **no other client**
  can claim that name/world.
- The lock is keyed by player **name**, owned by the requesting connection (a per-session
  connection id).
- A second client requesting an already-locked name is refused (`reason: "locked"`).
- A lock is **released when its owning client disconnects** (so a reconnecting client can
  reclaim its world), and **all locks reset at the start of each server session** (a fresh
  `Start`, or `SetSeed` loading a different seed). Locks do **not** survive a server restart
  — durable persistence is the later F-039.

## Decoded SeedData (v5) — exact binary byte layout

After base64-decoding `data`, the bytes are identical to the `.multiship` file. All integers
are **little-endian** (native x86-64; the writer does a raw `memcpy`-style `ostream::write`).
A `str` is a **u8 length prefix** followed by exactly that many raw bytes (max 255).

```
offset (relative)            field
-----------------------------------------------------------------------------
+0   char[4]                 magic = "MSHP"
+4   u32                     version = 5
+8   u64                     seed            (numeric RNG seed)
+16  str                     seedId          (u8 len + bytes; human-readable id)
     u8                      numWorlds
     numWorlds × str         player name per world (world index = order)

     u32                     placementCount
     placementCount × {
         u8                  locWorld        (world the location belongs to)
         u16                 loc             (RandomizerCheck enum value)
         u8                  ownerWorld      (world that OWNS the item -> who receives it)
         u16                 item            (RandomizerGet enum value)
     }

     u16                     settingCount
     settingCount × {
         u16                 key             (RandomizerSettingKey enum value)
         u16                 value           (BASE SoH option index, verbatim)
     }

     u16                     shopPriceCount  (v4+; 0 when shopsanity is off)
     shopPriceCount × {
         u16                 check           (RandomizerCheck enum value of a shuffled shop slot)
         u16                 price           (rupee cost of that slot)
     }

     u16                     gossipHintCount (v5+; 0 when Gossip Stone Hints = No Hints)
     gossipHintCount × {
         u8                  stoneWorld      (which world's gossip-stone set this hint is on)
         u16                 stone           (RandomizerCheck of the RC_*_GOSSIP_STONE)
         u8                  type            (GossipHintType: 0 junk,1 WOTH,2 foolish,
                                              3 item,4 item->area,5 trial)
         u16                 area            (RandomizerCheckArea; WOTH / foolish / item->area)
         u16                 check           (RandomizerCheck; item hint's location)
         u16                 item            (RandomizerGet; item / item->area hint)
         u8                  world           (world the area/location is in — owner-label ref)
         u8                  itemWorld       (world that OWNS `item` — item / item->area)
         u16                 arg             (junk text index 0..70 / required trial count)
     }
```

Notes for the client deserializer:

- Each **placement** is 6 bytes: `locWorld:u8, loc:u16, ownerWorld:u8, item:u16` (in that
  order — note `ownerWorld` sits *between* `loc` and `item`).
- `ownerWorld == locWorld` ⇒ a same-world item the client grants locally; otherwise the item
  routes cross-world to `ownerWorld`'s player.
- `key`'s enum NAME is `SeedFile::SettingKeyName(key)`; `value` is the base SoH option index
  (no subset remapping), apply it verbatim.
- **Shop prices (v4+)** are **per-check** (world-agnostic — the same slot costs the same in
  every world) and only present for **shuffled** shop slots (shopsanity ≠ off). Apply each via
  `ItemLocation::SetCustomPrice(check, price)`; non-shuffled slots ship no price and keep their
  vanilla shop-item cost. The block is **absent** on a v3 blob — treat a missing table as empty.
- **Gossip hints (v5+, F-053)** — one entry per hint-carrying gossip stone (each 14 bytes, in the
  order above). Empty when Gossip Stone Hints = No Hints (⇒ vanilla gossip text). The client groups
  them by `stoneWorld == myWorld`, maps each `stone` (RandomizerCheck) to its `RH_*_GOSSIP_STONE`
  via `StaticData::gossipStoneCheckToHint`, and rebuilds a `Rando::Hint` for it (reusing the F-051
  `MultiShip_BuildStaticHints` template plumbing) keyed by that slot. Only the fields relevant to
  `type` are set (rest are defaults). Rendering per type:
  - `1 WOTH` / `2 foolish` — area name = `rcAreaNames[area]` (RCAREA, matches the engine's grouping
    exactly — the table is extracted from the client), inserted into the `RHT_WAY_OF_THE_HERO` /
    `RHT_FOOLISH` template; owner-label (`Player N's <area>`) when `world != stoneWorld`.
  - `3 item` — location `check` (world `world`) holds `item` (owned by `itemWorld`); render the
    location's own hint text + the item name, F-037 owner-labelled when `itemWorld != stoneWorld`.
  - `4 item->area` — `item` (owned by `itemWorld`) can be found in `area` (world `world`).
  - `0 junk` — `RHT_JUNK01 + arg`. `5 trial` — `arg` = number of required Ganon's trials.
  - The **reveal gate** (`RSK_GOSSIP_STONE_HINTS`: Need Nothing / Stone of Agony / Mask of Truth)
    is applied client-side exactly like `BuildHintStoneMessage`; the block ships regardless of it.
  The block is **absent** on a v4-or-earlier blob — treat a missing table as empty.
- The reader accepts `version` 2–5: legacy `version == 2` (no `seedId`, a flat per-RSK settings
  byte block it skips), `version == 3` (no shop-price + no gossip block → empty), `version == 4`
  (no gossip block → empty). The **wire** only ever emits the current `version` (5).

This layout is the single source of truth shared with `SeedFile.h` /
`docs/multiship-generator-foundation.md`; if `SerializeSeed`/`kVersion` change, update all three.
```
