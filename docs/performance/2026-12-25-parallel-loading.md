# Overlapping terrain and scenery on local Skirmish loads

The owner starts one CPU task for the terrain atlas, mesh arrays and composite records. These depend on one another in that order. During that work the owner requests the terrain shader and prepares the static scenery models and their textures off-tree. The owner joins the task before creating terrain resources and attaches the scenery in its usual place after terrain, weather and glow. Simulation, scene operations, Godot resources and callbacks stay on their existing threads.

This applies to local Skirmish with `warm_match_view` enabled. The native match option `parallel_loading: false` or a single client thread selects the serial path. Network matches and War of the Ring battles keep the serial path. Weighted progress counts terrain milestones and completed scenery batches separately. Add `terrain_ms` and `static_layer_ms` for the combined elapsed cost. The nested scenery interval is excluded from `terrain_ms`. In the terrain detail, `scenery_overlap_ms` measures the intersection of the two work intervals, and `terrain_wait_ms` measures time at the join.

## Local comparison

Four separate windowed processes, each with one restart, in the order below. Same integrated test build, RotWK Original, Argonath, seed 9295, Windows, Godot 4.7.2, Vulkan Forward+, Intel Iris Xe, 1280 × 720, dummy audio. Only the native parallel loading option changed. The first frame is the first frame_post_draw in PLAYING, measured from match start or restart confirmation, including teardown on restart. Frame samples cover the next five seconds. CPU and GPU values are Godot viewport render times, separate from the full interval between frames.

| Run | First frame (s) | Terrain + scenery (ms) | Overlap (ms) | Model preload (ms) | Frame p95 / max (ms) | Viewport CPU / GPU p95 (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Serial 1 | 9.69 | 3093 | 0 | 1994 | 18.7 / 538.3 | 1.40 / 12.50 |
| Parallel 1 | 8.42 | 987 | 101 | 1468 | 18.3 / 23.1 | 1.80 / 13.73 |
| Parallel 2 | 5.39 | 723 | 146 | 1241 | 19.1 / 135.7 | 1.70 / 13.70 |
| Serial 2 | 11.02 | 1718 | 0 | 3055 | 18.0 / 60.1 | 1.91 / 12.06 |
| Serial 1 restart | 11.78 | 943 | 0 | 407 | 17.5 / 19.4 | 1.61 / 10.48 |
| Parallel 1 restart | 7.80 | 725 | 398 | 383 | 17.9 / 90.6 | 1.71 / 12.77 |
| Parallel 2 restart | 11.79 | 1365 | 422 | 943 | 18.5 / 21.6 | 2.19 / 14.53 |
| Serial 2 restart | 11.96 | 2078 | 0 | 1354 | 17.5 / 19.7 | 1.81 / 12.33 |

All eight starts produced the same initial hash (1068119018). Host load varied substantially even during unrelated operations such as model preload. These samples demonstrate concurrent work but cannot establish a reliable end-to-end speedup. There were still isolated long frames. Both variants logged a render-thread finalization error at process exit.

## Regression test

With retail installs configured, run `godot --headless --path godot --script res://tests/parallel_loading_test.gd`. Repeat with `OPENBFME_CLIENT_THREADS=1` to exercise fallback. The test compares scene order, terrain and scenery reports, starting objects, errors and simulation hashes across both paths and checks progress through the native handoff.
