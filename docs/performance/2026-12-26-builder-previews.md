# First placement and opening models on local Skirmish loads

The placement renderer owns translucent instancers per cursor slot. The world's
ordinary model cache cannot supply those. Collect each local starting command
set once and prepare its construction buttons, including castle layout pieces,
when attaching the HUD. Reuse the same model lookup on the first selection
and on repeat visits. Actual drawables, transforms, colours, scripts and
placement validation still run on demand. The existing parking limit applies.
Later command sets and unanticipated model variants retain the live path.

The world separately prepares the initial and construction states for each
starting builder in its owner's palette. Initial spell-book choices also supply
direct spawn candidates. This reads names without casting anything, creating
simulation objects or rolling the creation lists.

## Recheck

In a rendered local Skirmish, run with the following user arguments after
`--` and use the two-player Argonath map.

```
--auto --seed=9295 --faction=FactionMordor --opponents=1 --ai=5 "--map=maps/map mp argonath/map mp argonath.map" --play1=buildperf --buildperf-count=9 --buildperf-budget=33 --buildperf-warm=1
```

The warm check requires the cumulative model count to stay exactly at its
pre-selection value through each first placement. The existing CPU budget
measures the moving preview over idle. It does not measure display latency.

## Local measurements

Windows, RotWK Original, Godot 4.7.2, Vulkan on Iris Xe, windowed 1280 x 720,
AA off, dummy audio. Tournament Hills, seed 9295, Mordor with seven Brutal
opponents and allies split 4v4. Both builds included #783 and the independent
tint fix from #805. A local probe sampled consecutive frame_post_draw times
from entry to gameplay, with no clicks for 13 seconds.

| First 13 seconds | Before | With preload |
| --- | ---: | ---: |
| Median interval (ms) | 16.59 | 16.54 |
| 95th percentile (ms) | 18.29 | 18.00 |
| 99th percentile (ms) | 30.93 | 25.80 |
| Longest interval (ms) | 256.90 | 41.90 |
| Intervals over 33 ms | 7 | 3 |
| Intervals over 50 ms | 5 | 0 |
| Viewport GPU time, 95th percentile (ms) | 12.31 | 13.79 |

Both runs started with 176 objects and state hash 3388128691. The native
load report grew from 4.71 to 7.44 seconds, including 3.27 seconds for 155
additional construction variants in the latter run. The HUD separately spent
0.57 seconds on placements while the last submitted cards showed 100%.
Other runs took about 1.7 seconds for the same 155 variants. These are
individual runs on a machine with variable contention and warm driver caches.

The input probe selected a builder and clicked each construction button, then
moved the pointer onto the map and cancelled. The control built three models
for the first Troll Cage and reached 28 after the Fortress. With preloading
all 28 were already present and all nine choices left that count unchanged.

## Release to preview

Model reuse alone still left clicks queued until the next APT movie step.
For example the Orc Pit took 47.5 ms after release even with the model
cached. Two post-draw callbacks still had an empty cursor while the logic
was available. The third had the Orc Pit, with 0.12 ms of ghost work.
A matching left press and release on a construction button now drains
the ordinary APT input queue in order on release. It does not advance
movie time, invoke a command directly, bypass the worker gate or change
the simulation tick. Focus loss and modal entry clear the tracked press.

The probe timestamped left release, moved the pointer onto the map and
checked each frame_post_draw for a drawn instance in any placement slot.
The timer ends at the callback, before physical display latency. In the
final eight-player run Troll Cage took 12.3 ms and Fortress took 19.5 ms.
Eight of nine choices took 8.1 to 19.8 ms. Mumakil Pen took 55.1 ms. In
that case the logic was busy at release and the HUD had to defer input.
The drawing path spent 0.2 ms on the preview. Keep the worker safety gate.
These timings include frame scheduling and can vary under contention.

That final run recorded 27.43 ms as the longest interval in the first
13 seconds, 5.19 seconds in the native load report, 1.59 seconds of that
on the 155 construction models, and a separate 0.51 seconds in HUD warm-up.
The 33 ms goal is not guaranteed under contention.

## First use of local spell models

In a rendered local Skirmish the warm-up reads the cast bar, including later
tiers. It prepares direct models and one level of death lists for invisible
summon objects. Other players retain the affordability filter. No creation
list is executed. No power points or simulation state are changed.

Local verification used the Windows Vulkan build with the presentation
changes from #819, #820 and #823. The RotWK Mordor test bought the tree
using the existing 200-point test grant. Cast on dry land near the same
shore in fresh matches. Each cast produced its object and went on cooldown.
The model trace before the change recorded first-use creation of the arrow,
summon and meteor models. After the change none were created during the
cast windows. No other factions or BFME2 were tested for this follow-up.

| Power | Longest frame during cast before | After |
| --- | ---: | ---: |
| Arrow Volley | 246 ms | 54 ms |
| Balrog | 276 ms | 64 ms |
| Rain of Fire | 270 ms | 32 ms |

These are single samples with variable machine load. The spawn model pass
grew from four models in 210 ms to ten in 758 ms. A destroyed lair's
treasure appeared during the baseline Rain of Fire window and before the
second window, so the last row also includes that timing difference. The
treasure model still took 154 ms. The existing render thread finalization
error occurred on test exit in both runs.
