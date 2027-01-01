# Retail Replay Tools (`tools/replay/`)

Stdlib-only tools for inspecting retail Rise of the Witch-king 2.01 / BFME2 1.06 replays (`*.BfME2Replay`) and comparing OpenBFME headless match telemetry against retail or across builds/modes.

## `rotwk_replay.py`

Parses retail `BFME2RPL` replay files (header, `game_options`, all 8 slots including AI tiers `E`/`M`/`H`/`B`, typed command stream, and `MSG_LOGIC_CRC` checkpoints):

```sh
python3 tools/replay/rotwk_replay.py path/to/match.BfME2Replay [--json] [--messages 50]
```

## `replay_diff.py`

Three subcommands:

1. **`audit`** — Audits a retail `.BfME2Replay` against OpenBFME's live `GameLogicDispatch` handler registrations (`engine/src/GameLogic/` & `GameNetwork/`), listing exact command coverage, unhandled `MSG_*` types (with first frame and issuing players), stream-control messages, per-player command totals, slot/AI setup, and retail CRC checkpoints:

```sh
python3 tools/replay/replay_diff.py audit path/to/match.BfME2Replay \
  --out-json workspace/reports/audit.json --out-md workspace/reports/audit.md
```

2. **`diff`** — Compares two OpenBFME telemetry JSONL runs (e.g. Original vs. Enhanced, Commit A vs. Commit B, or two AI difficulty runs) or one telemetry run against a retail `.BfME2Replay`'s CRC timeline, pinpointing the exact first divergent frame per hash and per gameplay metric (`money`, `cp_used`, `structures`, `units`, `hordes`, `heroes`, template counts, 2D/3D position drift, player metadata, `new_stops`):

```sh
python3 tools/replay/replay_diff.py diff run_a.jsonl run_b.jsonl \
  [--retail path/to/match.BfME2Replay] --out-json diff.json --out-md diff.md

python3 tools/replay/replay_diff.py diff openbfme.jsonl \
  --retail path/to/match.BfME2Replay --out-md diff.md
```

3. **`run`** — Drives `openbfme_peer --retail-replay` headlessly on a retail `.BfME2Replay`, collects deterministic telemetry JSONL, and diffs it against retail CRC checkpoints (or compares Original vs. Enhanced via `--compare-uber`, or two builds via `--peer-b`):

```sh
python3 tools/replay/replay_diff.py run path/to/match.BfME2Replay \
  --peer path/to/openbfme_peer --compare-uber --max-frames 600 \
  --out-json workspace/reports/run_diff.json --out-md workspace/reports/run_diff.md
```

`openbfme_peer` also supports `--solo` for headless offline AI-vs-AI skirmish telemetry without networking:

```sh
openbfme_peer --solo --map "maps/map mp evendim/map mp evendim.map" --seed 1234 \
  --slot "hard,FactionMen,0,0" --slot "brutal,FactionMordor,1,1" --frames 600 \
  --telemetry workspace/reports/solo.jsonl --telemetry-interval 50
```

### Per-draw and per-object logs

To find the first difference between two runs of the same game (two builds, two platforms, or a trace of the original game), `--solo` can write everything the logic draws and every position it reaches:

```sh
openbfme_peer --solo --map "maps/map mp evendim/map mp evendim.map" --seed 1234 --rng rotwk --lobby-rules \
  --slot "human,FactionMen,1,0" --slot "brutal,FactionMordor,2,1" --frames 600 \
  --draw-log workspace/reports/draws.txt --object-log workspace/reports/objects.txt
```

- `--draw-log`: one line per logic RNG draw, `frame I|R low high result file:line` (`I` integer, `R` real), from the first object on. Draws of the setup (a random faction, colour or start position) come before that and are not in it.
- `--object-log`: one line per object and frame, `frame id template x y z`, in the logic's object list order.
- `--lobby-rules`: starts the game with the skirmish lobby's default rules (1000 resources, command point factor 100, custom and ring heroes allowed), as a game started from the menu has them. Without it the setup has no rule block and `--cash` (default 1500) is the starting cash. Also accepted with `--host` and `--lan-host`.

Both logs only read the game: its state hashes are the same with and without them. The object log grows by one line per object and frame, so keep `--frames` short.
