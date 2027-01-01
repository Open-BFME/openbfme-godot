# OpenBFME. GPL-3.0.
"""The plans, the choice of rivals and the verdict of gate_economy.py, without the game (python3 -m pytest tools/ai_v2/test_gate_economy.py)."""

import json
import pathlib
import re
import sys
import types

import pytest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gate_economy as gate  # noqa: E402

GOOD = {"earned": 1000, "army": 500, "early": 100, "cash": 0, "farms": 9, "factories": 2, "idle": 10, "factoryFrames": 1000, "heroes": 1, "upgrades": 2, "sciences": 1}


def numbers(**changed):
    return gate.means([{**GOOD, **changed}])


def test_the_searched_numbers_are_numbers_of_the_plan():
    plan = (HERE.parents[1] / "engine/src/GameLogic/SkirmishAI/AIPlan.h").read_text()
    names = set(re.findall(r"^\tint (\w+) = \d+;", plan, re.M))
    assert set(gate.RANGES) <= names


def test_random_plans_are_repeatable_and_inside_their_ranges():
    plans = gate.random_plans(50, 7)
    assert plans == gate.random_plans(50, 7) != gate.random_plans(50, 8)
    for plan in plans:
        values = dict(item.split(":") for item in plan.split(","))
        assert list(values) == list(gate.RANGES)
        assert all(low <= int(values[name]) <= high for name, (low, high) in gate.RANGES.items())


def test_every_plan_plays_the_same_worlds_and_the_own_plan_is_not_spelled_out():
    jobs = gate.jobs_for({0: "", 3: "workers:2"}, "F", ["a", "b"], 3000, 1000)
    assert [(j["id"], j["map"], j["seed"], j.get("plan0")) for j in jobs] == [
        ("0|F|0", "a", 1000, None),
        ("0|F|1", "b", 1001, None),
        ("3|F|0", "a", 1000, "workers:2"),
        ("3|F|1", "b", 1001, "workers:2"),
    ]


def test_a_record_takes_the_army_at_half_time_and_leaves_out_the_faction_s_own_science():
    series = [[300 * i, 0, 0, 0, 0, i, 2, 100 * i, 0] for i in range(1, 11)]
    economy = {"series": series, "idleFrames": 5, "factoryFrames": 50, "heroes": 1, "upgrades": 3, "sciences": 2}
    r = gate.record({"economy": [economy, {}], "sides": [{"earned": 9, "army": 1000, "cash": 7}, {}]})
    assert (r["early"], r["army"], r["farms"], r["factories"], r["sciences"]) == (500, 1000, 10, 2, 1)


def test_idle_time_is_weighed_by_the_buildings_not_by_the_matches():
    assert gate.means([{**GOOD, "idle": 0, "factoryFrames": 900}, {**GOOD, "idle": 100, "factoryFrames": 100}])["idlePercent"] == pytest.approx(10)


def test_the_best_plans_are_those_that_earned_most_and_had_as_many_soldiers_if_asked():
    by_plan = {
        0: [GOOD],
        1: [{**GOOD, "earned": 1300, "early": 0}],
        2: [{**GOOD, "earned": 1200, "army": 400}],
        3: [{**GOOD, "earned": 1100}],
        4: [{**GOOD, "earned": 900}],
    }
    assert gate.best(by_plan, 3) == [1, 2, 3]
    assert gate.best(by_plan, 3, gate.means(by_plan[0])) == [3, 0, 4]


def test_the_retest_has_the_own_plan_also_when_none_of_its_matches_was_played():
    rivals = {1: [{**GOOD, "earned": 1300, "early": 0}], 2: [{**GOOD, "earned": 1100}]}
    assert gate.to_retest({0: [GOOD], **rivals}, 1) == [0, 1, 2]
    assert gate.to_retest(rivals, 1) == [0, 1]
    assert gate.to_retest({}, 1) == [0]


def test_a_faction_whose_own_plan_was_never_played_fails_by_name(monkeypatch, tmp_path, capsys):
    listing = json.dumps({"factions": ["F"], "maps": ["a", "b", "c", "d"]})
    monkeypatch.setattr(gate.subprocess, "run", lambda *a, **k: types.SimpleNamespace(stdout=listing + "\n"))
    monkeypatch.setattr(gate, "split_maps", lambda maps: (maps[:2], maps[2:]))
    monkeypatch.setattr(gate, "Worker", lambda *a: types.SimpleNamespace(stop=lambda: None))

    def nothing_plays(jobs, workers, timeout, keep):
        for job, _ in jobs:
            keep(job, {"status": "load_failed", "error": "no map"})

    monkeypatch.setattr(gate, "run_jobs", nothing_plays)
    monkeypatch.setattr(sys, "argv", ["gate_economy.py", "--plans", "1", "--out", str(tmp_path / "out")])
    assert gate.main() == 1
    printed = capsys.readouterr().out
    assert "F                FAIL: no match of the own plan was played" in printed
    assert "NOT PLAYED search 0|F|0 on" in printed
    assert json.loads((tmp_path / "out" / "summary.json").read_text())["factions"]["F"]["missing"] == ["no match of the own plan was played"]


def test_only_a_rival_with_as_many_soldiers_has_to_be_matched():
    greedy, fair = numbers(earned=2000, early=99), numbers(earned=1050)
    assert gate.verdict(numbers(), [greedy, fair]) == (pytest.approx(100 / 1.05), [])
    assert gate.percent_of_best(numbers(), [greedy, fair]) == pytest.approx(50)
    assert gate.verdict(numbers(), [numbers(earned=1100)])[1] == ["income 90.9 %"]


def test_the_verdict_names_all_that_is_missing():
    assert gate.verdict(numbers(idle=50, heroes=0, upgrades=0, sciences=0), []) == (100, ["idle 5.0 %", "no heroes", "no upgrades", "no sciences"])
