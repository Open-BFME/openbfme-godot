# Uber performance mode (Enhanced simulation scaling)

> **Relationship to Original vs. Enhanced ([docs/ROADMAP.md](ROADMAP.md)):**
> Uber is the parallel & GPU-offloaded simulation scaling foundation of
> **Enhanced mode**. Today's Uber implementation targets the same game rules
> (aside from the queue/path changes documented below); broader Enhanced-mode
> game-logic improvements are planned follow-up work. In the current codebase,
> the profile enum and option key remain named `SimulationProfile::Faithful` /
> `SimulationProfile::Uber` and `OpenBFMEMode = enhanced`, and `ProfileIdentity`
> still serializes `Faithful` (Original) as `"profile enhanced"` and `Uber`
> (Enhanced) as `"profile uber"` until a dedicated code/UI alignment PR updates
> them.

The owner's bar (2026-10-11): **144 fps or more, sustained, with 10,000 to
40,000 units alive and fighting** (horde members count as units), the 1% low
also at or above 144 (a frame under 6.9 ms), no hitches, never a frame that
waits on a logic step. Reference machine: the owner's PC (RTX 4090, 24 CPU
threads, Windows). The Steam Deck's numbers are reported next to it.

This file is the design for getting there, the budget per system, the phases,
and the recorded measurements from UBER-1 / RENDERWAIT-1. The dated numbers below
are historical measurements, not a fresh benchmark of this checkout. Documented
phase sections delivered so far include `U1`, `PATHPERF-4`, `UBER-2A`,
`UBER-3P`, `PERF-HD`, `UBER-PATH`, and `PERF-WS` (the first piece of `U4`),
alongside additional landed code lanes (`UBER-2B`, `UBER-2C`, `UBER-3W`,
`UBER-HASH`); `U2–U3`, `U5`, and the remainder of `U4` remain planned work.

## What the mode is

Retail RotWK runs its logic frame on one thread. OpenBFME's default
(**Faithful**) simulation ports retail's. Retail replay compatibility is a goal,
not a supported input format here: the recorder reads OpenBFME replay versions
5, 6 and 7. The measurements below used about one core, not a fixed core limit.

**Uber** is a second simulation profile (`Common/SimulationProfile.h`), off by
default:

- **The switch:** Options → OpenBFME → Mode → "Enhanced"
  (`Options.ini OpenBFMEMode = enhanced`). Its help line says that games and
  replays only work with other Enhanced players, and it takes effect from the next
  game. The setting is locked while inside an online or LAN room; leave the
  room to change it.
- **Same rules, different computation.** Uber plays the same game: same INI
  data, modules and rules. But it may compute things differently from retail:
  a different order of independent work, snapshot semantics for queries, and
  per-thread scratch. That lets the work spread over every core and later the
  GPU.
- **Deterministic among Uber machines.** Every Uber peer computes bit-identical
  state whatever its core count, OS or compiler, with the same numeric facade
  rules as Faithful (no FMA, no CRT maths, no pointer or hash-order
  dependence). So Uber players can play each other in lockstep.
- **Never mixed.** The profile is in:
  - the game setup (`SkirmishGameInfo::simulationProfile`);
  - the LAN options and start;
  - the replay (current writer: format 7; readers accept 5, 6 and 7);
  - the profile identity (`profile uber`, compared at every lobby join and
    start and by replay playback);
  - the state hash.

  A mismatched running peer or replay is refused, never mixed into the game.
  Joining a room can first adopt that room's profile; the locked setting then
  reflects the room, rather than the previous preference.
- **Faithful's results don't move for Uber; some of its code paths did.**
  What is unchanged:
  - a Faithful game's state hash values (the PERF-1 per-frame vectors,
    `perf1: the big battle ... hash as the build before PERF-1 did`, the PERF-2
    matrix and the AI-vs-AI pins pass unchanged);
  - its profile identity text (`profile enhanced`, no new line).

  What did change:
  - the hash now goes through UBER-1's staging code: the sections are listed
    first, then fed in the same order into the same chain;
  - UBER-1 introduced replay format 5 (the setup's profile field); the writer
    now uses 7 (slot handicaps), and reads 5 / 6 / 7, not 4;
  - the LAN wire's GameInfo carries one more field.

  Uber has its own pin set (`test_uber1.cpp`, `tests/data/uber1/`).

What Uber may change, phase by phase, is listed under each phase below. Every
rule change is opt-in through the profile and leaves Faithful's results alone;
a shared code path (like the hash staging) is allowed only when the Faithful
pins prove its results unchanged.

## The benchmark (the Uber gate)

Linux / POSIX shell, from the project root, after building the C++ test target
into `engine/build` and setting `ROTWK_INSTALL` and `BFME2_INSTALL` to the game
folders (without both, this benchmark skips):

```sh
./engine/build/openbfme_tests -tc="uber bench*" --no-skip
```

Windows: use `engine\build\openbfme_tests.exe` from a command prompt with the
same environment and arguments. The implementation is `engine/tests/test_uber1_bench.cpp`:

- the setup: 8 players on map mp fall back 8p, players 1-4 Men against 5-8
  Mordor, as human slots, so no computer player acts;
- the armies: rows of fighter, tower shield guard and archer hordes facing
  each other across the middle of the map, made until there are at least N
  living troops (N = 10k / 20k / 40k). Troops are counted by
  `GameClient/FrameCensus.h`: living INFANTRY, CAVALRY or MONSTER objects, so
  every horde member counts and the horde controllers don't;
- the battle: two settling frames, then every horde attacks the enemy horde
  facing it. 50 warm-up frames (10 game seconds) let the armies march into
  contact; then the measured frames are the battle itself.

Environment variables: `OPENBFME_UBER_UNITS`, `OPENBFME_BENCH_FRAMES`,
`OPENBFME_UBER_WARMUP`, `OPENBFME_UBER_PROFILE` (faithful / uber / both) and
`OPENBFME_LOGIC_THREADS`. Defaults: unit counts `10000,20000,40000`, 50 measured
frames, 50 warm-up frames, both profiles; the thread override sizes the logic pool.

Reported per battle:

- the living troops: made, at the start of the window, the sustained mean over
  the window, the minimum and the end;
- **the tick**: logic plus the state hash, which every recorded game (every
  skirmish and LAN game) computes after each frame. Its mean, p99 and max, and
  the ticks over the 200 ms of the 5 fps logic clock;
- the logic frame's wall time and each of its six phases;
- the state hash's time and its own job-pool dispatches, counted apart from
  the frame's (PERF-2's collision jobs);
- the cores used (process CPU / wall, unavailable in this benchmark on Windows)
  and the hash chain.

**The game gate** is the same battle in the real client: the logic on its
worker, replay recording with its per-frame hash, drawables, terrain, HUD:

Linux / POSIX shell, from the project root, with Godot 4.7.2, the matching built
GDExtension, a working graphical session, and both game-folder environment
variables above. Set `OpenBFMEMode = enhanced` (or `original`) in the options
file; `--options-file=F` can select a separate file.

```sh
godot --path godot -- --auto --map="maps/map mp fall back 8p/map mp fall back 8p.map" --ai=2 \
  --uber1=10000 --uber1-seconds=20 --vsync=off --perf
```

`scripts/uber1_player.gd` makes the armies through `GameWorld.create_object`
until `GameWorld.get_census()` counts the troops, then orders every horde to
attack the horde facing it through the player command path
(`GameWorld.order_attack`). It times the render frames for the window and
prints:
- the average fps, the 1% low (the fps of the 99th percentile frame) and the
  worst frame;
- the logic frames run per second (5 = the logic kept its clock);
- the living troops at the start and end of the window;
- whether the owner's 144 fps bar was met.

One count per run.

The instancer's own bench isolates N animated soldiers through the GPU-skinned
W3DInstancer. With the same Linux graphical prerequisites, from the project root:

```sh
godot --path godot res://scenes/w3d_viewer.tscn -- --bench=10000
```

## Where a frame goes today

### The lane machine

Every number below is from the lane machine (the "Deck" of the briefs).
Godot reports its GPU as "AMD Steam Machine (RADV NAVI33)"; it has 12
hardware threads and was idle apart from other lanes' light work (load average
0.5-1.2). The reference PC: see the end of this file.

### Logic: the tick (logic + hash), the battle after 10 game seconds of marching

| Troops made (sustained in the window) | Faithful tick | Uber tick | Logic | Hash, Faithful → Uber | Ticks over 200 ms, Faithful → Uber |
|---|---|---|---|---|---|
| 10,079 (9,393) | 209 ms (p99 258) | 192 ms (p99 244) | 173-179 ms | 35.9 → 13.2 ms | 20 → 11 of 30 |
| 20,069 (19,510) | 364 ms (p99 489) | 322 ms (p99 444) | 295-298 ms | 69.0 → 23.2 ms | 30 → 30 of 30 |
| 40,049 (39,512) | 647 ms (p99 850) | 561 ms (p99 769) | 514-520 ms | 132.3 → 41.5 ms | 20 → 20 of 20 |

Details:
- 30 measured frames (40k: 20), 12 logic threads.
- The 40k phases (Uber) were 17 / 111 / 176 / 81 / 104 / 32 ms. Phase 2 is
  the partition update and collisions; phases 3-5 are the module updates and
  the AI row.
- The Uber hash ran 2 dispatches per frame, with 5,016 / 9,267 / 11,870 of
  their chunks on worker threads.
- Cores used: 1.1 Faithful, 1.6-1.7 Uber. The 40k peak RSS is 1.5 GB.
- Right after the mass order (the first frames, before the warm-up) the
  logic's p99 is 420-1290 ms: the path burst (PATHPERF-1).

### The game gate (the real client, 1280x800, vsync off, 20 s window)

| Troops | Profile | Average fps | 1% low | Worst frame | Logic frames/s (5 = on clock) |
|---|---|---|---|---|---|
| 10,000 | Faithful | 5.5 | 3.1 | 321 ms | 3.1 |
| 10,000 | Uber | 6.1 | 3.5 | 297 ms | 3.3 |
| 40,000 | Uber | 1.6 | 0.9 | 1,174 ms | 1.1 |

So the owner's bar is missed by about 24x at 10k and 90x at 40k on this
machine.

`--perf` breaks the 10k Uber frame down:
- the main thread's CPU is 51 ms a frame: the HUD update 8.5, the drawable
  sync 6, the pose and upload 4, and the logic hand-over 27;
- the frame takes 164 ms.

So about 110 ms of every frame is spent waiting, most likely for the logic
worker to finish its frame (the LiveGame accessors wait for the worker), and
the logic itself runs below its clock (3.3 of 5 frames a second). At 40k the
main thread's CPU is 166 ms and the frame 642 ms.

**Finding (UBER-1): the render did wait on the logic.** RENDERWAIT-1's wait
log (below) named the one site: the spell ring's per-frame HUD query
(`spell_target_ring.gd` -> `get_spellbook_state` -> `InGameHud::enterContext`
-> `LiveGame::waitIdle`), 12.8 s of waits in the 20 s window. Since
RENDERWAIT-1 the per-frame render reads use the client window; see "The
render and the logic".

Where the logic frame goes (perf on the lane machine, one thread, Faithful, 20k
units, the first 12 frames after the order, share of the logic frame):

| System | Share | Notes |
|---|---|---|
| Pathfinding (`processPathfindQueue` -> `internalFindPath`) | 33% | the order's 2,400 horde paths and their members; occupancy checks (`occupantCost`, `isParked`) dominate the search |
| Module updates, AI side (`AIUpdateInterface`, state machines, attack states) | 19% | per unit, serial, reads and writes neighbours |
| Collisions (`processCollisions`: snapshot, pair search, `onCollide`) | 16% | the snapshot and pair search are already parallel (PERF-2); the pair application is serial |
| Taunt / alert scans (`EmotionTrackerUpdate::tauntScan` -> `getClosestObject`) | 12% | a partition query per idle unit every few frames |
| Target scans (`TargetFinder`), large group bonus, horde member passes | 14% | partition range queries |
| Shroud (`ShroudManager`) | 3% | per looker, per frame |
| Rest (partition update, scheduler, players) | 3% | |

Over the whole run the logic grows about linearly with the troops (13-18 µs per
troop per frame on the lane machine), plus the path burst after a mass order.
So 40k troops are 2.8x over the 200 ms tick, before any client work.

### The soldiers alone (lane machine GPU, 1280x800, instancer bench)

| Animated soldiers | Average | fps | CPU pose evaluation | Palette upload |
|---|---|---|---|---|
| 1,000 | 1.13 ms | 887 | 0.4 ms | 0.3 ms |
| 10,000 | 8.64 ms | 116 | 3.9 ms | 3.9 ms |
| 40,000 | 37.2 ms | 27 | 15.8 ms | 17.3 ms |

The bench runs on 4 pose worker threads. At 40k the CPU computes and uploads
every bone of every soldier every frame: 40k x 23 bones = 2.76 M palette
texels. That cost, not the GPU's triangles, is what sets the frame. A game adds
the drawables' snapshot sync (`DrawableManager`, parallel since PERF-2), terrain,
water, particles, shroud and the HUD.

### The render and the logic (state today)

SMOOTH-1 runs the logic on its own worker thread (`LiveGame` `logicThread`)
and the presentation interpolates behind a presentation delay. When a logic
frame is late, the presented time stops at the end of the last completed frame
(S-1140).

**RENDERWAIT-1: per-frame live reads use the client window.**

Accessors outside the window can still wait; one-off teardown and mission
starts deliberately drain the worker. The static per-frame test excludes these
one-off operations, not normal HUD reads.

- **The wait log.** Every wait of a non-worker thread on the logic worker is
  logged by site: each `LiveGame` accessor passes its caller's file and line,
  the device layer adds the GDScript caller (or the native offsets of an
  engine callback), and contended locks of the publication mutex are timed.
  `GameWorld.get_logic_wait_sites()`; `--perf` prints `GAME PERF WAIT` lines
  per 5 s window, the Uber battle `UBER1 wait site` lines.
- **The client window.** The render thread reads and commands the live logic
  only in its render frame's client window: from SceneTree `process_frame`
  until `LiveGame::advance` has queued the frame's logic frames (at the latest
  `frame_pre_draw`), and only while the worker is between frames (it starts
  no frame while the window is open). That covers the HUD's update and queued
  input, its movie presses, the audio, the effects' logic part, the tree
  events and the per-frame scripts. A render frame that finds the worker
  inside a frame skips that work; the worker holds after its frame (at most
  50 ms) for the next render frame's window. The accessors return at once in
  the window. Per-frame scripts consult `GameWorld.is_logic_held()` before a
  live read (the pytest `tools/perf3/test_renderwait1_per_frame.py` enforces
  it). The logic's frames run whole, in order, with the same commands; only
  their start times move (`test_renderwait1.cpp` pins the state hash against
  the single-threaded run).
- **Input keeps its frame (review r2).** Commands issued in a window while
  older frames are still queued wait as pending input and run in the first
  frame queued after them, exactly as when every accessor drained the worker
  first; in a driver game (recording, lockstep) the input is pumped only with
  the worker idle and no batch is acquired until then. The campaign's script
  presentation (`campaign_cine.gd`) reads published data (the followed
  object, the script requests) and defers its live reads and the requests'
  audio to a held frame.
- **What is not bounded.** While a window is open the worker cannot start a
  frame: the render thread is reading the live logic. The window lasts for
  the render thread's work before `advance` (25.6 ms at most in the 10k
  battle, 62.7 ms in a 4-player QA game with the scripted player); a window
  no advance ended is ended at the next render frame's start. Stop S-4280.
- **What it costs.** When the logic keeps its clock, nothing (the worker was
  idle anyway: 1.5 ms held per 5 s in the 4-player skirmish). When it falls
  behind, the HUD's live work runs once per logic frame instead of every
  render frame (stop S-4280), and the worker loses the wait for the next
  render frame plus the window: 41.5 ms per logic frame at 25 fps rendering
  in the 10k battle (less at higher render rates: 12 ms per frame of 250 ms in
  the 60 Hz doctest).

The 10k Uber battle in the real client on the Deck (1280x800, vsync off, 20 s
window):

| | Before (UBER-1's site) | After |
|---|---|---|
| Render-side waits on the worker | 78 waits, 12,832 ms | 0 (a few contended publication locks, 0.1-0.2 ms) |
| Average fps / 1% low / worst frame | 7.2 / 3.5 / 290 ms | 30.5 / 15.7 / 122 ms (run 1); 24.5 / 11.4 / 180 ms (run 2, other lanes busier) |
| Logic frames per second | 3.88 | 4.65 (run 1); 3.20 (run 2) |
| Back-to-back, both under other lanes' builds (load ~12) | 2.9 fps, logic 1.92/s | 13.6 fps, logic 1.99/s |

Per second of the window, render frames against logic frames (the worker's
frames take 180-370 ms; before and run 1):

| Second | Before: render frames, worst frame | After: render frames, worst frame | Logic frames (before / after) |
|---|---|---|---|
| 2 | 7, 273 ms | 30, 66 ms | 4 / 4 |
| 6 | 9, 203 ms | 30, 59 ms | 5 / 4 |
| 10 | 8, 215 ms | 31, 64 ms | 4 / 4 |
| 14 | 7, 226 ms | 31, 61 ms | 4 / 3 |
| 18 | 8, 221 ms | 32, 57 ms | 4 / 3 |

Before, every render frame lasted as long as a logic frame; after, the render
runs at its own rate (here the 10k soldiers' CPU work bounds it) while the
logic frames take 200-370 ms. Making the logic finish inside its tick is
Uber's other half.

**PERF-SNAP: the snapshot's records on the logic job pool.** The worker
builds the client's snapshot between frames (`LiveGame::publish`,
`LogicSnapshot::build`), a record per object; at 30,000 troops that was
31-34 ms per logic frame of serial reads, in no tick's count. The records
(and the lastMovedFrame pass) are filled on the logic job pool, 256 objects a
job, after the caches a first read fills are warmed on the worker (every
template's info; the bounding radii of the radar's wall and command centre
shapes): 9.9-10.2 ms per logic frame with 16 logic threads. Nothing in the
snapshot is hashed; `test_perf2_snapshot.cpp` pins every field of every
record against the single-threaded build.

**PERF-CLIENT: the client pool while the logic is behind.** Both job pools
default to every hardware thread, so a late worker's single-threaded passes
compete with the client's slices for the cores. After 3 worker frames in a
row over the logic frame's budget (200 ms), counted by the worker itself as
it completes them, the client pool keeps a quarter
of the hardware threads (at least 2); after 5 worker frames in a row under
150 ms it has every thread again, and it has every thread again while the
game is paused and whenever it ends, for the menu and the next load
(`GameClient/ClientPoolPolicy.h`,
`GameWorld::adaptClientPool`; `get_frame_timings` `client_pool_behind`).
Measured on an 8-core / 16-thread PC, 30,000 troops, Uber, 1600x900, vsync
off, 30 s, twice each: with the rule 2.53 and 2.50 logic frames a second
against 2.17 and 2.20 with the pool fixed at 16 (+14 to +17 %), for 31-34
render frames a second against 39-41; a client pool fixed at 4 gave 2.47
and 2.46 against 2.03 and 2.03 in an earlier pair of runs; the logic pool's
size (8, 12 or 16) makes no difference; the shrunk size on 8 or 4 hardware
threads (2) is the rule's, not measured. At 10,000 troops the logic keeps its
clock, the pool stays full and both runs are the same (5.0 logic frames a
second, 121-123 fps). `OPENBFME_CLIENT_THREADS` (an explicit size)
or `OPENBFME_CLIENT_POOL_FIXED` turns the rule off. Nothing of the simulation
changes.

## The budget at 40,000 units

**Logic.** On the reference PC the logic tick must finish in its 200 ms (5 fps
clock) with room to spare. The target is 100 ms of wall time on 24 threads,
which leaves room for a slower peer: lockstep runs at the slowest machine's
pace. The Deck's target is 200 ms at 20k.

The "today" column splits the measured 40k Uber logic (520 ms) by the 20k
profile's shares and adds the measured hash.

| System | Today, 40k Uber on the lane machine | Target at 40k on the reference PC (unvalidated) | How (phase) |
|---|---|---|---|
| Pathfinding | ~170 ms, bursts of seconds after a mass order | 15 ms | parallel A* with per-thread scratch (U2), flow fields for groups (U3) |
| Module updates, AI side (state machines, attack states) | ~100 ms | 35 ms | parallel read / serial commit per module class (U3), SoA horde members (U3) |
| Collisions | ~85 ms | 10 ms | parallel pair application by conflict-free batches (U3) |
| Taunt, target and range scans, horde member passes | ~135 ms | 15 ms | snapshot queries on the job pool with per-thread partition buffers (U2) |
| Shroud and visibility | ~15 ms | 3 ms | parallel per player (U2), compute shader for the client side (U4) |
| Serial glue (partition update, scheduler, destroy list, players) | ~15 ms | 18 ms (commits added) | |
| State hash | 42 ms measured (Faithful: 132 ms) | 4 ms | parallel sections (U1, done) |
| **Total** | **~562 ms (measured tick: 561 ms)** | **~100 ms** | |

**Render.** The frame has 6.9 ms on the reference PC, with the logic off this
thread and no waits on it. These are targets, not measurements.

| System | Target at 40k | How |
|---|---|---|
| Snapshot interpolation and drawable sync | 1.0 ms (parallel) | already parallel (PERF-2); SoA snapshot (U3) |
| Animation | 0.3 ms CPU | GPU pose evaluation: animation data in textures, bones computed in the vertex or compute shader from (clip, time, blend) per instance; only the per-instance state is uploaded, 40k x 32 bytes (U2) |
| Culling and LOD | 0.3 ms CPU | GPU frustum culling and LOD selection (compute, indirect draws), impostors at distance (U3) |
| GPU: skinned instances | 3.0 ms | LOD so that 40k visible soldiers stay under ~25 M triangles a frame (U3) |
| Particles | 0.5 ms | GPU particle simulation (compute), CPU only spawns (U3) |
| Decals, selection rings, health bars | 0.3 ms | one instanced batch each (U3) |
| Terrain, water, shroud | 1.0 ms | shroud texture from a compute pass (U4) |
| HUD, UI | 0.5 ms | |

**What stays on the CPU for determinism.** Everything the simulation reads:
- the positions and paths, the targets, the damage and the shroud the logic
  uses;
- anything that decides a game event.

GPUs differ in their float results and their scheduling, so the GPU only draws
and simulates what never reaches the logic: particles, the drawn animation,
culling, decals and the client shroud texture. A GPU flow field would have to
be integer-exact and verified across vendors before the logic could read it.
That's a research item, not a plan.

## How determinism is proven

- **Across thread counts:** `uber1: the Uber battle hashes as its pin vector
  in every frame with 1, 4 and 16 logic threads and in a repeated run`:
  - the battle: at least 3,000 living troops, 8 players, 40 frames, a hash
    after every frame;
  - each run is compared with the stored Uber pin vector
    `tests/data/uber1/battle3000_40.hashes`;
  - the hash's own dispatches are counted apart from the frame's, and with
    more than one thread its chunks ran on workers;
  - a Faithful hash dispatches once (lane PERF-HD: its words are recorded on
    the pool, the objects' and the other sections', and chained in order on
    the calling thread: the serial walk's value).

  Every phase adds its own battle and threads to this test.
- **Across machines, with every parallel simulation change (not only at U5):**
  a change lands only after its Uber pin vector matched on at least two
  machines with different CPUs, and (from U2 on) in a native Windows run of
  the suite. UBER-1's evidence:
  - the pin vector made on the reference PC (Ryzen 9 5900X, WSL, 24 threads) passes
    in the remote gate's suite on a CI host (Ryzen 7 5800H, 12 threads);
  - the bench's hash chains (Faithful and Uber, 10k and 20k, 30 frames) are
    equal on the lane machine (12 threads) and the reference PC (24 threads).

  Not yet covered: the gate cross-builds the Windows game but doesn't run its
  suite. A native Windows run of the Uber pin test is the first item of U2's
  checklist.

  U5 automates it (Deck, the reference PC Windows native and WSL, a Mac, 1 / 4 / 16 /
  24 threads) and adds LAN peers with different `--logic-threads`
  (`openbfme_peer --uber`), as PERF-2 did for Faithful.
- **Rules every Uber change follows:**
  - fixed partitioning (`JobSystem::parallelFor`: chunk k is always
    [k * grain, (k + 1) * grain));
  - results written to the slots of the items a chunk owns, combined in item
    order on the calling thread;
  - no logic RNG in a parallel body (U3 gives each object its own stream,
    derived from the seed, the frame and the object id);
  - no object creation or destruction in a parallel body (requests are queued
    and committed in order);
  - the numeric facade's floating-point environment checked per chunk, as
    PERF-2 does.
- **Faithful results unchanged:** the PERF-1 per-frame vectors (400-frame
  battle, 6000-frame 4-player skirmish), the PERF-2 matrix and the AI-vs-AI
  pins (see "What the mode is" for the code paths and formats that changed).

## Phases

### U1: the switch, the plumbing, the benchmark, the first speed-up (UBER-1, done)

- The option and the profile everywhere it must be:
  - setup and wire: `SkirmishGameSetup`, `GameInfo`, `NetPacket`;
  - LAN: `LANAPI` (the host's game runs its identity's profile; options or a
    start of another profile are refused) and `LANLobby`;
  - replay format 5 at U1 (now writer 7, readers 5 / 6 / 7) and `ProfileIdentity` (`profile uber`); a replay header
    whose identity and setup name different profiles is never written, never
    read, never played (UBER-1 review);
  - `GameLogic` (hashed only when Uber);
  - `GameWorld.set_simulation_profile`: `prepare_new_game` and
    `start_new_game` refuse a game of another profile;
  - `game.gd` applies the option before a lobby, a game or a replay;
  - the load screen line and `openbfme_peer --uber`.
- The benchmark and the game gate above.
- **The speed-up: the Uber state hash.** Every section of the state hash on
  its own on the logic job pool, the objects section one object per slot, then
  the section values chained in their fixed order. The hash is 2.7-3.2x faster
  at 10k-40k (132 → 42 ms at 40k), 8-13% of the tick. The
  only rule Uber changes so far is the hash function, so its simulation is
  otherwise the Faithful one.
- Why the hash first: pathfinding is the biggest hotspot, but parallel A* needs
  per-thread search scratch inside the pathfinder that PATHPERF-1 is reworking
  right now (the retail request queue), and a second lane in the same code
  would collide. The hash was the biggest change that is safe on its own: a
  pure function of the state, on every frame of every recorded game.

### PATHPERF-4: the path queue's limits (done)

Retail's path queue holds 511 units: a unit refused by a full queue waits for
a path that never comes until its next order. It also serves only
`MaxPathfindCellsPerFrame` cells a call, so a mass order is served over
seconds (150 hordes: 4.6 s, 300 single soldiers: 9.6 s, `pathperf1 bench`).

- **Uber rule change:** the two request rings hold 16,384 units
  (`Pathfinder::setUberLimits`), and during a burst the cell budget is 4 times
  retail's: a burst starts at 120 waiting requests (a mass order) and lasts
  until 40 or fewer wait. A sustained battle's repaths keep 60-90 waiting
  (10,000 troops) and never start one; an always-4x budget only spent its
  time on that steady trickle (logic 232 instead of 197 ms a frame at 10,000
  troops, one thread). The 150 hordes' order is served in 1.6 s, the 300
  soldiers' in 4.6 s (`PATHPERF1_PROFILE=uber`). The burst flag is in the
  Uber state hash; the Uber pin vector was regenerated.
- **Uber rule change:** the pathfinder's cell-info pool grows past its 60,000
  records up to 1,000,000 (`Pathfinder::setUberLimits`), instead of failing
  searches and reservations in a big battle. The Faithful pool keeps its
  60,000 and fails when full, as before: RotWK 2.01's own limit has not been
  read from the binary (BFME1 keeps 0x200 fixed slots plus an overflow list,
  Open-BFME-1 `PathfindCellInfoPoolReset.cpp`), so the growth is the profile's.

### UBER-2A: the "what is near me" queries (done)

The 10k Uber profile had the taunt scans (`tauntScan` -> `getClosestObject`)
at 10% of the logic frame, nearly all of it the exact x87 distance of every
partition entry the search visited, plus the combat range checks recomputing
the bounding radii (6%), the large group bonus scans (4%) and `TargetFinder`
(4%, most of it rebuilding its grid about a dozen times a frame).

- **Both profiles (the same answers):** `getClosestObject` skips the exact
  distance of a candidate the double-precision bound puts beyond the best
  distance so far (the range walk's pre-reject, now inlined), and keeps its
  heap storage between calls. The Faithful pins and the Faithful bench hash
  chain are unchanged. (The bounding radii are UBER-2B's cache.)
- **Uber rule changes:** the taunt scan, the dual weapon switch scan and
  `TargetFinder` walk only the layers of the players the seeker sees as
  enemies (`Team::enemyLayerMask`), the large group bonus only its owner's;
  `TargetFinder` builds its grid once a frame and appends the objects made
  later in the frame instead of rebuilding. What a player can notice: nothing
  (of two candidates at exactly the same distance another may win; an object
  whose owner changed this frame is found on its old layer until the next
  partition update).
- Result (`uber bench` 10k, Uber, 30 frames, back to back on a busy PC): logic
  wall about 173 -> 137 ms, phases 3 / 4 about 33 / 30 -> 23 / 19 ms; the
  taunt scan went from 10% to 1.5% of the logic frame. The Uber bench hash
  chain did not change either (no tie or owner change met in that battle).

### UBER-3P: the battle's path searches that cannot succeed (done)

In the 30,000-troop clash the path queue runs at its budget in every one of a
logic frame's six calls, and each call is mostly one search: a repath toward
a contact point in the press whose goal cannot be reached (an approximate
search: the goal is in another zone or not a valid movement position; or its
goal cell was rejected). Such a search ends with the path to its closest cell
(or none), but kept expanding up to the slack or `MaxCellsFindPathLimit`: the
calls averaged 23,000 cells against a budget of 4,000. Of 2,094 searches in
that battle, a failed search's closest cell was final after about 10 cells
and never replaced 250 cells later; 1,182 of the 1,644 unreachable searches
found no closest cell at all and gave no path, after 72% of all their cells.

- **Uber rule change:** `internalFindPath` ends an unreachable search once its
  answer has held for 256 cells (the closest cell, or with none yet the
  candidate key that would test one) and gives that answer. A tunnelling
  search's pause starts when it leaves its obstacle. What a player can
  notice: nothing; the paths are served sooner (in that battle 45 of the
  unreachable searches tested a candidate after such a pause, the only ones
  whose answer can differ). That "nothing" was wrong: a search approximate
  only because its goal footprint fails can still reach its goal cell after
  such a pause (the 45 count only candidates); see the third step. The Uber
  pin vector was regenerated.
- Result (`uber bench` 30k, Uber, 30 frames, back to back, two rounds): logic
  wall 203 / 221 -> 175 / 181 ms (default threads), 240 -> 215 ms (one
  thread); the 15 clash frames 220 / 242 -> 179 / 184 ms, p99 316 / 363 ->
  240 / 261 ms. The queue's cells per call 23,000 -> 8,600, the horde repaths
  served in the 14 clash frames 170 -> 209. The 10k battle is unchanged within
  the noise (83-89 -> 86-94 ms default threads, 103-107 -> 106 ms one thread).
- **Uber rule change (second step):** `findAttackPath` with no endpoint yet
  ends once its closest cell has held for 256 examined cells and gives the
  fallback the exhausted search gives (the path to that cell). In the clash
  126 of 200 attack searches found no endpoint and spent 75% of their cells
  after such a pause; no endpoint of the other 74 came after one. Result on
  top of the first step (30k, 30 frames, a busy PC): 174 -> 161 ms default
  threads (clash frames 182 -> 154), 254 -> 237 ms one thread; the 10k battle
  within the noise. The Uber pin vector was regenerated again.
- **Uber rule change (third step, a fix):** an approximate search also
  covers a goal whose footprint fails on terrain or a structure
  (`checkDestination`, which ignores units), as in retail, yet such a goal
  cell may still be reached. On Helm's Deep a horde on the causeway
  ordered onto the Deeping Wall's top finds no cell on the narrow causeway
  whose footprint passes, so its closest cell stays its start; the stall
  ended the search (and the horde retry's) after 256 cells with a path to
  its own spot, and the horde turned back. Now such a search asks the
  goal's unit check (`checkForMovement`, which retail asks only when the
  footprint fits) and skips the stall when no unit blocks the goal's
  radius-1 box and the goal is in the start's zone (the terrain zone, and
  the strict zone a structure or a closed gate splits, or a portal chain
  between them), a valid movement position and, for a human player,
  inside the logical extent; once the goal cell is closed the stall
  applies again. A goal held by units (the battle's press) keeps the
  stall. Searches served in the 30k clash (deterministic counts): 4,290
  before, 4,215 with this rule (1.7% fewer); exempting goals held by
  units too 4,064 (5% fewer); stalling only on another zone, an invalid
  goal or a closed goal cell 3,499 (18% fewer). What a player can notice:
  a horde ordered onto a wall top whose rim its footprint touches (the
  Deeping Wall from the causeway) gets its full path, as in Faithful,
  instead of turning back. In the 30k clash no spared search was seen to
  reach its goal (a per-search log of the looser variant); they run on to
  retail's limits (a hierarchical search applies its slack only after
  2,000 cells), and the battle diverges through the queue's timing.
  Result (30k, 30 frames, 16 threads, 6 runs each interleaved with
  `main`'s, runs varying by up to 40 ms): every pair slower, logic +3.3 ms
  by the median of the pairs (+5.6 ms mean; medians 108.4 -> 113.6 ms),
  p99 +7.6 ms (medians 135.8 -> 146.8 ms); the 10k battle within the
  noise (means 59.7 -> 57.4 ms, 3 runs each). A longer stall for these
  searches (1,024 cells) measured no better (+3.9 ms by the median of the
  pairs). The Uber pin vector was regenerated (frames 21 to 39 move).

### PERF-HD: the queue's searches capped at the call's budget (done)

On Helm's Deep (11,700 objects) the profile ran 1.9x slower than Faithful with
logic frames of up to 1.4 s: PATHPERF-4's burst budget never ended in the
sustained melee (the queue sits at 300-450 requests), and retail's cell limit
counts only cells that passed the movement checks, so a search in a press
(nearly every neighbour occupied: a record already there, closed uncounted)
closed 200,000+ cells, plus up to 25,000 of the shortcut walk.

- **Uber rule change:** a request the queue serves is capped at the cells the
  call has left of its budget (at least 2,000), counted in every cell the
  search closes or walks, in every search kind (the main loop, the attack path,
  the hierarchical block search, the patch, the safe and the move-away
  searches); the capped search gives the exhausted search's answer. The cell
  search after a block search (in `findPath` and `findAttackPath`) and the
  attack path's fallback search each count from zero, so a block search that
  spent the cap still leaves them a closest cell. The burst
  scale is 2. What a player can notice: a unit in a press gets a partial path
  sooner. The Uber pin vector was regenerated.
- **Uber rule change:** a contained object's EmotionTrackerUpdate sleeps until
  it leaves its container (Faithful calls it every frame for every horde
  member; the wake frames are in the state hash).
- Result (Helm's Deep, seed 7, 400 frames, headless): logic 180 -> 88 ms a
  frame (Faithful 95), the worst frame 1,417 -> 384 ms, the melee's
  pathfinding over 100 -> 24-28 ms a frame. In the client the profile's mean
  frame is 4 % under Faithful's and its tail still worse: it plays the heavier
  battle (every path request served; Faithful's 511-slot ring refuses many).
- Result (the uber bench, map mp fall back 8p, 8 players, 16 threads, 50
  frames, mean tick of two runs, without and with this rule): 10k troops
  132 -> 92 ms, 20k 204 -> 133 ms, 40k 345 -> 217 ms; ticks over the 200 ms
  clock at 20k: 23-30 -> 0-1 of 50, at 40k: 49-50 -> 25-29.

### UBER-PATH: the attacker's target in the path search, the follower's tie (done)

Nearly every horde attack search toward its victim failed: the victim's own
members refused the attacker's goal cell and its way in, so the search flooded
to its limit and gave the closest free cell or no path, and the horde asked
again next frame. Retail's movement check (checkForMovement, RW 0x6EBAA0, the
enemy branch) lets an enemy pass when it is the searcher's target. The earlier
port applied this rule only in Enhanced; Slice 4 now applies it in both
profiles.

- **Retail parity:** both pathfinder profiles apply the target rule: an enemy
  does not refuse a cell when it is the searcher's goal object
  (RW 0x8DBACE) or current victim (RW 0x668303), contained in one (a horde's
  member), or the target's own container and its members; every other enemy
  still refuses. Slice 4 also ports the retail path rebuild, including release
  of the raw search chain before rebuilding from optimized nodes; the old
  note that this rebuild was missing is resolved. The relation is the same
  code in both profiles;
  test_path_target_rule.cpp pins it (a horde's target horde and its members
  pass, another enemy horde's members do not, nothing passes without a target;
  a lone unit's victim, its horde and the horde's other members; the goal
  object alone and the current victim alone each suffice).
- **Uber rule change:** a path the Uber pathfinder makes (`Path(true)`) takes a
  later segment the unit stands exactly on over an earlier one it stands
  exactly on with t < 1; a unit on a node two consecutive segments share keeps
  the earlier segment, as RW does. Faithful paths keep retail's tie in every
  case (`Path::updateClosestSegment`, RW 0x765598: a later leg must be strictly
  closer). Why: a blocked unit's patch is spliced into its path (RW 0x767A66)
  and can double back along one line, down to the patch's end and back up to
  the raw next node; on that line both legs are at distance 0, the earlier one
  wins, the point ahead runs back down to the tip, and a HORDE reforms 180
  degrees every frame and never leaves. test_pathfind_path.cpp pins both rules
  on a stylised path and on the legs captured from the stuck Rivendell horde
  (fractions bit for bit).
- What is known of retail here: run through tools/retail_oracle on the
  captured legs and positions (test_path_follower_oracle.py), RW 0x765598
  keeps the earlier leg at both positions the horde flipped between, with the
  engine's own fractions bit for bit. That shows retail's follower choice on
  the port's path, not that retail builds this path: upstream's review of
  PR #182 found that RotWK frees a finished path's raw node chain
  (RW 0x767B0E) while the port keeps it (AIPathfindSearch.cpp, the search's
  end; AIPathfindPatch.cpp), so a later blocked-unit detour can be offered raw
  nodes retail no longer has. Slice 4 ports the raw-chain release and rebuild
  in `AIPathfindRebuild.cpp`, and applies the retail target rule in Faithful as
  well as Enhanced. The follower tie remains an Enhanced-only path behavior.
- The Uber pin vector was regenerated; the Faithful pins (perf1, perf2, the
  retail-data tests) are unchanged. What a player can notice: attacking hordes
  reach their victims instead of milling at the edge; a unit on a doubled-back
  patch walks on instead of flipping.
- Cost (the uber bench, map mp fall back 8p, 30,000 troops, 16 threads,
  Windows MSVC, measured on the previous base): the searches that now reach
  their targets cover more cells. Over the first 25 frames, where the cell
  budget is 100 times larger, a frame took 322 ms instead of 221 ms (2.7 times
  the cells a search, fewer searches); from frame 25 on, 148 ms instead of
  140 ms. Retail runs the same rule.
### PERF-WS: the final list's weapon status conditions on the pool (done)

The final update list (phase 6) is one WeaponStatusHelper per weapon-capable
object (the troops, the horde controllers, the buildings), each a serial call
that reads its own object alone and writes its own weapons' slot conditions
and model conditions, so nothing a module of the pass writes changes what a
later one computes.

- Both profiles, no rule change: the conditions of every module the pass
  will update are computed on the logic job pool before the pass, against
  the list at its start and with the pass's own tests, and applied in list
  order where update would have computed them (the same writes, the same
  client events, the same hash: `GameLogic::prepareWeaponStatusWork`). With
  one logic thread the pass computes in update as before. An awake module of
  the list that is no such helper makes the frame serial again (counted in
  `GameLogic::Report::weaponStatusSerialFrames`).
- Result (the uber bench's battle, map mp fall back 8p, 30,000 troops, 16
  logic threads, Windows MSVC; the mean of frames 1-175 of one run each, read
  with a temporary per-phase wall-clock probe of the lane): phase 6 is 6.0 ms
  a frame instead of 10.1 (Uber) and 10.3 instead of 14.3 (Faithful); the hash
  chains are unchanged. With one logic thread phase 6 is the serial pass's.
- It is the first delivered piece of U4's parallel module phases: the
  compute-then-apply shape, pure reads on the pool and a serial commit in
  list order, is the one the other phases will take.

### Crowded orders and route checks

**Enhanced only (both editions).** A unit looking for a place
around a crowded point often tries many overlapping footprints. After two unsuccessful rings,
`AIPathfindUnits.cpp` can mark all centres that would include a known blocked cell. The marks last
for this unit's search only. It probes the outer edge of the footprint first so a blocker can
also rule out upcoming centres. On clear, unflagged ground with one goal occupant, a short
table remembers which owners already blocked this mover. A different owner, shared cell
or terrain restriction always gets its own check. Each remaining candidate still takes
the full check in spiral order.
The map and, for human orders, the playable boundaries rule out impossible centres up front.
For a rotated rectangle, `AIPathfindRectangle.cpp` starts at the high corner of the search window.
It checks how far the shape can translate on each axis before any rounded corner changes, a
fixed-point edge crosses zero or the first row gets clipped. Near a map edge, only the unproven
rows and columns need the ordinary walk. Marks outside the proven area are never read.

The neighbour and straight-line expansions collect the ground-goal bit over their whole footprint,
including the overlap with the parent. Only a complete scan with no goals can skip the separate
occupant cost. A footprint entirely inside the ground grid checks these costs directly in that
grid. Other layers and footprints near an edge still use the per-cell bounds and layer checks.
While straightening a route, each successful step on a continuous ground section
also proves its footprint clear. The next step need only check its newly exposed cells, and other
rays in the same optimisation may reuse the verdict from any direction. One contiguous run of
clear cells per column replaces repeated hash probes. A gap starts a new run. Each ray checks
its own extra-pass flag, and the first layer change ends this shortcut. Neither the runs nor
the verdicts persist beyond this path optimisation.

An empty clear ground cell contributes nothing to a movement check if the mover can cross
that surface or terrain penalties are disabled. In that case the footprint scan can skip the
cell and avoid touching the movement tables. For a centred three-by-three footprint in bounds,
it checks the three columns together and returns early only if all nine cells are empty and clear.
The scan still covers every exposed cell, including the edges of a wide formation. Gates, player restrictions, occupants and incompatible surfaces
take the full check. Each path edge retains its own corner and layer tests.

While exploring neighbours, the two movement tables and the optional goal-cost table each hold
at most 32,768 ground cells. Each search gives every page a distinct stamp. When distant cells
share a slot, movement facts are recomputed and a colliding cost uses scratch storage. Counters
clear their stamps on wrap. A raised walkway with its own cells still bypasses the ground tables.

These changes keep the original queue order, cell budget, tie breaks and path nodes.
`test_enhanced_destination_cache.cpp` and `test_enhanced_route_search.cpp` compare the accelerated
and full searches with rotated boxes, reservations, obstacles and layer transitions.

**Both modes and both editions.** After a search, the closed list walks the linked pool records
directly to release them. It visits the same cells in the same order and performs the same
cleanup. This avoids looking up each record a second time through its cell.

### Enhanced rule: every unit of an order gets a place of its own

- Uber only, a wanted rule change. Retail's destination adjustment
  (RW 0x6FE456) tries `MaxCellsAdjustDestination` = 400 cells around the
  clicked point. That holds about three warships of 20 x 6 cells; the rest
  of the group stops on the clicked point, on top of each other
  (RW 0x94DF97). Faithful keeps that.
- Uber tries up to 10,000 cells (50 each way) when other units, not the
  terrain, are what makes the point unsuitable. An order to a point the
  unit cannot stand on or reach (a ship onto land, infantry into deep
  water, a plateau without a way up) keeps retail's search.
- Only a group's move order to one point searches further. A formation's
  or a waypoint move, which has a place for each unit already, and a unit
  that corrects its own place (the start of a move, the melee back-off, a
  rally point) keep retail's search.
- A ship, siege engine or other LARGE_RECTANGLE_PATHFIND unit of a player's
  move order looks for its place, reserves it and stops at one heading (one
  of the 12 a reservation has), so its hull lies where it was reserved. A
  horde normally reserves its place without a final turn. When the unit already
  occupies the destination cell, the reservation uses its current facing.
- When a player sends multiple mobile ground battalions to one point from the same
  side, their outer ranks can meet if each faces its own approach. These battalions
  reserve and finish at the same heading, from their centre to the clicked point.
  Each approach must be within 60 degrees of that direction. This applies only
  to ordinary moves by eligible large rectangular hordes. Single units, mixed
  selections with individual units, opposing approaches and attack moves keep
  their existing orders. A battalion with a final facing checks the space it will
  occupy after the turn before adjusting its destination. If an ally has stopped
  in the reserved space, the battalion can request a correction one stride before
  the last. It checks again at arrival. Attack paths and explicit waypoints keep
  their existing timing.
- Code: `AIPathfindSpread.cpp`, `AIGroupSpread.cpp`, `AIGroup::planningMoveToPosition`.
  Tests include `test_enhanced_own_destination.cpp` and `test_friendly_passage.cpp`.

### Units go around each other (AVOID)

**Friendly formations, Enhanced only (both editions).** Each battalion keeps its own route.
During `Path::optimize`, a leader on an ordinary move may straighten a ground segment across
an idle ally's reserved formation slots when both formations are free to open a lane.
The two formations must agree they are allies. Members in combat rule out a passage even
if their leader is idle. Terrain, unrelated reservations and the actual soldier collision
checks still apply. Movement validation, blocked replans and destination searches keep
their usual reservation checks. The line memo distinguishes movement from path smoothing.

Allied ground formations temporarily adjust their soldiers' destinations in
`HordeMemberPass.cpp` without changing permanent slots or giving the guards a new order.
The prediction follows the path to the next sharp bend or the end of the order. It looks ahead six
ticks for marching ranks and nine for idle guards, with extra distance for wide formations.
A moving group chooses one crossing at a time. A stationary group considers all arrivals. Each
guard responds to the approach requiring the most room at its slot, breaking ties by horde ID.

On a glancing pass only the near files step aside. When the path runs inside the guard formation,
the ranks open on both sides of it and the approaching column draws in its outside files. Guards
check both the actual positions of approaching soldiers and the slots they are moving toward.
Each guard stops short of its neighbour until there is room to step aside, even on a step
short enough to go straight to the slot. When the incoming column turns, a guard moves only
the extra distance needed to clear the new approach. It waits while the column approaches,
then returns along its own displacement as the last soldiers clear the gap. While an outer
file is returning, the inner file waits for room. This shoulder check continues for an extra
half-width of the departing column, so guards can finish the longer return after a wide
formation. A trailing soldier can still get a single file of clearance after the nominal
rear rank has passed.

In a central head-on meeting the ranks alternate single files on either side of a shared midline.
The widest row determines the spacing. One RankInfo can contain several rows. A new depth that
reuses an authored lateral position starts a new row. Soldiers keep their order across each row,
including after an about-face. Before opening the files, both leaders check the ground on each
side of their meeting point. If one bank blocks the outer files, the formation can shift up to
30 units toward the wider side. If the files cannot fit a body diameter apart, fewer files open
and soldiers follow one another in each file. This only chooses target positions. Soldiers still
check the ground and other bodies at every step.

When several allied battalions meet head-on abreast, the individual
pairs can otherwise open their outside files into the same gap. Matching
lines project their centres along each march to the same cross section.
The projected lateral order places the battalions in adjacent strips.
File spacing follows the available frontage and the banks at the crossing.
Spare files queue behind other soldiers in their own strip. Soldiers
close the aisles gradually as the opposing ranks clear. Unequal lines
and incompatible file counts keep the local passage rules.

For an ordinary player move that turns a compact group of like battalions
back on itself, start the destination search with the group's existing
offsets translated to the new point. The old rear is already closest
to the destination and can lead. Terrain and goal reservations can still
displace a battalion. This does not change attack-move or orders that
explicitly specify a formation.

Near the boundary between passing outside and alternating files, use the
average sideways displacement of living soldiers from their slots to keep
the crossing they have already opened. Limit each contribution so a single
straggler cannot reverse the choice.

Enhanced only, both editions. When allied ground battalions are on
intersecting marches, the leader due to reach the intersection later
decides how to pass behind the earlier column. The estimate uses the straight part of each current path and
the formation's forward, rear and lateral extents. The leaders compare
arrival times at their ordinary speeds from the same recorded poses.
A tie within 50 ms goes to the lower object ID. Once a leader has crossed
it continues through. Only the central 70% of the width is scheduled,
leaving the outer files to make space with the ordinary passage rules.

For an isolated pair, the later leader compares arrival times before changing
a direct ground route. The direct ETA is the remaining distance at free
speed plus the time the passing rear still needs to clear after our front
reaches the near edge. A detour's ETA includes both legs to the original
destination. A bounded search behind the passing column checks terrain and
closest approach during each leg, assuming the other column maintains its
course and speed. The fastest clear detour wins a tie with waiting. Only
the winning bend is added to the existing path. Multi-column traffic,
waypoints and paths already following a bend retain ordinary pacing.

When yielding on the direct route, the column eases off. It stops if the timing would force it
below 28% of its normal speed and the other column is advancing at
more than half speed. Once stopped it waits for room to accelerate.
A blocked partner cannot keep the column waiting. A turn or Stop
releases the old crossing on the next evaluation. No new order,
timer or saved state is required. Head-on lanes, parallel movement,
stationary guards and a shared endpoint keep their own rules.

On diagonal crossings, the less aligned leader limits how much both formations shift. Each
soldier keeps at least half the forward distance to its original slot when the shift would move
that slot back. Columns on nearly parallel courses project the widths of both formations along the common
heading and make space first with their inner files. A soldier tries a shallow turn or a
shorter step with additional clearance from the other column before using the usual clearance.
Head-on lanes, waiting guards and terrain checks keep priority. An unengaged attack-move
can use the same passages until contact.

Enhanced only, both editions. While two allied formations march close together,
soldiers can ease into a turn and compare nine headings at four speeds. They use the
last two recorded simulation transforms to estimate each velocity. They prefer a
stride near the desired velocity that changes speed or direction gradually and
avoids close approaches over the next 1.65 ticks. The estimate is a preference.
Swept clearance still decides which steps are legal. A formation step from valid
ground also checks the terrain cells its centre traverses, including a corner
that a walk between cell centres can miss. Escape from invalid ground is unchanged.
A running soldier briefly ahead of a turning formation can carry part of its last
stride and correct sideways toward its file while braking. It uses the same member
movement path, without changing the leader's route or adding state to a save.

Without a predicted stride, a soldier following the file first tries a shallow turn, then half a stride. If the soldier is
keeping up, it can take a straight quarter stride before swerving into another file. In allied
traffic it shortens sharper turns by projecting the stride onto the new direction. The minimum
stride rises from half to full length as the soldier falls 30 to 45 units behind. This reduces
sideways overshoot and abrupt corrections. All steps must clear terrain and other bodies.
Soldiers far behind keep the wider escape search. Established formations use
`AIMover::StepUse::Formation` for a direct stride, sidestep or fallback path toward a slot.
Initial stationary placement, combat, attack moves, garrisons and cowering retain their
ordinary step checks. During a formation move, a ground soldier starting on legal
terrain must finish on legal terrain even when the step reaches the goal cell or the line
clips a corner. A soldier already on invalid terrain can still move out.
A soldier catching up to a march keeps at least 85% of its usual clearance from an idle
allied guard more than 22 units from home. This leaves room for the guard to finish its
sidestep or return when the march changes direction. The extra room expires after 25
blocked ticks. A soldier marching on an ordinary move then keeps at least 60% of its usual
clearance. An idle rank, including survivors after an attack, still uses the tighter escape.
An extended delay never disables body checks. A soldier that makes forward
progress clears the delay. Stragglers in a reforming rank keep their clearance
from defenders even when the leader has already arrived. In a crowded march,
try half a stride before a wide sidestep into the next file.
When reforming, a short step can help a soldier get around a rank even when a half stride
would collide. A soldier returning to its own slot among settled allies skips a sidestep
if taking half that step would get it closer. This avoids pacing across the file.
If the short steps fail, try a full stride with the usual slip margin. When a pair of
settled allies flanks the approach to an empty home slot, the soldier can also aim
between their centres. Only this pair can use a second slip margin, and only during
the stride. The endpoints, terrain and other neighbours keep their existing checks.
If an adjacent file grazes the intended position, the soldier can still approach
its actual slot. A temporary lane or a final step requires the slot to be clear.

An Enhanced soldier whose ground stride is blocked keeps the route around the obstacle.
The soldier can aim two strides ahead when the terrain is clear, but still moves at most
one stride from the position it actually reached. Only the step after local avoidance
advances the route. A blocked step releases it for a new attempt. As soon as the current
slot has a clear approach, normal formation orders take over. Combat orders,
deployment, ramps and waypoint paths retain their existing movement rules.

Enhanced ground battalions on a direct march, attack-move or approach to a building can
retry a blocked stride against the occupied cells of individual enemies. The
local path search can go around the end of a line. Soldiers keep their own
clearance against defenders as they pass through gaps. Defenders do not receive
yield orders. Soldiers already fighting stay under the combat controller.
If a line of defenders blocks a marching file, project the visible bodies in that rank across
the direction of travel. Aim for the nearer end of the connected obstruction. A gap breaks
the interval, and each step still needs clear terrain and space between soldiers. Ranged
files also respect enemy bodies while moving into attack positions. If most soldiers trail
their own slots, slow the leader in proportion to the gap until the formation catches up.

On a ground move, a formation ignores a contact behind its current path
segment when walking away from it. In a search without a corridor the first
steps may use a single open file within the starting footprint. The centre
cell must be clear and the full terrain and ally checks still apply. When a
marching soldier is behind and an enemy blocks the way, the soldier can try
a shorter step or turn out behind either shoulder without reducing clearance.
A partial endpoint more than 40 units from the goal can prompt up to five
retries. After the first retry the terrain and portals must connect the
endpoints. Stable object IDs spread the remaining attempts over five to nine
ticks per retry. Replacing or cancelling the order ends the retries.

When a short structure divides the files of a marching formation, both sides
can be used. The formation checks the ground along both edges before splitting.
It keeps the leader's path and permanent slots. Soldiers aim for temporary lanes
on their side of the obstacle and use their own position to check the terrain
back to the slot. This avoids pulling them across the building to the leader.
The lateral shift tapers off beyond the far edge. A blocked flank, an explicit
waypoint route or an allied crossing leaves the existing movement in control.

When the inside corner blocks the next step, an advancing soldier tries one
file farther out on the same side. If neither route fits, retry the original
lane from the leader's side. Otherwise the failed check returns the soldier's
own cell and the order repeats without moving. When a ground formation step
and its route search both fail, local avoidance tests alternatives within one
stride. If none fit, the soldier waits until the next movement update.

Against a structure, a lone battalion can look up to twelve ground steps away
for an attack position around the perimeter. Actual weapon reach and the
formation's outer building radius bound the search. Infantry with a two-cell
footprint can share the outer margin of a reservation with battalion mates at
three quarters of their combined geometry radii. The centre cell, terrain and
other units' reservations remain protected. Only the next step is reserved.
If no route is found the usual step selection applies.

When allied battalions attack the same structure, ground infantry with a
two-cell footprint share a local distance field within their own battalion.
A reverse breadth-first search starts at open positions in weapon range.
A joint attack normally starts spreading at half the configured outer
building range. Aggressive and Hold Ground use three quarters when
ordered to attack or engaging a building during attack-move. A single
Aggressive battalion can also begin flanking at that distance.
Each update builds a field per compatible member template, weapon and
movement type. Each reachable cell records the striking position that
its route leads to. Within that battalion and update, soldiers prefer gaps
that earlier soldiers have left open. A single open gap can still serve
several soldiers. The pathfinder reserves only the next step.
Soldiers can plan past allies approaching the same target. They check the
next step against current reservations and keep body clearance from guards
and other attackers. A level step can pass the end of a line, but cannot
immediately retrace recent steps. At equal distance prefer the current heading.
On a forward turn, retain part of the previous heading if the adjusted step
stays in the chosen cell and still clears the crowd. Keep the final step into
weapon range intact. Soldiers already attacking keep fighting. The ordinary
search handles other footprints, distant soldiers and disconnected open cells.

Each ground melee battalion uses its own stance against enemy buildings.
This applies to direct orders and buildings acquired during attack-move.
Changing to Hold Ground preserves a building order and an active march.
A new player attack or force-attack replaces the march only after acceptance.
An automatic attack leaves the destination available for resumption.
A subsequent Stop, move, team path or attack-move releases the previous melee target so
the next scan cannot restart an old assault from outside vision range.

Battle takes the nearest openings. Once a soldier has made contact, reserves
can wait for a closer gap when a detour exceeds one building radius.
Hold Ground, including its moving state, keeps reserves on the approach
side. Only defensive leaders approaching from the same side contribute
to that direction. The simulation saves and hashes the leader's position
at first contact so later recentering cannot reverse the approach.
A late switch routes unengaged files back to that side, even when every
near striking position is occupied. Soldiers already striking keep fighting.

Enhanced only, both editions. On a direct player order against an enemy
building, a stationary melee soldier waiting for a position or unable to
take a step may strike a member of an enemy battalion blocking the approach.
The defender must be visible, attackable and within the soldier's current
weapon range. The battalion keeps its building order. The soldier gets one
swing before the next approach check, so an opening can be used without
chasing the defender. Attack-move and ordinary movement are unchanged.

A defender or allied reservation can leave a soldier inside a blocked cell of the attack field.
When holding a front or following an established assault, look up to three cells away for a
way back into the field. Recheck each step. A reserve with no reachable opening can wait for
the perimeter to change instead of orbiting the target. Once at least two attackers are
striking for each reserve, a reserve with four prior steps can wait for a nearer opening
when a joint assault would otherwise send it more than a building radius out of its way.

Aggressive uses the joint attack direction when possible. A lone battalion
or one facing a conflicting approach uses its own original bearing.
A second search reuses the terrain checks to reach open striking cells
at least half a building radius past the centre. The outside files normally
allow up to half the search radius in extra travel. When a defensive line
is ahead, the centre files can also turn outward, allow up to the search
radius in extra travel and take a gap once clear of the line.
Battalions without a stance module retain their existing joint approach.
Neither search holds a distant reservation.

On a direct player attack against an enemy battalion, several allied ground
battalions can use the same approach around a moving line. Each attacking
battalion plans from the reachable striking positions of living enemy soldiers
on the ground. The field is rebuilt each update, so positions follow movement
and casualties. A reserve can keep advancing during the local search's idle
period, step sideways around a file and take a short detour to another gap.
Normal attack distance, swing recovery and the idle timer's random draws
still apply. Approaching melee soldiers on both sides check enemy bodies
before and during contact. This does not ask a defender to move aside.

These are intentional Enhanced changes for both editions. Original keeps its
existing movement and melee rules.

An idle ground formation beside a barrier can have several slots pulled onto one another.
These resting rules apply after the first formation refresh. They leave the initial placement
and the orders to escape impassable ground alone. If the normal adjustment finds no usable
cell and the leader cannot stand on the terrain at the centre, keep the original fallback.
When terrain displaces a soldier, protect the original slots and any fallback places already
assigned in this pass. If the adjusted destination overlaps one of them, search up to five
rings around the original slot in ten-unit steps. Each candidate must fit the terrain, have
a clear line to the leader and stay within the slot's original distance from the leader.
Use the existing adjustment if no alternative fits. The choices last only for this member
pass, so soldiers return to their own slots when the obstacle disappears. This search is
disabled when yielding to an ally or fighting.

A slowing leader sometimes takes several steps smaller than the distance at which a member
normally stops following its slot. On an ordinary ground move, if the leader's speed is also
below that threshold, soldiers already walking straight toward their slots keep taking
those short steps through the usual movement and collision checks. This avoids alternating between a stop and a double stride. The rank checks whether
it is free to march once per pass. When the leader stops, the normal settling rules apply.

On a final backward move of at most 20 units, soldiers trailing the move follow even when
the unchanged facing puts them ahead of their slots.

For these frequent neighbourhood checks, a local grid indexes leaders and models separately.
The 600-unit search for shared aisles uses the same leader grid as shorter searches.
A battalion can reuse its file count for identical rank data and slot counts. It
checks combat eligibility live and keeps each formation's own lateral spacing.
The lists follow current positions, including multiple moves between partition updates. The
quadtree still determines which nodes overlap and the order of the results. A member searches
the tiles within reach of its stride and the traffic check, while keeping the full 60-unit
window for dirty nodes. Independent large bodies, including trolls and siege engines,
also use the full 60-unit window. A clear straight stride can skip building a list of nearby bodies.
This first test assumes maximum width and leaves every initial overlap to the full check.
Read-only workers use the tree directly. The grid is derived on first use and rebuilt after restoring a save.
`test_enhanced_formation_neighbors.cpp` compares hits, distances and order with the quadtree
across tile boundaries, player layers, re-registration, dirty entries and save/load.

This is an intentional Enhanced departure from the Original member orders. It requires mutual alliance
and excludes combat orders, melee, garrisons and porcupine formations. The checks in
`test_friendly_passage.cpp` cover adjacent swaps, shorter strides, blocked slots, early opening,
offset crossings, six-way crossings, turns, trailing soldiers, glancing passes and combat. Other cases
cover guards controlled by a different player, one-way alliances, enemies and Original mode.

In Original a unit passes through every unit that is not an enemy (`RW 0x66E2CB`). In Enhanced it goes around them:

- **Places.** A group's units of one kind trade the places of a move order until their ways do not cross (`AIGroupSpread.cpp`).
- **Looking ahead.** A moving unit looks along its path for units that stand or come the other way and puts a detour into the path that its own footprint fits
  through, a little cheaper on its right, so two units that meet head on both give way (`AIPathfindAvoid.cpp`). It follows units that go its way and waits a
  second for one that crosses.
- **No step into another unit.** A step or turn that would put more of the footprint on another unit is undone (`AIMoveAvoid.cpp`). The unit then tries a step
  along its heading; a long hull waits 2 s first, then goes back and forward by turns, gathering and losing way smoothly,
  which makes room to turn.
- **Turning ships.** A ship that has to turn may lie in other ships with half of its hull until it is clear of them again, so ships do not all wait for each
  other's room to turn.
- **No sliding hulls.** A long hull (a ship, a siege engine, not a horde) that does not turn goes where its bow points. In Original it follows its path whatever its heading. One
  that left its path comes back to it at its own speed.
- **Mumakil.** A mumak (`PATH_THROUGH_INFANTRY`, `CrusherLevel` above 3) and the soldiers and riders of its own side walk through each other as in Original, or it
  could not be steered in its own army. Soldiers that stand in its way stay where they are; in Original the whole horde walks aside (`RW 0x6F503B`). It goes around everything larger: other mumakil, trolls, siege engines.
- **Hordes.** A horde walks through other hordes; its members do not walk through anyone (`AIUpdateMemberAvoid.cpp`). A member steps around every model of its own
  side and of neutrals that stands between it and its slot. One that fell behind squeezes past more closely.
- **Giving up.** After 2 s a held unit whose place lies close by stops where it is when a parked unit is in the way (not a builder or a gatherer); elsewhere it asks the unit in the way to
  step aside (`RW 0x66DA5F`). A long hull takes a place further away the longer it is held, up to three times its radius, and one that only steps aside stops as soon as
  it is held and asks no other. After 15 s it goes through the others until it is clear of them, so a narrow place never stays jammed. So does a horde member that fell
  behind and was held up for 15 s. A long hull counts the time since it last came closer to its goal,
  so going back and forth is not getting on: it goes through after 15 s and stops where it is after 30 s, so a fleet always comes to rest. These and the mumakil are the only cases in which models still pass through each other on purpose.

It does not apply to enemies (they block or are crushed as in Original), to a unit attacking its target, to units entering or leaving a container or a building (a recruit keeps to the door's line), to what a unit carries (the archers
on a mumak), or to
horde members in a melee, which move as in Original. The footprint is counted in map cells of 10 units, so units side by side may still overlap by part of a
cell. Moves in a crowd take longer than in Original.

### U2: parallel queries and paths, GPU animation (next)

- **Snapshot queries.** Before each module phase, the queries a module will
  ask (taunt scans, target acquisition, the large group bonus, the
  `TargetFinder` scans) are answered in parallel against the phase-start state.
  The partition manager gets per-thread hit buffers (its `m_hitPool` is shared
  today). Modules then read their answers in the serial order. Uber rule
  change: a query sees the phase start, not the moves of the modules that ran
  earlier in the same phase.
- **Parallel pathfinding.** The frame's queued requests are solved in parallel
  against the frame-start grid, each search with its own open list and cell
  scratch, and the paths are committed in queue order. Built on PATHPERF-1's
  merged queue. Uber rule change: every request of a frame sees the same grid.
  - What bounds the time: a request count doesn't, since one search can expand
    the whole map. A wall-clock budget would be non-deterministic. So the
    bound has to be a work budget counted in expanded cells, the same on every
    machine: a search that runs out continues in the next frame, as retail's
    queue does.
  - Even that bounds the tick only if the budget times the slowest supported
    machine's cost per cell fits; that is measured per machine class, not
    assumed. U3's flow fields then cut the work of group moves at the source.
- **No main-thread waits on the logic** (with PATHPERF-1): the client reads
  only published snapshots, so a slow logic frame never stops a render frame.
- **GPU animation.** The pose evaluation moves to the GPU: clips baked into
  textures, per-instance clip, time and blend uploaded, bones evaluated in the
  shader. This is Faithful as well (presentation only). The 40k bench's 33 ms
  of CPU pose and upload go to about 0.5 ms.
- The game gate runs on the reference PC (idle) and the Deck at
  10k / 20k / 40k.
- **Target (unvalidated until idle reference-PC measurements exist):** 10k at
  144 fps on the reference PC; 10k logic inside the tick on the Deck.

### Waiting soldiers in Enhanced mode (both editions)

When a blocked formation slot or melee approach is reissued, the client can keep the walk
animation off until the soldier actually steps. This does not change the simulation flag.
The goal stays live, so the first clear stride resumes the walk without a new player order.
This also handles a blocked approach to an empty slot.
For ordinary ground formation slots the client checks horizontal
translation from the recorded position. A turn in place or a live move
order alone cannot keep a motionless soldier in the running animation.
The next step restores the animation without another order.

`test_member_walk_presentation.cpp` also checks that this leaves the simulation hash unchanged.

### U3: data-oriented movement, flow fields, GPU culling

- **Flow fields** for group moves: one integration field per destination and
  locomotor class, shared by every horde and member that goes there, computed
  in parallel tiles (integer costs).
- Horde members as structure-of-arrays (position, velocity, slot, target),
  updated in parallel with a serial commit.
- **Collisions:** pairs applied in conflict-free batches (no object in two
  pairs of a batch; the batches in fixed order).
- **Per-object RNG streams** for the parallel bodies that draw randomness.
- **GPU:** culling and LOD selection, indirect draws, impostors at distance,
  GPU particles, instanced decals and selection rings.
- **Target (unvalidated):** 20k at 144 fps on the reference PC; 40k logic inside
  the tick on the reference PC.

### U4: AI on threads, parallel module phases, GPU shroud

- Each skirmish AI player plans on its own thread against the frame snapshot.
  Its commands are merged in player order into the next frame's command list.
- Module phases split by spatial tiles with a halo: a tile's modules run in
  parallel when their reads and writes stay inside the tile, and the cross-tile
  work commits serially in object order (the final list is done: PERF-WS).
- Shroud and visibility: per player in parallel for the logic, a compute
  shader for the client texture.
- **Target (unvalidated):** 40k at 144 fps sustained on the reference PC.

### U5: the gate in CI

- The Uber benchmark on every CI host: logic tick at 10k / 20k / 40k and the
  windowed run where a GPU exists, with average fps, 1% low and worst frame.
- Cross-machine hash vectors automated: Deck, the reference PC (Windows native and
  WSL), a Mac; 1 / 4 / 16 / 24 threads. (Each parallel change already checks
  two machines and Windows by hand, see above.)
- Uber LAN soaks with mixed thread counts, Uber replays.

## What's realistic when

Every row after "Today" is an unvalidated target until the game gate has
measured it on an idle reference PC.

| Milestone | 10k units | 40k units |
|---|---|---|
| Today (U1), lane machine | tick 192 ms (on the edge of the 200 ms); the game 6.1 fps (1% low 3.5); the soldiers alone 116 fps | tick 561 ms (2.8x over); the game 1.6 fps (1% low 0.9); the soldiers alone 27 fps |
| After U2 | 144 fps on the reference PC; the Deck at 60 fps with the logic inside the tick | logic about 2x over the tick on the Deck; render limited by the GPU, not the CPU |
| After U3 | 144 fps with margin; the Deck near 90 fps | logic inside the tick on the reference PC; 144 fps with LOD where the camera sees part of the army |
| After U4 | | 144 fps sustained on the reference PC, the 1% low included; the Deck at 30-60 fps at 40k (its 4 Zen 2 cores and 8 CUs are the limit) |

These are estimates from today's profile, not promises. The game gate's 6 fps
at 10k shows how far the client is from the bar: the waits on the logic and
the client's own per-object work have to go before any GPU work shows. The
risks:
- serial dependencies in the module updates that tiles can't break: horde
  members that reach across the map, garrisons and transports;
- the pathfinder's occupancy checks, which read live unit positions;
- the GPU's triangle load at the RTS camera when 40k are on screen;
- Amdahl: today 70% of the frame is serial module and path work.

## the reference PC numbers

The logic bench on the reference PC (Ryzen 9 5900X, 24 threads, WSL), 2026-10-12.
Conditions:
- the machine idle: no CI unit, load average 1-2 before and after;
- the desktop lock held for the run;
- run as a CI lane job: nice 10, capped at 16 cores. That is not the normal
  priority a reference measurement asks for. Pausing the CI would have
  stopped the lane job itself.

| Troops | Faithful tick | Uber tick | Uber logic | Hash, Faithful → Uber |
|---|---|---|---|---|
| 10k | 285 ms | 256 ms | 242 ms | 44.6 → 13.6 ms |
| 20k | 516 ms | 452 ms | 428 ms | 86.4 → 24.5 ms |
| 40k | 931 ms | 785 ms | 741 ms | 173 → 44 ms |

The serial logic runs about 40% slower here than on the lane machine. That
points to the WSL and lane-job conditions rather than the CPU, so these are not
the reference PC's numbers.

Every hash chain (Faithful and Uber, 10k / 20k / 40k) is equal to the lane
machine's: the same simulation on another CPU and thread count.

Still to do with the owner's desktop (a GPU job, one
job at a time):
- the reference measurement proper: the game gate (`--uber1`) in the native
  Windows build on the RTX 4090, idle, at normal priority;
- a native Windows run of the Uber pin test.
