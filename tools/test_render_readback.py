"""The device layer never reads an instance shader parameter back: with the separate render thread the read waits for the frame being drawn."""
from __future__ import annotations

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
READBACK = re.compile(r"\bget_instance_shader_parameter\s*\(|\binstance_geometry_get_shader_parameter\s*\(")


def test_no_instance_shader_parameter_is_read_back():
    # the placement ghost did so once a node and frame (GodotPlacementGhost.cpp applyTint): 19 .. 24 ms a frame while placing a farm instead of 4
    files = [p for d, g in (("engine/src/GodotDevice", "*.cpp"), ("engine/src/GodotDevice", "*.h"), ("godot/scripts", "*.gd")) for p in (ROOT / d).rglob(g)]
    assert len(files) > 100
    found = []
    for p in files:
        for n, line in enumerate(p.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            if READBACK.search(line.split("//")[0]):
                found.append(f"{p.relative_to(ROOT).as_posix()}:{n}")
    assert found == []
