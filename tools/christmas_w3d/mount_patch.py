"""Replace only mount surfaces. HLODs, named upgrades and clips stay retail."""
from __future__ import annotations

import struct

from mount_art import Skin
from mount_deer import Deer
from mount_sled import ram, team, wagon
from mount_tack import scorpion, spider, warg
from w3dlib import (
    W3D_CHUNK_MATERIAL_PASS, W3D_CHUNK_MESH, W3D_CHUNK_MESH_HEADER3,
    W3D_CHUNK_STAGE_TEXCOORDS, W3D_CHUNK_TEXTURE_STAGE, W3D_CHUNK_TRIANGLES,
    W3D_CHUNK_VERTEX_INFLUENCES, W3D_CHUNK_VERTEX_NORMALS, W3D_CHUNK_VERTEX_NORMALS_2,
    W3D_CHUNK_VERTEX_SHADE_INDICES, W3D_CHUNK_VERTICES, W3D_CHUNK_VERTICES_2,
    mat3_vec, parse_mesh_info,
)

# CreateAHeroModels.inc uses these directly, outside the unit filename prefixes.
CAH_MOUNTS = {"chhw_mw_m_skn", "chhw_sm_m_skn"}
HORSE_RIGS = {
    "GUCAVALRY_SKL", "GUGDFHRS_SKL", "RUHHS_THEO_SKL", "RUEWNHRHRS_SKL",
    "RUROHRM_SKL", "RURHRMARCH_SKL", "RURRMBNR_SKL", "MUBLKRIDER_SKL",
    "MUBLKRIDER_CINA", "MUBLKRIDER_CINB", "KUTHRLMNT_SKL", "CHHW_MW_M_SKL",
    "CHHW_SM_M_SKL", "NUHORSE_SKL",
}
WARG_RIGS = {"IUWARGRIDR_SKL", "IUWARGBNR_SKL", "IUSHRKMNT_SKL", "MUGOTHWARG_SKL"}
HEROES = ("chhw", "gugdf", "gufrm", "ruhhs", "rueom", "ruewn", "ruarwn", "euglr",
          "iush", "mug", "mumth", "kukng", "gudol")
# A character can have several skins on one rig, and some rigs cross factions.
LIVERIES = (
    (("gugdf",), "shadow"), (("ruoth",), "spirit"), (("mubl", "mumth", "kukng"), "wraith"),
    (("ku",), "angmar"), (("ruhara", "mu_hcav"), "harad"),
    (("eu", "ruarwn"), "rivendell"), (("ru", "chhw_mw"), "rohan"),
    (("iu",), "isengard"), (("mu",), "mordor"), (("nu",), "forest"),
)


def _remove_faces(mesh, remove):
    """Split a single-material skin, retaining both bone-local streams,
    UV seams, smoothing groups and face planes for the surviving geometry."""
    weights = list(struct.iter_unpack("<4H", mesh.find_first(W3D_CHUNK_VERTEX_INFLUENCES).data))
    tris = mesh.find_first(W3D_CHUNK_TRIANGLES)
    indices = {}
    remaining = bytearray()
    for off in range(0, len(tris.data), 32):
        verts = struct.unpack_from("<3I", tris.data, off)
        if not remove(verts, [weights[i][0] for i in verts]):
            ids = [indices.setdefault(i, len(indices)) for i in verts]
            remaining.extend(struct.pack("<3I", *ids))
            remaining.extend(tris.data[off+12:off+32])
    if not remaining or len(remaining) == len(tris.data):
        raise RuntimeError("Could not separate " + parse_mesh_info(mesh).mesh_name)

    def select(stream, size):
        if len(stream.data) != size * len(weights):
            raise RuntimeError("Inconsistent vertex stream in " + parse_mesh_info(mesh).mesh_name)
        stream.data = b"".join(stream.data[i*size:(i+1)*size] for i in indices)

    for cid in (W3D_CHUNK_VERTICES, W3D_CHUNK_VERTEX_NORMALS,
                W3D_CHUNK_VERTICES_2, W3D_CHUNK_VERTEX_NORMALS_2):
        for stream in mesh.find_all(cid):
            select(stream, 12)
    select(mesh.find_first(W3D_CHUNK_VERTEX_INFLUENCES), 8)
    for material in mesh.find_all(W3D_CHUNK_MATERIAL_PASS):
        for stage in material.find_all(W3D_CHUNK_TEXTURE_STAGE):
            for uv in stage.find_all(W3D_CHUNK_STAGE_TEXCOORDS):
                select(uv, 8)
    shade = mesh.find_first(W3D_CHUNK_VERTEX_SHADE_INDICES)
    if shade:
        select(shade, 4)
        groups = {}
        shade.data = b"".join(struct.pack("<I", groups.setdefault(g, len(groups)))
                              for g, in struct.iter_unpack("<I", shade.data))
    tris.data = bytes(remaining)
    header = mesh.find_first(W3D_CHUNK_MESH_HEADER3)
    counts = struct.pack("<II", len(remaining)//32, len(indices))
    header.data = header.data[:40] + counts + header.data[48:]
    return mesh


def _rest_pose(hier, bind, hierarchies):
    # Standalone death and cinematic files store frame zero as the hierarchy.
    # Their skin coordinates are in the ordinary SKL's local frames. Look up
    # each joint by name: the death file has different order and debris bones.
    source = {"MUBLKRIDER_CINA": "mublkrider_skl", "MUBLKRIDER_CINB": "mublkrider_skl",
              "DUBTLWAGON_DIEA": "dubtlwagon_skl", "EUDWARFRAM_DTHA": "eudwarfram_skl"}
    if hier.name not in source:
        return bind
    rest = hierarchies[source[hier.name]]
    frames = {p.name: t for p, t in zip(rest.pivots, rest.bind_world_transforms())}
    return [frames.get(p.name, t) for p, t in zip(hier.pivots, bind)]


def _dwarves(chunks, hier, bind, rest, container, lod, lib):
    is_ram = hier.name.startswith("EUDWARFRAM")
    replacements = {}
    for chunk in chunks:
        if chunk.chunk_id != W3D_CHUNK_MESH:
            continue
        name = parse_mesh_info(chunk).mesh_name
        skin = Skin(rest, "erebor", lod, lib.tex_out_dir)
        if is_ram and name.startswith("RHINOS"):
            if name == "RHINOS":  # Both animals share the death mesh.
                team(skin, hier, "1")
                team(skin, hier, "02")
            else:
                team(skin, hier, "02" if name.endswith("01") else "1")
        elif is_ram and name.startswith(("RAMSKIN", "RAM01")):
            # Wheels and axles are welded to the upper frame and share
            # influences. Cut below the lowest point of the moving ram in
            # bind space, retaining the hammer, counterweight and uprights.
            verts = list(struct.iter_unpack("<3f", chunk.find_first(W3D_CHUNK_VERTICES).data))
            def carriage(indices, joints):
                for i, j in zip(indices, joints):
                    rotation, origin = bind[j]
                    if mat3_vec(rotation, verts[i])[2] + origin[2] >= 11.95:
                        return False
                return True
            frame = _remove_faces(chunk, carriage)
            base = Skin(bind, "erebor", lod, lib.tex_out_dir)
            ram(base, hier)
            replacements[name] = [(frame, None), (base.chunk(container, "XM_RUNNERS"), 0)]
            continue
        elif not is_ram and name in {"BEASTM", "BEAST"}:
            team(skin, hier, "1")
        elif not is_ram and name in {"DUBTLWAGONM", "DW_P19"}:
            skin = Skin(bind, "erebor", lod, lib.tex_out_dir)
            wagon(skin, hier)
        elif not is_ram and name in {"DW_P15", "DUBTLWAGONBEAST"}:
            # Detached wheel and the rhino's caparison in DIEA.
            replacements[name] = []
            continue
        else:
            continue
        replacements[name] = [(skin.chunk(container, name), None)]
    return [], replacements


def patch_mounts(chunks, hier, bind_wt, container, low_stem, lib, hierarchies):
    """Return (added subobjects, mesh replacements) for patch_w3d_file."""
    rig = hier.name.upper()
    # GUgdfHrs_SKN_M and RUHhs_Theo_M are direct hero draw states.
    lod = 2 if low_stem.endswith("_sknl") else int(low_stem.endswith("_sknm"))
    if low_stem.startswith(("dubtlwagon_skn", "eudwarfram_skn")) or low_stem in {"dubtlwagon_diea", "eudwarfram_dtha"}:
        rest = _rest_pose(hier, bind_wt, hierarchies)
        return _dwarves(chunks, hier, bind_wt, rest, container, lod, lib)
    tack = {"IUWARG_SKL": warg, "MUSPIDRDR_SKL": spider, "MUSPDBNR_SKL": spider,
            "MUSPIDRIDR_SKL": spider, "MUSPIDRIDR_SKLC": spider, "WUGBKMNT_SKL": scorpion}
    if rig in tack:
        skin = Skin(bind_wt, "wild", lod, lib.tex_out_dir)
        tack[rig](skin, {p.name: p.index for p in hier.pivots})
        return [(skin.chunk(container, "XM_TACK"), 0)], {}
    if rig not in HORSE_RIGS | WARG_RIGS | {"KUORCRIDER_SKL", "KUKNGMOUNT_SKL"}:
        return [], {}
    # Unreferenced prototype with rider indices through 85 on a 43-pivot
    # SKL. The cinematic files CINA and CINB have their own complete rigs.
    if low_stem == "mublkrider_c":
        return [], {}
    # NUHORSE_SKL is also used by the wildlife elk. They have their own art.
    if rig == "NUHORSE_SKL" and not low_stem.startswith("nuhorse"):
        return [], {}
    livery = next((style for prefixes, style in LIVERIES if low_stem.startswith(prefixes)), "gondor")
    rest = _rest_pose(hier, bind_wt, hierarchies)
    replacements = {}
    for chunk in chunks:
        if chunk.chunk_id != W3D_CHUNK_MESH:
            continue
        name = parse_mesh_info(chunk).mesh_name
        skin = Skin(rest, livery, lod, lib.tex_out_dir)
        deer = Deer(skin, hier, low_stem.startswith(HEROES))
        if rig in HORSE_RIGS and "HORSE" in name:
            deer.horse()
        elif rig in WARG_RIGS and name in {"WARG", "WARGL", "WARG_M", "WARG_L"}:
            deer.warg()
            if low_stem.startswith("iuwargridr_skn"):
                # Only these three LODs put the orc, weapon and warg into
                # WARG. The two sets have no shared triangles.
                first = hier.find_bone("BAT_PELVISO")
                rider = _remove_faces(chunk, lambda _, joints: max(joints) < first)
                replacements[name] = [(rider, None), (skin.chunk(container, "XM_STAG"), 0)]
                continue
        elif rig in WARG_RIGS and name.startswith("FUR_ALPHA"):
            replacements[name] = []
            continue
        elif rig == "KUORCRIDER_SKL" and name == "BROWNWOLF01":
            deer.angmar(True)
        elif rig == "KUKNGMOUNT_SKL" and name == "HORSE":
            deer.angmar(False)
        else:
            continue
        replacements[name] = [(skin.chunk(container, name), None)]
    return [], replacements
