#!/usr/bin/env python3
"""Private map placement and texture-user audit. Requires both retail installs.

    python3 tools/christmas_w3d/tree_census.py --pack DIR --bfme2-pack BASE_DIR --out REPORT_DIR

Use the repository map oracle's pure archive lists with each edition's own
precedence. The RotWK set includes maps inherited from the base game. Counts
are placements, including cinematics and separate map variants, not a measure
of camera visibility. The generated CSVs contain measurements only.
"""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
import csv
from functools import lru_cache
import os
from pathlib import Path
import re
import sys

from tree_patch import FESTIVE, NEEDLES, SHARED, SHEETS, SPRUCE, WINTER, exception, tree_templates
from w3dlib import (
    RetailBigIndex, W3D_CHUNK_HLOD, W3D_CHUNK_MESH, W3D_CHUNK_SHADERS,
    parse_chunks, parse_hlod, parse_mesh_info,
)


@lru_cache(maxsize=None)
def objects(archive, offset, size):
    # Reuse the repository's RefPack decoder and bounded map reader. Only walk
    # ObjectsList. Script names, teams and build lists are not placed objects.
    import census
    import fullparse
    body, _ = census.decode(census.read_entry(archive, offset, size))
    names, pos = census.parse_toc(body)
    reader = fullparse.R(body, pos, len(body))
    counts = Counter()
    while reader.left():
        chunk = names[reader.u32()]
        reader.u16()
        length = reader.u32()
        reader.need(length)
        limit = reader.p+length
        if chunk == "ObjectsList":
            while reader.p < limit:
                if names[reader.u32()] != "Object":
                    raise ValueError("Non-object in ObjectsList")
                reader.u16()
                length = reader.u32()
                end = reader.p+length
                if end > limit:
                    raise ValueError("Map object overruns ObjectsList")
                record = fullparse.R(body, reader.p, end)
                record.raw(16)  # XYZ and angle. See fullparse.p_Object.
                flags, name = record.i32(), record.astr().lower()
                if not flags & 0x36:  # MapObject.h road and bridge endpoints
                    counts[name] += 1
                reader.p = end
        reader.p = limit
    return counts


def audit_aliases(index, templates):
    """Fail on any non-conifer referencing an overridden stem, incl. FX props."""
    users = defaultdict(set)
    for _, (model, tex) in templates.items():
        if tex in SHEETS:
            users[tex].add(model)
    for path in index.all_w3d_paths():
        stem = path.rsplit("\\", 1)[-1][:-4]
        data = index.read_path(path).lower()
        for match in re.finditer(rb"\.(?:tga|dds|png|jpg)\x00", data):
            prefix = data[max(0, match.start()-64):match.start()]
            tex = re.split(rb"[^a-z0-9_-]", prefix)[-1].decode("ascii")
            if tex in SHEETS:
                users[tex].add(stem)
    # INIs may specify a stem without the file extension, including in FX.
    pattern = re.compile(rb"\b(?:" + b"|".join(t.encode("ascii") for t in SHEETS) + rb")\b")
    for path in index.entries:
        if not path.endswith(".ini") or path.endswith("\\naturetrees.ini"):
            continue
        text = re.sub(rb"(?m)(;|//).*", b"", index.read_path(path).lower())
        for tex in pattern.findall(text):
            users[tex.decode()].add(path)
    for tex in users:
        unexpected = users[tex] - NEEDLES.keys()
        if unexpected:
            raise RuntimeError(f"Unsafe atlas alias {tex}: {sorted(unexpected)}")
        if len(users[tex]) > 1 and not any(users[tex] <= family for family in SHARED):
            raise RuntimeError(f"Partial builds would split {tex}: {sorted(users[tex])}")
    return users


def triangles(data, replacement=None):
    chunks = parse_chunks(data)
    meshes = [c for c in chunks if c.chunk_id == W3D_CHUNK_MESH and not parse_mesh_info(c).is_hidden]
    # A visible original canopy alone, or the old colour-baked cones, cannot
    # count as a successful replacement just because a file with that name exists.
    if replacement in NEEDLES:
        if (len(meshes) != 1 or not parse_mesh_info(meshes[0]).textures
                or not meshes[0].find_first(W3D_CHUNK_SHADERS).data[12]):
            raise ValueError(f"{replacement}: expected one textured, alpha-tested conifer")
    elif replacement:
        visible = {parse_mesh_info(c).mesh_name for c in meshes}
        attached = {sub.name.rsplit(".", 1)[-1] for c in chunks if c.chunk_id == W3D_CHUNK_HLOD
                    for sub in parse_hlod(c).lods[-1]}
        if "XM_FROST" not in visible & attached:
            raise ValueError(f"{replacement}: no attached crown details at the active LOD")
    return sum(parse_mesh_info(c).num_tris for c in meshes)


def treatment(stem, tex):
    if exception(stem):
        return exception(stem)
    if stem in NEEDLES:
        return "conifer " + {SPRUCE: "star", WINTER: "lights"}.get(SHEETS[tex], "frost")
    return "branch lights" if stem in FESTIVE else "branch frost"


def run(pack, out, bfme2_pack=None):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "maps" / "oracle"))
    import census
    import fullparse

    rw, b2 = (Path(os.environ[key]) for key in ("ROTWK_INSTALL", "BFME2_INSTALL"))
    out.mkdir(parents=True, exist_ok=True)
    model_rows = []
    details = []
    summary = []
    aliases = []
    problems = []
    for edition, roots, archives, assets in (
        ("RotWK", [rw, b2], fullparse.resolve_pure_bigs(rw, b2), pack),
        ("BFME2", [b2], census.resolve_archives(b2, fullparse.PURE_B2), bfme2_pack or pack),
    ):
        idx = RetailBigIndex(roots)
        templates = {name: (stem, tex) for name, stem, tex in tree_templates(idx)}
        for tex, users in sorted(audit_aliases(idx, templates).items()):
            aliases.append((edition, tex, ", ".join(sorted(users))))
            if not (assets/"textures"/(tex+".png")).exists():
                problems.append(f"Missing tree atlas {tex}")
        maps = {}
        for archive in archives:
            for path, offset, size in census.big_entries(archive):
                if path.lower().endswith(".map"):
                    maps.setdefault(path.lower(), (archive, offset, size))
        counts, excluded, modes = Counter(), Counter(), Counter()
        tri = {}
        for path, entry in sorted(maps.items()):
            costs = [0, 0]
            placed, treated = 0, 0
            for name, n in sorted(objects(*entry).items()):
                if name not in templates:
                    continue
                stem, tex = templates[name]
                mode = treatment(stem, tex)
                details.append((edition, path, name, stem, tex, mode, n))
                counts[stem] += n
                if exception(stem):
                    excluded[mode] += n
                    continue
                placed += n
                modes[mode] += n
                if stem not in tri:
                    replacement = assets/"models"/(stem+".w3d")
                    retail = idx.find_w3d(stem)
                    if not retail or not replacement.exists():
                        problems.append(f"{edition}: missing {stem}")
                        continue
                    tri[stem] = (triangles(retail[1]), triangles(replacement.read_bytes(), stem))
                treated += n
                for i in range(2):
                    costs[i] += n * tri[stem][i]
            summary.append((edition, path, placed, treated, *costs))
        for stem, n in sorted(counts.items()):
            model_rows.append((edition, stem, n, exception(stem) or "treated", *tri.get(stem, ("", ""))))
        print(edition, len(maps), "map files,", sum(k.startswith("maps/") for k in maps), "under maps/,",
              len(tri), "models,", sum(modes.values()), "placements", dict(modes), "exclusions", dict(excluded))
    for filename, header, rows in (
        ("models", "edition model count status retail_triangles pack_triangles", model_rows),
        ("placements", "edition map template model texture treatment count", details),
        ("maps", "edition map placements handled retail_triangles pack_triangles", summary),
        ("atlas_users", "edition texture models", aliases),
    ):
        with (out/(filename+".csv")).open("w", newline="", encoding="utf-8") as file:
            writer = csv.writer(file)
            writer.writerow(header.split())
            writer.writerows(rows)
    if problems:
        raise RuntimeError("\n".join(sorted(set(problems))))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pack", type=Path, required=True)
    parser.add_argument("--bfme2-pack", type=Path, help="Check standalone BFME2 assets separately")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    run(args.pack, args.out, args.bfme2_pack)
