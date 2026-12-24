# Drawing on its own thread

`rendering/driver/threads/thread_model=2` (`godot/project.godot`): Godot's RenderingServer draws on a thread of its own on Linux and Windows. macOS keeps
one thread until it has been tried there. `--render-thread safe` (a Godot argument, before `--`) goes back to one thread for a run.

The simulation, the network and the replays are not involved: the logic never reads the renderer.

## Measured

i7-14700K, Arc A770, Vulkan, 2560x1440, no vsync, `--auto --uber1=1500` (about 1,820 living troops), other programs running on the machine. The rows are
separate sessions; compare within a row only.

| Run | one thread, average / 1% low fps | own thread, average / 1% low fps |
|---|---|---|
| Original simulation, Enhanced picture | 129 / 71 | 222 / 115 |
| Original simulation, Original picture | 160 / 91 | 279 / 141 |
| Enhanced simulation, Enhanced picture | 102 / 55 | 143 / 75 |

## Rules for code that touches the renderer

- A `RenderingDevice` call from the main thread is refused. Free such objects with `RenderThread::freeRids` (`GodotRenderThread.h`), after
  `RenderThread::waitForDrawnFrames` when an effect's callback could still be running.
- An effect (`CompositorEffect`) waits for the drawn frames when it is freed; without that Godot crashes. An effect written in GDScript draws from an
  object of its own that the render thread's callback keeps (`pro_lens_effect.gd`, `Passes`), not from `_render_callback`: a queued frame would call an
  object being deleted. `godot/tests/render_thread_effects_test.gd` frees every effect in mid-frame.
- The render thread may be a frame behind. State that a callback needs for one frame goes with that frame's commands (`call_on_render_thread` from
  `frame_pre_draw`), not through a frame counter (`GammaCompositeEffect::frameBegin`).
- An `Image` given to a texture is the renderer's from then on: make a new one for the next update.
- A `Texture2DRD` that the render thread fills needs its `get_rid()` called once on the main thread first. Otherwise both threads can make its texture, and
  the materials keep the empty one (models that are never drawn; `glow_test.gd`, the whip case).
- Every font needs `generate_mipmaps`. Without it Godot 4.7 uploads a glyph atlas from the image it is still drawing glyphs into: "p_image is empty" on
  Vulkan, a crash on Compatibility.
- `RenderingServer` getters each frame (`viewport_get_measured_render_time_gpu`, `viewport_get_render_target`) make both threads wait for each other: read
  them on the render thread.
- A test that reads the picture after `frame_post_draw` waits two `process_frame`s first.

## Known

- At exit Godot 4.7.2 prints "This function (finalize) can only be called from the render thread", also for an empty project.
- Godot calls the separate thread experimental and warns once at the start.
