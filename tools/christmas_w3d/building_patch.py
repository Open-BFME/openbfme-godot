"""Surface-fitted seasonal structures. The installed models supply all contacts."""
from __future__ import annotations

from collections import defaultdict
from math import dist
import re
from fnmatch import fnmatchcase

from building_detail import candles, details
from building_pose import collapse_pose, construction_pose
from building_surface import UP, Roof, add, cross, dot, facade, mix, mul, surfaces, unit
from building_trim import Trim
from building_switch import add_switch_snow
from w3dlib import (
    W3D_CHUNK_HIERARCHY, W3D_CHUNK_HLOD, W3D_CHUNK_MESH, W3D_CHUNK_MESH_HEADER3,
    _encode_fixed, parse_chunks, parse_hierarchy, parse_hlod, parse_mesh_info, patch_w3d_file, write_chunks,
)

# Bind-pose measurements. These seven walkways are above the side wall, well
# inside the keep footprint. No ground, exit, build plot or expansion anchors.
# Values are terrace Y, deck Z, tree scale, pier Y and lamp Z, arch wreath Z.
FORTS = {
    "gb": (-38, 48, 1., 16, 28, None),
    "eb": (-44, 53, .74, 12, 36, 69),
    "db": (-40, 54, .88, 14, 26, None),
    "mb": (-40, 51, .91, 11, 34, 56),
    "ib": (-60, 48, .79, 14, 32, 50),
    "wb": (-38, 55, .94, 13, 30, None),
    "kb": (-59, 52, .83, 14, 32, None),
}
STYLES = {"gb": "Men", "eb": "Elves", "db": "Dwarves", "mb": "Mordor",
          "ib": "Isengard", "wb": "Goblins", "kb": "Angmar", "rb": "Rohan"}
IDENTITY = (((1., 0., 0.), (0., 1., 0.), UP), (0., 0., 0.))


def _group(trim, roof, plan):
    y, height, scale = plan[:3]
    # The simplified Elven terrace has a beveled inner edge.
    bevel = trim.style == "Elves" and trim.lod == 2
    if bevel:
        y = -46
    z, seat = roof.at(0, y)
    if not seat or abs(z-height) > 3 or seat.normal[2] < .91:
        return
    # All feet land on the actual deck. Check the entire cluster again for
    # each variant. On the Mordor build the deck splits across two pivots.
    items = []
    for x, dy in ((-12, -1), (10, -1), (7, -5), (3, -5 if bevel else -7)):
        px, py = x*scale, y+dy*scale
        h, f = roof.at(px, py)
        if not f or abs(h-z) > 1.5:
            return
        items.append((f.bone, (px, py, h+.19)))
    trim.fir(seat.bone, (0, y, z), scale)
    trim.snowman(*items[0])
    for (bone, p), size, shade in zip(items[1:], (4.6, 3.7, 3.2), (1, 7, 5)):
        trim.parcel(bone, p, size*scale, shade)
    trim.counts["snowman"] += 1
    trim.counts["gifts"] += 3


def _entrance(trim, faces, plan):
    pier, lamp, center = plan[3:]
    if center:
        hit = facade(faces, (152, 0, center), (-1, 0, 0))
        if hit and hit[0][0] > 47:
            p, f = hit
            trim.wreath(f.bone, p, (1, 0, 0), 11.5)
    if not trim.lod:
        for sign in (-1, 1):
            hit = facade(faces, (152, sign*pier, lamp), (-1, 0, 0))
            if hit and hit[0][0] > 40:
                p, f = hit
                trim.lantern(f.bone, p, (1, 0, 0))


def _doors(trim, faces, stem, uses):
    # Only recognizable leaves. In particular the two halves of a double
    # door can rotate in opposite directions and must never share a decal.
    door_draw = "door" in stem or any("door" in u.draw or "DOOR_" in u.state for u in uses)
    leaves = defaultdict(list)
    for f in faces:
        if ("door" in f.part or (door_draw and len(faces) <= 180)
                or ("wallgate" in stem and f.part.startswith("box"))):
            leaves[f.bone, f.part].append(f)
    for (bone, part), tris in leaves.items():
        vertical = [f for f in tris if abs(f.normal[2]) < .16]
        if not vertical:
            continue
        normal = max(vertical, key=lambda f: f.area).normal
        if abs(normal[0]) > .75 and normal[0] < 0:
            normal = mul(normal, -1)
        tangent = unit(cross(UP, normal))
        out = cross(tangent, UP)
        points = [p for f in tris for p in f.vertices]
        heights = [p[2] for p in points]
        across = [dot(p, tangent) for p in points]
        depth = [dot(p, out) for p in points]
        width, height = max(across)-min(across), max(heights)-min(heights)
        if stem.startswith(("dbwallgaten", "kbangwgn")) and 78 < width < 82:
            # A single rising or descending slab. Both sides are visible
            # to players. Seat the wreath below the projecting iron ridge.
            for sign in (-1, 1):
                hit = facade(tris, (15*sign, 0, 23), (-sign, 0, 0), 15)
                if hit and abs(hit[1].normal[0]) > .97:
                    trim.wreath(bone, hit[0], hit[1].normal, 18.)
            continue
        if stem.startswith("gbwallgaten") and part.startswith("box"):
            # One swag on each independently moving panel. The exporter
            # splits each top rail into two nearly equal edges.
            rail = [p for p in points if dot(p, out) > max(depth)-.1 and p[2] > max(heights)-.1]
            outer = min(abs(v) for v in across) > 15
            if rail:
                ordered = sorted(rail, key=lambda p: dot(p, tangent))
                if 18 < dist(ordered[0], ordered[-1]) < 22:
                    trim.garland(bone, ordered[0], ordered[-1], out, .85, pennant=outer)
            if outer:
                continue  # wreaths on the two central panels
        if not (5 <= width <= 38 and height >= 9 and max(depth)-min(depth) < width*.5):
            continue
        origin = add(mul(tangent, (min(across)+max(across))*.5), mul(out, max(depth)+1))
        hit = facade(tris, add(origin, mul(UP, min(heights)+.59*height)), mul(out, -1))
        if hit:
            trim.wreath(bone, hit[0], out, min(width*.84, height*.45, 13.5))


def _valances(trim, roof, exposed, fort, damaged, wall):
    # Select runs of the exposed roof perimeter. Split long runs at the
    # actual visible spans so that a tower interrupts the string.
    runs = []
    for f, a, b, out, length in roof.eaves(exposed):
        if length < 7 or (fort and min(a[2], b[2]) < 36):
            continue
        if dot(out, mix(a, b, .5)) < -1 and not wall:
            continue
        steps = max(2, round(length/2.))
        start = None
        for i in range(steps+1):
            if i < steps:
                p = mix(a, b, (i+.5)/steps)
                z, _ = roof.at(*p[:2])
                if z <= p[2]+.8:
                    if start is None:
                        start = i
                    continue
            if start is not None:
                span = length*(i-start)/steps
                if span >= 7.:
                    runs.append((span, f.bone, mix(a, b, start/steps), mix(a, b, i/steps), out))
                start = None
    limit = ((24, 15, 10) if fort else (4, 3, 2) if wall else (8, 5, 3))[trim.lod]
    if damaged:
        limit //= 2
    placed = []
    for span, bone, a, b, out in sorted(runs, reverse=True):
        mid = mix(a, b, .5)
        if any(dist(mid, other) < 6.5 for other in placed):
            continue
        parts = min(5, max(1, round(span/23)))
        for i in range(parts):
            p, q = mix(a, b, i/parts), mix(a, b, (i+1)/parts)
            # The Gondor keep's lower buttresses flare out 1.9 units below
            # the lip. Let the hanging fabric clear those stones.
            flare = 2.1 if fort and trim.style == "Men" and 46 < p[2] < 51 else 0.
            trim.garland(bone, p, q, out, 1. if fort else .85,
                         pennant=not damaged and (wall or span/parts >= 18), flare=flare)
        placed.append(mid)
        if len(placed) >= limit:
            break


def _patch_building_w3d(raw_bytes, stem, uses, lib, hierarchies, results, index):
    """Keep all existing materials, animation chunks, pivots and HLOD bindings."""
    chunks = parse_chunks(raw_bytes)
    lod = min(u.lod for u in uses)
    base = stem[:-1] if lod else stem
    hlods = [parse_hlod(c) for c in chunks if c.chunk_id == W3D_CHUNK_HLOD]
    meshes = [c for c in chunks if c.chunk_id == W3D_CHUNK_MESH]
    before = sum(parse_mesh_info(m).num_tris for m in meshes)
    results[stem] = ("no eligible surface", before, 0)
    if not meshes:
        return None
    if len(hlods) > 1 or (hlods and len(hlods[0].lods) != 1) or (not hlods and len(meshes) != 1):
        results[stem] = ("unverified model layout", before, 0)
        return None
    hlod = hlods[0] if hlods else None
    hierarchy = next((parse_hierarchy(c) for c in chunks if c.chunk_id == W3D_CHUNK_HIERARCHY), None)
    if hlod and not hierarchy:
        hierarchy = hierarchies.get(hlod.hierarchy_name.lower())
    if hlod and not hierarchy:
        results[stem] = ("unverified hierarchy " + hlod.hierarchy_name, before, 0)
        return None
    end = None
    if base.endswith("_d3"):
        end = collapse_pose(index, hierarchy, uses) if hierarchy else None
        if end is None:
            results[stem] = ("no verified collapse clip", before, 0)
            return None
        results[stem] = ("static remains", before, 0)
    pose = construction_pose(index, hierarchy, uses, base, chunks) if hierarchy and not end else None
    transforms = pose or (hierarchy.bind_world_transforms() if hierarchy else [IDENTITY])
    switches = {s for u in uses for s in u.switches}
    night = {s for u in uses for s in u.night}
    faces = []
    switched = defaultdict(list)
    for face in surfaces(chunks, hlod, hierarchy, transforms):
        part = face.part
        if part in night:
            continue
        if part.startswith(("v1", "v2")) or any(fnmatchcase(part, pattern) for pattern in switches):
            switched[part].append(face)
        else:
            faces.append(face)
    roof = Roof(faces)
    fort = FORTS.get(stem[:2]) if re.fullmatch(r"..fortress?(?:_a|_d[123])?", base) else None
    wrecked = base.endswith(("_d2", "_ud2", "_d3")) or all("REALLYDAMAGED" in u.state for u in uses)
    wall = any("wall" in u.template.lower() for u in uses)
    style = STYLES.get(stem[:2], "Rohan" if stem.startswith("rgeneric") else "Neutral")
    if base.startswith(("gbfarm", "gbstable")):
        style = "Rohan"
    elif base.startswith("ebbarracks"):
        style = "Dwarves"
    elif base.startswith("mbfurnace"):
        style = "Isengard"
    elif base.startswith(("gwatchers", "muorc", "mugenhar")):
        style = "Mordor"
    elif base.startswith("iuscaff"):
        style = "Isengard"
    elif base == "wugobkng_totem":
        style = "Goblins"
    elif any("lair" in u.template.lower() for u in uses):
        style = "Goblins"
    trim = Trim(style, lod)
    if pose:
        trim.counts["raised"] = 1
    exposed = list(roof.exposed())
    # Keep the largest projected patches in simpler LODs. The supporting
    # face still comes from that LOD. Never project high detail onto a hole.
    budget = ((680, 340, 160) if fort else (96, 54, 30) if wall else (250, 140, 68))[lod]
    threshold = .08 if base == "wugobkng_totem" else (.45, 1.7, 3.5)[lod]
    for f in sorted(exposed, key=lambda t: -t.area*t.normal[2])[:budget]:
        if f.area*f.normal[2] >= threshold:
            trim.drift(f)
    if "door" not in base:
        if base.startswith("gbwallgaten"):
            exposed = [f for f in exposed if not f.part.startswith("box")]
        _valances(trim, roof, exposed, fort, wrecked, wall)
    _doors(trim, faces, base, uses)
    if not end:
        details(trim, faces, base)
        candles(trim, faces, meshes, hlod, transforms)
    if fort:
        if end:
            # Never leave part of the terrace group above the fallen keep.
            check = Trim(style, lod)
            _group(check, roof, fort)
        if not end or not check.above_ground(transforms, end):
            _group(trim, roof, fort)
        _entrance(trim, faces, fort)
    if end:
        trim.keep_sinking_parts(transforms, end)
    extra = 0
    for mesh in meshes:
        part = parse_mesh_info(mesh).mesh_name.lower()
        if not end and part in switched:
            extra += add_switch_snow(mesh, switched[part], transforms, lod, lib.tex_out_dir)
    if extra:
        trim.counts["upgrade_snow"] = extra
        raw_bytes = write_chunks(chunks)
    if not extra and not any(layer.faces for layer in (trim.snow, trim.art, trim.lights)):
        return None
    container = hlod.name if hlod else parse_mesh_info(meshes[0]).mesh_name
    additions = list(trim.export(container, transforms, lib.tex_out_dir))
    added = extra + sum(parse_mesh_info(m).num_tris for m, _ in additions)
    results[stem] = (" ".join(f"{k}={v}" for k, v in sorted(trim.counts.items())), before, added)
    if not hlod:
        # A standalone mesh has no HLOD into which to insert the new passes.
        # Qualify its old geometry inside the wrapper to avoid a self-reference.
        original = meshes[0]
        header = original.find_first(W3D_CHUNK_MESH_HEADER3)
        header.data = header.data[:8] + _encode_fixed("STONE", 16) + _encode_fixed(container, 16) + header.data[40:]
        return patch_w3d_file(raw_bytes, replace_subobjects={container: [(original, 0)] + additions})
    return patch_w3d_file(raw_bytes, add_subobjects=additions)
