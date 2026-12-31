"""Synthetic geometry only. No install or game files needed."""
import struct
import sys
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent))

from mount_art import Skin, blend
from mount_patch import _remove_faces, patch_mounts
from w3dlib import (
    W3D_CHUNK_MATERIAL_PASS, W3D_CHUNK_STAGE_TEXCOORDS, W3D_CHUNK_TEXTURE_STAGE,
    W3D_CHUNK_TRIANGLES, W3D_CHUNK_VERTEX_INFLUENCES, W3D_CHUNK_VERTEX_NORMALS,
    W3D_CHUNK_VERTEX_NORMALS_2, W3D_CHUNK_VERTEX_SHADE_INDICES,
    W3D_CHUNK_VERTICES, W3D_CHUNK_VERTICES_2, W3DHierarchy, W3DPivot,
    parse_chunks, parse_mesh_info, write_chunks,
)


def _sample(tmp_path):
    identity = ((1, 0, 0), (0, 1, 0), (0, 0, 1))
    quarter_turn = ((1, 0, 0), (0, 0, -1), (0, 1, 0))
    skin = Skin([(identity, (0, 0, 0)), (identity, (2, 3, 4)),
                 (quarter_turn, (0, 1, 2))], "gondor", 0, tmp_path)
    skin.panel([(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)], 0, "hoof")
    skin.panel([(3, 6, 9), (4, 6, 9), (4, 7, 9), (3, 7, 9)], blend(2, 1, 35), "tack")
    return parse_chunks(write_chunks([skin.chunk("EXAMPLE", "STAG")]))[0]


def _values(mesh, chunk, fmt="<3f"):
    return list(struct.iter_unpack(fmt, mesh.find_first(chunk).data))


def test_skin_writes_both_joint_local_frames(tmp_path):
    mesh = _sample(tmp_path)
    assert _values(mesh, W3D_CHUNK_VERTEX_INFLUENCES, "<4H") == (
        [(0, 0, 100, 0)] * 4 + [(1, 2, 65, 35)] * 4
    )
    assert _values(mesh, W3D_CHUNK_VERTICES)[4] == (1, 3, 5)
    assert _values(mesh, W3D_CHUNK_VERTICES_2)[4] == (3, 7, -5)
    assert _values(mesh, W3D_CHUNK_VERTEX_NORMALS)[4] == (0, 0, 1)
    assert _values(mesh, W3D_CHUNK_VERTEX_NORMALS_2)[4] == (0, 1, 0)


def test_separate_rider_preserves_indexed_attributes(tmp_path):
    mesh = _sample(tmp_path)
    stage = mesh.find_first(W3D_CHUNK_MATERIAL_PASS).find_first(W3D_CHUNK_TEXTURE_STAGE)
    original_uvs = _values(stage, W3D_CHUNK_STAGE_TEXCOORDS, "<2f")
    _remove_faces(mesh, lambda _vertices, bones: max(bones) == 0)
    info = parse_mesh_info(mesh)
    assert (info.num_tris, info.num_verts) == (2, 4)
    assert [t[:3] for t in _values(mesh, W3D_CHUNK_TRIANGLES, "<4I4f")] == [(0, 1, 2), (0, 2, 3)]
    assert _values(mesh, W3D_CHUNK_VERTEX_INFLUENCES, "<4H") == [(1, 2, 65, 35)] * 4
    assert _values(mesh, W3D_CHUNK_VERTEX_SHADE_INDICES, "<I") == [(0,), (1,), (2,), (3,)]
    assert _values(mesh, W3D_CHUNK_VERTICES_2)[0] == (3, 7, -5)
    assert _values(stage, W3D_CHUNK_STAGE_TEXCOORDS, "<2f") == original_uvs[4:]


def test_horse_replacement_uses_all_four_feet_at_every_detail_level(tmp_path):
    # An artificial rig with the left legs first and every joint parented
    # directly to the root catches accidental reliance on retail numbering.
    joints = {
        "ROOT": (0, 0, 0), "BAT_HEAD": (0, 0, 28), "BAT_HHEAD": (13, 0, 21),
        "B_HNECK1": (7, 0, 16), "BAT_HNECK2": (10, 0, 18),
        "BAT_HSPINE1": (0, 0, 13), "BAT_HSPINE2": (6, 0, 13), "BAT_HTAIL1": (-7, 0, 13),
    }
    for side, y in (("L", 2), ("R", -2)):
        joints.update({
            "B_HCLAV"+side: (6, y, 14), "BAT_HF"+side+"ULEG": (6, y, 11),
            "B_HF"+side+"LLEG": (6, y, 6), "B_HF"+side+"FOOT": (5, y, 2),
            "B_HHIP"+side: (-6, y, 14), "BAT_HB"+side+"HAUNCH": (-6, y, 12),
            "B_HB"+side+"ULEG": (-6, y, 9), "B_HB"+side+"LLEG": (-9, y, 7),
            "B_HB"+side+"FOOT": (-9, y, 3),
        })
    rig = W3DHierarchy("GUCAVALRY_SKL", [
        W3DPivot(i, name, 0 if i else -1, pos, (0, 0, 0, 1))
        for i, (name, pos) in enumerate(joints.items())
    ])
    bind = rig.bind_world_transforms()
    skin = Skin(bind, "gondor", 0, tmp_path)
    skin.panel([(1, 0, 2), (2, 0, 2), (2, 1, 2), (1, 1, 2)], 0, "hoof")
    horse, rider = skin.chunk("TEST", "GUHORSE"), skin.chunk("TEST", "RIDER")
    source = write_chunks([horse, rider])
    counts = []
    for suffix in ("", "m", "l"):
        add, replace = patch_mounts([horse, rider], rig, bind, "TEST", "gucavalry_skn"+suffix,
                                    SimpleNamespace(tex_out_dir=tmp_path), {})
        assert (add, list(replace)) == ([], ["GUHORSE"])
        (mesh, override), = replace["GUHORSE"]
        assert override is None
        info = parse_mesh_info(mesh)
        assert (info.mesh_name, info.is_skin) == ("GUHORSE", True)
        counts.append(info.num_tris)
        weights = _values(mesh, W3D_CHUNK_VERTEX_INFLUENCES, "<4H")
        assert {a+b for _, _, a, b in weights} == {100}
        assert {rig.pivots[j].name for j, _, a, _ in weights
                if a == 100 and rig.pivots[j].name.endswith("FOOT")} == {
                    "B_HFLFOOT", "B_HFRFOOT", "B_HBLFOOT", "B_HBRFOOT",
                }
    assert counts == [403, 298, 243]
    assert write_chunks([horse, rider]) == source
