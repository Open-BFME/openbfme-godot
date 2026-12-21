# Retail Replay Tools (`tools/replay/`)

Stdlib-only tools for inspecting retail Rise of the Witch-king 2.01 / BFME2 1.06 replays (`*.BfME2Replay`) and comparing OpenBFME headless match telemetry against retail or across builds/modes.

## `rotwk_replay.py`

Parses retail `BFME2RPL` replay files (header, `game_options`, all 8 slots including AI tiers `E`/`M`/`H`/`B`, typed command stream, and `MSG_LOGIC_CRC` checkpoints):

```sh
python3 tools/replay/rotwk_replay.py path/to/match.BfME2Replay [--json] [--messages 50]
```

## `replay_diff.py`

Two subcommands:

1. **`audit`** — Audits a retail `.BfME2Replay` against OpenBFME's live `GameLogicDispatch` handler registrations (`engine/src/GameLogic/` & `GameNetwork/`), listing exact command coverage, unhandled `MSG_*` types (with first frame and issuing players), stream-control messages, per-player command totals, slot/AI setup, and retail CRC checkpoints:

```sh
python3 tools/replay/replay_diff.py audit path/to/match.BfME2Replay \
  --out-json workspace/reports/audit.json --out-md workspace/reports/audit.md
```

2. **`diff`** — Compares two OpenBFME telemetry JSONL runs (e.g. Original vs. Enhanced, Commit A vs. Commit B, or two AI difficulty runs) or one telemetry run against a retail `.BfME2Replay`'s CRC timeline, pinpointing the exact first divergent frame per hash and per gameplay metric (`money`, `cp_used`, `structures`, `units`, `hordes`, `heroes`, template counts, 2D/3D position drift, player metadata):

```sh
python3 tools/replay/replay_diff.py diff run_a.jsonl run_b.jsonl \
  [--retail path/to/match.BfME2Replay] --out-json diff.json --out-md diff.md

python3 tools/replay/replay_diff.py diff openbfme.jsonl \
  --retail path/to/match.BfME2Replay --out-md diff.md
```
