# OpenBFME plan

Goal: RotWK 2.01 in Godot, faithful to retail, loading the player's own game
files. Long term, also run BFME2/RotWK mods and play against retail clients.

**Editions.** The target list grows to two editions with their own rules:
BFME2 1.06 and RotWK 2.01. BFME2 is the base and RotWK is BFME2 plus its
differences. Source priority is per edition: that edition's own binary first
(the clean BFME2 1.06 `game.dat`, md5 `34391b253b0ee12d6cec1178f46d3bf9`, for
BFME2; the RotWK 2.01 `game.dat` for RotWK, rule 9), then that edition's
decomp (`Open-BFME/BFME2-Rebuild`, formerly `Open-BFME-2`, for BFME2; none yet for RotWK), then the other edition.
Until the BFME2 edition is switched on, every game runs RotWK's rules.
BFME1 is frozen in maintenance-only experimental mode (RotWK's rules on BFME1
data, `S-5017`; see `docs/BFME1.md#scope--maintenance-freeze`). The contributor
rules for editions are in `AGENTS.md`; the measured size of the work is in
`docs/EDITIONS.md`.

## Two modes: Original vs. Enhanced

This is the target architecture, not a claim of retail binary cross-play today.
In the current codebase, `SimulationProfile` still uses the names **Faithful**
(Original; currently serialized as `"profile enhanced"` in `ProfileIdentity`)
and **Uber** (the parallel-simulation foundation of Enhanced,
[docs/UBER.md](UBER.md), serialized as `"profile uber"`), and neither yet
satisfies the retail replay or cross-play gates below. OpenBFME's native saves
and replays carry its own engine/data/profile identity, not retail formats.

| | Original *(default)* | Enhanced *(opt-in)* |
|---|---|---|
| Rules & logic | exact RotWK 2.01 / BFME2 1.06 retail behaviour | beyond retail: improved pathing, unit responsiveness, AI, mechanics fixes, and parallel/GPU-offloaded simulation |
| Logic rate | 5 frames/s (retail rate) | 5 frames/s today; free to evolve as a pinned Enhanced profile feature |
| Numerics | reproduces retail results (see rule 3) | deterministic OpenBFME `SimMath.h` across OSes and thread counts |
| Replays | goal: play retail `.BfME2Replay` files | Enhanced-only OpenBFME replays |
| Multiplayer | goal: join retail LAN games (gates below) | Enhanced players only (never mixed with Original) |
| Mods | strict retail `-mod` semantics | compatible mods where feasible |
| Rendering & visuals | modern high-FPS rendering, upscaling, and client-side visual upgrades (`Look: Enhanced`, future RT/GI) work here too because rendering never mutates simulation state | full modern rendering stack pushing maximum hardware ceilings |

- **A profile has an immutable internal identifier.** It covers engine
  features, the numeric mode and the effective mounted data: archive hashes,
  the contents of every directory mod, and the final mount order and
  precedence.
  - **Original (retail-compatible target):** retail formats are never changed.
    Replays, saves and the network handshake carry only what retail carries (INI
    checksum, map CRC, options string, and so on). Identity is derived from
    that verified retail metadata. Extra OpenBFME metadata, if any, lives in a
    separate sidecar file next to the replay or save, never inside the retail
    format.
  - **Enhanced mode:** our own formats carry the identifier directly, and
    peers with different identifiers refuse to play.
- **Rendering runs at any frame rate and interpolates between logic frames.**
  It can never change authoritative state or consume simulation RNG, and the
  logic frame order is independent of render rate — which is why modern
  graphics, upscaling, and rendering performance work can serve both Original
  and Enhanced players.

## Standing engineering rules

1. **Port, don't invent. Sources, in priority order:**
   1. the target binary (a verified clean RotWK 2.01 engine, see rule 9);
   2. `Open-BFME/BFME2-Rebuild` (formerly `Open-BFME-2`) matching C++ (BFME2 1.06);
   3. `Open-BFME/Open-BFME-1` matching C++ (BFME1);
   4. Zero Hour source.

   A lower source never overrides an established BFME/RotWK difference. A ZH
   citation alone isn't enough where BFME may differ. Every port comment
   separates target facts, donor facts and inference.
2. **5 logic frames per second.** Each INI parser keeps its own conversion,
   taken from the binary.
   - `parseDurationUnsignedInt` (0x73A429, sequence at 0x73A440-0x73A458):
     1. load the integer onto the FPU (`fild`), applying the unsigned
        correction if needed;
     2. multiply by the stored float32 constant `0.005f` under the game's FPU
        state (24-bit precision, round-to-nearest);
     3. store as a double;
     4. call MSVCR71 `ceil`.

     The input is never first rounded to float32. That extra step changes
     results: 52,428,805 ms gives 262145 frames in retail but 262144 with an
     early float32 conversion.
   - `parseDurationReal` (0x73A403): the product is stored without `ceil`.
   - The velocity, angle and other parsers follow the INI spec.
3. **Numerics are specified, not assumed.**
   - Retail mixes x87 and SSE: `moveForward` at 0x5E586F uses both.
   - `setFPMode` (0x440809) selects 24-bit precision and round-to-nearest, and
     functions change the control word temporarily.
   - The game calls the MSVCR71 CRT for `sqrt`, `sin`, `cos`, `atan2`, ...

   All simulation maths goes through one facade so the implementation can
   change. That alone does not deliver parity: the retail-compatible profile
   also needs per-function operation order, precision state, conversions and
   CRT-identical results. Until that is shown on replays, numeric parity is an
   open research item, not a solved design.
4. **Retail message numbering.** Player commands use RotWK's GameMessage types
   1001-1147 (`MSG_LOGIC_CRC` = 1098). This fixes command names only; the live
   network serialization is a separate, unverified item.
5. **Checksums are reproduced exactly, from the binary.**
   - The logic and INI CRC step at 0xA211DF is `crc = rotl32(crc, 1) + le_word`
     (mod 2^32), with one rotate-add per trailing byte. Transfer-buffer
     boundaries matter.
   - The stored INI checksum adds a further, still unidentified subsystem value
     (0x63C809 / 0x63C820).
   - Retail CRC parity waits until the full input sequence is documented.
     The current INI reader has a line-CRC hook and the simulation has an
     OpenBFME state hasher using the rotate-add step; neither is proof that
     retail's complete checksum input is reproduced.
6. **Mods use retail `-mod` semantics.**
   - `-mod` (handler 0x7BADB9) takes a directory or archive and switches file
     precedence to prefer local files (flag 0xDEC490, used by the file-open
     path at 0xA149A2).
   - Layering is proven first with a simple data-only mod.
   - The 2.02 patch is not an ordinary mod: per its install guide it also
     changes the executable. Which binary modifications belong to which 2.02
     release is unverified. It becomes a pinned data-plus-engine profile later.
   - Mods that patch `game.dat` need those changes reimplemented as profile
     features.
   - **Mod compatibility is a design constraint, not a later feature.** A mod
     that runs in retail RotWK must run here unmodified, with its INI, W3D,
     textures, APT, maps, Lua and audio read at runtime from the mounted mod
     exactly as retail reads them. Therefore:
     - engine code never hard-codes retail content (template names, counts,
       faction lists, file lists); retail facts live only in tests and golden
       data;
     - every registry is the binary's full registry, not the subset retail
       data happens to use (e.g. every module class `ModuleFactory` registers,
       not only the ones retail objects reference);
     - every parser accepts exactly what retail accepts and fails where retail
       fails, so a mod that loads in retail loads here, and its errors are
       reported the way retail reports them;
     - a mod corpus (real mods on the developer's machine, never committed)
       is a standing gate next to the retail corpus.
7. **Loose files follow verified precedence; nothing is silently skipped.**
   - In the 2.01 baseline, any loose file in the install folders that isn't
     part of retail is reported as contamination and refused. That includes
     the two zero-byte `.map` files found under an inspected install's `libraries/`.
   - Precedence for explicitly mounted mods reproduces the binary's
     conditional ordering.
8. **Lua is part of the retail baseline, not a mod feature.**
   - Both games ship `data\scripts\scripts.lua` and `ScriptEvents.xml`. RotWK
     embeds Lua 4.0.1 and loads them at 0x73A0B9-0x73A0CD.
   - Retail gameplay depends on it: e.g. troll creation grants
     `Upgrade_SwitchToRockThrowing` through `scripts.lua:33` via
     `scriptevents.xml:91`.
   - Needs a Lua 4.0.1-compatible runtime plus the SAGE bindings and event
     dispatch.
9. **Verified target binary.**
   - The originally inspected `game.dat` is community-modified: added `stxt*`, `.mackt` and
     `.danetta` sections, with active calls from 0x5D8A64 and 0x5D8AF1 into
     `.danetta`.
   - It is not trusted as the 2.01 oracle until we have a clean 2.01 binary, or
     a complete, independently verified inventory of every modified site and
     every function that reaches added code.
   - Until then, findings from it carry that caveat, and lanes touching patched
     areas stop.
10. **No silent fallbacks.** Missing or unknown data is an error that reaches
    a test or report.
11. **Pure 2.01 data.** Never read 2.02/HD archives, an install's `asset.dat` or
    patched trees, except through an explicitly mounted profile.
12. **Update order is retail's.** The six-phase logic update and object order
    from the INI/object spec are preserved exactly.

## Acceptance stops

An item is blocked, not accepted, when any of these hold:
- the target's provenance is disputed;
- a donor-vs-target difference is unresolved;
- a required field is unidentified;
- no external expected result exists.

What a blocked item requires:
- **Report it at runtime.** The code reports it explicitly (an error, an
  `unverified` list, a thrown stop), never a silent default or guess.
- **Pin it in a test.** A test asserts the exact stop, so it can't
  silently disappear or grow.
- **Register it.** It is listed in `docs/STOPS.md` with evidence, impact, and
  the cheapest way to resolve it.

Under those conditions the rest of the lane can be accepted and merged. The
stop blocks only what depends on that item: for example, CRC parity can't
be claimed while a stop affects CRC input. Reviewers judge whether a stop is
properly reported and registered, not whether it exists.

## Oracles and gates

- **Retail replays.** MP replays carry `MSG_LOGIC_CRC` at the configured
  interval: 100 normally, suppressed under deep/lite CRC or interval 1.
  Skirmish replays carry none, so 2.01 LAN replays are needed. Replay CRC
  parity is necessary evidence for the retail-compatible profile. It is not
  sufficient for cross-play.
- **Cross-play has separate gates, each verified against retail, not inferred
  from replay headers:**
  1. packet encoding and transport;
  2. LAN discovery and lobby;
  3. version/INI/executable compatibility checks as RotWK actually performs
     them;
  4. map transfer;
  5. initial RNG, player and hero state;
  6. frame-command completeness and router pacing;
  7. replay CRC parity;
  8. a live game with a retail client.
- **Before CRC parity:** frame-counted recordings and memory traces of retail.

## Commit gate: tolerance assertions

`tools/precommit.py` flags tolerant assertions among the lines a commit
**adds** to C++ tests (`engine/tests/`) and GDScript tests (`godot/tests/`):
`CHECK_GE/LE/GT/LT` (and `REQUIRE_`/`WARN_`), `CHECK`/`REQUIRE`/`assert`
comparing with `>=`, `<=`, `>`, `<` or `!= 0`, and `doctest::Approx`. Assert
the exact value instead. If a bound is really right (a retail-derived limit, a
timing measurement), put `// tolerance: <reason>` (GDScript `# tolerance:
<reason>`) with a non-empty reason on the same line or the line above, so the
reviewer sees why. Lines already in the tree are never flagged.

## Commit gate: golden pins

A golden hash pin is a file matching `engine/tests/data/**/*.hashes`. When a
commit adds lines to one, `tools/precommit.py` needs a line the same commit
adds, in a staged C++ file under `engine/tests/`, that reads `// pin:
<reason>` with a non-empty reason. The reason says which gameplay change moves
the hashes. A comment already in the tree does not count, and removing pin
lines needs none. In a merge a line counts as added only when it is new
against both parents, so a merge that takes one parent's pin is not flagged.
Reviewers still judge whether the reason fits the code change (`REVIEW.md`,
rule 3).

## Review and contribution workflow

Pull requests follow `CONTRIBUTING.md` and `REVIEW.md`, with automated review
from Círdan (`docs/CIRDAN.md`) and maintainer approval before merge.
