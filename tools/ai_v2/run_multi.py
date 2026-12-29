#!/usr/bin/env python3
# OpenBFME. GPL-3.0.
"""Measures a commander against several enemies, or beside a teammate, with openbfme_eval_harness.

    run_multi.py --shape 1v3 --them brutal --matches 40 --out runs/multi/1v3
    run_multi.py --shape 2v2 --us v2 --mates brutal --them brutal --matches 40 --out runs/multi/2v2

One match is one world: a map with as many start positions as there are players (or as --starts says; else the next larger kind), the seats, the factions and the seed drawn anew. `--us` plays the
first seat of the first side, `--mates` the others of it (default: the same), `--them` the whole second side. A match that did not happen is listed and makes the exit
status 1; it is never a loss or a draw.
"""

import argparse
import json
import os
import pathlib
import random
import re
import statistics
import subprocess
import sys
import time

from run_eval import ENGINE, FRAMES_PER_MINUTE, Worker, interval, parse_pool, run_jobs, split_maps

MOST_PLAYERS = 8


def shape_of(text):
    """'2v3' -> (2, 3)"""
    found = re.fullmatch(r"([1-7])v([1-7])", text)
    if not found or int(found[1]) + int(found[2]) > MOST_PLAYERS:
        raise argparse.ArgumentTypeError(f"--shape {text}: expected e.g. 1v3, with no more than {MOST_PLAYERS} players")
    return int(found[1]), int(found[2])


def maps_for(players, by_players, held_out=False):
    """(start positions, maps): those made for so many players; when there are none, the next larger kind that has some."""
    for starts in range(players, MOST_PLAYERS + 1):
        maps = split_maps(by_players.get(str(starts), []))[1 if held_out else 0]
        if maps:
            return starts, maps
    raise ValueError(f"no map for {players} players")


def make_worlds(count, shape, ours, factions, starts, maps, seed):
    """`count` worlds; `ours`: the factions the first seat may have. Our faction and the map come up equally often (to within one); a longer run starts with the same worlds."""
    rng = random.Random(seed)
    decks = {"faction": [], "map": []}

    def deal(name, items):
        if not decks[name]:
            decks[name] = rng.sample(list(items), len(items))
        return decks[name].pop()

    worlds = []
    for number in range(count):
        first = deal("faction", ours)
        others = [rng.choice(factions) for _ in range(sum(shape) - 1)]
        worlds.append({"id": str(number), "map": deal("map", maps), "seed": rng.getrandbits(31), "f": [first, *others], "start": rng.sample(range(starts), sum(shape))})
    return worlds


def job_of(world, shape, us, mates, them, frames, plan="", extra=None):
    job = {**(extra or {}), "id": world["id"], "map": world["map"], "seed": world["seed"], "frames": frames}
    for seat, (faction, start) in enumerate(zip(world["f"], world["start"])):
        controller = us if seat == 0 else mates if seat < shape[0] else them
        job |= {f"f{seat}": faction, f"c{seat}": controller, f"team{seat}": 0 if seat < shape[0] else 1, f"start{seat}": start}
        if plan and controller == us:
            job[f"plan{seat}"] = plan
    return job


def outcome(result, shape):
    """('won' | 'lost' | 'limit', minutes our side stood, how many enemies fell)"""
    fell = result["defeatedAt"]
    ours, theirs = fell[: shape[0]], fell[shape[0] :]
    stood = result["frames"] if min(ours) < 0 else max(ours)
    how = "limit" if result["winner"] < 0 else "won" if result["winner"] < shape[0] else "lost"
    return how, stood / FRAMES_PER_MINUTE, sum(f >= 0 for f in theirs)


def summarise(worlds, results, shape):
    played = [(w, results[w["id"]]) for w in worlds if results.get(w["id"], {}).get("status") == "ok"]
    ends = [(w, *outcome(r, shape)) for w, r in played]
    by_faction = {}
    for w, how, _, _ in ends:
        by_faction.setdefault(w["f"][0], []).append(how == "won")
    count = {how: sum(e[1] == how for e in ends) for how in ("won", "limit", "lost")}
    mean, low, high = interval([float(e[1] == "won") for e in ends])
    return {
        "matches": len(ends),
        **count,
        "wins": [mean, low, high],
        "minutesWon": statistics.median([e[2] for e in ends if e[1] == "won"]) if count["won"] else None,
        "minutesStoodWhenLost": statistics.median([e[2] for e in ends if e[1] == "lost"]) if count["lost"] else None,
        "enemiesFelled": statistics.fmean(e[3] for e in ends) if ends else None,
        "byFaction": {f: [sum(v), len(v)] for f, v in sorted(by_faction.items())},
        "failed": [[w["id"], results.get(w["id"], {}).get("status", "missing"), results.get(w["id"], {}).get("error", "")] for w in worlds if results.get(w["id"], {}).get("status") != "ok"],
    }


def text_of(s, title, shape):
    def minutes(value):
        return "-" if value is None else f"{value:.1f} min"

    lines = [f"{title}: {s['matches']} matches"]
    if s["matches"]:
        lines += [
            f"  won {s['won']}, stood at the limit {s['limit']}, lost {s['lost']}: {100 * s['wins'][0]:.0f} % won (95 % interval {100 * s['wins'][1]:.0f} .. {100 * s['wins'][2]:.0f})",
            f"  median until won {minutes(s['minutesWon'])}; when lost our side stood for {minutes(s['minutesStoodWhenLost'])}; {s['enemiesFelled']:.1f} of {shape[1]} enemies fell on average",
            "  won by our faction: " + ", ".join(f"{f.removeprefix('Faction')} {won}/{n}" for f, (won, n) in s["byFaction"].items()),
        ]
    return "\n".join(lines + [f"  NOT PLAYED {i}: {status} {error}" for i, status, error in s["failed"][:20]])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--shape", type=shape_of, required=True, help="players on our side and on theirs, e.g. 1v3")
    ap.add_argument("--us", default="v2")
    ap.add_argument("--mates", help="who plays beside us; default: the same as --us")
    ap.add_argument("--them", required=True)
    ap.add_argument("--matches", type=int, required=True)
    ap.add_argument("--out", type=pathlib.Path, required=True, help="a new directory for the results")
    ap.add_argument("--maps", choices=("dev", "heldout"), default="dev")
    ap.add_argument("--starts", type=int, default=0, help="on maps with so many start positions, some of them empty; default: as many as there are players")
    ap.add_argument("--faction", action="append", help="ours, only this one; repeatable")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--minutes", type=float, default=60)
    ap.add_argument("--plan", default="", help="other numbers for our plan, name:value,name:value (AIPlan)")
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE", help="another key of the harness's jobs; repeatable")
    ap.add_argument("--timeout", type=float, default=7200, help="wall-clock seconds a match may take")
    ap.add_argument("--harness", type=pathlib.Path, default=ENGINE / "build" / "openbfme_eval_harness")
    ap.add_argument("--pool", action="append", help="NAME=COUNT[:COMMAND], repeatable; default local=4")
    args = ap.parse_args()

    env = {"OPENBFME_LOGIC_THREADS": "1", **os.environ}
    listing = json.loads(subprocess.run([str(args.harness), "--list"], env=env, check=True, capture_output=True, text=True).stdout.splitlines()[-1])
    factions = args.faction or listing["factions"]
    if unknown := [f for f in factions if f not in listing["factions"]]:
        ap.error(f"not in the loaded data: {', '.join(unknown)}")
    starts, maps = maps_for(max(args.starts, sum(args.shape)), listing["mapsByPlayers"], args.maps == "heldout")
    worlds = make_worlds(args.matches, args.shape, factions, listing["factions"], starts, maps, args.seed)
    mates = args.mates or args.us
    extra = dict(item.split("=", 1) for item in args.set)
    jobs = [job_of(w, args.shape, args.us, mates, args.them, round(args.minutes * FRAMES_PER_MINUTE), args.plan, extra) for w in worlds]

    args.out.mkdir(parents=True)
    (args.out / "setup.json").write_text(json.dumps({**{k: str(v) for k, v in vars(args).items()}, "mapsUsed": maps, "worlds": worlds}, indent=1))
    results = {}
    began = time.monotonic()
    pools = [parse_pool(p, [str(args.harness), "--serve"]) for p in args.pool or ["local=4"]]
    with open(args.out / "workers.log", "wb") as log, open(args.out / "results.jsonl", "w") as sink:
        workers = [Worker(name, command, env, log) for name, count, command in pools for _ in range(count)]

        def keep(job, result):
            results[job["id"]] = result
            sink.write(json.dumps(result) + "\n")
            sink.flush()
            print(f"{len(results)}/{len(jobs)} matches, {time.monotonic() - began:.0f} s", file=sys.stderr, flush=True)

        try:
            run_jobs([(j, None) for j in jobs], workers, args.timeout, keep)
        finally:
            for w in workers:
                w.stop()
    summary = summarise(worlds, results, args.shape)
    (args.out / "summary.json").write_text(json.dumps(summary, indent=1))
    side = args.us if args.shape[0] == 1 else f"{args.us} with {args.shape[0] - 1} {mates}"
    print(text_of(summary, f"{side} against {args.shape[1]} {args.them}", args.shape))
    return 1 if summary["failed"] else 0


if __name__ == "__main__":
    sys.exit(main())
