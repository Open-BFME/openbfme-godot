#!/usr/bin/env python3
# OpenBFME. GPL-3.0.
"""The gate of Commander v2's phase 4: whole matches, one against one, against each of the retail levels.

    gate_strategy.py --rounds 4 --pool local=14 --out runs/eval/strategy

A round is every pairing of two factions once, played from both seats, on the development maps and again on the held-out ones: 28 matches per level with each of 7 factions.

The gate: with every faction at least 95 % of the matches are won, against every level, on the held-out maps as well as on the others; the median win takes less than 15
minutes; the enemy loses at least as much army as we do. A match without a winner at the limit counts as not won. A match that did not happen fails the gate: it is
neither a win nor a loss.
"""

import argparse
import json
import os
import pathlib
import statistics
import subprocess
import sys
import time

from run_eval import ENGINE, FRAMES_PER_MINUTE, Worker, interval, job_of, make_pairs, parse_pool, run_jobs, split_maps

WINS, MINUTES, TRADE = 0.95, 15.0, 1.0
KINDS = ("dev", "heldout")


def schedule(levels, factions, maps, rounds, frames, seed, audit=0, us="v2"):
    """(job, what it measures) of every match. `maps`: kind -> maps. Every level plays the same worlds."""
    entries = []
    for number, kind in enumerate(KINDS):
        for pair in make_pairs(rounds * len(factions) ** 2, factions, maps[kind], 2 * seed + number):
            for level in levels:
                for game in (0, 1):
                    job = job_of(pair, game, us, level, frames, 1000, 25, audit)
                    job["id"] = f"{level}.{kind}.{pair['pair']}.{game}"
                    entries.append((job, {"level": level, "kind": kind, "faction": pair["f"][game], "seat": game}))
    return entries


def studied_too(dev, held, studied):
    """The two lists of maps when some of the held-out ones have been looked at since: those are development maps from then on."""
    names = [s.lower() for s in studied]
    for name in names:
        if not any(name in m.lower() for m in held):
            raise SystemExit(f"no held-out map is called {name}")
    moved = [m for m in held if any(name in m.lower() for name in names)]
    return sorted([*dev, *moved]), [m for m in held if m not in moved]


def tally(matches):
    """What came of these (what it measures, result) matches, all of them played."""
    won = [r for what, r in matches if r["winner"] == what["seat"]]
    lost = sum(r["winner"] == 1 - what["seat"] for what, r in matches)
    ours, theirs = (sum(r["sides"][what["seat"] if own else 1 - what["seat"]]["lostArmy"] for what, r in matches) for own in (True, False))
    share, low, high = interval([float(r["winner"] == what["seat"]) for what, r in matches])
    return {
        "matches": len(matches),
        "won": len(won),
        "limit": len(matches) - len(won) - lost,
        "lost": lost,
        "wins": [share, low, high],
        "minutesWon": statistics.median(r["frames"] for r in won) / FRAMES_PER_MINUTE if won else None,
        "trade": theirs / ours if ours else None,
    }


def judge(entries, results):
    """The report: per level the numbers over all maps, per kind of map and per faction, and what is missing for the gate."""
    played = [(what, results[job["id"]]) for job, what in entries if results.get(job["id"], {}).get("status") == "ok"]
    failed = [[job["id"], results.get(job["id"], {}).get("status", "missing"), results.get(job["id"], {}).get("error", "")] for job, _ in entries if results.get(job["id"], {}).get("status") != "ok"]
    levels, missed = {}, [f"{len(failed)} matches were not played"] if failed else []
    for level in dict.fromkeys(what["level"] for _, what in entries):
        own = [m for m in played if m[0]["level"] == level]
        if not own:
            continue
        report = {
            "all": tally(own),
            "maps": {kind: tally([m for m in own if m[0]["kind"] == kind]) for kind in KINDS if any(m[0]["kind"] == kind for m in own)},
            "factions": {f: tally([m for m in own if m[0]["faction"] == f]) for f in sorted({m[0]["faction"] for m in own})},
        }
        levels[level] = report
        for name, part in {**report["maps"], **report["factions"]}.items():
            if part["wins"][0] < WINS:
                missed.append(f"{level}, {name.removeprefix('Faction')}: {100 * part['wins'][0]:.1f} % won, {100 * WINS:.0f} % asked")
        minutes, trade = report["all"]["minutesWon"], report["all"]["trade"]
        if minutes is not None and minutes >= MINUTES:
            missed.append(f"{level}: the median win takes {minutes:.1f} minutes, less than {MINUTES:.0f} asked")
        if trade is not None and trade < TRADE:
            missed.append(f"{level}: trade {trade:.2f}, {TRADE:.1f} asked")
    return {"levels": levels, "missed": missed, "failed": failed, "pass": bool(levels) and not missed}


def text_of(report):
    lines = []
    for level, parts in report["levels"].items():
        lines.append(f"{level:<14} matches   won limit  lost   won %   95 % interval   median win   trade")
        for name, t in {"all": parts["all"], **parts["maps"], **parts["factions"]}.items():
            minutes, trade = ("-" if v is None else f"{v:.{digits}f}" for v, digits in ((t["minutesWon"], 1), (t["trade"], 2)))
            share, low, high = (100 * v for v in t["wins"])
            lines.append(f"  {name.removeprefix('Faction'):<12} {t['matches']:7} {t['won']:5} {t['limit']:5} {t['lost']:5} {share:7.1f}   {low:5.1f} .. {high:5.1f} {minutes:>8} min {trade:>7}")
    lines += [f"NOT PLAYED {i}: {status} {error}" for i, status, error in report["failed"][:20]]
    lines += [f"MISSED {m}" for m in report["missed"]]
    return "\n".join([*lines, "THE GATE IS MET" if report["pass"] else "THE GATE IS NOT MET"])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rounds", type=int, default=4)
    ap.add_argument("--them", action="append", help="a level to play against; repeatable; default: hard and brutal")
    ap.add_argument("--minutes", type=float, default=60, help="the match limit in game minutes")
    ap.add_argument("--seed", type=int, default=1, help="of the schedule")
    ap.add_argument("--audit", type=int, default=0, help="check AIFair against the client's picture every N frames")
    ap.add_argument("--studied", action="append", default=[], help="a part of the name of a held-out map that was looked at while tuning: it counts as a development map; repeatable")
    ap.add_argument("--timeout", type=float, default=7200, help="wall-clock seconds a match may take")
    ap.add_argument("--harness", type=pathlib.Path, default=ENGINE / "build" / "openbfme_eval_harness")
    ap.add_argument("--pool", action="append", help="NAME=COUNT[:COMMAND], repeatable; default local=4")
    ap.add_argument("--out", type=pathlib.Path, required=True, help="a new directory for the results")
    args = ap.parse_args()

    pools = [parse_pool(p, [str(args.harness), "--serve"]) for p in args.pool or ["local=4"]]
    env = {"OPENBFME_LOGIC_THREADS": "1", **os.environ}
    listing = json.loads(subprocess.run([str(args.harness), "--list"], env=env, check=True, capture_output=True, text=True).stdout.splitlines()[-1])
    maps = dict(zip(KINDS, studied_too(*split_maps(listing["maps"]), args.studied)))
    entries = schedule(args.them or ["hard", "brutal"], listing["factions"], maps, args.rounds, round(args.minutes * FRAMES_PER_MINUTE), args.seed, args.audit)

    args.out.mkdir(parents=True)
    (args.out / "setup.json").write_text(json.dumps({**{k: str(v) for k, v in vars(args).items()}, "mapsUsed": maps, "factionsUsed": listing["factions"]}, indent=1))
    results, leaks = {}, 0
    began = time.monotonic()
    with open(args.out / "workers.log", "wb") as log, open(args.out / "results.jsonl", "w") as sink:
        workers = [Worker(name, command, env, log) for name, count, command in pools for _ in range(count)]

        def keep(job, result):
            results[job["id"]] = result
            sink.write(json.dumps(result) + "\n")
            sink.flush()
            if len(results) % max(1, len(entries) // 50) == 0:
                print(f"{len(results)}/{len(entries)} matches, {time.monotonic() - began:.0f} s", file=sys.stderr, flush=True)

        try:
            run_jobs([(job, None) for job, _ in entries], workers, args.timeout, keep)
        finally:
            for w in workers:
                w.stop()

    report = judge(entries, results)
    leaks = sum(r.get("fair", {}).get("leaks", 0) for r in results.values())
    report["leaks"] = leaks
    (args.out / "summary.json").write_text(json.dumps(report, indent=1))
    print(text_of(report) + (f"\n{leaks} FAIRNESS LEAKS" if leaks else ""))
    return 0 if report["pass"] and not leaks else 1


if __name__ == "__main__":
    sys.exit(main())
