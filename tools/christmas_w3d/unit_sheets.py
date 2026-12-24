#!/usr/bin/env python3
"""Generate labelled OpenBFME contact sheets under a private workspace.

Example (from the repository root, with both install environment variables):
    python3 tools/christmas_w3d/unit_sheets.py --godot godot --retail --variants
    python3 tools/christmas_w3d/unit_sheets.py --only 'musauron|gumaarms' --size 400
    python3 tools/christmas_w3d/unit_sheets.py --check

The player supplies the built pack. Uses W3DInstancer, not a simulation.
Each PNG is ten poses by three views. Missing animations are left blank,
except that idle falls back to a labelled bind pose. See inventory.json for
all template, inherited module, state, weapon and upgrade observations.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import struct
import subprocess
from copy import deepcopy
from collections import defaultdict

from PIL import Image, ImageDraw, ImageFont

from unit_fitter import dominant_vertices
from unit_roster import inventory, shots
from w3dlib import (RetailBigIndex, parse_chunks, parse_hlod, parse_mesh_info,
                    W3D_CHUNK_HLOD, W3D_CHUNK_MESH, W3D_CHUNK_VERTICES,
                    W3D_CHUNK_TRIANGLES)

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / "workspace/christmas/units"


def bounds(data):
    """Bone-local boxes let the renderer frame each moving pose independently."""
    chunks = parse_chunks(data)
    hlod = next((parse_hlod(c) for c in chunks if c.chunk_id == W3D_CHUNK_HLOD), None)
    bones = {s.name.split(".")[-1].upper(): s.bone_index
             for s in hlod.lods[0]} if hlod and hlod.lods else {}
    boxes = defaultdict(list)
    for c in chunks:
        if c.chunk_id != W3D_CHUNK_MESH:
            continue
        info = parse_mesh_info(c)
        verts = c.find_first(W3D_CHUNK_VERTICES)
        if not info or info.is_hidden or not verts:
            continue
        name = info.mesh_name.upper()
        if name.startswith(("SHARD", "BBOX", "BND_BOX", "BOUNDINGBOX")) or (
                name.startswith("PLANE") and info.textures and info.textures[0].lower().startswith("ex")):
            continue
        # The mount patch can remove indexed triangles while retaining the
        # old backing vertex array for the rider. Frame the drawn vertices.
        used = {i for tri in struct.iter_unpack("<3I20x", c.find_first(W3D_CHUNK_TRIANGLES).data)
                for i in tri}
        for i, (bone, p) in enumerate(dominant_vertices(c, bones.get(name, 0))):
            if i in used:
                boxes[name, bone].append(p)
    # JHDrag has isolated points over 600 units up on ROOTTRANSFORM.
    # The animated dragon spans about 100 units at ground level.
    return [[name, bone, [round(f(axis), 3) for f in (min, max) for axis in zip(*ps)]]
            for (name, bone), ps in boxes.items()
            if not (bone == 0 and hlod and hlod.hierarchy_name.upper() == "JHDRAG_SKL"
                    and min(p[2] for p in ps) > 600)]


def hero_sample(row, data, boxes):
    """Resolve Create-a-Hero macros and show one named equipment set.

    The standalone renderer has no selected hero profile. The mesh names in
    this sample are recorded in the job, never written back to the INI.
    """
    hierarchy = next(parse_hlod(c).hierarchy_name for c in parse_chunks(data)
                     if c.chunk_id == W3D_CHUNK_HLOD)
    prefix = hierarchy.rsplit("_", 2)[0]
    meshes = {b[0] for b in boxes}
    selected, hidden = [], {"BARREL", "ARROW", "SPEAR", "FIREBRAND_FX01"}
    if row["model"].startswith("chss_or"):
        hidden.add("OBJECT02")
    preferences = ("AXE_01", "BOW_03", "CMSWORD01", "SWRD_05", "URUK_SWORD_01",
                   "WIZARDSTAFF01", "TROLLHAMMER", "SHLD_01")
    for pattern in (r"HLMT_", r"BOOT_", r"GNLT_", r"SLDR_", r"CHEST_", r"SHLD_|SHIELD_",
                    r"SWR?D_|SWORD|AXE|PAXE|BOW|CLUB|HMR|STFF|CMSWORD|TROLL|URUK_SWORD|WIZARD|"
                    r"GURTHANG|FIREBRAND|MITHLOND|BELTHRONDING|WESTRON"):
        choices = sorted(m for m in meshes if re.match(pattern, m) and "FX" not in m)
        if choices:
            selected.append(next((p for p in preferences if p in choices), choices[0]))
            hidden.update(choices)
    row["sample_equipment"] = selected
    row["bind_hide"] = sorted(hidden - set(selected))
    for options in row["poses"].values():
        for attempt in options:
            attempt["clip"] = attempt["clip"].replace("#(MODEL)", prefix)
            attempt["hide"] = sorted((set(attempt["hide"]) | hidden) - set(selected))
    # Several templates append a variation number to ATKA even though the
    # installed skeleton only provides one unnumbered clip.
    substitute = []
    for option in row["poses"]["attack"]:
        base = re.sub(r"(ATK[A-Z])\d+$", r"\1", option["clip"])
        if base != option["clip"]:
            substitute.append(dict(option, clip=base))
    if not row["model"].startswith("char_"):
        row["poses"]["attack"] = substitute + row["poses"]["attack"]


def label(out, rows, results, size, retail):
    sheets = out / "sheets"
    sheets.mkdir(exist_ok=True)
    font = ImageFont.truetype("DejaVuSans.ttf", 14)
    small = ImageFont.truetype("DejaVuSans.ttf", 11)
    groups = defaultdict(list)
    for row in rows:
        key = row["id"]
        render = results[key]
        if not render.get("frames") or not (out / (key + ".png")).is_file():
            continue
        with Image.open(out / (key + ".png")) as raw:
            width = size * (11 if retail else 10)
            img = Image.new("RGB", (width, 3*size+72), "#16212b")
            draw = ImageDraw.Draw(img)
            draw.text((7, 6), f'{row["faction"]}    {row["source"]}   /   {key}   '
                      '    |    front, side, rear 3/4', font=font)
            img.paste(raw, (0, 47))
            if (retail and results[key+"-retail"].get("frames")
                    and (out / (key+"-retail.png")).is_file()):
                with Image.open(out / (key+"-retail.png")) as ref:
                    img.paste(ref.crop((0, 0, size, 3*size)), (size*10, 47))
                draw.text((10*size+4, 27), "Retail idle", fill="#ffc377", font=font)
            for x in range(10):
                draw.text((x*size+5, 28), "Unavailable", font=small, fill="#ffa29b")
            for f in render["frames"]:
                x = f["x"] * size
                clip = f["clip"].split(".")[-1] or "BIND ONLY"
                draw.rectangle((x, 25, x+size-1, 46), fill="#26394a")
                draw.text((x+4, 28), f'{f["motion"]}    {clip}   f{f["frame"]}', font=small)
            draw.text((6, 3*size+52), ", ".join(row["objects"])[:width//8], font=small)
            img.save(sheets / f'{row["faction"]}-{key}.jpg', quality=96, subsampling=0)
            groups[row["faction"]].append(key)
    for group, keys in groups.items():
        for page in range(0, len(keys), 10):
            batch = keys[page:page+10]
            thumb = 99
            banner = 19
            img = Image.new("RGB", (12*thumb, 22+len(batch)*(thumb+banner)), "#16212b")
            draw = ImageDraw.Draw(img)
            for i, name in enumerate(["Idle", "Side", "Rear 3/4"] + [f"{m} {n}" for m in
                                          ["Walk", "Attack", "Death"] for n in range(1, 4)]):
                draw.text((i*thumb+4, 2), name, font=font)
            for j, key in enumerate(batch):
                y = 22 + j*(thumb+banner)
                draw.text((5, y), f"{group}    {key}", font=font, fill="#ffda95")
                with Image.open(out / (key+".png")) as raw:
                    for i, (x, v) in enumerate([(0, 0), (0, 1), (0, 2)] +
                                                 [(x, (x-1) % 3) for x in range(1, 10)]):
                        tile = raw.crop((x*size, v*size, (x+1)*size, (v+1)*size))
                        img.paste(tile.resize((thumb, thumb), Image.Resampling.LANCZOS),
                                  (i*thumb, y+banner))
            img.save(sheets / f"index-{group}-{page//10+1:02}.jpg", quality=95, subsampling=0)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--godot", default="godot")
    ap.add_argument("--pack", type=Path, default=BASE/"pack")
    ap.add_argument("--out", type=Path, default=BASE/"poses")
    ap.add_argument("--size", type=int, default=288)
    ap.add_argument("--only", default="")
    ap.add_argument("--attack-clip", help="Sample a declared special clip matching this regex in the attack columns")
    ap.add_argument("--variants", action="store_true", help="Include upgrade and weapon toggle samples")
    ap.add_argument("--lod", action="store_true")
    ap.add_argument("--retail", action="store_true")
    ap.add_argument("--check", action="store_true", help="Only run the engine model compatibility check")
    ap.add_argument("--strict", action="store_true", help="Fail after labelling if any requested render has errors")
    ap.add_argument("--pack-only", action="store_true")
    ap.add_argument("--hide", default="", help="Regex of subobject names to hide, e.g. ^(FELL_BEAST|WINGS)$")
    ap.add_argument("--frame", help="Frame matching meshes with surrounding geometry still visible, e.g. ^XM_HAT")
    ap.add_argument("--margin", type=float, default=1.0, help="Multiply camera span, e.g. 2.4 to see around a cap")
    ap.add_argument("--tilt", type=float, default=9.0, help="Elevation in degrees, negative for an underside view")
    args = ap.parse_args()
    if args.size < 32 or not 1 <= args.margin <= 100 or not -90 <= args.tilt <= 90:
        ap.error("Use a tile size of at least 32, a margin of 1–100 and a tilt of -90 to 90.")
    out, pack = args.out.resolve(), args.pack.resolve()
    if not (pack / "models").is_dir():
        ap.error("Build a local asset pack first")
    out.mkdir(parents=True, exist_ok=True)
    rows = []
    skipped = {}
    if not args.check:
        installs = ["BFME2_INSTALL"]
        if os.environ.get("OPENBFME_EDITION", "").lower() != "bfme2":
            installs.insert(0, "ROTWK_INSTALL")
        idx = RetailBigIndex([Path(os.environ[k]) for k in installs])
        roster = inventory(idx)
        (out/"inventory.json").write_text(json.dumps(roster, indent=1))
        plan = shots(roster, variants=args.variants, attack_clip=args.attack_clip)
        for key, row in sorted(plan.items()):
            variants = ("", "l", "m") if args.lod and row["model"].endswith("_skn") else ("",)
            for suffix in variants:
                name = row["model"] + suffix
                key2 = name + key[len(row["model"]):]
                if not re.search(args.only, key2 + " " + " ".join(row["objects"]), re.I):
                    continue
                packed = pack/"models"/(name + ".w3d")
                retail = idx.find_w3d(name)
                if not retail or (args.pack_only and not packed.exists()):
                    if not suffix:
                        skipped[key2] = "No W3D file" if not retail else "Unmodified retail"
                    continue
                data = packed.read_bytes() if packed.exists() else retail[1]
                boxes = bounds(data)
                if not boxes:
                    skipped[key2] = "No drawable mesh"
                    continue
                item = dict(row, id=key2, model=name, bounds=boxes, packed=packed.exists())
                if name.startswith("ch") and "_skn" in name:
                    item["poses"] = deepcopy(item["poses"])
                    hero_sample(item, data, boxes)
                if args.hide:
                    item["hide"] = sorted({mesh for mesh, _, _ in boxes if re.search(args.hide, mesh, re.I)})
                if args.frame:
                    item["bounds"] = [b for b in boxes if re.search(args.frame, b[0], re.I)]
                    if not item["bounds"]:
                        skipped[key2] = "No matching framing mesh"
                        continue
                rows.append(item)
    job = dict(rows=rows, skipped=skipped, out=str(out), size=args.size, retail=args.retail,
               pack=str(pack), check=args.check, margin=args.margin, tilt=args.tilt,
               frame=args.frame or "")
    (out/"job.json").write_text(json.dumps(job))
    env = dict(os.environ)
    for kind in ("DATA", "CACHE", "CONFIG"):
        env["XDG_"+kind+"_HOME"] = str(out.parent/kind.lower())
    command = [args.godot, "--audio-driver", "Dummy", "--path", str(ROOT/"godot"),
               "--resolution", "320x180", "--script", str(Path(__file__).with_name("unit_poses.gd").resolve()),
               "--", str(out/"job.json")]
    if args.check:
        command.insert(1, "--headless")
    print(f"Requesting {len(rows)} sheets. {len(skipped)} omitted, see {out}/job.json.", flush=True)
    (out/"render.json").unlink(missing_ok=True)
    for row in rows:
        for suffix in (("", "-retail") if args.retail else ("",)):
            (out / (row["id"] + suffix + ".png")).unlink(missing_ok=True)
    with (out/"godot.log").open("w") as log:
        result = subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT)
    if not (out/"render.json").exists():
        raise SystemExit(f"Godot produced no report, see {out/'godot.log'}")
    report = json.loads((out/"render.json").read_text())
    print(report.get("check"), report.get("mount_errors", ""))
    if not args.check and "renders" in report:
        renders = report["renders"]
        print("Renders with errors:", sum(bool(v["errors"]) for v in renders.values()))
        label(out, rows, renders, args.size, args.retail)
        if args.strict and any(v["errors"] for v in renders.values()):
            raise SystemExit(f"Inspect the render errors in {out / 'render.json'}")
    result.check_returncode()


if __name__ == "__main__":
    main()
