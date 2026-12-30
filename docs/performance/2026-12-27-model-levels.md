# Lighter soldiers where nobody can see the difference

A soldier of the games has 300 to 1,600 triangles, and a battle draws each one again into up to four shadow maps. From the camera's height most of those
triangles are smaller than a pixel, or than a texel of the shadow map. They cost the graphics card as much as large ones and cannot be seen. An asset pack
with more detailed soldiers makes this many times worse.

The simulation, the network and the replays are not involved. This is drawing only, the same in Original and Enhanced mode.

## What changed

- Members of hordes are drawn with the most detailed version of their model (`X`, `XM`, `XL`) whose average triangle still covers a pixel. The choice is made
  per soldier and per frame, from the model's own triangles and surface (`engine/src/Libraries/WWVegas/WW3D2/modellevels.h`), without a distance setting.
  Since 2026-12-28 the limit is 4 pixels, not one: `2026-12-28-model-levels-earlier.md`. The numbers below were measured with one pixel.
- The shadow maps draw the version whose average triangle covers a texel.
- A lighter file is used only when it shows the same soldier. The conditions, and the units that stay as they are, are in `docs/stops/S-7777.md`.

## Measured

i7-14700K (cores 8 to 19), its built-in graphics (Intel UHD 770), 1920x1080, Vulkan, no vsync, Original mode. The hordes fight each other on open ground and
fill the screen. Median frame of 4 s; the runs with and without alternated. "Normal" is the highest normal camera, "far" the 2.5x zoom-out. Without shadows
the gain comes from the picture alone; with shadows (Ultra High) from both.

The games' own models, 900 Corsairs of Umbar (1,604 / 1,036 / 534 triangles, two runs each):

| View | graphics card before | after | triangles before | after | main thread before | after |
|---|---|---|---|---|---|---|
| normal | 17.6 ms | 17.5 ms | 2.4 M | 2.4 M | 5.6 ms | 5.4 ms |
| far | 20.9 ms | 19.1 ms | 3.0 M | 2.2 M | 5.8 ms | 6.2 ms |
| normal, shadows | 29.0 ms | 26.7 ms | 11.5 M | 6.2 M | 7.3 ms | 6.9 ms |
| far, shadows | 31.0 ms | 28.0 ms | 9.1 M | 5.0 M | 7.7 ms | 6.6 ms |

An asset pack with a more detailed Gondor soldier (3,040 / 1,203 / 418 triangles, not published yet):

| Battle and view | graphics card before | after | triangles before | after |
|---|---|---|---|---|
| 1,200 soldiers, normal (two runs each) | 27.6 ms | 27.5 ms | 5.2 M | 5.2 M |
| 1,200 soldiers, far | 35.1 ms | 22.1 ms | 7.4 M | 3.0 M |
| 1,200 soldiers, normal, shadows | 45.2 ms | 37.1 ms | 25.4 M | 8.7 M |
| 1,200 soldiers, far, shadows | 48.1 ms | 30.8 ms | 20.4 M | 5.7 M |
| 5,000 soldiers, normal, shadows (one run each) | 114.4 ms | 64.3 ms | 113.9 M | 26.1 M |
| 5,000 soldiers, far, shadows | 127.3 ms | 63.1 ms | 81.2 M | 19.3 M |

The games' own Gondor soldier (386 triangles) needs 20.2 ms (normal, shadows) and 23.3 ms (far, shadows) for the same 1,200 soldiers. The detailed pack is
still slower than that: 1.8 times instead of 2.2 times in the normal view, and 1.3 times instead of 2.1 times in the far view.

Loading a map takes as long as before (355 to 382 ms in twelve headless loads, no difference). A unit type costs about 5 ms more when its first horde appears
and its lighter files are read (two types: 24 to 26 ms before, 33 to 37 ms after). Memory for buffers grows by up to 1 MB at 5,000 soldiers.

## Rules

- A mesh whose surfaces are blended and sorted keeps one batch: split over two batches it would no longer be drawn back to front.
- What a second camera shows (the caster's picture) stays the full model, because the size is known for the main camera only.
- `GameWorld.set_model_levels(false)` before `load_map` turns the choice off, for comparisons.

## Known

- Not measured on a dedicated graphics card. There the share of the triangles in a frame differs.
- In the normal view up close nothing is gained in the picture itself: the soldiers are large enough for their full model.
- The original Gondor soldier, the orc warriors, the Uruk-hai and some others gain nothing: their own lighter files have other materials.
