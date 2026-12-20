# OpenBFME Roadmap

This file sets the **current active priorities** for OpenBFME. Standing engineering rules and acceptance gates live in [docs/PLAN.md](PLAN.md); contributor and coding-agent onboarding lives in [AGENTS.md](../AGENTS.md) and [CONTRIBUTING.md](../CONTRIBUTING.md); open evidence gaps live in [docs/STOPS.md](STOPS.md).

> Looking for the original 2026-10-10 (`v0.3.0-preview.1`) milestone ledger and early lane history? It is archived at [docs/history/ROADMAP-2026-10.md](history/ROADMAP-2026-10.md).

## Current priorities

OpenBFME already runs skirmish across all 7 factions, LAN and online multiplayer, War of the Ring (RotWK 2.01), campaigns, Create-a-Hero, native saves/replays, and early `-mod` loading on Windows, Linux, and macOS (Apple Silicon). Current work focuses on closing the gap between "it runs" and "it feels indistinguishable from retail, at modern frame rates":

### 1. Skirmish & online multiplayer feel, bugs, and performance

- **Gameplay responsiveness and feel:** eliminate camera input lag/stuttering, fix unit/builder facing and animation glitches, and keep online lockstep matches smooth under real network latency.
- **High frame-rate rendering:** profile and optimize W3D instancing, APT HUD redraws, shaders, and per-frame sweeps so standard skirmishes sustain high refresh rates (144+ FPS on desktop GPUs) while keeping the 5 Hz logic tick comfortably inside its budget.
- **Zero-desync multiplayer:** strengthen cross-OS determinism (Windows, Linux, macOS arm64), online relay stability, rejoin/spectator flow, and replay/caster polish.
- **Uber performance mode:** continue parallel simulation and GPU offloading under the opt-in Uber profile ([docs/UBER.md](UBER.md)) without disturbing Faithful determinism or golden pins.

### 2. Retail gameplay parity (decompilation-driven)

- **Systematic parity tracking:** compare implemented C++ modules, methods, and INI `FieldParse` tables against [Open-BFME/BFME2-Rebuild](https://github.com/Open-BFME/BFME2-Rebuild) (BFME2 1.06) and verified RotWK 2.01 binary facts (`RW 0x...`) to map every remaining missing or stubbed behaviour.
- **Skirmish AI & combat fidelity:** replace remaining AI inferences (`S-413`, `S-415`, `S-417`), tighten horde formations/melee/pathing, and finish missing audio and visual details (shadows, decals, ambient effects).
- **Game editions (`BFME2 1.06` + `RotWK 2.01`):** finish building out per-system BFME2 edition variants behind `OPENBFME_EDITION=bfme2` ([docs/EDITIONS.md](EDITIONS.md)); BFME1 remains frozen in maintenance-only experimental mode (`S-5017`, [docs/BFME1.md](BFME1.md#scope--maintenance-freeze)).
- **Retail replay & cross-play gates:** work toward `.BfME2Replay` `MSG_LOGIC_CRC` parity and retail cross-play gates once clean unpatched 2.01 provenance and retail LAN replays are available ([docs/PLAN.md](PLAN.md#oracles-and-gates)).

### 3. Campaigns & War of the Ring

- **RotWK campaign polish:** complete mission scripts, cinematics, hero carry-over between missions, and campaign save/load fidelity.
- **BFME2 Good & Evil campaigns:** bring BFME2's story campaigns online alongside the BFME2 edition.
- **War of the Ring:** polish RotWK 2.01 strategic + tactical transitions (including online War of the Ring, [docs/WOTR-ONLINE.md](WOTR-ONLINE.md)) and plan BFME2-edition WotR differences ([docs/WOTR-EDITIONS.md](WOTR-EDITIONS.md)).

### 4. Mod compatibility

- **Retail `-mod` parity:** expand [docs/MODS.md](MODS.md) support against real mod corpora (Edain first), ensuring every registered module class and INI field retail accepts parses and runs cleanly ([docs/PLAN.md](PLAN.md) rule 6).
- **WorldBuilder user maps:** finish user-map discovery and full match support (`S-5160`).
- **Executable-patching mods (2.02, Age of the Ring):** reimplement binary patches as explicit, pinned profile features rather than loose patches.

## Cross-cutting tracks

### Stop burn-down

Open evidence gaps and unverified guesses are tracked explicitly in [docs/STOPS.md](STOPS.md) and per-stop files in [docs/stops/](stops/README.md). An open stop is any row whose `Kind` is not `closed`; run `python3 tools/stops_count.py` to validate the register and print the current open count. Every PR that resolves a stop closes its row and removes the runtime stop line.

### Online multiplayer & Hot join

Online play runs on OpenBFME's self-hosted lobby, relay, and platform services ([docs/ONLINE.md](ONLINE.md)), supporting server browser, rejoin, spectating, accounts, friends, and statistics.

- **Hot join** (letting a new player join an already-running match, distinct from rejoining an original seat) is **not built** and requires an owner design decision before implementation (slot eligibility, starting state, host/ranked policy, and snapshot handoff; see the archived design notes in [docs/history/ROADMAP-2026-10.md](history/ROADMAP-2026-10.md)).

### Graphics options & future platforms

- **Options scope:** RotWK's Options screen and OpenBFME's own display/gameplay settings are documented in [docs/OPTIONS.md](OPTIONS.md); the rationale for intentionally deferred options (such as hotkey rebinding and colour-blind draw remaps) is archived in [docs/history/ROADMAP-2026-10.md](history/ROADMAP-2026-10.md).
- **Upscaling plugins:** OpenBFME currently ships Godot 4.7's built-in scalers (bilinear, FSR 1, FSR 2 on Forward+); FSR 3, DLSS, and XeSS remain later work via GDExtension plugins.
- **Android:** roadmap-only for later (after desktop parity), building on the existing arm64 deterministic simulation build.

## How to pick work

1. Browse [GitHub Issues](https://github.com/Open-BFME/openbfme-godot/issues) for open bugs, gameplay parity items, and performance tasks — or inspect open entries in [docs/STOPS.md](STOPS.md) and [docs/module-coverage.md](module-coverage.md).
2. Comment on an issue (or open one) before starting large work so contributors don't collide.
3. Read [AGENTS.md](../AGENTS.md) and [CONTRIBUTING.md](../CONTRIBUTING.md) before writing code, and keep PRs small and single-purpose.
