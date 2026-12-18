#!/usr/bin/env python3
"""The register of open stops: docs/STOPS.md and one file per newer stop, docs/stops/S-<number>.md.

A new stop gets a file of its own, named after its ID and holding its one row in STOPS.md's format (text below the row is fine), so two changes
that each add a stop never edit the same file. An open stop is a row whose Kind is not `closed` (docs/ROADMAP.md, "Stop burn-down"): the `code`
rows (runtime-reported gaps) and the `project` rows (provenance facts). `python3 tools/stops_count.py` checks the register and prints the count;
nothing else repeats that number, so it cannot go stale.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
STOPS = REPO / "docs" / "STOPS.md"
STOPS_DIR = REPO / "docs" / "stops"

ROW = re.compile(r"^\| (S-\d+) \| ([a-z]+) \|")
KINDS = {"code", "project", "closed"}


def kinds(text: str) -> dict[str, str]:
    """ID -> Kind for every stop row; an unknown Kind or a repeated ID is an error, never skipped."""
    out: dict[str, str] = {}
    for n, line in enumerate(text.splitlines(), 1):
        if not line.startswith("| S-"):
            continue
        m = ROW.match(line)
        if not m or m.group(2) not in KINDS:
            raise ValueError(f"stop register line {n}: a stop row without a known Kind ({sorted(KINDS)})")
        if m.group(1) in out:
            raise ValueError(f"stop register line {n}: {m.group(1)} is listed twice")
        out[m.group(1)] = m.group(2)
    return out


def open_count(text: str) -> int:
    return sum(1 for k in kinds(text).values() if k != "closed")


def register_text(stops_md: Path = STOPS, directory: Path = STOPS_DIR) -> str:
    """STOPS.md followed by every docs/stops/S-*.md; a file that does not hold exactly the one row it is named after is an error"""
    parts = [stops_md.read_text(encoding="utf-8")]
    for path in sorted(directory.glob("*.md")):
        if path.name == "README.md":
            continue
        text = path.read_text(encoding="utf-8")
        if list(kinds(text)) != [path.stem]:
            raise ValueError(f"docs/stops/{path.name}: expected the one row of {path.stem}")
        parts.append(text)
    return "\n".join(parts)


def main() -> int:
    print(f"{open_count(register_text())} open stops")
    return 0


if __name__ == "__main__":
    sys.exit(main())
