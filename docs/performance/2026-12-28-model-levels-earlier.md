# Lighter soldiers already at the normal camera height

Since `2026-12-27-model-levels.md` a horde member is drawn with the most detailed version of its model whose average triangle still covers a pixel. That
helps in the shadow maps and when the camera is zoomed out. At the normal camera height a detailed soldier from an asset pack was still drawn with his full
model: his average triangle covers 3.5 pixels there, in the middle of a 1920x1080 picture.

The simulation, the network and the replays are not involved. This is drawing only, the same in Original and Enhanced mode.

## What changed

- The limit in the picture is 4 pixels per triangle instead of one (`W3D_MODEL_LEVEL_PIXELS` in `engine/src/Libraries/WWVegas/WW3D2/modellevels.h`).
- The limit in the shadow maps stays at one texel. The picture magnifies a shadow, so a coarser outline would show.

## Why 4

One moment of a battle, drawn with the full models everywhere and with a limit of 1, 4 and 6 pixels, at 1920x1080 with Ultra High shadows, in front of an
empty background. The table shows how many pixels of the picture differ from the full models by more than 16 of 255, and by more than 48.

| Camera | Units | limit 1 | limit 4 | limit 6 |
|---|---|---|---|---|
| 200 | detailed Gondor soldiers (3,040 / 1,203 / 418 triangles) | 0.62 %, 0.00 % | 0.63 %, 0.00 % | 1.46 %, 0.26 % |
| 300, the highest normal camera | the same | 0.27 %, 0.00 % | 1.58 %, 0.40 % | 3.34 %, 0.96 % |
| 750, the 2.5x zoom-out | the same | 0.60 %, 0.18 % | 2.17 %, 0.65 % | 2.17 %, 0.65 % |
| 200 | the games' own Corsairs, wildmen and Lorien warriors | 0.28 %, 0.00 % | 0.28 %, 0.00 % | 0.28 %, 0.00 % |
| 300 | the same | 0.09 %, 0.00 % | 0.42 %, 0.11 % | 2.14 %, 0.67 % |
| 750 | the same | 0.52 %, 0.16 % | 1.84 %, 0.57 % | 1.84 %, 0.57 % |

Side by side and enlarged, the Gondor soldiers also on real ground, no difference was seen at any of the three limits. The full models drawn twice give the
same picture, and a part of each number comes from the shadows. 4 is the smallest of the tried limits that helps at the normal height (3.5 pixels in the
middle, fewer towards the top). 6 would also exchange the games' own Corsairs in the middle of the picture, for little gain.

At the normal height about two thirds of the detailed soldiers in the picture are drawn with a lighter version. Of the games' own units few are, all of them
towards the top: 25 of 423 in the picture above, about 110 of 750 in the battle of Corsairs below. Up close (camera 120) every one keeps the full model. At
the 2.5x zoom-out nearly all of them use the lightest version, where most used the middle one before.

## Measured

i7-14700K (cores 8 to 19), its built-in graphics (Intel UHD 770), 1920x1080, Vulkan, no vsync, Original mode: the graphics card's time per frame. The hordes
fight each other on open ground and fill the screen. Each run takes the median frame of 4 s per view, and the runs alternated. The tables show the median
run and, in brackets, the fastest and the slowest. "Normal" is the highest normal camera, "far" the 2.5x zoom-out, shadows are Ultra High. "Before" is the
limit of one pixel.

1,200 Gondor soldiers of a detailed asset pack (3,040 / 1,203 / 418 triangles, not published yet), three runs each:

| View | before | after | the games' own soldier (386 triangles) | triangles before | after |
|---|---|---|---|---|---|
| normal | 28.2 ms (28.0 to 28.2) | 22.0 ms (21.9 to 22.2) | 13.3 ms (13.1 to 14.0) | 5.2 M | 3.3 M |
| far | 22.4 ms (22.3 to 22.4) | 15.8 ms (15.6 to 15.9) | 15.5 ms (15.3 to 16.8) | 3.0 M | 1.1 M |
| normal, shadows | 37.7 ms (37.4 to 38.4) | 31.5 ms (31.3 to 31.8) | 21.1 ms (20.6 to 21.6) | 8.7 M | 6.9 M |
| far, shadows | 31.0 ms (30.9 to 31.0) | 24.5 ms (24.4 to 24.5) | 23.6 ms (23.3 to 24.4) | 5.6 M | 3.9 M |

5,000 of them, three runs each. Other programs kept the processor busy, so these runs differ more:

| View | before | after | the games' own soldier (386 triangles) | triangles before | after |
|---|---|---|---|---|---|
| normal | 47.6 ms (43.6 to 48.7) | 32.5 ms (31.1 to 32.6) | 17.2 ms (15.5 to 18.5) | 10.0 M | 5.1 M |
| far | 48.4 ms (45.1 to 49.1) | 29.5 ms (28.9 to 36.6) | 25.2 ms (23.7 to 26.4) | 8.8 M | 3.4 M |
| normal, shadows | 76.5 ms (64.8 to 81.8) | 57.0 ms (56.4 to 61.1) | 33.8 ms (33.5 to 37.2) | 26.9 M | 21.3 M |
| far, shadows | 70.7 ms (65.0 to 72.3) | 47.4 ms (42.6 to 47.7) | 41.7 ms (39.4 to 43.5) | 18.9 M | 12.6 M |

The games' own models, 900 Corsairs of Umbar (1,604 / 1,036 / 534 triangles), two runs each. The normal view does not change beyond the noise, because few of
them are exchanged there:

| View | before | after | triangles before | after |
|---|---|---|---|---|
| normal | 19.3 ms (18.0 to 20.6) | 19.8 ms (19.2 to 20.3) | 2.4 M | 2.3 M |
| far | 20.8 ms (19.4 to 22.3) | 18.7 ms (18.5 to 18.9) | 2.2 M | 1.0 M |
| normal, shadows | 29.3 ms (27.2 to 31.3) | 30.1 ms (29.7 to 30.6) | 5.9 M | 6.1 M |
| far, shadows | 30.0 ms (28.0 to 32.0) | 27.9 ms (26.8 to 29.0) | 4.9 M | 3.9 M |

The time of the main thread did not change beyond the noise (4 to 6 ms with 1,200 soldiers).

## Known

- A higher resolution or render scale keeps the detailed versions longer, because the rule counts pixels.
- The original Gondor soldier, the orc warriors, the Uruk-hai and some others gain nothing: their own lighter files have other materials.
- Not measured on a dedicated graphics card.
