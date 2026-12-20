# OpenBFME Roadmap

This file sets the **current active priorities** for OpenBFME. Standing engineering rules and acceptance gates live in [docs/PLAN.md](PLAN.md); contributor and coding-agent onboarding lives in [AGENTS.md](../AGENTS.md) and [CONTRIBUTING.md](../CONTRIBUTING.md); open evidence gaps live in [docs/STOPS.md](STOPS.md).

> Looking for the original 2026-10-10 (`v0.3.0-preview.1`) milestone ledger and early lane history? It is archived at [docs/history/ROADMAP-2026-10.md](history/ROADMAP-2026-10.md).

## Direction: Original vs. Enhanced

OpenBFME builds toward **two distinct modes** on one shared C++17 + Godot 4.7 engine:

- **Original** *(default)* — A rock-solid, retail-faithful recreation of **RotWK 2.01** and **BFME2 1.06** with full retail `-mod` parity and long-term retail replay/cross-play fidelity.
- **Enhanced** *(opt-in)* — **The absolute best modern BFME / RotWK experience modern hardware and software can deliver.** Enhanced players only play and replay with other Enhanced players (never mixed with Original), freeing Enhanced mode to push past retail limits in both **performance** (multi-core/GPU simulation, massive battles, pushing frame rates toward ultra-high desktop ceilings up to 1000 FPS) and **better game logic** (smarter pathing, tighter unit responsiveness, stronger AI, mechanics fixes), while supporting compatible mods where feasible.
- **Client-side graphics & rendering** stay strictly decoupled from simulation, so **most modern visual and FPS upgrades** (high-FPS instancing/GPU skinning, modern shaders/lighting/weather, upscaling, and future raytracing/GI) can be enjoyed in **Original** mode too without disturbing retail parity.

*(In the current codebase, the simulation profile enum is still named `SimulationProfile::Faithful` / `SimulationProfile::Uber` with `OpenBFMEUberPerformance` in `Options.ini`, the visual look toggle is `OpenBFMELook`, and in `ProfileIdentity` `"profile enhanced"` currently identifies `Faithful` (Original) while `"profile uber"` identifies `Uber` (Enhanced); a dedicated code PR will unify the code/UI naming without breaking live compatibility.)*

## Current priorities

OpenBFME already runs skirmish across all 7 factions, LAN and online multiplayer, War of the Ring (RotWK 2.01), campaigns, Create-a-Hero, native saves/replays, and early `-mod` loading on Windows, Linux, and macOS (Apple Silicon).

### 1. Ultra-high-FPS rendering, match feel & modern graphics *(benefits Original & Enhanced)*

- **Smoothness and responsiveness:** keep eliminating camera/input stuttering, animation/facing bugs, and lockstep latency under real network conditions.
- **Push modern FPS ceilings (144–1000 FPS):** profile and eliminate CPU/GPU bottlenecks across W3D instancing, GPU-side animation/skinning, APT HUD redraws, shaders, culling, and per-frame sweeps so standard matches fly on modern hardware while keeping the logic tick comfortably inside budget.
- **Modern graphics, upscaling & raytracing:** expand `Look: Enhanced` (AgX tone mapping, glow, weatherFX, modern shadows/lighting), integrate modern upscalers (FSR 3, DLSS, XeSS via GDExtension plugins alongside Godot 4.7's built-in bilinear / FSR 1 / FSR 2 on Forward+), and explore Godot/hardware raytracing and GI — kept strictly client-side so Original players can enable them too.

### 2. Original mode — retail parity, editions & mods

- **Systematic decomp-driven parity:** compare implemented C++ modules, methods, and INI `FieldParse` tables against [Open-BFME/BFME2-Rebuild](https://github.com/Open-BFME/BFME2-Rebuild) (BFME2 1.06) and verified RotWK 2.01 binary facts (`RW 0x...`) to map and close every remaining missing or stubbed behaviour.
- **Skirmish AI & combat fidelity:** replace remaining AI inferences (`S-413`, `S-415`, `S-417`), tighten horde formations/melee/pathing, and finish missing audio and visual details (shadows, decals, ambient effects).
- **Game editions (`BFME2 1.06` + `RotWK 2.01`):** finish per-system BFME2 edition variants behind `OPENBFME_EDITION=bfme2` ([docs/EDITIONS.md](EDITIONS.md)); BFME1 remains frozen in maintenance-only experimental mode (`S-5017`, [docs/BFME1.md](BFME1.md#scope--maintenance-freeze)).
- **Campaigns & War of the Ring:** complete RotWK campaign scripts/cinematics/hero carry-over, bring BFME2 Good & Evil campaigns online, polish RotWK online War of the Ring ([docs/WOTR-ONLINE.md](WOTR-ONLINE.md)), and plan BFME2 WotR differences ([docs/WOTR-EDITIONS.md](WOTR-EDITIONS.md)).
- **Retail `-mod` parity & user maps:** expand [docs/MODS.md](MODS.md) support against real mod corpora (Edain first), finish WorldBuilder user-map support (`S-5160`), and reimplement executable-patching mods (2.02, Age of the Ring) as explicit, pinned profile features.
- **Zero-desync multiplayer & retail replay/cross-play gates:** strengthen cross-OS determinism (Windows, Linux, macOS arm64), relay/rejoin/spectator stability, and work toward `.BfME2Replay` `MSG_LOGIC_CRC` parity once clean unpatched 2.01 provenance and retail LAN replays are available ([docs/PLAN.md](PLAN.md#oracles-and-gates)).

### 3. Enhanced mode — next-gen simulation & better game logic *(opt-in, Enhanced-only multiplayer)*

- **Parallel & GPU-offloaded simulation ([docs/UBER.md](UBER.md) phases U2–U5):** build on the landed Uber foundation (documented sections `U1`, `PATHPERF-4`, `UBER-2A`, `UBER-3P`, `PERF-HD`, `UBER-PATH`, `PERF-WS`, plus additional landed code lanes `UBER-2B`, `UBER-2C`, `UBER-3W`, `UBER-HASH`) with parallel snapshot queries, cell-budgeted parallel pathfinding, flow fields, SoA horde movement, conflict-free batch collisions, threaded per-player AI, tiled parallel module phases, and GPU culling/shroud for 10,000–40,000+ unit battles.
- **Better game logic (beyond retail constraints):** because Enhanced mode does not need retail replay/cross-play compatibility, introduce opt-in, deterministic improvements to pathfinding, unit responsiveness, formations, skirmish AI, and long-standing retail mechanics bugs — always strictly isolated behind the Enhanced simulation profile so Original hashes never drift.
- **Enhanced mod support:** keep compatible mods playable under Enhanced mode where they work cleanly with Enhanced rules.
- **Code/UI alignment:** unify the `SimulationProfile` enum, `Options.ini` keys, and Options UI around **Original** vs. **Enhanced** once wire/replay compatibility transitions are planned cleanly.

## Cross-cutting tracks

### Stop burn-down

Open evidence gaps and unverified guesses are tracked explicitly in [docs/STOPS.md](STOPS.md) and per-stop files in [docs/stops/](stops/README.md). An open stop is any row whose `Kind` is not `closed`; run `python3 tools/stops_count.py` to validate the register and print the current open count. Every PR that resolves a stop closes its row and removes the runtime stop line.

### Online multiplayer & Hot join

Online play runs on OpenBFME's self-hosted lobby, relay, and platform services ([docs/ONLINE.md](ONLINE.md)), supporting server browser, rejoin, spectating, accounts, friends, and statistics.

- **Hot join** (letting a new player join an already-running match, distinct from rejoining an original seat) is **not built** and requires an owner design decision before implementation (slot eligibility, starting state, host/ranked policy, and snapshot handoff; see the archived design notes in [docs/history/ROADMAP-2026-10.md](history/ROADMAP-2026-10.md)).

### Graphics options & future platforms

- **Options scope:** RotWK's Options screen and OpenBFME's own display/gameplay settings are documented in [docs/OPTIONS.md](OPTIONS.md); the rationale for intentionally deferred options (such as hotkey rebinding and colour-blind draw remaps) is archived in [docs/history/ROADMAP-2026-10.md](history/ROADMAP-2026-10.md).
- **Android:** roadmap-only for later (after desktop parity), building on the existing arm64 deterministic simulation build.

## How to pick work

1. Decide which track your change belongs to: **Client rendering/graphics** (benefits both), **Original mode** (retail parity), or **Enhanced mode** (next-gen sim/logic behind the Enhanced profile).
2. Browse [GitHub Issues](https://github.com/Open-BFME/openbfme-godot/issues) for open bugs, parity items, Enhanced features, and performance tasks — or inspect [docs/STOPS.md](STOPS.md), [docs/module-coverage.md](module-coverage.md), and [docs/UBER.md](UBER.md).
3. Comment on an issue (or open one) before starting large work so contributors don't collide.
4. Read [AGENTS.md](../AGENTS.md) and [CONTRIBUTING.md](../CONTRIBUTING.md) before writing code, and keep PRs small and single-purpose.
