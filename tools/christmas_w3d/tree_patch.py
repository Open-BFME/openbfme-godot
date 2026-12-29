"""Build Christmas forest models for the retail RotWK and BFME2 asset pack.

Select only standing draws (W3DTreeDraw or the scripted default). Some retail
BURNED states reuse those basenames, so they see the same mesh replacement.
Most foliage keeps the player's cutouts, branch shapes and materials. The
conifers use original needle cards.
"""
from __future__ import annotations

from collections import defaultdict
import re
import shutil
import struct

from glb_to_w3d import transform_primitive
from tree_frost import dress
from w3dlib import (
    W3D_CHUNK_HLOD, W3D_CHUNK_MESH, W3D_CHUNK_MESH_HEADER3, W3D_CHUNK_VERTICES,
    build_w3d_mesh_chunk, parse_chunks, parse_mesh_info, patch_w3d_file, write_chunks,
)

# Positive selection from NatureTrees, then exact exceptions. In particular
# "reed" is inside PTreeDiospyros, PTreeDeath and PTreeDalbergia.
EXCEPTIONS = {
    "pcornstalk01": "crop",
    "ptcollapse": "fallen log", "ptlog": "fallen log", "ptreeirnhildd01": "fallen log",
    "pleafcoverlog01": "fallen log", "psnowcoverlog01": "fallen log",
    # Unplaced templates with missing retail texture references.
    "ptcypress02": "no PTreeShare01", "ptxwilow03": "no PTXWILOW03", "ptoakfall2": "no PTOakFall2",
}
# Additional prop names using tree models outside NatureTrees. CAH_tree is
# the dedicated, high-detail Create-a-Hero menu backdrop.
PROP_TREES = {
    "camponly08": "ptreedeath02", "cine_snowpine02": "cine_pine2",
    "cahero_mortree01": "cine_pine1", "cahero_mortree02": "cine_pine2", "cah_tree": "cah_tree",
}


def exception(stem):
    return "stump" if stem.startswith(("ptstump", "pstump")) else EXCEPTIONS.get(stem)


def tree_templates(idx):
    """Yield template, standing mesh, INI override stem (empty for scripted props)."""
    paths = idx.by_basename.get("naturetrees.ini", [])
    path = next((p for p in paths if p.startswith("data\\ini\\object\\")), None)
    if not path:
        raise RuntimeError("Cannot inventory standing trees without NatureTrees.ini")
    text = re.sub(r"(?m)(?:;|//).*", "", idx.read_path(path).decode("latin1").lower())
    sections = re.split(r"(?m)^[ \t]*(?:objectreskin|object|childobject)\s+([\w-]+)\b", text)
    for name, body in zip(sections[1::2], sections[2::2]):
        draw = re.search(r"(?ms)^\s*draw\s*=\s*w3dtreedraw\b(.*?)^\s*end\b", body)
        if draw:
            model = re.search(r"\bmodelname\s*=\s*([\w-]+)", draw[1])
            texture = re.search(r"\btexturename\s*=\s*([\w-]+)", draw[1])
            if not model:
                raise RuntimeError(f"{name}: W3DTreeDraw without a ModelName")
            yield name, model[1], texture[1] if texture else ""
        else:
            default = re.search(r"(?ms)^\s*defaultmodelconditionstate\b(.*?)^\s*end\b", body)
            if default:
                model = re.search(r"\bmodel\s*=\s*([\w-]+)", default[1])
                if model and model[1] != "none":
                    yield name, model[1], ""
    for name, model in PROP_TREES.items():
        yield name, model, ""


def _extract_w3d_tree_models(idx):
    trees = defaultdict(set)
    for _, stem, tex in tree_templates(idx):
        if not exception(stem):
            trees[stem+".w3d"].add(tex)
    return dict(trees)


# Only these closed texture families can be rebound. The census audits every
# texture user in both editions. With --only an incomplete family retains the
# retail cutouts and gets the branch treatment instead.
SPRUCE = "spruce_tall"
PINE = "pine_stout"
FIR = "silver_fir"
WINTER = "winter_frost"
CYPRESS = "cypress"
NEEDLES = {
    "ptevgreen01": SPRUCE, "ptevgreen02": PINE, "ptevgreen03": WINTER,
    "ptreesprusnow01": SPRUCE, "ptreesprusnow02": FIR,
    "ptreesprusnow03": FIR, "ptreesprusnow04": WINTER,
    "ptcypressgrn": CYPRESS, "ptpine01": PINE, "ptpine01_hi": PINE,
    "ptspruce01": WINTER, "ptspruce01_l": WINTER, "ptspruce01_hi": WINTER,
    "ptspruce01_s": WINTER, "ptspruce02_l": WINTER,
    "ptspruce01f": FIR, "ptspruce02f": FIR,
}
SHARED = (
    {"ptpine01", "ptpine01_hi"},
    {"ptspruce01", "ptspruce01_l", "ptspruce01_hi", "ptspruce01_s", "ptspruce02_l"},
    {"ptspruce01f", "ptspruce02f"},
)
# The swapped-in sheet has matching UV islands. Unlit sheets leave empty
# space where the star and strings would be, to vary trees sharing a model.
SHEETS = {
    "t_evergreen1": SPRUCE, "t_evergreen1b": FIR, "t_evergreen1c": WINTER, "t_evergreen1d": PINE,
    "t_evergreen2": PINE, "t_evergreen2b": WINTER, "t_evergreen2c": PINE, "t_evergreen2d": WINTER,
    "t_evergreen3": PINE, "t_evergreen3b": FIR, "t_evergreen3c": WINTER, "t_evergreen3d": PINE,
    "t_falltree09": PINE, "t_falltree10": WINTER,
    "ptreesprucesnow01": SPRUCE, "ptreesprucesnow02": FIR,
    "ptreesprucesnow03": FIR, "ptreesprucesnow04": WINTER,
    "ptcypressgrn": CYPRESS, "ptpine01": WINTER, "ptspruce01": WINTER, "ptspruce02": FIR,
    "ptspruce01a": FIR, "ptspruce01b": FIR, "ptspruce01c": FIR, "ptspruce01d": FIR, "ptspruce01f": FIR,
}
# Short strings or individual pendants on selected standing trees.
# Some dead-tree models double as scenery and as BURNED states.
FESTIVE = {
    "ptreebanyan", "ptreeheaven", "ptreeindica", "ptreeacacia", "ptreesnowbell", "ptdogwod01",
    "sb_tree02", "ptoldforest02", "ptloth09", "ptloth10", "ptlothlorien_1",
    "ptreemirkwood02", "ptreemirkwood03", "ptreemirknweb05", "ptreeirnhills04",
    "ptree03a_l", "ptree09", "ptree11", "ptree14", "ptree05", "ptree02_l", "ptreegldfield02",
    "ptreedeadsnow02", "ptreedeadsnow05", "ptreedeath02", "ptreedeath12", "ptreeettenmrs02",
    "t_hartree02", "t_fortree02", "ptelvnwood02", "fptree02", "cine_pine2",
}


def _needles(chunks, mesh, stem, aliases, lib):
    """Replace the original single rigid mesh in place, including its local pivot."""
    info = parse_mesh_info(mesh)
    art, = lib.get(f"w3d_tree_{NEEDLES[stem]}.glb")
    if not art.material.alpha_test or not art.material.two_sided or not art.material.texture_name:
        raise RuntimeError(f"{stem}: expected one two-sided, alpha-tested evergreen sheet")
    source = list(zip(*struct.iter_unpack("<3f", mesh.find_first(W3D_CHUNK_VERTICES).data)))
    axes = list(zip(*art.vertices))
    scale = tuple((max(dst)-min(dst))/(max(src)-min(src)) for dst, src in zip(source, axes))
    # Centre the trunk at the model origin. Match the original lowest vertex
    # and top, including any length sunk below the terrain.
    offset = (0, 0, min(source[2])-min(axes[2])*scale[2])
    p = transform_primitive(art, scale=scale, offset=offset)
    result = build_w3d_mesh_chunk(info.mesh_name, info.container_name, p.vertices, p.normals, p.uvs,
                                  p.triangles, p.material)
    for tex in sorted(aliases):
        if tex not in SHEETS:
            raise RuntimeError(f"{stem}: unaudited tree texture {tex!r}")
        sheet, = lib.get(f"w3d_tree_{SHEETS[tex]}.glb")
        shutil.copyfile(lib.tex_out_dir / sheet.material.texture_name, lib.tex_out_dir / (tex+".png"))
    return write_chunks([result if c is mesh else c for c in chunks])


def _patch_tree_w3d(raw_bytes, stem, lib, *, index, aliases, only=None):
    stem = stem.lower()
    chunks = parse_chunks(raw_bytes)
    meshes = [c for c in chunks if c.chunk_id == W3D_CHUNK_MESH and not parse_mesh_info(c).is_hidden]
    if not meshes:
        raise RuntimeError(f"{stem}: no visible tree mesh")
    family = next((names for names in SHARED if stem in names), ())
    if stem in NEEDLES and (not only or all(re.search(only, name+".w3d") for name in family)):
        if len(meshes) != 1:
            raise RuntimeError(f"{stem}: expected a single conifer mesh")
        return _needles(chunks, meshes[0], stem, aliases, lib)

    # Attach to the crown's own bone, including the multi-part cinematic trees.
    mesh = max(meshes, key=lambda c: parse_mesh_info(c).num_tris)
    info = parse_mesh_info(mesh)
    container = info.container_name or info.mesh_name
    overlay = dress(mesh, container, stem, index, stem in FESTIVE, aliases)
    if not any(c.chunk_id == W3D_CHUNK_HLOD for c in chunks):
        # The standalone name now belongs to the HLOD. Retain the player's
        # original mesh under it, without shadowing that HLOD in the asset manager.
        header = mesh.find_first(W3D_CHUNK_MESH_HEADER3)
        header.data = header.data[:8] + struct.pack("<16s16s", b"BOUGHS", container.encode("ascii")) + header.data[40:]
    return patch_w3d_file(raw_bytes, replace_subobjects={info.mesh_name.lower(): [(mesh, None), (overlay, None)]})
