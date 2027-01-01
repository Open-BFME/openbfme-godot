# A cheaper picture in big battles

Work that was done every frame for nothing: the shadow map drew the whole map's army, the renderer built every model's draw records again because a texture
that never changes was set again, and the main thread went through every unit one by one after each simulation step.

The simulation, the network and the replays are not involved. All of this is client work, and the picture is the same as before.

## What limits a frame

A frame is finished when the slowest of three is: the graphics card, the main thread, the render thread.

- At 1,500 troops it is the render thread, a little ahead of the main thread.
- At 5,000 and more it is the main thread. The graphics card is never the slowest here.
- The Enhanced mode is slower mostly because of its picture, not its simulation. At 1,500 troops the Enhanced simulation alone cost about 6 % of the frame
  rate and the Enhanced picture 25 %. Nearly all of the picture's share was the renderer building every model's draw records again in every frame
  (below, "Textures that all shaders read"). The table in `2026-12-24-render-thread.md` compares within its rows only, so its 222 and 143 fps are not a measure of that.

## What changed

- **Textures that all shaders read.** Setting a texture global (`global_shader_parameter_set` with a sampler) makes Godot build every material that reads it
  again and mark every model that uses one of them as changed, also when it is the same texture. The Enhanced weather (`weather_fx.gd`, also in clear weather)
  and the blob shadows (`GodotBlobShadows.cpp`, shadow detail Low and Medium) did that in every frame. Now they set it once. With
  the Enhanced picture at 1,500 troops the render thread went from 11.7 to 8.5 ms a frame (both measured beside the same heavy outside load).
- **Moving textures.** The place of every moving texture was written to its material in every frame. In the battle that was 133 materials, of which one was in
  view. A material now gets it only while something drawn uses it, and has it in the frame that shows it again (`W3DInstancer::send_mappers`).
  Material updates went from 13 % of the render thread to under 2 %.
- **Shadow casters.** Every unit of the map was drawn into the shadow map, up to four times. Now only those whose shadow can fall on something in the
  picture are (`W3D_Shadow_Reaches` in `instancepack.h`, `docs/OBJECT_SHADOWS.md`). The others are not posed either.
- **Draw lists.** What a camera sees, which version of a model it needs, whose shadow it sees and the instances' records for the graphics card are worked
  out on the client job pool, in one pass over the units and one over the draws. The main thread hands the finished buffers to Godot. A batch whose content
  did not change is not written again when the camera moves.
- **Units after a simulation step.** A unit that starts another animation keeps its model, but was refreshed on the main thread as if it might not. It is
  now recognised and refreshed on the pool. In the battle of `perfclient_views_test.gd` 39 of 450 frames still have a unit for the main thread, before it
  was 443.
- **Fades, stealth looks, suspension and footsteps.** Units with nothing to do there are found on the pool. The ones with something to do are handled on the
  main thread in the same order as before.

## Measured

Intel i7-14700K (20 threads), Intel Arc A770, 1920x1080, Vulkan, no vsync, detail UltraHigh, `--auto --ai=2 --uber1=<troops> --seed=4711` on Fall Back, 15 seconds of
battle. Before and after ran in turns, and which one went first changed each round. The average of the pairs; the last column is the frame rate's gain in each pair.

This PC was never idle (other programs were building), so a pair counts only if they used fewer than 12 of the 20 threads during both battles: 32 of 38 pairs.

| Troops, mode | Frames a second | Lowest 1 % | p99 | Main thread | Render thread | Graphics card | Gain in each pair |
|---|---|---|---|---|---|---|---|
| 1,500 Original | 271 → 330 (1.22×) | 133 → 150 | 7.9 → 8.1 ms | 2.8 → 2.1 ms | 3.0 → 2.4 ms | 1.9 → 1.7 ms | 1.25, 1.02, 1.47, 1.21, 1.12 |
| 1,500 Enhanced | 235 → 279 (1.19×) | 123 → 130 | 8.6 → 8.9 ms | 2.9 → 2.7 ms | 3.9 → 2.9 ms | 2.2 → 2.1 ms | 1.21, 1.41, 0.79, 1.39, 1.11 |
| 5,000 Original | 114 → 151 (1.33×) | 58 → 70 | 19.1 → 15.1 ms | 7.9 → 5.5 ms | 5.1 → 3.9 ms | 4.0 → 3.1 ms | 1.46, 1.36, 1.19, 1.27, 1.36, 1.39 |
| 5,000 Enhanced | 113 → 135 (1.20×) | 54 → 61 | 20.4 → 19.9 ms | 7.6 → 6.3 ms | 5.8 → 4.2 ms | 4.0 → 3.7 ms | 1.23, 0.67, 1.45, 1.44 |
| 10,000 Original | 53 → 81 (1.54×) | 26 → 40 | 43.3 → 26.8 ms | 16.5 → 11.1 ms | 6.6 → 4.7 ms | 7.0 → 5.2 ms | 1.41, 1.23, 1.46, 1.55, 1.81, 1.65 |
| 10,000 Enhanced | 54 → 76 (1.40×) | 24 → 30 | 48.5 → 40.5 ms | 15.8 → 11.5 ms | 8.2 → 5.0 ms | 7.4 → 6.0 ms | 1.13, 1.52, 1.49, 1.47 |
| 1,500 Original, detail Medium | 192 → 289 (1.51×) | 103 → 130 | 9.7 → 7.7 ms | 3.6 → 2.4 ms | 4.6 → 2.7 ms | 2.1 → 1.4 ms | 1.46, 1.56 |

- Two pairs were slower after the change (0.79 and 0.67). Other programs used more of the processor in their second battle than in their first (10 threads against 4, 9 against 6).
  They count all the same.
- The lowest 1 % and the p99 at 1,500 troops, and the p99 at 5,000 in the Enhanced mode, did not change reliably.
- The number of triangles drawn went down by 62 to 66 % in every pair at UltraHigh. That is the shadow casters.
- "Enhanced" is the mode as players get it: its simulation and its picture.
- `w3d_viewer.tscn -- --bench=10000`, four pairs: 558 → 602, 335 → 418, 261 → 391, 342 → 413 fps.

The goal was two to three times the frame rate. This is not that: 1.2 times in a small battle, about 1.5 times in a huge one. What is left on the main thread is
spread over many parts, none of them as large as these were.

**Measure without the timers.** These runs are without `--perf`, and the battle script did not read `GameWorld.get_frame_timings` while it was timed. Reading it counted
every draw of the map, in every frame, about a tenth of the main thread's time. It is cheap now,
so against a build from before this change `--uber1` and `--perf` can show too large a gain. A round with them, beside less outside load, gave 1.46 (Original) and 1.59
times (Enhanced) at 10,000 troops.

When other programs take most of the processor the simulation falls behind its clock, the client then gets 5 threads instead of 20, and the frame rate at 5,000 troops
falls to 20 to 55, before and after this change.

## Rule for code that touches the renderer

Set a texture global only when it is another texture. A number or a vector may be set every frame.

## Tried and left out

- Lower priority for the simulation's worker threads: a tenth more frames at best, none at 1,500 troops, and a slower simulation on an overloaded PC (2.1
  instead of 2.8 steps a second at 5,000 troops).
- Waking only as many pool threads as a loop has chunks: no gain.
- A smaller client job pool: 6 threads instead of 20 made the client's part of a frame slower.

## Tests

- `engine/tests/test_perf_render_mt.cpp`: no caster whose shadow falls into a camera's view is left out (60 cameras); the draw buffers are the same from
  one loop, one thread and eight threads; every client frame of a fight with changing stealth looks, fades and a trebuchet is the same from the ordered
  walk, one thread and eight threads (needs the games' files).
- `godot/tests/shadow_caster_cull_test.gd`: the picture is byte for byte the same with and without the casters left out.
- `godot/tests/moving_texture_cull_test.gd`: a well out of view is left alone, and in view again its water is where it is without culling.
- `godot/tests/weatherfx_test.gd`: the weather hands its texture over once.
- `godot/tests/perfclient_views_test.gd`: every buffer, pose and state hash is the same after each frame with and without the pool.
