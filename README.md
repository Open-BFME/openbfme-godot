<div align="center">

# OpenBFME

**The Battle for Middle-earth II: The Rise of the Witch-king 2.01, rebuilt in Godot.**

[![Latest alpha build](https://img.shields.io/github/v/release/Open-BFME/openbfme-godot?include_prereleases&label=alpha)](https://github.com/Open-BFME/openbfme-godot/releases)
[![Licence: GPL-3.0](https://img.shields.io/github/license/Open-BFME/openbfme-godot)](LICENSE)
[![Godot 4.7](https://img.shields.io/badge/Godot-4.7-478cbf?logo=godotengine&logoColor=white)](https://godotengine.org)
[![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20macOS%20arm64-555)](#play-it)

<a href="https://github.com/Open-BFME/openbfme-godot/releases"><img alt="Download the alpha build (Windows / Linux / macOS)" src="https://img.shields.io/badge/Download-the%20alpha%20build%20for%20Windows%20%2F%20Linux%20%2F%20macOS-2ea44f?style=for-the-badge&logo=github"></a>

<sub>The newest alpha build is at the top of the releases page: one file per system — <code>openbfme-…-windows-x64.zip</code>, <code>openbfme-…-linux-x64.tar.gz</code>, or <code>openbfme-…-macos-arm64.zip</code> — with the game and the launcher in it.</sub>

[Play it](#play-it) · [Status](#status) · [Where it's going](#where-its-going) · [Build from source](#build-from-source) · [Contribute](CONTRIBUTING.md) · [Player guide](docs/PLAYING.md) · [Roadmap](docs/ROADMAP.md)

</div>

## What it is

OpenBFME is built with AI assistance and is still being optimized. The Rise
of the Witch-king has not been decompiled yet, so many features are reverse
engineered from the game, and some use a stand-in until OpenBFME's RotWK
decompilation project is complete.

OpenBFME is a faithful, fan-made recreation of **The Rise of the Witch-king
2.01** that runs on the original game files from your own install. This
repository contains no game assets: you bring your own copy of the game, or
let the launcher download it (see [Play it](#play-it)).

The game logic is C++ in a GDExtension (`engine/`). It is translated from
EA's Command & Conquer Generals: Zero Hour source and the BFME decompiles,
and checked against the RotWK program itself, keeping the original SAGE class
and file names. Godot 4.7 (`godot/`) does the drawing, sound, input and
windows. The previous codebase lives on in this repository's history (tag `legacy-final`).

```mermaid
flowchart LR
    A["Your RotWK 2.01 +<br/>BFME2 1.06 install"] -->|read only| B["OpenBFME engine<br/>(C++ GDExtension:<br/>the game's rules)"]
    B --> C["Godot 4.7<br/>(graphics, sound,<br/>input, windows)"]
    L["OpenBFME Launcher"] -->|installs, checks, starts| C
```

OpenBFME is unofficial. It is not made or endorsed by EA.

## Play it

> **Alpha builds.** These are early alpha builds for testers. Expect missing
> features and rough edges; see [Status](#status) and the known issues in the
> [player guide](docs/PLAYING.md#known-issues). Releases have plain numbers:
> Alpha 0.4.5, then 0.4.6 and so on, and the middle number goes up (0.5.0) when
> a big new feature lands. Your launcher updates to each one by itself.

Having trouble? See the [troubleshooting guide](docs/TROUBLESHOOTING.md)
for game folders, updates, crashes, logs and online errors on Windows,
Linux and macOS.

**You need** **The Rise of the Witch-king 2.01** and **The Battle for
Middle-earth II 1.06**, in any language, and x86-64 Windows 10/11 (Vulkan or
Direct3D 12), x86-64 Linux (GLIBC 2.28+, Vulkan), or **macOS 13+ on Apple
Silicon** (arm64, Metal — no Intel/Rosetta build).

1. **Download OpenBFME** from
   [GitHub Releases](https://github.com/Open-BFME/openbfme-godot/releases):
   `openbfme-<version>-windows-x64.zip`,
   `openbfme-<version>-linux-x64.tar.gz`, or
   `openbfme-<version>-macos-arm64.zip`. It is one file with the game and the
   launcher in it. Unpack it into a folder you can write to.
2. **Start the game or the launcher**: `OpenBFME.exe` or
   `OpenBFMELauncher.exe` (Linux: `./OpenBFME.x86_64` or
   `./OpenBFMELauncher.x86_64`; macOS: keep `OpenBFME.app` and
   `OpenBFME Launcher.app` together and open either in Finder). On Windows and
   Linux, whichever one you start keeps OpenBFME up to date: a newer build is
   downloaded in the background, checked against the signed release, and used
   from your next start. On Windows, SmartScreen may say *Windows protected
   your PC* because the files are not code-signed yet: choose *More info*,
   then *Run anyway*. On macOS, the apps are ad-hoc signed; see
   [docs/PLAYING.md](docs/PLAYING.md#installing) for first-open steps.
3. **Play.** On the first start the game looks for your RotWK and BFME2
   folders (the registry entries the original installers write, and on Linux
   also Wine, Proton, Lutris, Heroic and Bottles prefixes). Confirm them or
   choose them with *Browse...*. It checks every game file once (this can
   take a minute) and remembers the folders.

**No games installed?** The launcher shows *Download the games*: files from the
All In One BFME Launcher service (BFME Foundation, Patch 2.22 team), about
8.6 GB, every file checked.

**Logs.** Every run writes a session log, with your user name and home folder
removed:

| | Log folder |
|---|---|
| Windows | `%APPDATA%\Godot\app_userdata\OpenBFME\logs\` |
| Linux | `~/.local/share/godot/app_userdata/OpenBFME/logs/` |
| macOS | `~/Library/Application Support/Godot/app_userdata/OpenBFME/logs/` |

You never have to find it by hand: click **Logs** next to the version number
in the menus, or **Open log folder** in any error or crash message. After a
crash, the next start tells you which log to send.

**Free camera.** The launcher's *Free camera* setting (Settings > General) lets
the camera zoom out to the whole map. This is an OpenBFME option,
not part of the original game; in a game, Ctrl+Z switches it on and off. From
the command line it is `-- --free-camera`.

Everything else (updates, hotkeys, troubleshooting) is in the
**[player guide](docs/PLAYING.md)**.

## Status

What works today, in plain terms. "Partial" means you can use it but parts of
the original are still missing.

| Area | Status | Notes |
|---|---|---|
| Finding and checking your game files | ✅ Works | 2.01 / 1.06 installs in any language (the languages the All In One service lists are checked by MD5; others load with an in-game warning and a *Copy details* button so you can send them to us); the launcher's download picks the text and voice language |
| Skirmish, all 7 factions | ✅ Works | Men, Elves, Dwarves, Isengard, Mordor, Goblins and Angmar |
| Combat, hordes, heroes, spell book | ✅ Works | horde formations, cavalry charges, sieges, powers; details are still being matched to the original |
| Team colours | 🟡 Partial | units and buildings show their player's colour, with minor parity details still open |
| Building, economy, upgrades | ✅ Works | builders, walls, castles, resources, upgrades and experience |
| Computer opponent | 🟡 Partial | builds a base, trains armies and heroes, uses its spell book and most of its powers, attacks and finishes games, defends its base with troops and towers, and adds farms, lumber mills and a second base; still missing: its walls, its Ring hero tactic, raids on tech buildings and Create-a-Hero heroes (`S-413`, `S-415`, `S-417`, `S-893`) |
| In-game interface | ✅ Works | Palantir, command bar, RotWK's radar and pings, health bars and levels, control groups, camera bookmarks, hotkeys, right-click orders as in the original |
| Main menu, options and shadows | 🟡 Partial | real menus with the original layout, credits, directional object shadow maps (Medium/High/UltraHigh), blob/decal shadows, graphics detail presets, and OpenBFME's own settings inside Options ([docs/OPTIONS.md](docs/OPTIONS.md), [docs/OBJECT_SHADOWS.md](docs/OBJECT_SHADOWS.md)) |
| Sound and music | 🟡 Partial | voices, effects, music and the original stereo image; some sounds (damage sounds, scripted music, parts of the big-battle ambience) are missing |
| Movies | ✅ Works | the start-up logos and intro, and the campaign movies (no subtitles) |
| Campaign | 🟡 Partial | missions start from the menu with their movies and narration; missions and campaign progress can be saved and loaded, including the between-mission menu and auto-save; saves are OpenBFME's own format and heroes do not carry over between missions yet |
| LAN multiplayer | ✅ Works | cross-OS lockstep play, disconnect screen, every game recorded |
| Online multiplayer | 🟡 Partial | server browser, rejoin, spectating, Quick Match/tournaments, accounts, friends, and statistics through OpenBFME's self-hosted lobby and relay ([player guide](docs/PLAYING.md#online-play-test-feature)) |
| Replays | 🟡 Partial | every game is recorded, can be watched from *Load Replay* or opened directly via the launcher (`--replay` / drag-and-drop), with observer/caster overlays; native OpenBFME format rather than retail `.BfME2Replay` |
| Create-a-Hero | ✅ Works | the hero builder, colours and saving; heroes can be fielded in skirmish and LAN |
| Save / load | 🟡 Partial | skirmish and campaign missions save and load through the original Save / Load screens (OpenBFME's own save files, not the original game's) |
| War of the Ring | 🟡 Partial | RotWK 2.01 strategic map, real-time battles, saving/loading, and LAN/online War of the Ring ([docs/WOTR-ONLINE.md](docs/WOTR-ONLINE.md)); BFME2-edition WotR is planned ([docs/WOTR-EDITIONS.md](docs/WOTR-EDITIONS.md)) |
| Mods | 🟡 Partial | retail `-mod` folders and archives mount and load ([docs/MODS.md](docs/MODS.md)); full mod-corpus compatibility (Edain first) is in progress |

**Original first, Enhanced without limits.** OpenBFME's default **Original**
mode faithfully recreates the original game's rules — where evidence runs out
and the team has to make an educated guess, it is never hidden: it is recorded
as an *acceptance stop* in [docs/STOPS.md](docs/STOPS.md), reported at runtime
and pinned by a test (`python3 tools/stops_count.py` counts the open ones).
Alongside Original, our opt-in **Enhanced** mode (Enhanced-only multiplayer and
replays) pushes modern hardware, FPS, graphics, and improved game logic past
retail constraints — while client-side graphics and rendering upgrades stay
available to Original players too. Current priorities are in
[docs/ROADMAP.md](docs/ROADMAP.md).

**Latest version.** The newest build and its patch notes are on the
[releases page](https://github.com/Open-BFME/openbfme-godot/releases); the
history is in [docs/CHANGELOG.md](docs/CHANGELOG.md).

## Where it's going

1. Ultra-high-FPS rendering, match feel, modern graphics, upscaling, and raytracing exploration (benefiting both Original and Enhanced).
2. Systematic **Original** retail parity across RotWK 2.01 & BFME2 1.06 (campaigns, War of the Ring, AI, zero-desync online play, and full `-mod` support starting with Edain).
3. **Enhanced** mode pushing modern hardware and better game logic to the limit (parallel/GPU-offloaded simulation for massive battles, smarter pathing & AI, Enhanced-only multiplayer).

See [docs/ROADMAP.md](docs/ROADMAP.md) for current focus areas and how to pick up work.

### Game editions

The engine is growing two editions, each with its own rules: **The Battle
for Middle-earth II 1.06** and **The Rise of the Witch-king 2.01**. BFME2 is
the base: its rules come from the clean BFME2 1.06 program (`game.dat`), with
[Open-BFME/BFME2-Rebuild](https://github.com/Open-BFME/BFME2-Rebuild) (formerly
`Open-BFME-2`) as the reading aid. RotWK is BFME2 plus its changes. Today every
game still runs RotWK's rules; the BFME2 edition is being built behind a
developer switch (see [docs/EDITIONS.md](docs/EDITIONS.md)).
Mods will declare which edition they are for. BFME1 is currently frozen in
maintenance-only experimental mode (see
[docs/BFME1.md](docs/BFME1.md#scope--maintenance-freeze)).

## Build from source

You need Git, CMake (3.17 or newer), Ninja, Python 3, a C++17 compiler and
[Godot 4.7](https://godotengine.org/download). Clone with the `godot-cpp`
submodule (POSIX shell on Linux/macOS; run from your parent source folder):

```sh
git clone --recursive https://github.com/Open-BFME/openbfme-godot
cd openbfme-godot
```

**Linux** (GCC or Clang, from the repository root). For MP3 fixture generation,
put the reference LAME 3.100 and mpg123 on `PATH`; otherwise use the reference
fixtures and `-DOPENBFME_LAME=OFF` as described below:

```sh
cmake -S engine -B engine/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build engine/build --target openbfme openbfme_tests   # extension -> godot/bin/
export ROTWK_INSTALL=/path/to/RotWK BFME2_INSTALL=/path/to/BFME2
engine/build/openbfme_tests                                   # unit tests (retail tests skip without the two folders)
godot --path godot                                            # start the game
```

**Windows only** (Visual Studio C++ x64/x86 tools, CMake, Ninja, Python on
`PATH`, reference MP3 tools or fixtures). Run from the repository root in an
x64 Native Tools Command Prompt; install the LLVM 19+ AST-audit prerequisites
in [docs/WINDOWS.md](docs/WINDOWS.md) first:

```bat
build.bat
set "ROTWK_INSTALL=C:\Games\RotWK"
set "BFME2_INSTALL=C:\Games\BFME2"
set "GODOT=C:\path\to\Godot_v4.7.2-stable_win64_console.exe"
run_tests.bat
"%GODOT%" --path godot
```

`build.bat` writes the extension to `godot\bin` and the tests to
`engine\build`. `run_tests.bat` runs the unit tests, simulation AST audit,
headless smoke test and windowed shader test. With the default required AST
check, it exits 0 when all pass, 77 for a smoke/shader prerequisite skip,
and 1 for a failure. Overriding `SIM_AUDIT_ARGS=--ast=skip` only warns and
continues, so a final 0 with that override is not proof of an AST pass. Windows builds
can also be cross-compiled from Linux with `tools/release/build_windows.sh`;
see [docs/WINDOWS.md](docs/WINDOWS.md).

**macOS (Apple Silicon / arm64):** see [docs/MACOS.md](docs/MACOS.md) for Xcode
Command Line Tools, CMake/Ninja build, and `.app` packaging instructions.
Packaging and releases are described in [docs/RELEASE.md](docs/RELEASE.md).

MP3 decoder tests use the reference-machine fixtures (LAME 3.100, matching
`engine/tests/data/audio/mp3_golden.tsv`). Test-enabled configuration first checks
`<build>/audio_fixtures` (or `OPENBFME_AUDIO_FIXTURES`). Valid reference streams
need no encoder/decoder tools or extra flag, even if an incompatible LAME is on
PATH. Otherwise generation requires LAME **3.100** and mpg123; other LAME versions
are rejected explicitly. Missing fixtures/tools yield one configure warning,
never a configure/build error; exactly the five MP3 test cases fail at test time
with the reason and manual command. For standalone generation outside a CMake sandbox,
run `python3 tools/audio/gen_mp3_fixtures.py --out workspace/audio_fixtures` from
the repository root. See the [MP3 test README](engine/tests/data/audio/README.md)
for hash validation. `-DOPENBFME_BUILD_TESTS=OFF` removes the C++ test target and
all MP3 fixture/tool checks for release-only builds. `build.bat` and
`build.bat Release` build the extension, tests and test helpers without fixtures
or audio tools; executing the five MP3 cases still requires verified fixtures.

Instead of the environment variables, the install folders can live in
`user://install-paths.cfg` as `KEY=VALUE` lines (the game's first-run screen
writes this file). Mounting checks every archive's size and MD5 against
`engine/data/retail-archives/` and stops on any unknown or changed file. The
load order is documented in `engine/src/Common/RetailArchivePolicy.h`.

## How it's made

OpenBFME ports systems directly from the RotWK 2.01 binary, the Open-BFME
decompilations, and EA's Zero Hour source, citing the exact address or file
each behaviour comes from. Every pull request is checked by automated CI
(Linux, Windows, and macOS builds + unit tests) and reviewed by
[Círdan](docs/CIRDAN.md) against [REVIEW.md](REVIEW.md) before maintainer
review. The standing rules are in [docs/PLAN.md](docs/PLAN.md) and
[AGENTS.md](AGENTS.md).

## Devlogs

Video devlogs on the [OpenBFME YouTube channel](https://www.youtube.com/@OpenBFMEGodot):

- [Devblog #1](https://www.youtube.com/watch?v=dPUWMVaxbSM)
- [Devblog #2](https://www.youtube.com/watch?v=tynar_O2_ps)
- [Devlog #3: You Asked, We Fixed](https://www.youtube.com/watch?v=15T9RJKba9g)

## Feedback, bug reports, and contributing

- **Bugs:** open an issue on
  [GitHub](https://github.com/Open-BFME/openbfme-godot/issues), or post in
  the OpenBFME Discord's `#bug-reports` forum (join from the YouTube channel
  page).
- **Always attach the session log** of the run where it happened (see
  [Logs](#play-it)), and say which version you played (it is shown in the top
  right corner of the menus) and what you did. On Windows, send the log file,
  not a copy of the console window.
- **Contributing (humans and AI coding agents):** start with
  [AGENTS.md](AGENTS.md) and [CONTRIBUTING.md](CONTRIBUTING.md) — they cover
  architecture, edition rules, local checks, Círdan review, and how pull
  requests land (and that game files never go into the repository).

## Behaviour references

- RotWK 2.01 INI files: every number in the game.
- EA's Command & Conquer Generals: Zero Hour source (GPL-3): the SAGE
  engine that BFME was built on.
- [Open-BFME/BFME2-Rebuild](https://github.com/Open-BFME/BFME2-Rebuild) (active
  BFME2 1.06 byte-matching rebuild; replaces the archived
  [Open-BFME-2](https://github.com/Open-BFME/Open-BFME-2) repo) and
  [Open-BFME-1](https://github.com/Open-BFME/Open-BFME-1).

## Licence

GPL-3.0; see `LICENSE` and `NOTICE` (Zero Hour-derived parts and EA's terms).
