#!/usr/bin/env python3
# OpenBFME. GPL-3.0.
"""Measures controller A against controller B with openbfme_eval_harness.

One PAIR is one world (map, seed, the factions at the two start positions) played twice: first A holds start position 0, then B does. Each controller plays both sides of
the same world, so the map, the factions, the seat and the seed's luck cancel out. If A and B are the same controller the two matches must be the same match, bit for bit.

A result counts only when both matches of the pair were played. Failed loads, crashes and timeouts are listed and make the exit status 1; they are never draws.

    run_eval.py --a brutal --b easy --pairs 50 --out runs/eval/brutal-easy
    run_eval.py --a hard --b brutal --pairs 200 --maps heldout --verify 20 \\
        --pool local=8 --pool vps=12:'ssh build-host /path/to/harness.sh'

--verify N replays N matches and compares the chained state hash; with two pools on the other machine, so another compiler and CPU must agree on every hash.
"""

import argparse
import collections
import itertools
import json
import math
import os
import pathlib
import queue
import random
import select
import shlex
import statistics
import subprocess
import sys
import threading
import time

ENGINE = pathlib.Path(__file__).resolve().parents[2] / "engine"
FRAMES_PER_MINUTE = 300
HELD_OUT_EVERY = 4  # every 4th map in name order is never used for tuning
ADJUDICATE_RATIO = 3.0  # at the limit, this much more in assets counts as ahead in the adjudicated score


# ---- the schedule ---------------------------------------------------------------------------------------------------------------------------------------------------


def split_maps(maps):
    """(development maps, held-out maps): fixed by the names alone."""
    ordered = sorted(maps)
    held = ordered[HELD_OUT_EVERY - 1 :: HELD_OUT_EVERY]
    return [m for m in ordered if m not in held], held


def make_pairs(count, factions, maps, seed):
    """`count` worlds. Every ordered faction pairing and every map comes up equally often (to within one); a longer run starts with the same pairs."""
    source = random.Random(seed)
    streams = [random.Random(source.getrandbits(64)) for _ in range(3)]  # one each, so that a longer run does not move the shorter one's draws

    def cycle(items, rng):
        while True:
            block = list(items)
            rng.shuffle(block)
            yield from block

    matchups = cycle(list(itertools.product(factions, factions)), streams[0])
    places = cycle(maps, streams[1])
    return [{"pair": i, "f": next(matchups), "map": next(places), "seed": streams[2].getrandbits(31)} for i in range(count)]


def job_of(pair, game, a, b, frames, cash, hash_every, audit, plans=("", ""), extra=None):
    """`plans`: other plan numbers of A and of B; `extra`: more keys of the harness's job line."""
    controllers = (a, b) if game == 0 else (b, a)
    seats = plans if game == 0 else plans[::-1]
    return {
        **(extra or {}),
        **{f"plan{seat}": plan for seat, plan in enumerate(seats) if plan},
        "id": f"{pair['pair']}.{game}",
        "map": pair["map"],
        "seed": pair["seed"],
        "f0": pair["f"][0],
        "f1": pair["f"][1],
        "c0": controllers[0],
        "c1": controllers[1],
        "frames": frames,
        "cash": cash,
        "hash": hash_every,
        "audit": audit,
    }


# ---- the workers ----------------------------------------------------------------------------------------------------------------------------------------------------


class Worker:
    """One harness process, restarted after a crash or a timeout."""

    retry_seconds = 4.0
    most_mib = 1700  # a fresh one needs 1,200; long matches leave their heap larger than the next one needs

    def __init__(self, pool, command, env, log):
        self.pool, self.command, self.env, self.log = pool, command, env, log
        self.process = None

    def _read(self, timeout):
        fd = self.process.stdout.fileno()
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buffer:
            left = deadline - time.monotonic()
            if left <= 0 or not select.select([fd], [], [], left)[0]:
                raise TimeoutError
            data = os.read(fd, 65536)
            if not data:
                raise EOFError
            self.buffer += data
        line, self.buffer = self.buffer.split(b"\n", 1)
        return json.loads(line)

    def _start(self):
        self.buffer = b""
        self.process = subprocess.Popen(self.command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log, env=self.env)
        if self._read(600) != {"ready": True}:
            raise EOFError

    def stop(self):
        if self.process:
            self.process.kill()
            self.process.wait()
            self.process = None

    def play(self, job, timeout):
        status = "worker_failed"  # the process did not come up
        try:
            for left in (4, 3, 2, 1, 0) if not self.process else ():
                try:
                    self._start()
                    break
                except (TimeoutError, EOFError, OSError, ValueError):  # e.g. a remote machine that refuses many logins at once
                    self.stop()
                    if not left:
                        raise
                    time.sleep(self.retry_seconds * random.uniform(0.5, 1.5))
            status = "crashed"
            self.process.stdin.write(("\t".join(f"{k}={v}" for k, v in job.items()) + "\n").encode())
            self.process.stdin.flush()
            result = self._read(timeout)
            if result["status"] == "engine_error" or result.get("rssMiB", 0) > self.most_mib:
                self.stop()  # after an error the harness ends itself
        except TimeoutError:
            self.stop()
            result = {"id": job["id"], "status": "timeout" if status == "crashed" else status}
        except (EOFError, OSError, ValueError):
            self.stop()
            result = {"id": job["id"], "status": status}
        result["pool"] = self.pool
        return result


def run_jobs(jobs, workers, timeout, on_result):
    """Plays (job, allowed pools or None) entries; every entry gets exactly one result. An entry no pool may take is an error."""
    names = {w.pool for w in workers}
    queues = {name: queue.Queue() for name in [None, *names]}
    for job, pools in jobs:
        allowed = pools and [p for p in pools if p in names]
        if pools and not allowed:
            raise ValueError(f"no worker of pool {pools}")
        queues[allowed[0] if allowed else None].put(job)
    lock = threading.Lock()

    def loop(worker):
        while True:
            for source in (queues[worker.pool], queues[None]):
                try:
                    job = source.get_nowait()
                    break
                except queue.Empty:
                    continue
            else:
                return
            result = worker.play(job, timeout)
            with lock:
                on_result(job, result)

    threads = [threading.Thread(target=loop, args=(w,)) for w in workers]
    for t in threads:
        t.start()
    for t in threads:
        t.join()


# ---- the statistics -------------------------------------------------------------------------------------------------------------------------------------------------


def score_a(result, game, adjudicate=False):
    """A's score of one match: 1 win, 0.5 draw, 0 loss. A holds the start position of the game's number."""
    winner = result["winner"]
    if winner < 0 and adjudicate:
        worth = [s["army"] + s["structures"] for s in result["sides"]]
        for side in (0, 1):
            if worth[side] >= ADJUDICATE_RATIO * max(1, worth[1 - side]):
                winner = side
    return 0.5 if winner < 0 else float(winner == game)


def interval(pair_scores, z=1.959964):
    """(mean, low, high): a 95 % Wilson interval whose sample size is what the spread of the PAIR scores supports. The two matches of a pair are not independent, so
    the plain binomial formula over matches would be wrong; with no spread at all, only the number of pairs is claimed."""
    n = len(pair_scores)
    if n == 0:
        return (float("nan"), 0.0, 1.0)
    p = statistics.fmean(pair_scores)
    spread = statistics.variance(pair_scores) / n if n > 1 else 0.0
    size = min(2.0 * n, p * (1 - p) / spread) if spread > 0 else float(n)
    centre = (p + z * z / (2 * size)) / (1 + z * z / size)
    half = z * math.sqrt(p * (1 - p) / size + z * z / (4 * size * size)) / (1 + z * z / size)
    return (p, max(0.0, centre - half), min(1.0, centre + half))


def summarise(pairs, results, a, b):
    """The report of a finished run as a dict. `results`: id -> result."""
    scores, adjudicated, failed = [], [], []
    by_faction = collections.defaultdict(list)
    wins = draws = losses = identical = 0
    seat0 = decisive = 0
    lost = {"a": 0, "b": 0}
    lengths = []
    fair = collections.Counter()
    leaks = []
    for pair in pairs:
        games = [results.get(f"{pair['pair']}.{g}", {"status": "missing"}) for g in (0, 1)]
        failed += [(f"{pair['pair']}.{g}", r["status"], r.get("error", "")) for g, r in enumerate(games) if r["status"] != "ok"]
        for r in games:
            for key, value in r.get("fair", {}).items():
                if isinstance(value, int):
                    fair[key] += value
                elif value and key == "firstLeak":
                    leaks.append(f"{r['id']}: {value}")
        if any(r["status"] != "ok" for r in games):
            continue
        identical += games[0]["chain"] == games[1]["chain"]
        pair_score = [score_a(r, g) for g, r in enumerate(games)]
        scores.append(statistics.fmean(pair_score))
        adjudicated.append(statistics.fmean(score_a(r, g, True) for g, r in enumerate(games)))
        for g, r in enumerate(games):
            wins += pair_score[g] == 1.0
            draws += pair_score[g] == 0.5
            losses += pair_score[g] == 0.0
            by_faction[pair["f"][g]].append(pair_score[g])
            lost["a"] += r["sides"][g]["lostArmy"]
            lost["b"] += r["sides"][1 - g]["lostArmy"]
            lengths.append(r["frames"] / FRAMES_PER_MINUTE)
            if r["winner"] >= 0:
                decisive += 1
                seat0 += r["winner"] == 0
    mean, low, high = interval(scores)
    return {
        "a": a,
        "b": b,
        "pairs": len(scores),
        "score": mean,
        "low": low,
        "high": high,
        "wdl": [wins, draws, losses],
        "adjudicatedScore": statistics.fmean(adjudicated) if adjudicated else float("nan"),
        "identicalPairs": identical,
        "trade": lost["b"] / lost["a"] if lost["a"] else None,
        "lostArmy": lost,
        "medianMinutes": statistics.median(lengths) if lengths else None,
        "seat0": [seat0, decisive],
        "byFaction": {f: [statistics.fmean(v), len(v)] for f, v in sorted(by_faction.items())},
        "fair": dict(fair),
        "leaks": leaks,
        "failed": failed,
    }


def text_of(s):
    w, d, l = s["wdl"]
    lines = [
        f"{s['a']} vs {s['b']}: {100 * s['score']:.1f} % (95 % interval {100 * s['low']:.1f} .. {100 * s['high']:.1f}) over {s['pairs']} pairs",
        f"  matches W-D-L {w}-{d}-{l}; a draw at the limit is half a point (adjudicated by assets: {100 * s['adjudicatedScore']:.1f} %)",
        f"  army value destroyed / lost: {'-' if s['trade'] is None else format(s['trade'], '.2f')}; median length {s['medianMinutes'] or 0:.1f} min; "
        f"start position 0 won {s['seat0'][0]} of {s['seat0'][1]} decided",
        "  by A's faction: " + ", ".join(f"{f.removeprefix('Faction')} {100 * m:.0f} % ({n})" for f, (m, n) in s["byFaction"].items()),
    ]
    if s["identicalPairs"]:
        lines.append(f"  {s['identicalPairs']} of {s['pairs']} pairs were bit-identical matches")
    if s["fair"]:
        lines.append("  fairness audit: " + ", ".join(f"{k} {v}" for k, v in s["fair"].items()))
        lines += [f"  LEAK {leak}" for leak in s["leaks"][:10]]
    lines += [f"  NOT PLAYED {i}: {status} {error}" for i, status, error in s["failed"][:20]]
    if len(s["failed"]) > 20:
        lines.append(f"  ... and {len(s['failed']) - 20} more not played")
    return "\n".join(lines)


# ---- the program ----------------------------------------------------------------------------------------------------------------------------------------------------


def parse_pool(text, default_command):
    """NAME=COUNT or NAME=COUNT:COMMAND"""
    name, _, rest = text.partition("=")
    count, _, command = rest.partition(":")
    if not name or not count.isdigit() or int(count) < 1:
        raise argparse.ArgumentTypeError(f"--pool {text}: expected NAME=COUNT or NAME=COUNT:COMMAND")
    return name, int(count), shlex.split(command) if command else default_command


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--a", required=True)
    ap.add_argument("--b", required=True)
    ap.add_argument("--pairs", type=int, required=True)
    ap.add_argument("--out", type=pathlib.Path, required=True, help="a new directory for the results")
    ap.add_argument("--maps", choices=("dev", "heldout", "all"), default="dev")
    ap.add_argument("--map", action="append", help="only this map (its name in --list); repeatable")
    ap.add_argument("--faction", action="append", help="only this faction; repeatable")
    ap.add_argument("--seed", type=int, default=1, help="of the schedule")
    ap.add_argument("--minutes", type=float, default=35, help="the match limit in game minutes")
    ap.add_argument("--cash", type=int, default=1000)
    ap.add_argument("--hash", type=int, default=25)
    ap.add_argument("--audit", type=int, default=0, help="check AIFair against the client's picture every N frames")
    ap.add_argument("--verify", type=int, default=0, help="replay N matches and compare the chained state hash")
    ap.add_argument("--plan-a", default="", help="other numbers for A's plan, name:value,name:value (AIPlan)")
    ap.add_argument("--plan-b", default="", help="the same for B")
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE", help="another key of the harness's jobs, e.g. film=50 or journal=1; repeatable")
    ap.add_argument("--timeout", type=float, default=3600, help="wall-clock seconds a match may take")
    ap.add_argument("--harness", type=pathlib.Path, default=ENGINE / "build" / "openbfme_eval_harness")
    ap.add_argument("--pool", action="append", help="NAME=COUNT[:COMMAND], repeatable; default local=8")
    args = ap.parse_args()

    pools = [parse_pool(p, [str(args.harness), "--serve"]) for p in args.pool or ["local=8"]]
    env = {"OPENBFME_LOGIC_THREADS": "1", **os.environ}
    listing = json.loads(subprocess.run([str(args.harness), "--list"], env=env, check=True, capture_output=True, text=True).stdout.splitlines()[-1])
    dev, held = split_maps(listing["maps"])
    maps = args.map or {"dev": dev, "heldout": held, "all": dev + held}[args.maps]
    factions = args.faction or listing["factions"]
    unknown = [m for m in maps if m not in listing["maps"]] + [f for f in factions if f not in listing["factions"]]
    if unknown:
        ap.error(f"not in the loaded data: {', '.join(unknown)}")
    pairs = make_pairs(args.pairs, factions, maps, args.seed)
    frames = round(args.minutes * FRAMES_PER_MINUTE)
    extra = dict(item.split("=", 1) for item in args.set)
    jobs = [job_of(p, g, args.a, args.b, frames, args.cash, args.hash, args.audit, (args.plan_a, args.plan_b), extra) for p in pairs for g in (0, 1)]

    args.out.mkdir(parents=True)
    (args.out / "setup.json").write_text(json.dumps({**{k: str(v) for k, v in vars(args).items()}, "mapsUsed": maps, "factionsUsed": factions}, indent=1))
    results, verified = {}, []
    began = time.monotonic()
    with open(args.out / "workers.log", "wb") as log, open(args.out / "results.jsonl", "w") as sink:
        workers = [Worker(name, command, env, log) for name, count, command in pools for _ in range(count)]

        def keep(job, result):
            results[job["id"]] = result
            sink.write(json.dumps(result) + "\n")
            sink.flush()
            if len(results) % max(1, len(jobs) // 20) == 0:
                print(f"{len(results)}/{len(jobs)} matches, {time.monotonic() - began:.0f} s", file=sys.stderr, flush=True)

        try:
            run_jobs([(j, None) for j in jobs], workers, args.timeout, keep)
            elapsed = time.monotonic() - began
            played = [j for j in jobs if results[j["id"]]["status"] == "ok"]
            again = random.Random(args.seed).sample(played, min(args.verify, len(played)))
            names = [name for name, _, _ in pools]
            entries = [(j, [n for n in names if n != results[j["id"]]["pool"]] or None) for j in again]
            run_jobs(entries, workers, args.timeout, lambda j, r: verified.append((j["id"], results[j["id"]]["pool"], r)))
        finally:
            for w in workers:
                w.stop()

    summary = summarise(pairs, results, args.a, args.b)
    ok = [r for r in results.values() if r["status"] == "ok"]
    summary["wallSeconds"] = elapsed
    summary["matchesPerHour"] = 3600 * len(ok) / elapsed
    summary["framesPerSecondPerWorker"] = {
        name: sum(r["frames"] for r in ok if r["pool"] == name) / max(1e-9, sum(r["playMs"] for r in ok if r["pool"] == name) / 1000) for name, _, _ in pools
    }
    mismatched = [(i, first, r["pool"], r["status"]) for i, first, r in verified if r.get("chain") != results[i]["chain"] or r.get("finalHash") != results[i]["finalHash"]]
    summary["verified"] = len(verified)
    summary["mismatched"] = mismatched
    (args.out / "summary.json").write_text(json.dumps(summary, indent=1))
    print(text_of(summary))
    speeds = ", ".join(f"{n} {v:.0f}" for n, v in summary["framesPerSecondPerWorker"].items())
    print(f"  {summary['matchesPerHour']:.0f} matches an hour; frames a second per worker: {speeds}")
    if args.verify:
        print(f"  replayed {len(verified)} matches, {len(mismatched)} with another state hash" + "".join(f"\n  DESYNC {m}" for m in mismatched))
    return 1 if summary["failed"] or mismatched or summary["fair"].get("leaks") else 0


if __name__ == "__main__":
    sys.exit(main())
