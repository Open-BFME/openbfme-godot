# OpenBFME. GPL-3.0.
"""The schedule and the statistics of run_eval.py, without the game (python3 -m pytest tools/ai_v2/test_run_eval.py)."""

import pathlib
import random
import sys

import pytest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import run_eval  # noqa: E402

FACTIONS = [f"F{i}" for i in range(7)]
MAPS = [f"map {i:02}" for i in range(24)]


def side(army=0, structures=0, lost=0):
    return {"army": army, "structures": structures, "lostArmy": lost}


def result(i, winner, chain=0, sides=None):
    return {"id": i, "status": "ok", "winner": winner, "chain": chain, "finalHash": chain, "frames": 3000, "sides": sides or [side(), side()]}


def test_held_out_maps_are_fixed_by_name_and_never_shared():
    dev, held = run_eval.split_maps(MAPS)
    shuffled = MAPS[:]
    random.Random(3).shuffle(shuffled)
    assert run_eval.split_maps(shuffled) == (dev, held)
    assert (len(dev), len(held)) == (18, 6)
    assert set(dev) | set(held) == set(MAPS)


def test_schedule_is_balanced_and_a_longer_run_extends_a_shorter_one():
    pairs = run_eval.make_pairs(98, FACTIONS, MAPS, 5)
    assert all(sum(p["f"] == (x, y) for p in pairs) == 2 for x in FACTIONS for y in FACTIONS)
    assert {sum(p["map"] == m for p in pairs) for m in MAPS} == {4, 5}
    assert run_eval.make_pairs(20, FACTIONS, MAPS, 5) == pairs[:20]
    assert run_eval.make_pairs(20, FACTIONS, MAPS, 6) != pairs[:20]


def test_a_pair_swaps_the_controllers_and_nothing_else():
    pair = run_eval.make_pairs(1, FACTIONS, MAPS, 1)[0]
    first, second = (run_eval.job_of(pair, g, "x", "y", 100, 1000, 25, 0) for g in (0, 1))
    assert (first.pop("c0"), first.pop("c1"), first.pop("id")) == ("x", "y", "0.0")
    assert (second.pop("c0"), second.pop("c1"), second.pop("id")) == ("y", "x", "0.1")
    assert first == second


def test_the_plans_follow_their_controllers_and_the_extra_keys_every_job():
    pair = run_eval.make_pairs(1, FACTIONS, MAPS, 1)[0]
    first, second = (run_eval.job_of(pair, g, "x", "x", 100, 1000, 25, 0, ("reach:1", ""), {"film": "50"}) for g in (0, 1))
    assert (first["plan0"], second["plan1"], first["film"], second["film"]) == ("reach:1", "reach:1", "50", "50")
    assert "plan1" not in first and "plan0" not in second


def test_the_score_follows_the_controller_not_the_seat():
    pairs = [{"pair": 0, "f": ("F0", "F1")}]
    # A wins from both seats: position 0 in game 0, position 1 in game 1
    s = run_eval.summarise(pairs, {"0.0": result("0.0", 0), "0.1": result("0.1", 1)}, "a", "b")
    assert (s["score"], s["wdl"]) == (1.0, [2, 0, 0])
    # position 0 wins both times: the seat is better, the controllers are equal
    s = run_eval.summarise(pairs, {"0.0": result("0.0", 0), "0.1": result("0.1", 0)}, "a", "b")
    assert (s["score"], s["wdl"], s["seat0"]) == (0.5, [1, 0, 1], [2, 2])


def test_trade_counts_what_each_controller_lost():
    pairs = [{"pair": 0, "f": ("F0", "F1")}]
    games = {"0.0": result("0.0", 0, sides=[side(lost=100), side(lost=300)]), "0.1": result("0.1", 1, sides=[side(lost=500), side(lost=100)])}
    s = run_eval.summarise(pairs, games, "a", "b")
    assert (s["lostArmy"], s["trade"]) == ({"a": 200, "b": 800}, 4.0)


def test_a_match_that_was_not_played_is_reported_and_never_scored():
    pairs = [{"pair": 0, "f": ("F0", "F1")}, {"pair": 1, "f": ("F0", "F1")}]
    games = {"0.0": result("0.0", 0), "0.1": {"id": "0.1", "status": "load_failed", "error": "no map"}, "1.0": result("1.0", 1), "1.1": result("1.1", 0)}
    s = run_eval.summarise(pairs, games, "a", "b")
    assert (s["pairs"], s["score"], s["wdl"]) == (1, 0.0, [0, 0, 2])
    assert s["failed"] == [("0.1", "load_failed", "no map")]
    assert "NOT PLAYED 0.1: load_failed no map" in run_eval.text_of(s)


def test_a_draw_at_the_limit_is_adjudicated_only_when_asked_and_only_when_clear():
    ahead = result("0.0", -1, sides=[side(army=900), side(structures=300)])
    close = result("0.0", -1, sides=[side(army=899), side(structures=300)])
    assert [run_eval.score_a(ahead, g) for g in (0, 1)] == [0.5, 0.5]
    assert [run_eval.score_a(ahead, g, True) for g in (0, 1)] == [1.0, 0.0]
    assert run_eval.score_a(close, 0, True) == 0.5


def test_the_interval_never_claims_certainty_and_covers_the_truth():
    p, low, high = run_eval.interval([1.0] * 20)
    assert (p, high) == (1.0, 1.0)
    assert 0.83 < low < 0.85  # Wilson, 20 of 20
    rng = random.Random(11)
    for truth in (0.5, 0.7, 0.9):
        covered = 0
        for _ in range(400):
            pairs = [((rng.random() < truth) + (rng.random() < truth)) / 2 for _ in range(100)]
            _, low, high = run_eval.interval(pairs)
            covered += low <= truth <= high
        assert covered >= 368  # 92 % of 400; 95 % is nominal


def test_pools():
    assert run_eval.parse_pool("local=8", ["h"]) == ("local", 8, ["h"])
    assert run_eval.parse_pool("vps=12:ssh host 'a b'", ["h"]) == ("vps", 12, ["ssh", "host", "a b"])
    with pytest.raises(Exception):
        run_eval.parse_pool("local", ["h"])


# a stand-in for the harness: answers, dies on seed 13, hangs on seed 14, refuses seed 15
FAKE = r"""
import json, sys, time
print(json.dumps({"ready": True}), flush=True)
for line in sys.stdin:
    job = dict(item.split("=", 1) for item in line.rstrip("\n").split("\t"))
    if job["seed"] == "13": sys.exit(3)
    if job["seed"] == "14": time.sleep(60)
    if job["seed"] == "16": print(json.dumps({"id": job["id"], "status": "engine_error", "error": "why"}), flush=True); sys.exit(3)
    status = "load_failed" if job["seed"] == "15" else "ok"
    print(json.dumps({"id": job["id"], "status": status}), flush=True)
"""


def test_every_job_gets_one_result_through_crashes_and_hangs(tmp_path):
    with open(tmp_path / "log", "wb") as log:
        workers = [run_eval.Worker(pool, [sys.executable, "-c", FAKE], None, log) for pool in ("x", "x", "y")]
        got = []
        jobs = [({"id": str(i), "seed": i}, None) for i in range(10, 30)] + [({"id": "only-y", "seed": 1}, ["y"])]
        run_eval.run_jobs(jobs, workers, 2.0, lambda job, r: got.append(r))
        for w in workers:
            w.stop()
        assert sorted(r["id"] for r in got) == sorted(j["id"] for j, _ in jobs)
        assert {r["id"]: r["status"] for r in got if r["status"] != "ok"} == {"13": "crashed", "14": "timeout", "15": "load_failed", "16": "engine_error"}
        assert next(r for r in got if r["id"] == "only-y")["pool"] == "y"
        with pytest.raises(ValueError):
            run_eval.run_jobs([({"id": "0"}, ["z"])], workers, 1.0, None)


def test_a_worker_that_is_refused_at_first_is_started_again(tmp_path, monkeypatch):
    monkeypatch.setattr(run_eval.Worker, "retry_seconds", 0.01)
    refused = f"import os, sys\nn = len(os.listdir({str(tmp_path / 'tries')!r}))\nopen({str(tmp_path / 'tries')!r} + f'/{{n}}', 'w')\nif n < 3: sys.exit(255)\n"
    (tmp_path / "tries").mkdir()
    with open(tmp_path / "log", "wb") as log:
        worker = run_eval.Worker("x", [sys.executable, "-c", refused + FAKE], None, log)
        assert worker.play({"id": "a", "seed": 1}, 5.0)["status"] == "ok"
        worker.stop()
        never = run_eval.Worker("x", [sys.executable, "-c", "pass"], None, log)
        assert never.play({"id": "a", "seed": 1}, 5.0)["status"] == "worker_failed"
