# OpenBFME. GPL-3.0.
"""Schedule and verdict tests for gate_strategy.py, without the game (python3 -m pytest tools/ai_v2/test_gate_strategy.py)."""

import collections
import pathlib
import sys

import pytest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gate_strategy as gate  # noqa: E402

MAPS = {"dev": ["a", "b", "c"], "heldout": ["d"]}
FACTIONS = ["FactionMen", "FactionWild"]


def won(job, what, minutes=10, killed=2000, lost=1000):
    seat = what["seat"]
    sides = [{"lostArmy": lost if s == seat else killed} for s in (0, 1)]
    return {"id": job["id"], "status": "ok", "winner": seat, "frames": minutes * 300, "sides": sides}


def test_every_faction_plays_every_level_equally_often_from_both_seats_on_both_kinds_of_map():
    entries = gate.schedule(["hard", "brutal"], FACTIONS, MAPS, 3, 18000, 1)
    assert len(entries) == 2 * 2 * 2 * 3 * 4
    assert len({job["id"] for job, _ in entries}) == len(entries)
    assert set(collections.Counter((w["level"], w["kind"], w["faction"], w["seat"]) for _, w in entries).values()) == {6}
    for job, what in entries:
        assert job["map"] in MAPS[what["kind"]]
        assert job[f"c{what['seat']}"] == "v2" and job[f"c{1 - what['seat']}"] == what["level"]
        assert job[f"f{what['seat']}"] == what["faction"]


def test_the_gate_is_met_when_every_part_is():
    entries = gate.schedule(["hard"], FACTIONS, MAPS, 1, 18000, 1)
    report = gate.judge(entries, {job["id"]: won(job, what) for job, what in entries})
    assert report["pass"] and report["missed"] == []
    assert report["levels"]["hard"]["all"]["trade"] == pytest.approx(2.0)
    assert report["levels"]["hard"]["all"]["minutesWon"] == 10


def test_one_faction_below_the_line_misses_the_gate_and_a_match_at_the_limit_is_not_won():
    entries = gate.schedule(["hard"], FACTIONS, MAPS, 5, 18000, 1)
    results = {job["id"]: won(job, what) for job, what in entries}
    mine = [job["id"] for job, what in entries if what["faction"] == "FactionWild"]
    for i in mine[:3]:
        results[i]["winner"] = -1
    report = gate.judge(entries, results)
    wild = report["levels"]["hard"]["factions"]["FactionWild"]
    assert (wild["matches"], wild["won"], wild["limit"], wild["lost"]) == (40, 37, 3, 0)
    assert not report["pass"]
    assert [m for m in report["missed"] if "Wild" in m] == ["hard, Wild: 92.5 % won, 95 % asked"]
    assert not [m for m in report["missed"] if "Men" in m]


def test_long_wins_and_a_bad_trade_miss_the_gate():
    entries = gate.schedule(["hard"], FACTIONS, MAPS, 1, 18000, 1)
    report = gate.judge(entries, {job["id"]: won(job, what, minutes=16, killed=900) for job, what in entries})
    assert report["missed"] == ["hard: the median win takes 16.0 minutes, less than 15 asked", "hard: trade 0.90, 1.0 asked"]


def test_a_match_that_did_not_happen_fails_the_gate_and_counts_for_nobody():
    entries = gate.schedule(["hard"], FACTIONS, MAPS, 1, 18000, 1)
    results = {job["id"]: won(job, what) for job, what in entries}
    first = entries[0][0]["id"]
    results[first] = {"id": first, "status": "timeout"}
    report = gate.judge(entries, results)
    assert not report["pass"]
    assert report["missed"] == ["1 matches were not played"]
    assert report["levels"]["hard"]["all"]["won"] == report["levels"]["hard"]["all"]["matches"] == len(entries) - 1
    assert f"NOT PLAYED {first}: timeout" in gate.text_of(report)


def test_nothing_played_is_no_pass():
    assert not gate.judge([], {})["pass"]


def test_a_held_out_map_that_was_looked_at_counts_as_a_development_map():
    assert gate.studied_too(["map dale", "map rhun"], ["map Moria", "map umbar"], ["moria"]) == (["map Moria", "map dale", "map rhun"], ["map umbar"])
    assert gate.studied_too(["map dale"], ["map umbar"], []) == (["map dale"], ["map umbar"])
    with pytest.raises(SystemExit):
        gate.studied_too(["map dale"], ["map umbar"], ["dale"])
