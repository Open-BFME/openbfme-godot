#!/usr/bin/env python3
"""Build the full-suite MiddleEarthChristmas W3D Asset Pack for OpenBFME.

Reads the player's local RotWK 2.01 + BFME2 1.06 BIG archives (never committing
any retail bytes to git) and patches units, heroes, mounts, fortresses, primary
buildings, and map trees across all 7 factions into a cosmetic-only OpenBFME
Asset Pack (`GameClient/AssetPacks.h`).
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
from collections import Counter
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
from glb_to_w3d import (
    W3DPrimitive,
    load_glb_as_w3d_primitives,
    primitives_to_w3d_chunks,
    transform_primitive,
    transform_primitive_mat3,
)
from mount_art import blend
from pack_common import skinned_mesh, spectral_material
from mount_patch import CAH_MOUNTS, patch_mounts
from building_patch import _patch_building_w3d
from building_roster import inventory, roster, write_inventory
from tree_patch import _extract_w3d_tree_models, _patch_tree_w3d
from unit_art import cap
from unit_fitter import compute_custom_hat_fit
from unit_gear import dress, house_textures
from w3dlib import (
    RetailBigIndex,
    W3D_CHUNK_HIERARCHY,
    W3D_CHUNK_HLOD,
    W3D_CHUNK_MESH,
    W3DChunk,
    W3DHierarchy,
    parse_chunks,
    parse_hierarchy,
    parse_hlod,
    parse_mesh_info,
    patch_w3d_file,
    write_chunks,
)

from pack_files import check_destination, check_sources, pack_directory

DEFAULT_MODELS_DIR = Path(__file__).resolve().parent / "art" / "assets" / "models"
DEFAULT_OUT_DIR = (
    Path(os.environ.get("APPDATA") or Path.home() / "AppData" / "Roaming") / "Godot"
    if sys.platform == "win32"
    else Path.home() / "Library" / "Application Support" / "Godot"
    if sys.platform == "darwin"
    else Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local" / "share") / "godot"
) / "app_userdata" / "OpenBFME" / "openbfme-mod-packs" / "christmas"

FACTION_PREFIXES = {
    "GU": "Men", "GB": "Men", "RU": "Men", "RB": "Men",
    "EU": "Elves", "EB": "Elves",
    "DU": "Dwarves", "DB": "Dwarves",
    "MU": "Mordor", "MB": "Mordor",
    "IU": "Isengard", "IB": "Isengard",
    "WU": "Goblins", "WB": "Goblins",
    "KU": "Angmar", "KB": "Angmar",
    "CU": "Neutral", "CB": "Neutral", "NU": "Neutral", "NB": "Neutral",
}

HERO_KEYWORDS = (
    "aragorn", "boromir", "faramir", "gandalf", "theoden", "eomer", "eowyn",
    "frodo", "sam", "merry", "pippin", "elrond", "legolas", "arwen", "glorf",
    "haldir", "thrand", "galad", "treebeard", "gimli", "dain", "gloin",
    "sauron", "witch", "wchkng", "nazgul", "blkrider", "mthsrn", "mthmnt",
    "gothmog", "balrog", "saruman", "lurtz", "sharku", "wormtng", "grima",
    "gorkil", "shelob", "drogoth", "karsh", "morgom", "rogash", "hwitch",
    "earnur", "brand", "bard", "smaug", "tom", "goldb", "hero", "king",
)

HEAD_BONE_PRIORITY = (
    "bat_head", "bat_heado", "c-bat_head", "bip01 head", "bip02 head", "b_head", "head",
)
def _find_bone_index(hier: W3DHierarchy, candidates: Sequence[str]) -> int:
    by_low = {p.name.lower(): p.index for p in hier.pivots}
    for cand in candidates:
        if cand in by_low:
            return by_low[cand]
    # Substring fallback for head bones (avoiding mount heads when searching rider head)
    for p in hier.pivots:
        low = p.name.lower()
        if any(cand in low for cand in candidates):
            return p.index
    return -1


class AssetLibrary:
    def __init__(self, models_dir: Path, tex_out_dir: Path):
        self.models_dir = models_dir
        self.tex_out_dir = tex_out_dir
        self._cache: Dict[str, List[W3DPrimitive]] = {}

    def get(self, filename: str) -> List[W3DPrimitive]:
        if filename in self._cache:
            return self._cache[filename]
        p = self.models_dir / filename
        if not p.exists():
            raise FileNotFoundError(f"Missing Christmas GLB asset: {p}")
        prims = load_glb_as_w3d_primitives(p, self.tex_out_dir, tex_prefix="xm")
        self._cache[filename] = prims
        return prims

    def hero_hat(self, style: str) -> List[W3DPrimitive]:
        if style == "Goblins":
            return self.get("hat_goblins_troop.glb")
        if style == "Neutral":
            return self.get("santa_hat_hero.glb")
        return self.get(f"hat_{style.lower()}_hero.glb")


def _split_cap(primitive, container, head, other, bind, seat):
    # KUWWolf's high-detail skull opens along Y=0 on the howl and death
    # tracks. Fit each side to its own pivot and let the wool bridge the seam.
    if other < 0 or other == head:
        raise RuntimeError(f"{container}: missing second skull pivot")
    points = [tuple(a+b for a, b in zip(p, seat)) for p in primitive.vertices]
    weights = [blend(head, other, min(100, max(0, round(50-25*y))))
               for _, y, _ in primitive.vertices]
    return skinned_mesh("XM_HAT00", container, points, primitive.normals, primitive.uvs,
                        primitive.triangles, primitive.material, weights, bind)


def _lookup_override(stem: str, overrides: Dict[str, dict]) -> Optional[dict]:
    low = stem.lower()
    best_k = ""
    best_v = None
    for k, v in overrides.items():
        if k.startswith("_"):
            continue
        if low.startswith(k.lower()) and len(k) > len(best_k):
            best_k = k
            best_v = v
    return best_v


def _patch_unit_w3d(
    raw_bytes: bytes,
    stem: str,
    faction: str,
    hierarchies: Dict[str, W3DHierarchy],
    lib: AssetLibrary,
    overrides: Dict[str, dict],
    fit_log: Optional[List[dict]] = None,
    index: Optional[RetailBigIndex] = None,
    house=frozenset(),
) -> Optional[bytes]:
    chunks = parse_chunks(raw_bytes)
    hlods = [parse_hlod(c) for c in chunks if c.chunk_id == W3D_CHUNK_HLOD]
    if not hlods:
        return None
    hlod = hlods[0]
    container = hlod.name
    hier = None
    for c in chunks:
        if c.chunk_id == W3D_CHUNK_HIERARCHY:
            hier = parse_hierarchy(c)
            break
    if hier is None:
        hier = hierarchies.get(hlod.hierarchy_name.lower())
    if hier is None or not hlod.lods:
        return None

    subs0 = [(so.bone_index, so.name) for so in hlod.lods[0]]
    bind_wt = hier.bind_world_transforms()
    low_stem = stem.lower()
    is_hero = (low_stem.startswith(("ch", "mugothwarg", "gugdf", "rueomr", "ruhhs_theo",
                                    "ruewn", "gufrmrhrs", "kukhwal", "kuhwaldar", "kukng",
                                    "euglrfdl", "euglrf", "euthrndl", "eugaldrl", "wugobkng", "wugbkmnt"))
               or any(k in low_stem for k in HERO_KEYWORDS))
    # A reduced skin can weld the rider's entire head into its torso or
    # simplify away one operator's brow. For the same skeleton use the
    # detailed head sample and seat at every LOD, even in an --only build.
    fit_stem, fit_chunks, fit_subs = low_stem, chunks, subs0
    if index and low_stem.endswith(("_sknl", "_sknm")):
        detailed = index.find_w3d(low_stem[:-1])
        if detailed:
            base = parse_chunks(detailed[1])
            base_lod = next((parse_hlod(c) for c in base if c.chunk_id == W3D_CHUNK_HLOD), None)
            if (base_lod and base_lod.lods
                    and base_lod.hierarchy_name.lower() == hlod.hierarchy_name.lower()):
                fit_stem, fit_chunks = low_stem[:-1], base
                fit_subs = [(so.bone_index, so.name) for so in base_lod.lods[0]]
    ov = _lookup_override(fit_stem, overrides)

    add_subs: List[Tuple[W3DChunk, int]] = []
    level = 2 if low_stem.endswith(("_sknl", "_l")) else int(low_stem.endswith(("_sknm", "_m")))
    style = (ov or {}).get("style", faction)
    if low_stem.startswith(("ruroh", "rurrm", "rurhr", "rueom", "rueow", "ruewn", "ruhhs", "rutheo",
                            "rugaml", "ruarch", "ruyeo", "rupsnt", "ruspear", "rusmaid")):
        style = "Rohan"
    if low_stem.startswith(("eudwarf", "rudwrf", "ruaxe", "rubatl", "rugimli")):
        style = "Dwarves"
    if low_stem.startswith(("rulego", "ruarw", "ruelf", "ruelr", "rulaelf", "ruhaldir", "ruelvn")):
        style = "Elves"
    unit_rec: dict = {"stem": stem, "faction": faction, "hero": is_hero, "weapons": [], "shields": []}

    ghost = low_stem.startswith(("ruothhrse_", "ruoath3"))
    if ghost:
        owners = {parse_mesh_info(c).mesh_name: c for c in chunks if c.chunk_id == W3D_CHUNK_MESH}
        rider = next((mesh for name, mesh in owners.items() if name.startswith("OATHBREAKER")), None)
        if not rider:
            raise RuntimeError(f"{stem}: missing Oathbreaker material source")

    # 1. Per-unit cranial-slice custom-fitted Santa hat
    heads = [_find_bone_index(hier, HEAD_BONE_PRIORITY)]
    if ov and ov.get("heads"):
        heads = [hier.find_bone(name) for name in ov["heads"]]
    for head_number, head_bone in enumerate(heads):
        if head_bone < 0 or head_bone >= len(bind_wt) or (ov and ov.get("skip_hat")):
            continue
        brot, bpos = bind_wt[head_bone]
        seat = ov["fixed_seats"][head_number] if ov and ov.get("fixed_seats") else ov
        hfit = compute_custom_hat_fit(fit_chunks, fit_subs, head_bone, brot, bpos, is_hero, seat)
        # A rigid hat must have a matching head, even on the death/debris files.
        if not hfit.vertex_count:
            unit_rec.setdefault("unverified", []).append("No head vertices on " + hier.pivots[head_bone].name)
            continue
        # Create-a-Hero has interchangeable helmet meshes. Leave the top
        # of the headpiece open for crests on the player's chosen helmet.
        crown = low_stem.startswith("ch") or bool(ov and ov.get("crown"))
        if level or crown or not is_hero or style == "Rohan":
            source = cap(style, level, lib.tex_out_dir, crown=crown, royal=is_hero, ghost=ghost)
        else:
            source = lib.hero_hat(style)
        hat_prims = [transform_primitive(p, scale=hfit.scale_xyz, rot_y_deg=hfit.pitch_deg,
                                         rot_z_deg=hfit.yaw_deg) for p in source]
        if seat and seat.get("split_head") and not level:
            primitive, = hat_prims
            mesh = _split_cap(primitive, container, head_bone, hier.find_bone(seat["split_head"]),
                              bind_wt, hfit.world_seat)
            add_subs.append((mesh, 0))
        else:
            local = [transform_primitive_mat3(p, hfit.inv_bone_rot, hfit.local_seat) for p in hat_prims]
            prefix = f"XM_HAT{head_number}_" if head_number else "XM_HAT"
            for mc in primitives_to_w3d_chunks(local, container, prefix):
                if ghost:
                    spectral_material(mc, rider)
                add_subs.append((mc, head_bone))
        unit_rec["hat" if not head_number else f"hat_{head_number}"] = {
            "bone": hier.pivots[head_bone].name, "style": style, "crown": crown,
            "triangles": sum(len(p.triangles) for p in hat_prims),
            "scale": [round(x, 2) for x in hfit.scale_xyz],
            "rx": round(hfit.cranial_rx, 2), "ry": round(hfit.cranial_ry, 2),
            "spikes": hfit.has_spikes, "verts": hfit.vertex_count,
        }

    # 2. Mounts (cavalry, BattleWagon): mount_patch.py
    m_add, mounts = patch_mounts(chunks, hier, bind_wt, container, low_stem, lib, hierarchies)
    add_subs.extend(m_add)
    if ghost:
        for name, pieces in mounts.items():
            for mesh, _ in pieces:
                spectral_material(mesh, owners[name])

    # Follow morphs, switches and upgrades on the same subobject as the retail item.
    if not (ov and ov.get("skip_inlay")):
        dress(chunks, subs0, hier, bind_wt, low_stem, lib.tex_out_dir, unit_rec, house=house, ghost=ghost)
    decorated = unit_rec["weapons"] or unit_rec["shields"]
    if not add_subs and not mounts and not decorated:
        return None
    if decorated:
        raw_bytes = write_chunks(chunks)
    if fit_log is not None and not low_stem.endswith(("_sknl", "_sknm")):
        fit_log.append(unit_rec)
    return patch_w3d_file(raw_bytes, add_subobjects=add_subs, replace_subobjects=mounts)


def main() -> None:
    ap = argparse.ArgumentParser(description="Build MiddleEarthChristmas full-suite W3D Asset Pack.")
    ap.add_argument("--rotwk", type=Path, default=os.environ.get("ROTWK_INSTALL") or None)
    ap.add_argument("--bfme2", type=Path, default=os.environ.get("BFME2_INSTALL") or None)
    ap.add_argument("--bfme2-only", action="store_true", help="Build from standalone BFME2 without RotWK")
    ap.add_argument("--models", type=Path, default=DEFAULT_MODELS_DIR)
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT_DIR)
    ap.add_argument("--overrides", type=Path, default=Path(__file__).resolve().parent / "unit_fit_overrides.json")
    ap.add_argument("--report-json", type=Path, default=None, help="Optional path to dump per-unit fit report JSON")
    ap.add_argument("--clean", action="store_true", help="Replace an earlier generated pack on success (the default)")
    ap.add_argument("--building-report", type=Path, help="Write building object, draw, model states and costs to CSV")
    ap.add_argument("--only", default=None, help="Build only the models whose file name matches this regular expression")
    args = ap.parse_args()

    if not args.bfme2:
        ap.error("Set BFME2_INSTALL or pass --bfme2.")
    if not args.bfme2_only and not args.rotwk:
        ap.error("Set ROTWK_INSTALL or pass --rotwk, or use --bfme2-only.")
    installs = [args.bfme2] if args.bfme2_only else [args.rotwk, args.bfme2]
    try:
        protected = [p for p in (args.rotwk, args.bfme2, args.models) if p]
        protected.extend(Path(os.environ[k]) for k in ("BFME2_INSTALL", "ROTWK_INSTALL") if os.environ.get(k))
        out = check_destination(args.out, protected)
        for report in (args.report_json, args.building_report):
            if report:
                check_destination(report, protected + [out], report=True)
        overrides = json.loads(args.overrides.read_text())
        print("Indexing retail BIG archives from:", *installs)
        idx = RetailBigIndex(installs)
        check_sources(args.bfme2, "bfme2")
        if not args.bfme2_only:
            check_sources(args.rotwk, "rotwk")
        edition = "bfme2" if args.bfme2_only else "rotwk"
        with pack_directory(out, edition, args.only is not None) as folder:
            build(args, folder, idx, overrides)
    except (OSError, ValueError, RuntimeError, re.error) as exc:
        ap.error(str(exc))


def build(args, folder, idx, overrides):
    fit_log: List[dict] = []
    models_out = folder / "models"
    tex_out = folder / "textures"
    models_out.mkdir()
    tex_out.mkdir()
    w3ds = idx.all_w3d_paths()
    house = house_textures(idx)
    tree_files = _extract_w3d_tree_models(idx)
    missing = tree_files.keys() - idx.by_basename.keys()
    if missing:
        raise ValueError("Missing standing trees " + ", ".join(sorted(missing)))
    building_uses = list(inventory(idx))
    buildings = roster(building_uses)
    building_results = {}
    print(f"Indexed {len(w3ds)} W3Ds, {len(tree_files)} tree models (including scripted props).")

    # Pass 1: index all hierarchies across all W3Ds
    hierarchies: Dict[str, W3DHierarchy] = {}
    for vp in w3ds:
        data = idx.read_path(vp)
        if data is None or len(data) != idx.entries[vp].size:
            raise ValueError(f"Missing or truncated W3D {vp}")
        if not data:
            print(f"Unverified empty retail placeholder {vp}")
            continue
        try:
            chunks = parse_chunks(data)
        except ValueError as exc:
            print(f"Unverified hierarchy scan {vp}: {exc}")
            continue
        for c in chunks:
            if c.chunk_id == W3D_CHUNK_HIERARCHY:
                try:
                    h = parse_hierarchy(c)
                    hierarchies[h.name.lower()] = h
                except ValueError as exc:
                    print(f"Unverified hierarchy {vp}: {exc}")
    print(f"Indexed {len(hierarchies)} W3D hierarchies.")

    lib = AssetLibrary(args.models, tex_out)
    stats = Counter()
    errors = []

    for vp in w3ds:
        fname = vp.rsplit("\\", 1)[-1]
        stem = fname[:-4]
        low_fname = fname.lower()
        if args.only and not re.search(args.only, low_fname):
            continue
        if not idx.entries[vp].size:
            continue  # Empty retail placeholder reported in the hierarchy pass.
        data = idx.read_path(vp)

        patched: Optional[bytes] = None
        category = ""
        try:
            if low_fname in tree_files:
                patched = _patch_tree_w3d(data, stem, lib, index=idx, aliases=tree_files[low_fname], only=args.only)
                category = "Trees"
            elif stem in buildings:
                uses = buildings[stem]
                patched = _patch_building_w3d(data, stem, uses, lib, hierarchies, building_results, idx)
                category = f"{next((u.faction for u in uses if u.faction != 'Arnor'), uses[0].faction)}:buildings"
            else:
                pref2 = stem[:2].upper()
                fac = FACTION_PREFIXES.get(pref2)
                if (stem.lower() in CAH_MOUNTS or stem.lower() in {"ch_shield01", "cine_gryrng"}
                        or re.fullmatch(r"ch(?:ar|cm|dw|hw|ss|tl|wz)_\w+_skn[lm]?", stem.lower())):
                    pref2, fac = "GU", "Men"
                elif re.fullmatch(r"(?:dragstrike|jhdrag|sumndrag)_skn[lm]?|chieftain01", stem.lower()):
                    pref2, fac = "WU", "Goblins"
                if fac is not None:
                    if pref2.endswith("U"):
                        patched = _patch_unit_w3d(data, stem, fac, hierarchies, lib, overrides, fit_log, index=idx, house=house)
                        category = f"{fac}:units"
        except ValueError as exc:
            if low_fname not in {"cuwyrm_cld_skl.w3d", "cuwyrm_cld_skn.w3d",
                                  "guhbtshfb_cinb.w3d", "guhbtshfb_cinc.w3d"}:
                errors.append(f"{fname}: {exc}")
                continue
            # Skip known malformed/unused retail cinematic W3D chunks cleanly
            print(f"Skipped malformed {fname}: {exc}")
            stats["skipped_malformed"] += 1
            continue
        except Exception as exc:
            errors.append(f"{fname}: {exc}")
            continue

        if patched is not None:
            # Self-verify chunk integrity
            parse_chunks(patched)
            (models_out / low_fname).write_bytes(patched)
            stats[category] += 1

    # Write pack info text (AssetPacks whitelist allows .txt/.md)
    summary = {
        "pack": "MiddleEarthChristmas",
        "total_models": len(list(models_out.glob("*.w3d"))),
        "total_textures": len(list(tex_out.glob("*"))),
        "by_category": dict(sorted(stats.items())),
        "errors": errors[:20],
    }
    (folder / "README.txt").write_text(
        "Middle-earth Christmas W3D Asset Pack (cosmetic only)\n"
        f"Patched W3D models: {summary['total_models']}\n"
        f"Custom textures: {summary['total_textures']}\n"
        + "\n".join(f"  {k}: {v}" for k, v in sorted(stats.items()))
        + "\n"
    )
    if args.building_report is not None:
        write_inventory(args.building_report, building_uses, building_results)
    if args.report_json is not None:
        args.report_json.parent.mkdir(parents=True, exist_ok=True)
        args.report_json.write_text(json.dumps(fit_log, indent=1))
    print(json.dumps(summary, indent=2))
    weapons_fitted = sum(len(u["weapons"]) for u in fit_log)
    shields_fitted = sum(len(u["shields"]) for u in fit_log)
    spikes_detected = sum(1 for u in fit_log if u.get("hat", {}).get("spikes"))
    print(f"Per-unit custom fits: {len(fit_log)} base units, {weapons_fitted} equipment surfaces, {shields_fitted} shield surfaces, {spikes_detected} spiked-helm heads adjusted.")
    if errors:
        raise ValueError(f"{len(errors)} build errors. First error: {errors[0]}")


if __name__ == "__main__":
    main()
