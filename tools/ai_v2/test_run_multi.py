# OpenBFME. GPL-3.0.
"""The schedule and the statistics of run_multi.py, without the game (python3 -m pytest tools/ai_v2/test_run_multi.py)."""

import argparse
import pathlib
import sys

import pytest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import run_multi  # noqa: E402

FACTIONS = [f"F{i}" for i in range(7)]


def test_a_shape_has_two_sides_and_no_more_than_eight_players():
    assert run_multi.shape_of("1v7") == (1, 7)
    assert run_multi.shape_of("4v4") == (4, 4)
    for wrong in ("1v8", "4v5", "0v2", "v3", "1x2"):
        with pytest.raises(argparse.ArgumentTypeError):
            run_multi.shape_of(wrong)


def test_a_match_takes_a_map_for_its_players_or_the_next_larger_kind():
    maps = {"4": [f"four {i}" for i in range(8)], "8": [f"eight {i}" for i in range(4)], "5": []}
    assert run_multi.maps_for(4, maps) == (4, ["four 0", "four 1", "four 2", "four 4", "four 5", "four 6"])
    assert run_multi.maps_for(4, maps, held_out=True) == (4, ["four 3", "four 7"])
    assert run_multi.maps_for(5, maps) == (8, ["eight 0", "eight 1", "eight 2"])
    with pytest.raises(ValueError):
        run_multi.maps_for(3, {"2": ["two"]})


def test_worlds_are_balanced_and_a_longer_run_extends_a_shorter_one():
    maps = ["a", "b", "c"]
    worlds = run_multi.make_worlds(21, (1, 3), FACTIONS, FACTIONS, 6, maps, 5)
    assert {sum(w["f"][0] == f for w in worlds) for f in FACTIONS} == {3}
    assert {sum(w["map"] == m for w in worlds) for m in maps} == {7}
    assert all(len(w["f"]) == 4 and len(set(w["start"])) == 4 and set(w["start"]) <= set(range(6)) for w in worlds)
    assert run_multi.make_worlds(9, (1, 3), FACTIONS, FACTIONS, 6, maps, 5) == worlds[:9]
    assert {w["f"][0] for w in run_multi.make_worlds(9, (1, 3), ["F1"], FACTIONS, 6, maps, 5)} == {"F1"}


def test_a_job_seats_us_the_mates_and_them_in_two_teams():
    world = {"id": "0", "map": "m", "seed": 3, "f": ["A", "B", "C", "D"], "start": [2, 0, 3, 1]}
    job = run_multi.job_of(world, (2, 2), "v2", "hard", "brutal", 100, "reach:1", {"film": "50"})
    assert [job[f"c{i}"] for i in range(4)] == ["v2", "hard", "brutal", "brutal"]
    assert [job[f"team{i}"] for i in range(4)] == [0, 0, 1, 1]
    assert [job[f"start{i}"] for i in range(4)] == [2, 0, 3, 1]
    assert (job["plan0"], job["film"], [k for k in job if k.startswith("plan")]) == ("reach:1", "50", ["plan0"])


def test_the_outcome_is_our_sides():
    assert run_multi.outcome({"winner": 0, "frames": 6000, "defeatedAt": [-1, 3000, 6000]}, (1, 2)) == ("won", 20.0, 2)
    assert run_multi.outcome({"winner": 1, "frames": 6000, "defeatedAt": [6000, -1, 3000]}, (1, 2)) == ("lost", 20.0, 1)
    assert run_multi.outcome({"winner": -1, "frames": 9000, "defeatedAt": [-1, -1, -1]}, (1, 2)) == ("limit", 30.0, 0)
    assert run_multi.outcome({"winner": 1, "frames": 9000, "defeatedAt": [3000, -1, 9000, 6000]}, (2, 2)) == ("won", 30.0, 2)  # the mate stood


def test_a_match_that_was_not_played_is_no_loss():
    worlds = [{"id": "0", "f": ["A", "B", "C"]}, {"id": "1", "f": ["A", "B", "C"]}]
    s = run_multi.summarise(worlds, {"0": {"id": "0", "status": "ok", "winner": 0, "frames": 3000, "defeatedAt": [-1, 1500, 3000]}, "1": {"id": "1", "status": "timeout"}}, (1, 2))
    assert (s["matches"], s["won"], s["lost"], s["enemiesFelled"], s["failed"]) == (1, 1, 0, 2, [["1", "timeout", ""]])
    assert "NOT PLAYED 1: timeout" in run_multi.text_of(s, "x", (1, 2))
