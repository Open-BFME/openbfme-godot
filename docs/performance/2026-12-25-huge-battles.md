# Frames in battles of 5,000 and more troops

The logic runs five steps a second on its own thread. In a big battle the one render frame that takes over a new step took about twice as long as its
neighbours, because every job that is due once per step ran in it, most of them walking every object of the battle on the main thread. That is the regular
small hitch players saw at 5,000 troops.

The simulation, the network and the replays are not involved. Everything below is client work, and except for the last point it gives the same result as
before.

## What changed

- The walks that look for a few drawables or objects among thousands (radar attacks, icons over units, attached effects, footsteps, decal shadows,
  streaks) ask them on the client job pool. Only the ones with something to do are then handled on the main thread, in the same order as before.
- The hero list reads the objects that are new since the last step and no longer sorts all of them.
- Values that depend only on an object's template (its announcer events, its ambient sounds) are looked up once.
- The members of the crowd sounds are counted side by side, one job per `LargeGroupAudioMap`.
- With 2,000 or more objects, the sounds that follow the objects' states are updated one render frame after the frame that takes over a step. The delay is
  one render frame, never two in a row (`GameWorld::heldClientWork`).

## Measured

i7-14700K (cores 0 to 15), Arc A770, 1920x1080, Vulkan, no vsync, Original mode, `--uber1=<troops>` for 40 s. The runs of before and after alternated
on the same machine; other programs were running.

| Battle | average fps before | after | 1% low before | after | 99th percentile frame before | after |
|---|---|---|---|---|---|---|
| 5,000 troops (two runs each) | 142, 133 | 155, 168 | 65, 60 | 92, 101 | 15.4 ms, 16.8 ms | 10.9 ms, 9.9 ms |
| 8,000 troops (two runs each) | 76, 80 | 103, 102 | 36, 35 | 64, 63 | 28.0 ms, 29.0 ms | 15.7 ms, 15.8 ms |
| 5,000 troops, Enhanced mode | 123 | 168 | 59 | 101 | 17.0 ms | 9.9 ms |
| 1,500 troops | 334 | 319 | 189 | 187 | 5.3 ms | 5.4 ms |
| 1,500 troops, another game running on the same GPU (two runs each) | 154, 151 | 153, 155 | 100, 100 | 99, 101 | 10.0 ms, 10.0 ms | 10.1 ms, 9.9 ms |

At 1,500 troops nothing was gained. The runs do not show a loss either, but the first pair (334 and 319) is a single run each. One more pair was thrown
away: the other game started between its two runs.

## Rules

- A thread of the client job pool has no world context: a `thread_local` store such as `TheExperienceLevelSystem` is null there (`Common/JobSystem.h`). A
  parallel walk takes such a pointer from the main thread first, or leaves the question to the main thread. `engine/tests/test_perf_huge_battle.cpp`
  compares the walks with 1 and with many threads.
- Object ids are not always the object list's order: a siege tower's crew is listed before the tower that made it.

## Known

- Applying a step's events (new model states and animations, about 2 ms at 8,000 troops) is still one job in one frame.
- One frame of 40 to 70 ms in most 40 s runs remains, before and after, on the machine above. In the run where it was traced, the Intel Vulkan driver was
  allocating memory for its command buffers.
