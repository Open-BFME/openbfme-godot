"""The stop register (tools/stops_count.py): docs/STOPS.md and docs/stops/S-*.md."""
from __future__ import annotations

import re
import sys
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import stops_count  # noqa: E402


def test_the_register_is_well_formed():
    assert stops_count.open_count(stops_count.register_text()) > 0  # tolerance: the count itself is pinned nowhere on purpose, it moves with every stop


def test_a_stop_in_a_file_of_its_own_is_counted_and_checked(tmp_path):
    md, d = tmp_path / "STOPS.md", tmp_path / "stops"
    d.mkdir()
    md.write_text("| S-1 | code | a |\n")
    (d / "README.md").write_text("how to add one\n")
    (d / "S-2.md").write_text("| S-2 | code | b |\n\nmore text\n")
    assert stops_count.open_count(stops_count.register_text(md, d)) == 2
    for name, text in (("S-3.md", "| S-4 | code | c |\n"), ("S-3.md", "no row\n"), ("S-3.md", "| S-3 | code | c |\n| S-5 | code | c |\n")):
        (d / name).write_text(text)
        with pytest.raises(ValueError):
            stops_count.register_text(md, d)
    (d / "S-3.md").unlink()
    (d / "S-1.md").write_text("| S-1 | code | twice |\n")
    with pytest.raises(ValueError):
        stops_count.open_count(stops_count.register_text(md, d))


def test_open_count_skips_closed_rows_only():
    text = ("| ID | Kind |\n|---|---|\n"
            "| S-1 | code | a |\n| S-2 | project | b |\n| S-3 | closed | c |\n| S-40 | code | d |\n")
    assert stops_count.open_count(text) == 3


@pytest.mark.parametrize("text", ["| S-1 | cod | a |\n", "| S-1 | code | a |\n| S-1 | code | b |\n", "| S-1 |code| a |\n"])
def test_malformed_rows_are_errors(text):
    with pytest.raises(ValueError):
        stops_count.open_count(text)


def test_no_script_excuses_a_result_with_a_closed_stop():
    # a harness that reports "stop S-n" in the place of a failure hides a regression once the stop is closed
    closed = set(re.findall(r"^\| (S-\d+) \| closed \|", stops_count.register_text(), re.M))
    assert closed
    scripts = HERE.parent / "godot" / "scripts"
    found = [f"{p.name}:{i}: {m}" for p in sorted(scripts.glob("*.gd")) for i, line in enumerate(p.read_text(encoding="utf-8").splitlines(), 1)
             for m in re.findall(r"\bstop (S-\d+)", line.split("#")[0]) if m in closed]
    assert not found
