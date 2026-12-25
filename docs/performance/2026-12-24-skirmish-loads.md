# Skirmish loading and first frames on Argonath

## Test conditions

A local Windows benchmark used Godot 4.7.2, Vulkan Forward+, Intel Iris Xe graphics, a 1280 × 720 window, Original mode, UltraHigh detail, antialiasing off and the dummy audio driver. The game still ran audio setup. A separate headless pack check overlapped the third revised process. Each process loaded Argonath, waited in the opening view, paused and confirmed Restart. The map, seed 9295, human Mordor and one Brutal AI were held constant. All measured starts and restarts reported the same opening simulation hash. The automated AI slot resolved to Dwarves, faction index 6. The comparison across modes uses different opponents.

The baseline was the previous combined Windows test build. The second baseline sample also recorded nested resource timings. The first two revised samples used the same renderer and HUD changes as the third. They showed activity during the rules reset. The third also counted completed rules files in the bar. A final menu-only change hides the Enhanced rules label before the forced rune draw. No screen capture ran in these timed samples. System load varied, the driver cache was not cleared, and the machine was shared. These measurements describe this workload. They cannot isolate speedup on an idle machine or predict an eight-player result.

## Wall time

Times start on entry to the new-game or restart handler and end at the first render-server post-draw event after gameplay is enabled. That is the start of the map and HUD reveal. The original benchmark targeted a 0.36 s visible blend. The subsequent live ring measurements below use 0.32 s. The interval excludes lobby navigation and confirmation. It includes the covered work and the rune transition. A render submission can precede display scanout. The player estimated end-to-end times of 30 s vs 10 s on first load and 35 s vs 12 s on restart. The paired local measurements below use different settings and timing boundaries.

| Run | Initial (s) | Restart (s) | Worst initial frame (ms) | Worst restart frame (ms) |
|---|---:|---:|---:|---:|
| Before 1 | 22.84 | 22.50 | 283.6 | 244.1 |
| Before 2 | 16.08 | 20.41 | 841.6 | 321.7 |
| Before 3 | 17.27 | 19.56 | 239.7 | 210.5 |
| After 1 | 12.28 | 9.26 | 59.7 | 37.6 |
| After 2 | 5.55 | 7.58 | 43.6 | 24.1 |
| After 3 | 14.63 | 14.11 | 71.4 | 42.7 |

The median initial time fell from 17.27 s to 12.28 s. Restart fell from 20.41 s to 9.26 s. The three revised restart card submissions took 1.695 s, 0.018 s and 0.060 s from confirmation. Previously, teardown and the reset by themselves took 10.227 s, 9.655 s and 4.392 s before the new-game handler could even begin. Card submission measures a forced draw. It does not time the display scanout or completion of every animated detail.

## Stage medians in milliseconds

Each cell is a separate median of three samples. Rows overlap. The native total is timed around the call, excluding shell preparation. Original internal totals mixed model counts with milliseconds. Revised internal totals use one wall clock. Native phase callbacks can include presentation time.

| Operation | Before initial | After initial | Before restart | After restart |
|---|---:|---:|---:|---:|
| Teardown and fresh rules | — | — | 9655 | 6262 |
| Simulation and map setup | 1262 | 705 | 2096 | 422 |
| Particle textures | 190 | 101 | 0 | 2 |
| Terrain | 1964 | 1176 | 2148 | 792 |
| Scenery | 817 | 693 | 443 | 348 |
| Speculative opening models | 8137 | 2216 | 1966 | 418 |
| Live objects | 1599 | 2199 | 79 | 225 |
| Synthetic shader scene | 2057 | 0 | 3095 | 0 |
| Native call | 15301 | 8521 | 10217 | 2380 |
| Weather setup | 187 | 133 | 180 | 80 |
| Audio attachment | 9 | 4 | 8 | 2 |
| HUD setup | 964 | 1641 | 448 | 240 |
| Native return to reveal | 2082 | 3423 | 752 | 1468 |
| Total to reveal | 17266 | 12282 | 20414 | 9263 |

The old synthetic scene collected shader keys and built dummy meshes in batches. A zero in that row means the skirmish now submits the actual opening view under cover. Shaders still compile during material creation and first render. The local opening set on this map fell from 189 to 43 names. Live objects are built with their real owner and state, so some cost moves from speculative models to live views. The HUD creates the two Palantir globe layers before their first visible movie callback. The old hitch coincided with loading both sphere models and an increase in the pipeline counters. On the original baseline, the first peak frame took 284 ms while viewport GPU time stayed under 20 ms.

The map rules are rebuilt on a worker from the same mount. The previous resolved roster supplies the restart cards. The first 40% of restart progress covers disposing of the old rules and parsing fresh files. This is an estimated weight, with file counts measured against the previous base load. The worker publishes only progress until the owner joins it. Active simulation stores, changed terrain and game objects are never carried into the next match. The progress weights are estimates. Completed INI files, textures, terrain work, scenery, model variants and drawable slots advance them. Cards close before the HUD takes over the shell. The completion signal is recorded only when gameplay can start.

## Resource costs

The additional baseline probe ran once. Revised values below are the median of three instrumented runs. These subtotals overlap. Material creation includes texture work and mesh construction includes materials. Resource submission measures the cost on the loading thread. It cannot determine when asynchronous GPU uploads or driver compilation complete.

| Initial load work | Baseline sample 2 (ms) | Revised median (ms) |
|---|---:|---:|
| W3D prototype creation | 703 | 266 |
| Mesh construction | 7142 | 3863 |
| Material creation | 6794 | 3797 |
| Texture read and decode | 1042 | 604 |
| Texture submission | 88 | 38 |
| Geometry submission | 109 | 17 |
| Terrain map read | 42 | 35 |
| Terrain atlas | 63 | 55 |
| Terrain mesh arrays | 115 | 138 |
| Terrain nodes and materials | 429 | 666 |

The dedicated shader-discovery pass alone took 1.90 s in baseline sample 2. Most of its 2.06 s cost occurred before submission. The revised W3D shader-resource lookup and creation counter measured a median 192 ms, nested inside the resource work. That counter measures a different operation. First covered battlefield submission and synchronization took a median 20 ms, followed by a median 179 ms for the covered HUD draws and synchronization after attachment. HUD attachment itself is still a significant cost and moved earlier in presentation.

## Frame pacing

The first five seconds start with the gameplay post-draw event. Frame durations are differences between consecutive post-draw timestamps. The initial event has no duration and is excluded. CPU and GPU samples come from Godot viewport render-time measurement. These asynchronous values can lag or repeat and exclude work outside that viewport. The engine's main-thread CPU clock is separate, coarse on Windows and excludes time waiting. Quantiles are nearest rank within each run. The table reports the median of those three per-run values.

| Milliseconds | Before initial | After initial | Before restart | After restart |
|---|---:|---:|---:|---:|
| Frame p50 | 16.27 | 16.64 | 16.21 | 16.66 |
| Frame p95 | 18.66 | 17.59 | 19.19 | 17.73 |
| Frame p99 | 80.71 | 19.67 | 73.61 | 18.46 |
| Worst frame | 283.65 | 59.66 | 244.11 | 37.65 |
| Render CPU p95 | 1.95 | 1.58 | 3.07 | 1.66 |
| GPU p95 | 12.49 | 10.86 | 9.92 | 10.49 |
| Simulation p95 | 0.76 | 1.14 | 0.57 | 0.29 |
| HUD p95 | 0.32 | 0.27 | 0.40 | 0.27 |

## Interpretation

Across the six measured five-second windows per version, frames over 100 ms fell from 16 to zero. The revised worst frame was 71.39 ms. The median p50 intervals stayed close to one refresh. The improvement is concentrated in the spikes. GPU p95 on restart was slightly higher. These statistics cover the Original-mode runs in the table.

## Visual comparison

The first implementation used a tinted plate between the runes and the scene. The follow-up removed it after it looked like a black screen in play. The loading cards now sit over the live blue background with its texture clock paused. The handoff keeps that same 3D viewport above the prepared HUD and world, resumes the clock for about a second, then blends the background from opaque to transparent over 0.32 s with a sine ease. The implementation uses the requested sequence. The precise retail opacity curve was not recovered. Menu clips run at their authored rate.

The test does not prove absence of long-tail stalls. Newly encountered spells, distant factions and later damage states can still require work at first use. The baseline and revised instrumented runs both emitted a rendering-device finalization error and a warning about two remaining ObjectDB instances at process shutdown. These tests do not establish the cause of those shutdown diagnostics.

## Enhanced mode and anti-aliasing

The recording used Enhanced, UltraHigh and AA off. These additional runs used those settings with the automated roster described above. The order was revised, baseline, then revised again, with a separate MSAA test between the first two. With one baseline run, the comparison does not establish a repeatable initial-load improvement in Enhanced mode. Both builds reported the same start hash for this mode.

| Run | Initial (s) | Restart (s) | Initial frame p99 (ms) | Worst initial frame (ms) | Worst restart frame (ms) |
|---|---:|---:|---:|---:|---:|
| Before | 13.56 | 19.01 | 160.2 | 347.4 | 122.2 |
| After 1 | 26.79 | 9.40 | 99.9 | 308.7 | 64.0 |
| After 2 | 14.45 | 15.00 | 23.8 | 50.7 | 58.8 |

The slower revised Enhanced sample included 8.57 s of model preparation and 6.57 s of live-view setup. Nested counters recorded 4.36 s of texture reads and decoding, 2.25 s of prototype creation and 0.22 s of shader-resource work. The covered render and synchronization cost 73 ms. A 125 ms early frame spent 93 ms in view synchronization. The 309 ms frame at 1.14 s coincided with a 560 ms worker-frame sample, 16 ms of main-thread CPU and 17 ms of viewport GPU time. The surface-pipeline counter stayed at 223 over that interval. This does not isolate the scheduling delays or prove that the worker caused the entire stall.

A separate Enhanced, High, 1152 × 648, 2× MSAA visual test recorded 28.36 s between the first covered draw request and completion of render synchronization. The post-draw counters included 90 draw-time pipeline compilations. The first map reveal took 39.92 s. That run included diagnostic frame captures and is separate from the AA-off timings. After returning from statistics, the same draw took 43 ms. A new process with the same AA settings took 160 ms in that draw and 6.83 s to the reveal. The difference is consistent with first-use pipeline work. These measurements do not separate driver compilation from other render-thread waits. The cold MSAA stall remains unresolved. The test exercised pause, resume, exit confirmation, all four statistics tabs, Continue and a second load.

## Verification

- Native checks covered prewarm policy, the in-game background and fresh-world resets, including monotonic worker progress and joining before use.
- The earlier revised restart trace submitted the full cards before disposal, kept the simulation stopped during warm-up and reached 100 only at handoff. The visible player cards close at 97 on initial load and 98 on restart. The HUD then owns the shell, so 100 is an internal completion event. The UI never sits on a full bar.
- The exported package passed the timeline marker test. The subsequent menu-label cleanup hides the Enhanced rules line immediately before the first forced rune draw. The package was checked again against the previous content manifest.
- The AA and mode checks are samples. They do not cover every driver, edition, eight-player setup, map, resolution or menu path.

## Follow-up on the live ring and early unit spawns

These runs use Enhanced mode at 1280 × 720 with UltraHigh detail and antialiasing off. A separate capture run showed the blue viewport on the first forced frame and during restart. The map, fortress, builder and interface were visible together as the background faded. The simulation remained on frame 1 until the reveal. The Argonath runs retained opening hash 2248986700 and Tournament Hills retained 1491922358. These checks only compare opening state.

The first skirmish snapshot precedes the first units from active spawners. Their models were being built in the middle of a frame, even for off-camera units. The revised load builds their default models using the owning team's palette. It deduplicates matching keys and excludes inactive and upgrade-gated spawners. Model preparation includes this work, so its timing must not be added to the total a second time.

The table measures the first seven seconds starting at the reveal. Each row reports initial load followed by restart. The second Tournament Hills run buffered frame logs until exit. These are individual samples on a shared machine with an uncleared driver cache. The Tournament Hills comparison ran the revised version first. Timing variation is substantial.

| Map and version | Time to reveal (s) | Frame p99 (ms) | Longest frame (ms) | New surface pipelines |
|---|---:|---:|---:|---:|
| Argonath, live ring before spawn preparation | 11.00 / 12.80 | 27.70 / 21.66 | 285.58 / 60.34 | 2 / 2 |
| Argonath, revised | 12.87 / 6.53 | 18.95 / 18.69 | 20.01 / 20.12 | 0 / 0 |
| Tournament Hills, prior test build | 12.17 / 10.73 | 31.76 / 20.06 | 253.98 / 336.17 | 4 / 4 |
| Tournament Hills, revised | 14.56 / 12.53 | 65.88 / 20.25 | 310.92 / 22.57 | 0 / 0 |
| Tournament Hills, revised repeat | 9.88 / 12.58 | 44.65 / 28.38 | 319.50 / 45.29 | 0 / 0 |

On Argonath, the first goblin swordsman and archer appeared alongside two new surface pipelines in the earlier run. Preparing three spawn models cost 205 ms on initial load and 5 ms on restart. On Tournament Hills with human Mordor and seven Brutal AI in two teams of four, an earlier frame spent 77 ms creating two models. In the two revised runs three models took 279 and 181 ms during loading. Restart cards were submitted after 57 and 55 ms.

The eight-player initial load still has intermittent stalls. The 311 ms interval had 1.6 ms of recorded world update time and 6 ms of viewport GPU time. In the repeat, the 320 ms interval spanned about 313 ms between a post-draw callback and the next scene process signal. Threaded rendering can delay those callbacks. The samples cannot attribute the remaining time to a particular driver, OS wait or engine operation. No new surface pipeline or model was recorded in either interval. A diagnostic run with rendering on the main thread also stalled. One 247 ms interval included 239 ms in the logic section of the world update and a 232 ms worker sample. Only 16 ms of main-thread CPU was recorded. The normal threaded renderer remains enabled.
