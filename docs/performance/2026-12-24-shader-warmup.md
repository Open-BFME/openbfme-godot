# Shaders are built behind the loading screen

The long stops in battles were graphics pipelines built when something was drawn for the first time: an effect, a buff's glow, a damaged building, a unit
seen through a building, a banner. `GameWorld::warm_shaders` now draws the shaders the match can need once, on a tiny mesh, while the loading screen is up
(`engine/src/GodotDevice/GodotShaderWarmup.h`). The list comes from the models that `prewarm_match_models` finds for the match's players, their objects'
states and upgrades, and from the particle system templates. Horde members and banner carriers were missing from that list and are in it now.

The simulation, the network and the replays are not involved.

## Measured

i7-14700K, Arc A770, Vulkan, no vsync, other programs running on the machine. "Cold" is an empty shader cache, as after an installation or a driver update.

| Run | before | with the warm-up |
|---|---|---|
| Scripted match against three AI players, 1920x1080, cold: 10 s windows with a frame over 50 ms | 16 of 62 | 6 of 61 and 10 of 61 (two runs, the second with tests running beside it) |
| The same: worst frame | 4605 ms | 80 ms |
| 1,820 troops, 2560x1440, 60 s, cold: worst frame | 538 ms in one run, 68 to 190 ms in others | 35 to 62 ms (four runs) |
| The same: average / 1% low fps | 216 to 221 / 120 to 128 | 218 to 224 / 130 to 132 |
| Load, cold | about 3 s | about 13 s |
| Load, first match after a start of the game | about 3 s | about 4.5 s |
| Load, further matches of the same session (two players, the same map) | not measured | about 1.2 s, 0.3 s of it the warm-up |

## Rules

- A new drawing path with its own shader adds that shader to `warm_shaders` with the vertex layout and instancing it is drawn with. A pipeline belongs to
  all three. `godot/tests/shader_warmup_test.gd` counts the pipelines a small battle waits for: 0; with `OPENBFME_NO_SHADER_WARMUP=1` it is 12.
- Shadow pipelines are built for the shadow map's depth format, so the project starts with the 32-bit one that `object_shadows.gd` sets in every match.
- The load stops the warm-up after 15 s. In a network game it stops after 8 s, or 12 s after the load began: the other players hear nothing from a
  loading game and show the "waiting for players" screen after 20 s. `shader_warmup.left` in the load's report is what was left; it is built when
  first drawn, and the next load gets further.
- `OPENBFME_NO_SHADER_WARMUP=1` turns it off, for comparisons.

## Known

- The Compatibility renderer has no warm-up. It took about 15 s at every start of the game, also with a full cache, and with a full cache its battles have
  no such stops without it (worst frame 45 ms). The first battle with an empty cache still stops there, up to 0.5 s.
- About once a minute one frame of 40 to 70 ms remains on the machine above, inside the Intel Vulkan driver (it maps a new memory pool).
- At 5,000 troops and more the frames that take over a logic step reach 20 to 30 ms.
