"""Fit festive inlays to the actual animated weapon surfaces.

The W3D material pass has one texture ID per triangle (or a single constant).
Assign an original UV pattern to the equipment triangles and leave the other
texture slots, shader IDs, HLOD names, skin weights and visibility tracks alone.
This also works for a shield baked into an arm or a weapon inside a body mesh.
"""
from __future__ import annotations

import re
import struct
from collections import defaultdict

from unit_art import atlas, texcoord
from unit_smith import forge, substitute
from unit_fitter import _jacobi_eigen_sym3, _vdot, dominant_vertices
from w3dlib import (
    W3D_CHUNK_DCG, W3D_CHUNK_MATERIAL_INFO, W3D_CHUNK_MATERIAL_PASS, W3D_CHUNK_MESH,
    W3D_CHUNK_STAGE_TEXCOORDS, W3D_CHUNK_TEXTURE, W3D_CHUNK_TEXTURE_IDS,
    W3D_CHUNK_TEXTURE_NAME, W3D_CHUNK_TEXTURE_STAGE, W3D_CHUNK_TEXTURES,
    W3D_CHUNK_SHADERS, W3D_CHUNK_TRIANGLES, W3D_CHUNK_VERTEX_INFLUENCES,
    W3D_CHUNK_VERTEX_MATERIALS, W3D_CHUNK_VERTEX_MATERIAL, W3D_CHUNK_VERTEX_MATERIAL_INFO,
    W3D_CHUNK_SHADER_MATERIALS, W3D_CHUNK_VERTEX_NORMALS,
    SimpleMaterial, W3DChunk, build_w3d_mesh_chunk, mat3_vec, parse_mesh_info,
)

# Only solid pieces. FORGED_BLADE, ARROWFIRE etc. are translucent upgrade
# effects over the weapon, even on models where the effect uses its bone.
_EFFECT = re.compile("FORGED|FIRE|FLAME|TRAIL|GLOW|LIGHT|FLASH|SHADOW|DUST|SMOKE|SPARK|BBOX|FX_")
_RULES = [
    ("shield", r"SHIELD|SHEILD|SHLD(?!R)|SHILD"),
    ("quiver", r"QUIV"),
    ("sheath", r"SHEATH|SCABBARD"),
    ("arrow", r"ARR+OW|^AROW|^B_KNOCK"),
    ("crossbow", r"CRSBOW|CRSSBW|CROSSBOW"),
    ("bow", r"(?<!EL)BOW|BELTHRONDING|MITHLONDRECURVE"),
    ("flail", r"MCHAIN|MACEBALL|MACEHANDLE|FLAIL"),
    ("whip", r"^WHIP"),
    ("mace", r"MACE"),
    ("hammer", r"HAMMER|HMMR|^HMR_"),
    ("club", r"CLUB|TRUNK01|STICK[LR]|TROLLTREE"),
    ("dagger", r"DAGGER|KNIFE|KNFE"),
    ("axe", r"AXE|HATCHET"),
    ("pike", r"(?<!S)PIKE"),
    ("spear", r"SPEAR|LANCE"),
    ("staff", r"STAFF|STFF_|SCEPTER|WAND"),
    ("horn", r"^HORN$"),
    ("banner", r"BANNER|^B_?FLAG|STREAMER|^BN_CLOTH"),
    ("torch", r"^TORCH$"),
    ("sword", r"SWORD|^SWR?D_|^BLADE|WEAPON|^WPN|TROLLBANE|GURTHANG|^FIREBRAND$"),
]
_RULES = [(kind, re.compile(pattern)) for kind, pattern in _RULES]

# Specific skeletons reuse the same motion-controller bone for unrelated props.
_ALIASES = [
    (("mudrmtroll",), {"STICK": "club"}),
    (("chhw",), {"BELTHRONDING": "sword"}),
    (("gugandalf", "gugdf"), {"B_BOWBONE": "staff", "B_SWORDBONE": "sword"}),
    (("guboromir",), {"B_BOWBONE": "horn"}),
    (("rutheoden", "ruhhs_theo", "rueomer", "rueomrhrs", "rueowyn"), {"B_BOWBONE": "shield"}),
    (("gutwrgrd",), {"B_SWORD": "pike"}),
    (("mugobarch",), {"C_WEAPON": "bow", "BONE01": "bow", "BONE03": "bow"}),
    (("duphalanx", "rudwrfhlbd"), {"AXE": "halberd", "B-AXE": "halberd"}),
    (("iubanner", "iuwldbnr"), {"B_WEAPON": "banner"}),
    (("iupikeman",), {"B_WEAPON": "pike"}),
    (("wumaraud", "wumrdbnr"), {"B_HATCHET": "halberd"}),
    (("kuhtroll", "kuhtrlbnr"), {"WEAPON": "hammer"}),
    (("kusntroll", "kustrollbn"), {"WEAPONCOB": "hammer"}),
    (("kukng",), {"PROPS0": "sword", "PROPS1": "mace"}),
    (("muatktroll", "muatktr2"), {"TRUNK01": "mace"}),
    (("iuwildman",), {"WEAPON_L": "axe"}),
    (("mucor",), {"C_WEAPON": "dagger"}),
]
# Rigid islands inside the same skinned body as the hands, forearms or torso.
# The thresholds reject fingers, arm bands and shirt fronts.
_HAND = [
    # The reduced rigs weld equipment to the hand instead of retaining
    # the separate high-detail weapon joint.
    (("guarcher_sknl", "guarcher_sknm", "muorcarchr_sknl", "muorcarchr_sknm",
      "rulegolas_sknl"), "L", "bow"),
    (("rutheoden_sknl", "ruhhs_theo_sknl", "ruhhs_theo_sknm"), "L", "shield"),
    (("gunumnrean_sknl",), "R", "sword"),
    (("eumirkarch", "ruarcher", "dumendale", "muharadim", "gunumnarch"), "L", "bow"),
    (("rurohrm", "rurrmbnr", "ruharacav", "ruothhrse", "gudolamrth", "eurivenlan", "eurvnbnr"), "R", "lance"),
    (("gubnrcav", "rurrmbnr", "eurvnbnr"), "L", "banner"),
    (("gucavalry", "gubnrcav", "gucaptain", "mumthmnt", "mublkrider", "ruarwn_hrs",
      "kuorcwar", "muorc", "ruoath", "mu_hcav", "cuhero", "mu_brcrew",
      "cufellbst", "cufellwrth", "muwchkngfb"), "R", "sword"),
    (("muorcwar", "muorcmorb", "ruoath"), "L", "dagger"),
]
_ARCHERS = ("dumendale", "guarcher", "ruarcher", "gunumnarch", "euhaldir", "rulegolas", "cine_gryrng",
            "ruelfwar", "rulaelfwar", "guranger", "gudamrod", "gucarthcap", "gufaramir",
            "eulorarch", "muorcarchr", "kudranger", "muspidrdr", "euthrndl", "muharadim")
_TILES = {"bow": 5, "crossbow": 5, "sword": 6, "dagger": 6, "pike": 7, "lance": 7,
          "spear": 7, "mace": 8, "club": 8, "arrow": 9, "horn": 9, "flail": 9, "whip": 7,
          "staff": 10, "hammer": 11, "axe": 11, "halberd": 11, "torch": 10,
          "quiver": 12, "sheath": 12, "banner": 13}


def _role(stem, name):
    if "HORSE" in name or name == "SHIELDMAIDEN":
        return None
    for stems, lookup in _ALIASES:
        if stem.startswith(stems) and name in lookup:
            return lookup[name]
    for kind, pattern in _RULES:
        if pattern.search(name):
            return kind
    return None


def _island_role(stem, bone):
    # These stills have a single rigid pivot for the body and dropped weapon.
    if stem == "rurohrm_deda" and bone == "RUROHRM01":
        return "lance"
    if stem in ("gucavalry_deda", "gucavalry_dedb") and bone == "MANATARMS01":
        return "sword"
    if stem.startswith("eudwarfaxe") and bone == "BIP01 SPINE1":
        return "axe"
    if "HAND" in bone:
        for stems, side, role in _HAND:
            if stem.startswith(stems) and re.search(rf"HAND_?{side}|{side} HAND", bone):
                return role
    if ("FARML" in bone or "FOREARM_L" in bone or "LFOREARM" in bone or "L FOREARM" in bone):
        if stem.startswith(("iuuruk", "kuorcwar", "kusntroll", "kustrollbn", "gucaptain",
                            "ruoath", "kudrkdun", "muestrlg")):
            return "shield"
    if stem.startswith(_ARCHERS) and ("RIBS" in bone or "SPINE" in bone):
        return "quiver"
    return None


def _islands(triangles, indices, points):
    """Connected components, welding UV seams but never nearby hands."""
    groups = {}
    for i in indices:
        keys = {tuple(round(x, 3) for x in points[j]) for j in triangles[i]}
        linked = {id(groups[k]): groups[k] for k in keys if k in groups}
        if not linked:
            group = (keys, {i})
        else:
            group = max(linked.values(), key=lambda item: len(item[0]))
            for other in linked.values():
                if group is not other:
                    group[0].update(other[0])
                    group[1].update(other[1])
                    for key in other[0]:
                        groups[key] = group
            group[0].update(keys)
            group[1].add(i)
        for key in keys:
            groups[key] = group
    for keys, faces in {id(g): g for g in groups.values()}.values():
        yield sorted((max(q)-min(q) for q in zip(*keys)), reverse=True), faces


def _selection(stem, mesh, bones, triangles, points):
    whole = "flail" if stem.startswith("muwchkng") and mesh == "MACE" else _role(stem, mesh)
    if mesh.startswith(("BANNER", "BANNR")):
        whole = "banner"
    if whole and (stem.startswith("ch") or not any("HEAD" in b or "PELVIS" in b for b in set(bones))):
        return {(whole, mesh): set(range(len(triangles)))}
    marked = defaultdict(set)
    names = set(bones)
    roles = {b: _role(stem, b) for b in names}
    islands = {b: _island_role(stem, b) for b in names}
    candidates = defaultdict(list)
    # The lower limb of this specific bow is bound to the forearm.
    # Separate the long connected bow from the short hand and cuff.
    if (stem == "muorcarchr_sknm" or stem.startswith("eumirkarch_skn")) and "B_HANDL" in names:
        indices = [i for i, tri in enumerate(triangles)
                   if all(bones[j] in {"B_HANDL", "BAT_FARML"} for j in tri)]
        for (length, _, _), faces in _islands(triangles, indices, points):
            if length > 10:
                marked["bow", "B_HANDL"].update(faces)
        islands["B_HANDL"] = None
    if stem.startswith("eumirkarch_skn") and mesh == "MIRKWOODARCHER":
        # The detailed quiver and shafts use both head and root weights.
        # Separate by vertex IDs: equal coordinates on different bones
        # don't represent the same point in the assembled model.
        keys = [(i, 0, 0) for i in range(len(points))]
        for _, faces in _islands(triangles, range(len(triangles)), keys):
            joints = {bones[j] for i in faces for j in triangles[i]}
            if joints == {"BAT_HEAD", "ROOT DUMMY"} and len(faces) in (16, 24):
                kind = "quiver" if len(faces) == 16 else "arrow"
            elif joints == {"BAT_RIBS"} and len(faces) in (14, 16, 18):
                kind = "quiver" if len(faces) == 14 else "arrow"
            else:
                continue
            marked[kind, "BACK"].update(faces)
    for i, tri in enumerate(triangles):
        a, b, c = (bones[j] for j in tri)
        kind = roles[a]
        if stem.startswith(("guworker", "euworker")) and "HAMMERBONE" in (a, b, c):
            marked["hammer", "HAMMERBONE"].add(i)
        elif kind and kind == roles[b] == roles[c]:
            group = kind if kind in ("bow", "crossbow", "banner", "flail") else a
            marked[kind, group].add(i)
        elif a == b == c and islands[a]:
            candidates[a].append(i)
    for bone, indices in candidates.items():
        role = islands[bone]
        for (length, width, depth), faces in _islands(triangles, indices, points):
            if stem in ("rurohrm_deda", "gucavalry_deda", "gucavalry_dedb"):
                ok = length > 10 and depth < 1 and width < 7
            elif role == "quiver":
                ok = length > 5.5 and depth < 2.1 and width < 5.8
                if stem.startswith(("guranger", "kudranger", "gufaramir", "gudamrod", "gucarthcap", "cine_gryrng")):
                    ok = (len(faces) == 14 and 5 < length < 8) or (len(faces) == 4 and length > 6)
                elif stem.startswith("muharadim"):
                    ok = length > 5.5 and width < 3 and depth < 2.5
            elif role == "axe" and stem.startswith("eudwarfaxe"):
                ok = len(faces) == 13 and length > 5
            elif role == "shield":
                ok = length > 5.0 and width > 3.4 and depth < 3.8
            else:
                ok = length > 5.8 and (length > width*1.4 or depth < 2.5)
            if ok:
                marked[role, bone].update(faces)
    return marked


def _project(points):
    """Two principal directions in the object's bind frame. Keep both shield axes."""
    center = tuple(sum(axis)/len(points) for axis in zip(*points))
    local = [tuple(x-c for x, c in zip(p, center)) for p in points]
    cov = [[sum(p[a]*p[b] for p in local) for b in range(3)] for a in range(3)]
    _, axes = _jacobi_eigen_sym3(cov)
    along, across = [[_vdot(p, direction) for p in local] for direction in axes[:2]]
    lo, hi = min(along), max(along)
    left, right = min(across), max(across)
    u = [(x-left)/max(.001, right-left) for x in across]
    v = [(z-lo)/max(.001, hi-lo) for z in along]
    return u, v, hi-lo


def _shield_tile(stem):
    if stem.startswith(("ru", "guboromir", "guhero")):
        return 1
    if stem.startswith(("iu", "ku")):
        return 2
    if stem.startswith(("du", "eudwarf", "chdw")):
        return 3
    if stem.startswith(("eu", "wu")):
        return 4
    return 0


def _stage(mesh):
    materials = mesh.find_first(W3D_CHUNK_MATERIAL_INFO)
    textures = mesh.find_first(W3D_CHUNK_TEXTURES)
    surface = mesh.find_first(W3D_CHUNK_MATERIAL_PASS)
    if not (materials and textures and surface):
        return None
    stage = surface.find_first(W3D_CHUNK_TEXTURE_STAGE)
    if not stage:
        return None
    ids = stage.find_first(W3D_CHUNK_TEXTURE_IDS)
    uvs = stage.find_first(W3D_CHUNK_STAGE_TEXCOORDS)
    return (materials, textures, ids, uvs) if ids and uvs else None


def _shader_shield(mesh, info, points, triangles, stem, tex_dir):
    """Replace the lone FX material on the low-detail Gondor shield.

    Here the installed mesh has no classic texture IDs. Leave the original
    rigid geometry, name and attachment intact, replacing only its material.
    """
    normals = mesh.find_first(W3D_CHUNK_VERTEX_NORMALS)
    if not normals or len(normals.data) != 12 * len(points):
        return False
    u, v, _ = _project(points)
    tile = _shield_tile(stem)
    material = SimpleMaterial(texture_name=atlas(tex_dir), two_sided=True)
    source = build_w3d_mesh_chunk(
        info.mesh_name, info.container_name, points, list(struct.iter_unpack("<3f", normals.data)),
        [texcoord(tile, x, y) for x, y in zip(u, v)], triangles, material)
    fields = {W3D_CHUNK_MATERIAL_INFO, W3D_CHUNK_VERTEX_MATERIALS, W3D_CHUNK_SHADERS,
              W3D_CHUNK_TEXTURES, W3D_CHUNK_MATERIAL_PASS, W3D_CHUNK_SHADER_MATERIALS}
    mesh.children[:] = [c for c in mesh.children if c.chunk_id not in fields]
    mesh.children.extend(c for c in source.children if c.chunk_id in fields)
    return True


def house_textures(index):
    """The renderer keys the player-colour mask on the first texture's name."""
    path = r"data\ini\housecolor.ini"
    if path not in index.entries:
        raise RuntimeError("Missing HouseColor.ini for banner materials")
    text = index.read_path(path).decode("latin1")
    bases = re.findall(r"(?im)^\s*BaseTexture\s*=\s*([\w.-]+)", text)
    if not bases:
        raise RuntimeError("No BaseTexture entries in HouseColor.ini")
    return {t.lower() for t in bases}


def _house_banner(mesh, size, indices, u, v, body):
    # Keep stage zero, including the pole/cloth UV seams and alpha cutouts.
    # Vertex dye affects only the background beneath the engine's player mask.
    surface = mesh.find_first(W3D_CHUNK_MATERIAL_PASS)
    dcg = surface.find_first(W3D_CHUNK_DCG)
    if not dcg:
        dcg = W3DChunk(W3D_CHUNK_DCG, False, b"\xff"*size*4)
        surface.children.insert(surface.children.index(surface.find_first(W3D_CHUNK_TEXTURE_STAGE)), dcg)
    data = bytearray(dcg.data)
    for j, x, y in zip(indices, u, v):
        if j in body:
            continue
        edge = min(x, y, 1-x, 1-y)
        dye = (202, 151, 80) if edge < .07 else (106, 168, 128) if edge < .14 else (184, 74, 78)
        for k, channel in enumerate(dye):
            data[4*j+k] = data[4*j+k]*channel//255
    dcg.data = bytes(data)


def dress(chunks, subs, hierarchy, bind, stem, tex_dir, record, *, house=frozenset(), ghost=False):
    """Apply surface edits in place. Never change the original subobject list."""
    if stem.startswith(("eubomship", "eubombalista", "iucorshipproj", "iusiegproj")):
        return
    rigid = {name.split(".")[-1].upper(): i for i, name in subs}
    for mesh in chunks:
        if mesh.chunk_id != W3D_CHUNK_MESH:
            continue
        info = parse_mesh_info(mesh)
        if not info or info.is_hidden:
            continue
        name = info.mesh_name.upper().strip()
        if ((_EFFECT.search(name) and name != "FIREBRAND")
                or (info.textures and info.textures[0].lower().startswith("ex"))):
            continue
        if not info.is_skin and name not in rigid:
            continue
        vertices = list(dominant_vertices(mesh, rigid.get(name, 0)))
        if not vertices:
            continue
        bones, points = zip(*vertices)
        if not bones or max(bones) >= len(bind):
            continue
        labels = [hierarchy.pivots[b].name.upper().strip() for b in bones]
        if not _role(stem, name) and not any(_role(stem, b) or _island_role(stem, b) for b in set(labels)):
            continue
        tris = list(struct.iter_unpack("<III20x", mesh.find_first(W3D_CHUNK_TRIANGLES).data))
        marked = _selection(stem, name, labels, tris, points)
        if not marked:
            continue
        stage = _stage(mesh)
        if not stage:
            if (stem == "gumaarms_sknl" and name == "BAT_SHIELD" and not info.is_skin
                    and mesh.find_first(W3D_CHUNK_SHADER_MATERIALS)
                    and _shader_shield(mesh, info, points, tris, stem, tex_dir)):
                record["shields"].append({"kind": "shield", "mesh": name, "bone": sorted(set(labels)),
                                          "faces": len(tris), "hid": []})
                continue
            record.setdefault("unverified", []).append(name + ": no classic texture stage")
            continue
        materials, textures, ids, uvs = stage
        # The webbed-victim copy uses the ordinary orc texture with its
        # house-colour mask as alpha. Only the belt survives the alpha test.
        # Make it opaque, or the cap and axes appear to float around it.
        if stem == "muorcwarr_skn" and name == "ORC":
            shaders = mesh.find_first(W3D_CHUNK_SHADERS)
            if shaders and len(shaders.data) == 16:
                shaders.data = shaders.data[:12] + b"\0" + shaders.data[13:]
        # The broken gradient reference on the dismounted knight, and the
        # Balrog's second lava stage, cover the whole solid piece. Their
        # replacement uses one layer. Keep the separate flame effect intact.
        if ((stem.startswith("gucavalry_ded") and name.startswith("SSHIELD")) or
                (stem.startswith("mubal") and name in ("SWORD", "WHIP"))):
            surface = mesh.find_first(W3D_CHUNK_MATERIAL_PASS)
            # Balrog's stages are byte-identical, so equality-based removal
            # could discard the first stage whose arrays we are editing.
            keep = surface.find_first(W3D_CHUNK_TEXTURE_STAGE)
            surface.children[:] = [c for c in surface.children
                                   if c.chunk_id != W3D_CHUNK_TEXTURE_STAGE or c is keep]
            if name in ("SWORD", "WHIP"):
                # The lava mapper scrolls both UV sets and uses white
                # emission. Give the blade a fixed amber glow under the
                # independent fire mesh, so the inlay survives the flare.
                palette = mesh.find_first(W3D_CHUNK_VERTEX_MATERIALS)
                for material in palette.find_all(W3D_CHUNK_VERTEX_MATERIAL):
                    desc = material.find_first(W3D_CHUNK_VERTEX_MATERIAL_INFO)
                    if desc and len(desc.data) == 32:
                        desc.data = struct.pack("<I4B4B4B4B", 0, 255, 255, 255, 0, 255, 255, 255, 0,
                                                0, 0, 0, 0, 32, 8, 1, 0) + desc.data[20:]
        slots = [n for n, in struct.iter_unpack("<I", ids.data)]
        if len(slots) == 1:
            slots *= len(tris)
        if len(slots) != len(tris) or len(uvs.data) != len(points)*8:
            record.setdefault("unverified", []).append(name + ": unexpected texture array size")
            continue
        # The wagon passenger's 64px placeholder is solid red. The foot
        # archer uses this very same UV layout. Reference its installed skin.
        if stem == "dumendale_skn" and name == "MANATARMS":
            tex = textures.find_first(W3D_CHUNK_TEXTURE).find_first(W3D_CHUNK_TEXTURE_NAME)
            if tex.data.rstrip(b"\0").lower() == b"dumendale.tga":
                tex.data = b"RUArcher.tga\0"
        count = len(textures.find_all(W3D_CHUNK_TEXTURE))
        coords = bytearray(uvs.data)
        painted = set().union(*marked.values())
        body = {j for i, tri in enumerate(tris) if i not in painted for j in tri}
        additions = []
        for (kind, source), faces in marked.items():
            indexes = sorted({j for i in faces for j in tris[i]})
            transformed = []
            for j in indexes:
                rotation, origin = bind[bones[j]]
                transformed.append(tuple(a+b for a, b in zip(mat3_vec(rotation, points[j]), origin)))
            u, v, length = _project(transformed)
            tile = _shield_tile(stem) if kind == "shield" else _TILES[kind]
            if kind == "shield":
                # The back of the Gondor kite has baked charcoal vertex
                # lighting (42/255). Leave some shade, but make the design
                # legible from above and behind the unit as well.
                tint = mesh.find_first(W3D_CHUNK_MATERIAL_PASS).find_first(W3D_CHUNK_DCG)
                if tint and len(tint.data) == len(points)*4:
                    colours = bytearray(tint.data)
                    for j in indexes:
                        if j not in body:
                            for i in range(4*j, 4*j+3):
                                colours[i] = max(colours[i], 192)
                    tint.data = bytes(colours)
            if kind == "banner" and any(info.textures[slots[i]].lower() in house for i in faces):
                _house_banner(mesh, len(points), indexes, u, v, body)
            else:
                for j, x, y in zip(indexes, u, v):
                    if j not in body:
                        struct.pack_into("<2f", coords, j*8, *texcoord(tile, x, y))
                for i in faces:
                    slots[i] = count
            entry = {"kind": kind, "mesh": name, "bone": sorted({labels[j] for j in indexes}),
                     "retail_len": round(length, 2), "faces": len(faces), "hid": []}
            record["shields" if kind == "shield" else "weapons"].append(entry)
            if not stem.endswith(("_sknl", "_sknm", "_l", "_m")) and not body.intersection(indexes):
                joints = {bones[j] for j in indexes}
                skin = mesh.find_first(W3D_CHUNK_VERTEX_INFLUENCES)
                if len(joints) == 1 and not (skin and any(
                        all(struct.unpack_from("<2H", skin.data, j*8+4)) for j in indexes)):
                    result = forge(stem, kind, source, [points[j] for j in indexes])
                    if result:
                        model, label = result
                        additions.append((model, faces, next(iter(joints)), entry, label))
        if count not in slots:
            continue
        substitute(mesh, additions, slots, coords)
        texture = atlas(tex_dir, ghost).encode("ascii") + b"\0"
        textures.children.append(W3DChunk(W3D_CHUNK_TEXTURE, True, children=[
            W3DChunk(W3D_CHUNK_TEXTURE_NAME, False, texture)]))
        materials.data = materials.data[:12] + struct.pack("<I", count+1) + materials.data[16:]
        ids.data = struct.pack(f"<{len(slots)}I", *slots)
        uvs.data = bytes(coords)
