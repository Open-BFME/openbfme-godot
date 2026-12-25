#!/usr/bin/env python3
"""Count triangles from both HLODs of each horde member in the local game.

One row per initial payload, alternative default model and available detail
level. Distinct alternative models are choices, not cumulative costs. Includes
mounts and every drawable upgrade layer. Excludes initially hidden W3D meshes,
unreferenced meshes, particles, reinforcements and separately spawned banners.
"""
from __future__ import annotations

import argparse
import csv
from functools import lru_cache
import json
import os
from pathlib import Path

from unit_roster import inventory
from w3dlib import (RetailBigIndex, W3D_CHUNK_HLOD, W3D_CHUNK_MESH, parse_chunks,
                    parse_hlod, parse_mesh_info)


def triangles(raw):
    chunks = parse_chunks(raw)
    lod = next((parse_hlod(c) for c in chunks if c.chunk_id == W3D_CHUNK_HLOD), None)
    counts = {}
    for chunk in chunks:
        if chunk.chunk_id == W3D_CHUNK_MESH:
            mesh = parse_mesh_info(chunk)
            if mesh and not mesh.is_hidden:
                counts[mesh.mesh_name.upper()] = mesh.num_tris
    names = ([sub.name.split(".")[-1].upper() for sub in lod.lods[0]]
             if lod and lod.lods else counts)
    return {name: counts[name] for name in names if name in counts}


def costs(idx, roster, pack):
    @lru_cache(maxsize=None)
    def measure(name):
        retail = idx.find_w3d(name)
        if retail is None:
            return None
        path = pack / "models" / (name + ".w3d")
        before = triangles(retail[1])
        after = triangles(path.read_bytes()) if path.exists() else before
        hats = sum(n for k, n in after.items() if k.startswith("XM_HAT"))
        return sum(before.values()), sum(after.values()), hats

    for unit, obj in sorted(roster["objects"].items()):
        if not obj["hordes"]:
            continue
        for draw in obj["draw"]:
            choices = {m["model"] for m in draw["models"]
                       if m["conditions"] in ("", "NONE") and m["model"] != "none"}
            for name in sorted(choices):
                levels = ("", "m", "l") if name.endswith("_skn") else ("",)
                for level in levels:
                    result = measure(name + level)
                    if not result:
                        continue
                    old, new, hats = result
                    for horde, count in sorted(obj["hordes"].items()):
                        numbers = [old, new, new - old, hats]
                        yield (horde, unit, draw["tag"], name+level, count, *numbers,
                               *(n * count if isinstance(count, int) else "" for n in numbers))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--pack", required=True, type=Path)
    ap.add_argument("--inventory", type=Path, help="Reuse inventory.json from unit_sheets.py")
    ap.add_argument("--out", required=True, type=Path, help="Private CSV output file")
    args = ap.parse_args()
    if not (args.pack / "models").is_dir():
        ap.error("Build the asset pack before counting triangles.")
    installs = ["BFME2_INSTALL"]
    if os.environ.get("OPENBFME_EDITION", "").lower() != "bfme2":
        installs.insert(0, "ROTWK_INSTALL")
    idx = RetailBigIndex([Path(os.environ[k]) for k in installs])
    roster = json.loads(args.inventory.read_text()) if args.inventory else inventory(idx)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open("w", encoding="utf-8", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(("horde", "member", "draw", "model", "count", "retail", "packed",
                         "delta", "headgear", "horde_retail", "horde_packed", "horde_delta",
                         "horde_headgear"))
        writer.writerows(costs(idx, roster, args.pack))


if __name__ == "__main__":
    main()
