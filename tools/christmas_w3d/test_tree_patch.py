"""Small, synthetic fixtures. No installed game, Blender or Pillow required."""
from pathlib import Path
import struct
import sys
from types import SimpleNamespace

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from glb_to_w3d import W3DPrimitive
from tree_census import audit_aliases
from tree_frost import _opacity
from tree_patch import _extract_w3d_tree_models, _patch_tree_w3d, tree_templates
from w3dlib import (
    SimpleMaterial, W3D_CHUNK_HLOD, W3D_CHUNK_MESH, W3D_CHUNK_SHADERS, W3D_CHUNK_VERTICES,
    build_w3d_mesh_chunk, parse_chunks, parse_hlod, parse_mesh_info, write_chunks,
)


class Archive:
    def __init__(self, name, data):
        self.entries = {name: data}
        self.by_basename = {name.rsplit("\\", 1)[-1]: [name]}

    def read_path(self, path):
        return self.entries[path]

    def all_w3d_paths(self):
        return []


def test_standing_tree_models_include_scripted_defaults_and_reskins():
    archive = Archive(r"data\ini\object\naturetrees.ini", b"""
Object TreeDiospyros
  Draw = W3DTreeDraw Example
    ModelName = PTreeDiospyros
    TextureName = Autumn.tga
  End
End
ObjectReskin TreeDiospyros2 TreeDiospyros
  Draw = W3DTreeDraw Example
    ModelName = PTreeDiospyros
    TextureName = Winter
  End
End
ChildObject TreeDead03 GenericTree
  Draw = W3DScriptedModelDraw Example
    DefaultModelConditionState
      Model = PTreeDeath03
    End
    ModelConditionState = BURNED
      Model = Burnt
    End
  End
End
Object TreeStump
  Draw = W3DTreeDraw Example
    ModelName = PTStump01
  End
End
""")
    assert list(tree_templates(archive))[:4] == [
        ("treediospyros", "ptreediospyros", "autumn"),
        ("treediospyros2", "ptreediospyros", "winter"),
        ("treedead03", "ptreedeath03", ""),
        ("treestump", "ptstump01", ""),
    ]
    models = _extract_w3d_tree_models(archive)
    assert models["ptreediospyros.w3d"] == {"autumn", "winter"}
    assert models["ptreedeath03.w3d"] == {""}
    assert {"ptstump01.w3d", "burnt.w3d"}.isdisjoint(models)


def dds(codec, block):
    header = bytearray(128)
    header[:4] = b"DDS "
    struct.pack_into("<II", header, 12, 4, 4)
    header[84:88] = codec
    return Archive("leaf.dds", bytes(header) + block)


def test_cutouts_use_the_w3d_v_axis_and_handle_both_alpha_encodings():
    # DXT1 colour 3 is transparent only in three-colour mode.
    for a, b, expected in [(1, 2, False), (2, 1, True)]:
        mask = _opacity(dds(b"DXT1", struct.pack("<HHI", a, b, 3)), "leaf")
        assert mask(.125, .875) is expected
        assert mask(.125, .125) is True
    # DXT5 codes 6/7 are explicit 0/255 for a <= b. Test interpolants too.
    selectors = sum(i << (i*3) for i in range(8))
    for a, b, expected in [(0, 255, "01001101"), (255, 0, "10111000")]:
        mask = _opacity(dds(b"DXT5", bytes([a, b]) + selectors.to_bytes(6, "little") + bytes(8)), "leaf")
        assert "".join(str(int(mask((i%4+.5)/4, -(i//4+.5)/4))) for i in range(8)) == expected


def test_partial_conifer_family_keeps_cutout_and_mounts_both_batches():
    # Asking for only the low poly variant must not override the atlas of
    # other meshes. The source is deliberately asymmetric about the pivot.
    mesh = build_w3d_mesh_chunk(
        "PTPINE01", "", [(-2, -1, -1), (1, -1, 0), (0, 3, 5)], [(0, 0, 1)]*3,
        [(0, 0), (1, 0), (0, 1)], [(0, 1, 2)], SimpleMaterial(texture_name="Leaf.tga", alpha_test=True))
    archive = dds(b"DXT1", bytes(8))
    raw = write_chunks([mesh])
    kwargs = dict(index=archive, aliases={"leaf"}, only=r"^ptpine01\.w3d$")
    data = _patch_tree_w3d(raw, "ptpine01", None, **kwargs)
    assert data == _patch_tree_w3d(raw, "ptpine01", None, **kwargs)
    chunks = parse_chunks(data)
    base, overlay = [c for c in chunks if c.chunk_id == W3D_CHUNK_MESH]
    hlod, = [parse_hlod(c) for c in chunks if c.chunk_id == W3D_CHUNK_HLOD]
    assert [s.name for s in hlod.lods[-1]] == ["PTPINE01.BOUGHS", "PTPINE01.XM_FROST"]
    assert [s.bone_index for s in hlod.lods[-1]] == [0, 0]
    assert base.find_first(W3D_CHUNK_VERTICES).data == mesh.find_first(W3D_CHUNK_VERTICES).data
    assert parse_mesh_info(base).textures == parse_mesh_info(overlay).textures == ["Leaf.tga"]
    assert overlay.find_first(W3D_CHUNK_SHADERS).data[8:13] == bytes([1, 3, 2, 0, 1])


def test_alias_audit_rejects_non_tree_stem_without_extension():
    archive = Archive("fx.ini", b"Texture = T_Evergreen1")
    with pytest.raises(RuntimeError, match="Unsafe atlas alias t_evergreen1"):
        audit_aliases(archive, {"evergreen": ("ptevgreen01", "t_evergreen1")})


def test_conifer_keeps_cutout_and_fits_footprint_and_root(tmp_path):
    src = [(-4, -3, -1), (4, -3, -1), (0, 3, 11)]
    normal = [(0, 0, 1)]*3
    uv = [(0, 0), (1, 0), (.5, 1)]
    faces = [(0, 1, 2)]
    old = build_w3d_mesh_chunk("PTEvgreen01", "", src, normal, uv, faces, SimpleMaterial())
    art = W3DPrimitive("fir", [(-1, -1, 0), (1, -1, 0), (0, 1, 3)], normal, uv, faces,
                       SimpleMaterial(texture_name="custom.png", alpha_test=True, two_sided=True))
    (tmp_path/"custom.png").write_bytes(b"original sheet")
    lib = SimpleNamespace(get=lambda _: [art], tex_out_dir=tmp_path)
    data = _patch_tree_w3d(write_chunks([old]), "ptevgreen01", lib, index=None, aliases={"t_evergreen1"})
    mesh, = parse_chunks(data)
    assert parse_mesh_info(mesh).textures == ["custom.png"]
    assert mesh.find_first(W3D_CHUNK_SHADERS).data[12] == 1
    assert mesh.find_first(W3D_CHUNK_VERTICES).data == old.find_first(W3D_CHUNK_VERTICES).data
    assert (tmp_path/"t_evergreen1.png").read_bytes() == b"original sheet"
    with pytest.raises(RuntimeError, match="unaudited tree texture"):
        _patch_tree_w3d(write_chunks([old]), "ptevgreen01", lib, index=None, aliases={"also_used_by_a_house"})


def test_cutout_or_separate_branch_prevents_a_garland_but_keeps_baubles():
    from tree_frost import Details

    a, b = ((0, 0, 4), (0., 0.)), ((8, 0, 4), (1., 0.))
    solid = lambda u, v: True
    gap = lambda u, v: not .42 < u < .55
    solid.resolution = gap.resolution = 32
    for hooks, masks, triangles in [
            ({0: [a, b]}, [solid], 20),
            ({0: [a, b]}, [solid, gap], 16),
            ({0: [a], 1: [b]}, [solid], 16)]:
        details = Details((0, 0))
        details.ornaments(hooks, masks, 1.)
        assert len(details.faces) == triangles
    with pytest.raises(RuntimeError, match="No ornament hook"):
        Details((0, 0)).ornaments({}, [solid], 1.)


def test_frost_fades_to_leaf_colour_inside_the_original_uv_triangle():
    from random import Random
    from tree_frost import Details

    details = Details((0, 0))
    details.frost(((.25, .25, 0), (0, 1, 2), (.5, .25, .25)),
                  [(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 0), (1, 0), (0, 1)], Random(1), 1.)
    assert len(details.faces) == 6
    assert details.colors[1:] == [(0, 1, 3, 106)]*6
    assert details.uv == [p[:2] for p in details.points]
    assert all(u > 0 and v > 0 and u+v < 1 for u, v in details.uv)
