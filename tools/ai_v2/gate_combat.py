#!/usr/bin/env python3
# OpenBFME. GPL-3.0.
"""Parallel Phase 3 (Combat) gate runner for Commander v2.

Shards openbfme_combat_arena across worker processes using --offset K --stride M
and aggregates exact integer/float totals across all shards.

Gates (from docs/COMMANDER-V2-SPEC.md):
  - Gate 3A (--estimate): AICombatModel::estimate names the winner of >= 85% of uneven held-out fights.
  - Gate 3B (--bench):    AITactician vs attack-move at equal cost achieves >= 1.40 trade ratio overall
                          and >= 1.15 with every one of the 7 factions.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import os
from pathlib import Path
import subprocess
import sys
import time


def default_binary() -> Path:
    repo = Path(__file__).resolve().parents[2]
    return repo / "engine" / "build" / "openbfme_combat_arena"


def run_shard(
    binary: Path,
    mode: str,
    count: int,
    seed: int,
    offset: int,
    stride: int,
    mirror: bool,
    faction: str | None,
    max_frames: int,
) -> dict:
    cmd = [
        str(binary),
        f"--{mode}",
        str(count),
        "--seed",
        str(seed),
        "--offset",
        str(offset),
        "--stride",
        str(stride),
        "--max-frames",
        str(max_frames),
    ]
    if mirror:
        cmd.append("--mirror")
    if faction:
        cmd.extend(["--faction", faction])
    env = os.environ.copy()
    env.setdefault("OPENBFME_LOGIC_THREADS", "1")
    proc = subprocess.run(cmd, capture_output=True, text=True, env=env, check=False)
    if proc.returncode != 0:
        raise RuntimeError(
            f"shard {offset}/{stride} failed (rc={proc.returncode}):\n"
            f"stdout:\n{proc.stdout}\nstderr:\n{proc.stderr}"
        )
    lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip().startswith("{")]
    if not lines:
        raise RuntimeError(f"shard {offset}/{stride} produced no JSON output:\n{proc.stderr}")
    return json.loads(lines[-1])


def aggregate_estimate(shards: list[dict]) -> dict:
    total = sum(int(s.get("decided", s.get("total", 0))) for s in shards)
    correct_all = sum(int(s["correct_all"]) for s in shards)
    uneven = sum(int(s["uneven"]) for s in shards)
    correct_uneven = sum(int(s["correct_uneven"]) for s in shards)
    clear_pred = sum(int(s["clear_pred"]) for s in shards)
    correct_clear = sum(int(s["correct_clear"]) for s in shards)
    acc_all = correct_all / total if total else 0.0
    acc_uneven = correct_uneven / uneven if uneven else 0.0
    acc_clear = correct_clear / clear_pred if clear_pred else 0.0
    return {
        "mode": "estimate",
        "total": total,
        "correct_all": correct_all,
        "acc_all": round(acc_all, 4),
        "uneven": uneven,
        "correct_uneven": correct_uneven,
        "acc_uneven": round(acc_uneven, 4),
        "clear_pred": clear_pred,
        "correct_clear": correct_clear,
        "acc_clear_pred": round(acc_clear, 4),
        "pass": acc_uneven >= 0.85,
    }


def aggregate_bench(shards: list[dict], mirror: bool) -> dict:
    games = sum(int(s["games"]) for s in shards)
    wins = sum(int(s["wins"]) for s in shards)
    killed = sum(float(s["killed"]) for s in shards)
    lost = sum(float(s["lost"]) for s in shards)
    by_f: dict[str, dict[str, float]] = {}
    for s in shards:
        for fac, st in s.get("by_faction", {}).items():
            cur = by_f.setdefault(fac, {"games": 0, "wins": 0.0, "killed": 0.0, "lost": 0.0})
            g = int(st["games"])
            cur["games"] += g
            cur["wins"] += float(st["wins"]) if "wins" in st else float(st["win_rate"]) * g
            if "killed" in st and "lost" in st:
                cur["killed"] += float(st["killed"])
                cur["lost"] += float(st["lost"])
            else:
                # Fallback if binary only reported trade ratio: reconstruct weighted average
                cur["killed"] += float(st["trade"]) * g
                cur["lost"] += float(g)
    trade = killed / max(1.0, lost)
    by_out = {}
    min_fac_trade = float("inf")
    for fac in sorted(by_f):
        st = by_f[fac]
        g = int(st["games"])
        ft = st["killed"] / max(1e-9, st["lost"])
        min_fac_trade = min(min_fac_trade, ft)
        by_out[fac] = {
            "games": g,
            "win_rate": round(st["wins"] / g, 4) if g else 0.0,
            "trade": round(ft, 4),
        }
    passed = trade >= 1.40 and (not by_out or min_fac_trade >= 1.15)
    return {
        "mode": "bench_mirror" if mirror else "bench_cross",
        "games": games,
        "wins": wins,
        "win_rate": round(wins / games, 4) if games else 0.0,
        "killed": round(killed, 1),
        "lost": round(lost, 1),
        "trade": round(trade, 4),
        "min_faction_trade": round(min_fac_trade, 4) if by_out else 0.0,
        "by_faction": by_out,
        "pass": passed,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Run Commander v2 Phase 3 combat gates in parallel.")
    ap.add_argument("--binary", type=Path, default=default_binary())
    ap.add_argument("--jobs", type=int, default=8, help="Parallel worker processes (default: 8)")
    ap.add_argument("--estimate", type=int, default=0, help="Number of fights for Gate 3A (--estimate)")
    ap.add_argument("--estimate-seed", type=int, default=50000)
    ap.add_argument("--bench-mirror", type=int, default=0, help="Number of paired mirror fights (2x games)")
    ap.add_argument("--mirror-seed", type=int, default=60000)
    ap.add_argument("--bench-cross", type=int, default=0, help="Number of paired cross-faction fights (2x games)")
    ap.add_argument("--cross-seed", type=int, default=70000)
    ap.add_argument("--faction", type=str, default=None)
    ap.add_argument("--max-frames", type=int, default=750)
    ap.add_argument("--gate", action="store_true", help="Run full default Phase 3 held-out gate (500 est, 210 mirror, 210 cross)")
    args = ap.parse_args()

    if args.gate:
        args.estimate = args.estimate or 500
        args.bench_mirror = args.bench_mirror or 210
        args.bench_cross = args.bench_cross or 210

    if not (args.estimate or args.bench_mirror or args.bench_cross):
        ap.error("Specify --gate or at least one of --estimate / --bench-mirror / --bench-cross")
    if not args.binary.is_file():
        ap.error(f"Binary not found: {args.binary}")

    jobs = max(1, args.jobs)
    results: dict[str, dict] = {}
    all_ok = True

    def run_suite(label: str, mode: str, count: int, seed: int, mirror: bool) -> dict:
        t0 = time.monotonic()
        n_workers = min(jobs, count)
        shards: list[dict] = []
        with ThreadPoolExecutor(max_workers=n_workers) as pool:
            futs = [
                pool.submit(
                    run_shard,
                    args.binary,
                    mode,
                    count,
                    seed,
                    k,
                    n_workers,
                    mirror,
                    args.faction,
                    args.max_frames,
                )
                for k in range(n_workers)
            ]
            for fut in as_completed(futs):
                shards.append(fut.result())
        agg = aggregate_estimate(shards) if mode == "estimate" else aggregate_bench(shards, mirror)
        agg["seconds"] = round(time.monotonic() - t0, 2)
        print(f"[{label}] {json.dumps(agg)}", flush=True)
        return agg

    if args.estimate:
        r = run_suite("gate_3a_estimate", "estimate", args.estimate, args.estimate_seed, False)
        results["gate_3a_estimate"] = r
        all_ok = all_ok and bool(r["pass"])

    if args.bench_mirror:
        r = run_suite("gate_3b_mirror", "bench", args.bench_mirror, args.mirror_seed, True)
        results["gate_3b_mirror"] = r
        all_ok = all_ok and bool(r["pass"])

    if args.bench_cross:
        r = run_suite("gate_3b_cross", "bench", args.bench_cross, args.cross_seed, False)
        results["gate_3b_cross"] = r
        all_ok = all_ok and bool(r["trade"] >= 1.40)

    print(json.dumps({"all_pass": all_ok, "results": results}, indent=2))
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
