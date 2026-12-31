#!/usr/bin/env python3
"""Catalog all RotWK 2.01 + BFME2 1.06 W3D models across all 7 factions, buildings, and trees."""

from __future__ import annotations

import json
import os
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from w3dlib import (
    RetailBigIndex,
    W3D_CHUNK_HIERARCHY,
    W3D_CHUNK_HLOD,
    W3D_CHUNK_MESH,
    parse_chunks,
    parse_hierarchy,
    parse_hlod,
    parse_mesh_info,
)

FACTION_PREFIXES = {
    "GU": "Men",
    "GB": "Men",
    "RU": "Men",
    "RB": "Men",
    "EU": "Elves",
    "EB": "Elves",
    "DU": "Dwarves",
    "DB": "Dwarves",
    "MU": "Mordor",
    "MB": "Mordor",
    "IU": "Isengard",
    "IB": "Isengard",
    "WU": "Goblins",
    "WB": "Goblins",
    "KU": "Angmar",
    "KB": "Angmar",
    "CU": "Neutral",
    "CB": "Neutral",
    "NU": "Neutral",
    "NB": "Neutral",
    "PT": "Trees",
    "PM": "Props",
    "PL": "Props",
    "PR": "Props",
}


def classify_file(stem: str) -> tuple[str, str]:
    up = stem.upper()
    if up.startswith(("PT", "TRE", "TREE")) or "TREE" in up or "PINE" in up or "FIR" in up or "OAK" in up or "MALLORN" in up:
        if not up.startswith(("GU", "RU", "EU", "DU", "MU", "IU", "WU", "KU", "GB", "RB", "EB", "DB", "MB", "IB", "WB", "KB")):
            return "Trees", "tree"
    pref2 = up[:2]
    fac = FACTION_PREFIXES.get(pref2, "Other")
    if pref2.endswith("B") and fac in ("Men", "Elves", "Dwarves", "Mordor", "Isengard", "Goblins", "Angmar", "Neutral"):
        kind = "building"
    elif pref2.endswith("U") and fac in ("Men", "Elves", "Dwarves", "Mordor", "Isengard", "Goblins", "Angmar", "Neutral"):
        kind = "unit"
    elif fac == "Trees":
        kind = "tree"
    else:
        kind = "other"
    return fac, kind


def main() -> None:
    for key in ("ROTWK_INSTALL", "BFME2_INSTALL"):
        if not os.environ.get(key):
            sys.exit(f"Set {key} to the game folder.")
    idx = RetailBigIndex([Path(os.environ["ROTWK_INSTALL"]), Path(os.environ["BFME2_INSTALL"])])
    w3ds = idx.all_w3d_paths()
    print(f"Total W3D files indexed: {len(w3ds)}")

    # First pass: index all hierarchies by lowercase name
    hierarchies = {}
    records = []
    counts = Counter()

    for vp in w3ds:
        base = vp.rsplit("\\", 1)[-1]
        stem = base[:-4]
        up = stem.upper()
        # Skip animation-only files (most are *_IDLA, *_RUNA, *_ATKA, etc., or have no mesh)
        data = idx.read_path(vp)
        if not data:
            continue
        try:
            chunks = parse_chunks(data)
        except Exception:
            continue
        for c in chunks:
            if c.chunk_id == W3D_CHUNK_HIERARCHY:
                try:
                    h = parse_hierarchy(c)
                    hierarchies[h.name.lower()] = [p.name for p in h.pivots]
                except Exception:
                    pass
        meshes = [parse_mesh_info(c) for c in chunks if c.chunk_id == W3D_CHUNK_MESH]
        meshes = [m for m in meshes if m is not None]
        if not meshes:
            continue
        hlods = [parse_hlod(c) for c in chunks if c.chunk_id == W3D_CHUNK_HLOD]
        hname = hlods[0].hierarchy_name if hlods else ""
        fac, kind = classify_file(stem)
        counts[(fac, kind)] += 1
        records.append({
            "file": base,
            "path": vp,
            "stem": stem,
            "faction": fac,
            "kind": kind,
            "hierarchy": hname,
            "hlod_name": hlods[0].name if hlods else "",
            "num_meshes": len(meshes),
            "mesh_names": [m.mesh_name for m in meshes[:24]],
            "total_tris": sum(m.num_tris for m in meshes),
            "has_skin": any(m.is_skin for m in meshes),
        })

    # Attach resolved bone names
    head_hits = Counter()
    for r in records:
        bones = hierarchies.get(r["hierarchy"].lower(), [])
        r["num_bones"] = len(bones)
        head_bones = [b for b in bones if "head" in b.lower() or "hat" in b.lower() or "helm" in b.lower()]
        r["head_bones"] = head_bones
        if head_bones:
            head_hits[r["faction"]] += 1

    print("\nMesh-bearing W3D files by (faction, kind):")
    for (fac, kind), cnt in sorted(counts.items()):
        print(f"  {fac:10s} {kind:10s}: {cnt:4d}")
    print("\nModels with head bones by faction:")
    for fac, cnt in sorted(head_hits.items()):
        print(f"  {fac:10s}: {cnt:4d}")

    out_path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("workspace/retail_w3d_catalog.json")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps({"total": len(records), "records": records}, indent=1))
    print(f"\nWrote catalog ({len(records)} mesh-bearing W3Ds) to {out_path}")


if __name__ == "__main__":
    main()
