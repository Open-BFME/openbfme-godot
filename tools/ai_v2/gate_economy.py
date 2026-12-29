#!/usr/bin/env python3
# OpenBFME. GPL-3.0.
"""The gate of Commander v2's phase 2: ten undisturbed minutes of every faction, the other side idle.

    gate_economy.py --plans 200 --pool local=9 --out runs/eval/economy

1. SEARCH: the commander's own plan and --plans random ones (every number of AIPlan that steers the economy, drawn from RANGES) play the development maps.
2. RE-TEST: per faction the --keep plans that earned most, and the commander's own, play the held-out maps. The best of 200 noisy numbers is too good by luck; on maps
   the search has not seen it has to earn its place again.

The gate: the own plan earns at least 95 % of the best re-tested one that had at least as many soldiers after five and after ten minutes; its production buildings are idle,
while a unit could have been paid, for under 5 % of their time; every faction buys heroes, upgrades and powers. A plan without soldiers earns more, until somebody comes
for a visit: the report shows its income too (`of any`), but nobody has to match it.
"""

import argparse
import collections
import json
import os
import pathlib
import random
import statistics
import subprocess
import sys
import time

from run_eval import ENGINE, FRAMES_PER_MINUTE, Worker, parse_pool, run_jobs, split_maps

RANGES = {
    "buildAhead": (60, 200),
    "buildFuture": (1000, 6000),
    "buildRisk": (0, 40000),
    "buildFight": (0, 1000),
    "parity": (0, 3000),
    "farmFear": (0, 3000),
    "mostFarms": (8, 40),
    "workers": (2, 6),
    "guardFrom": (0, 1500),
    "armyShare": (200, 850),
    "laterShare": (0, 700),
    "pointHorizon": (0, 3000),
    "commandPointWorth": (0, 3000),
    "caution": (0, 600),
    "armyHorizon": (300, 3000),
    "heroReserve": (0, 400),
    "heroNext": (300, 1300),
    "heroFade": (0, 800),
}
INCOME, IDLE = 95.0, 5.0


def random_plans(count, seed):
    rng = random.Random(seed)
    return [",".join(f"{name}:{rng.randint(low, high)}" for name, (low, high) in RANGES.items()) for _ in range(count)]


def jobs_for(plans, faction, maps, frames, seed):
    """`plans`: number -> plan text ("" is the commander's own). Every plan plays the same worlds."""
    jobs = []
    for number, plan in plans.items():
        for k, name in enumerate(maps):
            job = {"id": f"{number}|{faction}|{k}", "map": name, "seed": seed + k, "f0": faction, "f1": faction, "c0": "v2", "c1": "idle", "frames": frames, "hash": 0, "eco": 300}
            jobs.append({**job, "plan0": plan} if plan else job)
    return jobs


def record(result):
    economy, side = result["economy"][0], result["sides"][0]
    return {
        "earned": side["earned"],
        "army": side["army"],
        "early": economy["series"][len(economy["series"]) // 2 - 1][7],  # the army at half time
        "cash": side["cash"],
        "farms": economy["series"][-1][5],
        "factories": economy["series"][-1][6],
        "idle": economy["idleFrames"],
        "factoryFrames": economy["factoryFrames"],
        "heroes": economy["heroes"],
        "upgrades": economy["upgrades"],
        "sciences": economy["sciences"] - 1,  # the faction's own is no power
    }


def means(records):
    out = {key: statistics.fmean(r[key] for r in records) for key in records[0]}
    out["idlePercent"] = 100 * sum(r["idle"] for r in records) / max(1, sum(r["factoryFrames"] for r in records))
    return out


def as_safe(rival, own):
    return rival["army"] >= own["army"] and rival["early"] >= own["early"]


def best(by_plan, count, own=None):
    """The numbers of the `count` plans that earned most; with `own`, of those that had as many soldiers as it."""
    all_means = {p: means(r) for p, r in by_plan.items()}
    ranked = sorted((p for p, m in all_means.items() if own is None or as_safe(m, own)), key=lambda p: (-all_means[p]["earned"], p))
    return ranked[:count]


def to_retest(by_plan, count):
    """The own plan (0), the plans that earned most, and those that earned most with as many soldiers as it had (nobody knows, if it did not play a match)."""
    own = by_plan.get(0)
    return sorted({0, *best(by_plan, count), *(best(by_plan, count, means(own)) if own else [])})


def percent_of_best(own, rivals):
    return 100 * own["earned"] / max([own["earned"], *(r["earned"] for r in rivals)])


def verdict(own, rivals):
    """(percent of the income of the best rival with as many soldiers, what is missing)"""
    percent = percent_of_best(own, [r for r in rivals if as_safe(r, own)])
    missing = []
    if percent < INCOME:
        missing.append(f"income {percent:.1f} %")
    if own["idlePercent"] >= IDLE:
        missing.append(f"idle {own['idlePercent']:.1f} %")
    missing += [f"no {what}" for what in ("heroes", "upgrades", "sciences") if own[what] == 0]
    return percent, missing


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--plans", type=int, default=200)
    ap.add_argument("--keep", type=int, default=8, help="plans per faction in the re-test")
    ap.add_argument("--search-maps", type=int, default=2)
    ap.add_argument("--test-maps", type=int, default=8)
    ap.add_argument("--minutes", type=float, default=10)
    ap.add_argument("--faction", action="append")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--timeout", type=float, default=600)
    ap.add_argument("--out", type=pathlib.Path, required=True, help="a new directory for the results")
    ap.add_argument("--harness", type=pathlib.Path, default=ENGINE / "build" / "openbfme_eval_harness")
    ap.add_argument("--pool", action="append", help="NAME=COUNT[:COMMAND], repeatable; default local=8")
    args = ap.parse_args()

    pools = [parse_pool(p, [str(args.harness), "--serve"]) for p in args.pool or ["local=8"]]
    env = {"OPENBFME_LOGIC_THREADS": "1", **os.environ}
    listing = json.loads(subprocess.run([str(args.harness), "--list"], env=env, check=True, capture_output=True, text=True).stdout.splitlines()[-1])
    factions = args.faction or listing["factions"]
    dev, held = split_maps(listing["maps"])
    rng = random.Random(args.seed)
    rng.shuffle(dev)
    rng.shuffle(held)
    frames = round(args.minutes * FRAMES_PER_MINUTE)
    plans = dict(enumerate(["", *random_plans(args.plans, args.seed)]))
    args.out.mkdir(parents=True)
    failed = []
    began = time.monotonic()

    def play(jobs, name):
        found = collections.defaultdict(lambda: collections.defaultdict(list))
        with open(args.out / f"{name}.jsonl", "w", buffering=1) as sink:

            def keep(job, result):
                number, faction, _ = job["id"].split("|")
                if result["status"] != "ok":
                    failed.append(f"{name} {job['id']} on {job['map']}: {result['status']} {result.get('error', '')}")
                    return
                entry = record(result)
                found[faction][int(number)].append(entry)
                sink.write(json.dumps({"id": job["id"], "map": job["map"], "plan": job.get("plan0", ""), **entry}) + "\n")

            run_jobs([(j, None) for j in jobs], workers, args.timeout, keep)
        print(f"{name}: {len(jobs)} matches, {time.monotonic() - began:.0f} s", file=sys.stderr, flush=True)
        return found

    with open(args.out / "workers.log", "wb") as log:
        workers = [Worker(name, command, env, log) for name, count, command in pools for _ in range(count)]
        try:
            search = play([j for f in factions for j in jobs_for(plans, f, dev[: args.search_maps], frames, 1000)], "search")
            chosen = {f: to_retest(search[f], args.keep) for f in factions}
            test = play([j for f in factions for j in jobs_for({n: plans[n] for n in chosen[f]}, f, held[: args.test_maps], frames, 5000)], "test")
        finally:
            for w in workers:
                w.stop()

    report = {}
    print(f"{'faction':<16} {'earned':>7} {'of best':>8} {'of any':>7} {'5 min':>6} {'army':>6} {'idle %':>6} {'cash':>5} {'farms':>5} {'fact.':>5} {'heroes':>6} {'upgr.':>5} {'powers':>6}")
    for f in factions:
        if not test[f].get(0):
            report[f] = {"missing": ["no match of the own plan was played"]}
            print(f"{f:<16} FAIL: {report[f]['missing'][0]}")
            continue
        own = means(test[f][0])
        rivals = {n: means(r) for n, r in test[f].items() if n}
        percent, missing = verdict(own, rivals.values())
        any_percent = percent_of_best(own, rivals.values())
        report[f] = {"own": own, "percent": percent, "percentOfAny": any_percent, "missing": missing, "rivals": {plans[n]: r for n, r in rivals.items()}}
        print(
            f"{f:<16} {own['earned']:7.0f} {percent:7.1f}% {any_percent:6.1f}% {own['early']:6.0f} {own['army']:6.0f} {own['idlePercent']:6.1f} {own['cash']:5.0f} {own['farms']:5.1f} {own['factories']:5.1f}"
            f" {own['heroes']:6.1f} {own['upgrades']:5.1f} {own['sciences']:6.1f}  {'PASS' if not missing else 'FAIL: ' + ', '.join(missing)}"
        )
    (args.out / "summary.json").write_text(json.dumps({"factions": report, "failed": failed}, indent=1))
    for line in failed[:20]:
        print("NOT PLAYED", line)
    return 1 if failed or any(r["missing"] for r in report.values()) else 0


if __name__ == "__main__":
    sys.exit(main())
