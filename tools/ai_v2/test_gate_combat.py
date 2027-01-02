# OpenBFME. GPL-3.0.
"""Aggregation and gate-verdict tests for gate_combat.py, without the game (python3 -m pytest tools/ai_v2/test_gate_combat.py)."""

import pathlib
import sys

import pytest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gate_combat as gate  # noqa: E402


def test_estimate_aggregation_sums_shards_and_checks_85_percent_gate():
    s0 = {"decided": 50, "correct_all": 43, "uneven": 45, "correct_uneven": 39, "clear_pred": 46, "correct_clear": 40}
    s1 = {"decided": 50, "correct_all": 44, "uneven": 45, "correct_uneven": 38, "clear_pred": 48, "correct_clear": 41}
    agg = gate.aggregate_estimate([s0, s1])
    assert agg["total"] == 100
    assert agg["uneven"] == 90
    assert agg["correct_uneven"] == 77
    assert agg["acc_uneven"] == pytest.approx(77 / 90, abs=1e-4)
    assert agg["pass"] is True

    bad = gate.aggregate_estimate([{"decided": 20, "correct_all": 15, "uneven": 20, "correct_uneven": 16, "clear_pred": 20, "correct_clear": 16}])
    assert bad["acc_uneven"] == pytest.approx(0.8)
    assert bad["pass"] is False


def test_bench_aggregation_uses_exact_killed_and_lost_across_shards():
    s0 = {
        "games": 4,
        "wins": 3,
        "killed": 6000.0,
        "lost": 4000.0,
        "by_faction": {
            "FactionMen": {"games": 2, "wins": 2, "win_rate": 1.0, "killed": 3600.0, "lost": 2000.0, "trade": 1.8},
            "FactionWild": {"games": 2, "wins": 1, "win_rate": 0.5, "killed": 2400.0, "lost": 2000.0, "trade": 1.2},
        },
    }
    s1 = {
        "games": 4,
        "wins": 3,
        "killed": 5200.0,
        "lost": 3600.0,
        "by_faction": {
            "FactionMen": {"games": 2, "wins": 2, "win_rate": 1.0, "killed": 2800.0, "lost": 1600.0, "trade": 1.75},
            "FactionWild": {"games": 2, "wins": 1, "win_rate": 0.5, "killed": 2400.0, "lost": 2000.0, "trade": 1.2},
        },
    }
    agg = gate.aggregate_bench([s0, s1], mirror=True)
    assert agg["games"] == 8
    assert agg["wins"] == 6
    assert agg["trade"] == pytest.approx(11200.0 / 7600.0, abs=1e-4)
    assert agg["by_faction"]["FactionMen"]["trade"] == pytest.approx(6400.0 / 3600.0, abs=1e-4)
    assert agg["by_faction"]["FactionWild"]["trade"] == pytest.approx(4800.0 / 4000.0, abs=1e-4)
    assert agg["pass"] is True


def test_bench_gate_fails_when_any_faction_drops_below_1_15():
    shard = {
        "games": 4,
        "wins": 3,
        "killed": 6000.0,
        "lost": 4000.0,
        "by_faction": {
            "FactionMen": {"games": 2, "wins": 2, "win_rate": 1.0, "killed": 3800.0, "lost": 2000.0, "trade": 1.9},
            "FactionWild": {"games": 2, "wins": 1, "win_rate": 0.5, "killed": 2200.0, "lost": 2000.0, "trade": 1.1},
        },
    }
    agg = gate.aggregate_bench([shard], mirror=True)
    assert agg["trade"] == pytest.approx(1.5)
    assert agg["min_faction_trade"] == pytest.approx(1.1)
    assert agg["pass"] is False
