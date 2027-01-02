# OpenBFME — Contributor and Coding-Agent Handbook

OpenBFME is a C++17 + Godot 4.7 rebuild of **The Battle for Middle-earth II: The Rise of the Witch-king 2.01** (and growing **BFME2 1.06** support) that loads the player's own game files at runtime, supporting both a retail-faithful **Original** mode and an opt-in **Enhanced** mode that pushes modern hardware, graphics, and game logic beyond retail limits. This file is the single canonical guide for human contributors and AI coding agents (Claude Code, Codex, Antigravity, Cursor, OpenCode, Copilot).

Read `CONTRIBUTING.md` for the PR process, `REVIEW.md` for the exact rules enforced on every PR, and `docs/PLAN.md` for deep engineering specs and acceptance gates.

## Before you start

1. **Check open issues and PRs first.** For anything larger than a small bug fix, comment on an existing issue or open one before writing code so two people (or agents) do not build the same change in parallel.
2. **Keep every PR focused on one change.** Small, single-purpose PRs review fast and pass automated checks cleanly.
3. **Never commit game files or personal data.** Nothing from EA's installs or archives (original, extracted, or converted), and no local machine paths, e-mail addresses, or personal install logs.

## Original vs. Enhanced modes

OpenBFME has **two simulation modes** plus a **client-only rendering layer** that benefits both:

| Track | Scope & multiplayer | Rules & engineering bar |
|---|---|---|
| **Original** *(default)* | Retail-faithful 5 Hz simulation (`RotWK 2.01` / `BFME2 1.06`), retail `-mod` parity, long-term retail replay/cross-play target. | Port retail behaviour from `game.dat` / decomp / Zero Hour (`REVIEW.md` rule 5). Never invent gameplay rules or disturb Original golden hash pins. |
| **Enhanced** *(opt-in)* | OpenBFME's flagship modern experience: multi-core & GPU-offloaded simulation, ultra-high FPS ceilings, massive battles, and **better game logic** (smarter pathing, unit responsiveness, AI, mechanics fixes). Compatible **only** with other Enhanced peers/replays — never mixed with Original. | Explicitly gated behind the Enhanced simulation profile (zero drift on Original hashes). Still strictly cross-OS and thread-count deterministic among Enhanced peers (`REVIEW.md` rule 4), documented as an intentional Enhanced divergence, and verified by exact tests. Mods are supported where compatible. |
| **Client rendering & visuals** | `GodotDevice/` and `godot/`: high-FPS instancing/GPU skinning, native Forward+ PBR (`W3DShaderKey::EnhancedPbr`, `EnhancedMaterialSynth`), live-swapped Enhanced shaders (`*_enhanced.gdshader`, `enhanced_grass.gdshader`, `enhanced_rock.gdshader`), `GodotEnhancedGraphics`, `GodotEnhancedCompositor`, modern lighting/weather, upscaling (built-in bilinear/FSR 1/FSR 2; planned FSR 3/DLSS/XeSS), and future raytracing/GI. | Strictly presentation-only — must never mutate simulation state or consume simulation RNG. Because of that boundary, **FPS upgrades work in Original mode too**. Keep Original shaders (`terrain.gdshader`, `road.gdshader`, `water_standing.gdshader`) untouched for Enhanced-only visual changes; Enhanced visuals live in the live-swapped Enhanced shaders and `godot/scripts/enhanced_graphics.gd`. Any `.gdshader` / `.gdshaderinc` edit must stay within Intel Arc DG2's 29-varying limit (`python3 tools/check_shader_varyings.py`). |

> **Current code names during transition:** The simulation profile enum in [`engine/src/Common/SimulationProfile.h`](engine/src/Common/SimulationProfile.h) currently names these `SimulationProfile::Faithful` (Original) and `SimulationProfile::Uber` (the parallel-simulation foundation of Enhanced, see `docs/UBER.md`). Players choose one setting, Options > Mode (`OpenBFMEMode` = `original` / `enhanced` in `Options.ini`), which also decides the picture. **Watch out for the legacy wire-identity trap:** in [`engine/src/GameNetwork/ProfileIdentity.h`](engine/src/GameNetwork/ProfileIdentity.h), `"profile enhanced"` currently identifies `Faithful` (**Original**), whereas `"profile uber"` identifies `Uber` (**Enhanced**) until renamed. State which mode(s) your PR affects (`Original + Enhanced`, `Original only`, `Enhanced only`, or `Presentation / client only`) in your commit and PR description.

## Game editions

OpenBFME is growing two editions of the game, each with its own rules:

- **BFME2 1.06**: the base. Its rules come from the clean BFME2 1.06 `game.dat` (md5 `34391b253b0ee12d6cec1178f46d3bf9`); the [Open-BFME/BFME2-Rebuild](https://github.com/Open-BFME/BFME2-Rebuild) decompilation (and its archived predecessor `Open-BFME/Open-BFME-2`) is the reading aid, not the authority.
- **RotWK 2.01**: BFME2 plus its differences. Its rules come from the RotWK 2.01 `game.dat` (cited as `RW 0x...`).

The mounted game data decides the active `GameEdition` (`GameLogic::edition()` in simulation, `ShellEnvironment::edition` in menus/shell; pass `OPENBFME_EDITION=bfme2` to run BFME2 1.06 — see `docs/EDITIONS.md`). Most subsystems already run BFME2 1.06's own rules through per-system `*EditionRules.h` tables: INI/templates, audio, linear campaigns & carryover, economy/production, War of the Ring / LivingWorld, castles/structures, script engine, combat/weapons, APT/UI/shell, networking, engine core, and special power/upgrade/body/die/create/damage/emotion/aura modules. Check `docs/EDITIONS.md` before auditing a subsystem — the main BFME2 divergence groups still open are **Skirmish AI**, **hordes**, the remaining **`objects / modules`** families, and the named follow-up stops listed there. BFME1 is frozen in maintenance-only experimental mode (RotWK's rules on BFME1 data, stop `S-5017`; see `docs/BFME1.md#scope--maintenance-freeze`).

### Rules for every change

1. **State the editions.** Every simulation change says in its commit, pull request, and report which editions it affects (`RotWK only`, `both`, `BFME2 only`).
2. **Cite both sources where the games differ.** A function whose behaviour differs between the editions cites the RotWK address (`RW 0x...`) and the BFME2 one (`BFME2 0x...`, or the decomp's file / `Rva` row). `tools/re/rw2decomp.py` and `tools/re/pair_diff.py` find the pair; `tools/re/edition_census.py` lists which functions differ.
3. **Never fall back silently.** A rule that one edition has and the other lacks is a named error, an `unverified` report line, or a registered stop (`docs/STOPS.md`), never the other edition's rule used quietly. Do not give a new virtual method or host hook a default implementation that silently returns RotWK's behaviour — make it pure virtual or pass `GameEdition` explicitly.
4. **Per-system variants, not scattered checks.** Edition differences live in the existing per-system `*EditionRules.h` table (see "Where new things go" below) reached through `GameLogic::edition()` or `ShellEnvironment::edition`, never in duplicate rule headers or per-function `if` checks on strings or install paths.
5. **Mods declare their edition.** A mod is loaded for the edition it names.
6. **Check every edition.** A change to a shared parser, data table, or startup path is checked against BFME1, BFME2, and RotWK data; a field another edition uses is handled or reported, never rejected by accident. Every new edition rule test covers all three lanes (`BFME2_106`, `RotWK201`, and `BFME1` data keeping `RotWK201` rules under `S-5017`) and fails if BFME2 falls back to RotWK's answer.

## Architecture at a glance

```text
engine/src/
  Common/          Shared types, BIG/INI/W3D parsers, archive policy, edition/mod mount
  GameLogic/       Deterministic 5 Hz simulation (objects, modules, AI, pathfinding, SimMath.h)
  GameClient/      Client-side presentation logic (drawables, FX, APT, audio, HUD logic)
  GameNetwork/     Lockstep networking, packet router, replays, LAN/online protocol
  GodotDevice/     Godot 4.7 GDExtension bridge, W3D rendering, render interpolation, input
  Libraries/       Supporting C++ libraries
  Main/            GDExtension entry point
engine/tests/      doctest C++ unit tests (retail tests skip cleanly without game installs)
godot/             Godot 4.7 project, shaders, scenes, thin UI glue scripts
launcher/          OpenBFME Launcher (updates, game-file download/verification, online social)
services/          Self-hosted services (cirdan/ PR reviewer, online/ lobby/relay/platform)
tools/             Pre-commit gate, CI/release audits, RE helpers, test drivers
docs/              Engineering specs, edition docs, stop register, living roadmap
workspace/         Gitignored local folder for retail installs, fixtures, and decomp clones
```

Key boundaries:

- **Simulation stays Godot-free.** Engine code with no Godot dependency belongs in `openbfme_core` (`Common/`, `GameLogic/`, `GameClient/`, `GameNetwork/`), where it is fast to unit-test without Godot.
- **Render never drives simulation.** `GodotDevice/` renders and interpolates at arbitrary frame rates; it must never mutate authoritative simulation state or consume simulation RNG.
- **Keep `godot/scripts/game.gd` thin.** Do not add game rules or large new UI features into `game.gd`; put simulation in C++ and new GDScript UI helpers in dedicated scripts under `godot/scripts/`.
- **Keep original SAGE names.** Match Zero Hour / BFME class and file names wherever the original engine has them.

## Sources of truth (priority order)

For **Original** mode (and any shared behaviour), port original behaviour; do not invent new rules. Intentional **Enhanced-only** gameplay improvements and parallel-simulation changes must be strictly gated behind the Enhanced simulation profile so Original behaviour and hashes never move, and must document the intentional divergence (`// enhanced-only: <reason>` or an `Enhanced-only: <reason>` note in the commit/PR).

1. Target edition's clean `game.dat` (`RW 0x...` for RotWK 2.01; `BFME2 0x...` for BFME2 1.06).
2. [Open-BFME/BFME2-Rebuild](https://github.com/Open-BFME/BFME2-Rebuild) matching C++ (BFME2 1.06; supersedes the archived `Open-BFME/Open-BFME-2` repo).
3. [Open-BFME/Open-BFME-1](https://github.com/Open-BFME/Open-BFME-1) matching C++ (BFME1).
4. EA's *Command & Conquer Generals: Zero Hour* GPL-3 source (SAGE base engine).

A lower source never overrides an established BFME/RotWK difference. In comments on ported gameplay code, keep **target facts**, **donor facts**, and **inference** clearly separated.

## Non-negotiable engineering invariants

- **Cross-platform determinism (`REVIEW.md` rule 4):** Simulation logic runs in lockstep across Linux, Windows, and macOS (x86-64 and arm64). Route simulation floating-point arithmetic, math functions, and float-to-integer conversions through `engine/src/GameLogic/SimMath.h`. Never depend on wall clocks, render state, pointer addresses, or unordered container iteration order. Work moved onto a job pool must match the serial result bit-for-bit, verified by a test.
- **No silent fallbacks (`REVIEW.md` rule 2):** A missing file, unknown archive, failed parse, or unverified rule must produce a named error, an `unverified` line, or a registered acceptance stop (`docs/STOPS.md`), never a quiet default.
- **Mod compatibility from day one (`docs/PLAN.md` rule 6):** Never hard-code retail template names, counts, or faction lists in engine code (retail facts belong in tests and golden data). Keep registries complete and parser acceptance/rejection faithful to retail.
- **Exact test assertions (`REVIEW.md` rule 6):** Assert exact values (`CHECK(count == 3);`), not loose bounds (`CHECK(count > 0);` or `doctest::Approx`). If a bound is genuinely warranted, justify it with `// tolerance: <reason>` (GDScript `# tolerance: <reason>`) on the same line or the line above.
- **Golden hash pins (`REVIEW.md` rule 3):** Any commit adding lines to `engine/tests/data/**/*.hashes` must include the gameplay change that explains it and an added `// pin: <reason>` line in a staged C++ test under `engine/tests/`.

## Where new things go

To prevent merge conflicts across parallel PRs, never append to legacy shared lists — add a dedicated file instead:

| You add | Where it goes |
|---|---|
| A C++ unit test | `engine/tests/test_<name>.cpp` (auto-discovered by CMake) |
| Engine sources or a module class | `engine/cmake/features/<Name>.cmake` (see `engine/cmake/Features.cmake`) |
| A BFME2 vs. RotWK rule difference | The subsystem's existing `*EditionRules.h` table (`Common/IniEditionRules.h`, `Common/Audio/AudioEditionRules.h`, `GameClient/CampaignEditionRules.h`, `GameClient/GUI/AptEditionRules.h`, `GameLogic/CampaignCarryoverEditionRules.h`, `GameLogic/Combat/CombatEditionRules.h`, `GameLogic/CoreEditionRules.h`, `GameLogic/EconomyEditionRules.h`, `GameLogic/LivingWorld/LivingWorldEditionRules.h`, `GameLogic/Module/ModuleEditionRules.h`, `GameLogic/ScriptEngine/ScriptEngineEditionRules.h`, `GameLogic/SkirmishAI/SkirmishAIEditionRules.h`, `GameLogic/StructureEditionRules.h`, `GameNetwork/NetworkEditionRules.h`) + `docs/EDITIONS.md` |
| An Enhanced-only shader or visual pass | `godot/shaders/*_enhanced.gdshader`, `godot/scripts/enhanced_graphics.gd`, `GodotEnhancedGraphics` / `GodotEnhancedCompositor`, or `W3DShaderKey::EnhancedPbr` (leave Original shaders untouched) |
| A ported module's status | Its own row in `engine/tests/data/module_status.tsv` |
| An acceptance stop | `docs/stops/S-<number>.md` (see `docs/stops/README.md`) |
| A save-audit closed-set reason | `tools/save/closed_sets.d/<Name>.json` |
| A non-simulation source exemption | `tools/sim/sim_policy.d/<Name>.json` |
| What a module saves | A comment above its `xfer` method (do not add rows to `docs/SAVES.md`) |

## Build, test, and pre-PR checks

### Linux (GCC or Clang)

```sh
cmake -S engine -B engine/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build engine/build --target openbfme openbfme_tests
engine/build/openbfme_tests                         # retail tests skip cleanly if installs unset
```

### Windows (x64 Native Tools Command Prompt)

```bat
build.bat
run_tests.bat
```

### macOS (Apple Silicon / arm64)

See `docs/MACOS.md` for prerequisites, CMake configuration, and packaging.

### Retail tests vs public CI

Set `ROTWK_INSTALL` and `BFME2_INSTALL` to run retail-data tests and the Godot smoke test (`godot --headless --path godot --script res://tests/smoke_test.gd`). Public GitHub Actions CI has **no game files** (`REVIEW.md` rule 7): retail tests print `SKIP` there and count as green. Always state explicitly in your PR which retail tests or in-game checks you actually ran locally.

### Mandatory local checks before committing and pushing

Stage explicit file paths (`git add <paths>`), then run the pre-commit and tree audits on your staged blobs:

```sh
python3 tools/precommit.py                          # commit gate on staged blobs (install as .git/hooks/pre-commit)
python3 tools/release/pr_audit.py --tree $(git write-tree)
```

After committing (before pushing), run Círdan's deterministic checks against `origin/main` (it diffs committed `HEAD`, not unstaged or uncommitted staged edits):

```sh
python3 services/cirdan/cirdan.py review --no-llm --repo . --base origin/main --head HEAD
```

If you modified any `.gdshader` or `.gdshaderinc` file, run `python3 tools/check_shader_varyings.py` (enforces Intel Arc DG2's 29-varying limit). If you added or closed a stop, also run `python3 tools/stops_count.py`. For Python tooling changes, run `python3 -m pytest -n 6 -q tools` (with `tools/requirements-test.txt` installed).

## Passing Círdan and CI on the first try

Every PR is reviewed automatically by **Círdan** (`docs/CIRDAN.md`) against `REVIEW.md` rules 1–6 and 8 (rule 7 is checked via the PR template and maintainer review) and built by `.github/workflows/pr.yml`:

- **Círdan gates CI.** Círdan's own check run (`Cirdan review`) stays `neutral` and never approves PRs, while `.github/workflows/pr.yml`'s `Cirdan review gate` job runs beside the builds and fails the aggregate **CI** check if Círdan reports `FAIL`. Address every real finding; if you hit a false positive, reply with a concrete technical reason and ask a maintainer to override or re-run `/cirdan review`.
- **State editions, sources, and proof in the PR.** Fill out `.github/pull_request_template.md` completely: affected editions, source citations for gameplay code, failing-before-fix test name (or before/after screenshots attached to the PR — never committed — for purely visual changes), and honest retail test status.
- **Scope-filtered CI.** Docs-only PRs skip heavy C++ builds; engine PRs build and test on Linux, Windows (llvm-mingw cross + MSVC), and macOS arm64.

## Strict honesty rules for AI coding agents

- **Never invent citations.** Never guess or fabricate `RW 0x...` / `BFME2 0x...` addresses, symbol names, or binary offsets. Only cite addresses verified directly from the binary, decompilation, or existing verified docs in this repo.
- **Never misreport test coverage.** If a test skipped (e.g., missing retail files or fixtures) or was not executed locally, say so plainly — never claim it passed.
- **Never hide failures.** Do not silence failing tests with unjustified `// tolerance:`, `SKIP`, weakened assertions, or silent fallback defaults.
- **Never leak private state.** Never commit local agent override files, `workspace/`, personal paths, credentials, tokens, or retail game bytes.

## Key references

- `CONTRIBUTING.md` — full PR workflow, fork policy, AI-assisted PR guidelines, and CI breakdown
- `REVIEW.md` — exact rules 1–8 enforced by Círdan and human reviewers
- `docs/PLAN.md` — standing engineering rules, numerics, Original/Enhanced profiles, and acceptance stops
- `docs/UBER.md` — parallel & GPU-offloaded simulation scaling plan (foundation of Enhanced mode)
- `docs/EDITIONS.md` — BFME2 1.06 vs RotWK 2.01 architecture and roadmap
- `docs/CIRDAN.md` — how the automated Círdan reviewer works
- `docs/ROADMAP.md` — current project priorities and active focus areas
