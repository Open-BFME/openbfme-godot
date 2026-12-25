"""Pack regressions. These fixtures are synthetic and require no installed game."""
import struct
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import w3dlib as w
from unit_art import cap, TEXTURE
from unit_costs import triangles
from unit_fitter import dominant_vertices
from unit_gear import dress, _role, _selection
from unit_roster import inventory, shots


def actor(mesh_name="BODY", weight=(1, 0, 100, 0)):
    joints = [w.W3DPivot(i, name, -1, (0, 0, 0), (0, 0, 0, 1))
              for i, name in enumerate(("BAT_PELVIS", "B_MACE"))]
    h = w.W3DHierarchy("TEST", joints)
    mesh = w.build_w3d_mesh_chunk(mesh_name, "TEST",
        [(0, 0, 0), (1, 0, 0), (0, 1, 0), (0, 0, 0), (9, 1, 0), (9, -1, 0)],
        [(0, 0, 1)]*6, [(.25, .5)]*6, [(0, 1, 2), (3, 4, 5)],
        w.SimpleMaterial(texture_name="old.png"), [(0, 0, 100, 0)]*3 + [weight]*3)
    return h, mesh


def apply(h, mesh, stem, directory):
    report = {"weapons": [], "shields": []}
    dress([mesh], [], h, h.bind_world_transforms(), stem, directory, report)
    return report


def test_second_position_stream_follows_dominant_joint():
    _, mesh = actor(weight=(0, 1, 0, 100))
    mesh.children.append(w.W3DChunk(w.W3D_CHUNK_VERTICES_2, False, struct.pack("<3f", 5, 6, 7)*6))
    values = list(dominant_vertices(mesh))
    assert values[0] == (0, (0, 0, 0))
    assert values[3:] == [(1, (5, 6, 7))]*3


@pytest.mark.parametrize("weight", [(1, 0, 100, 0), (0, 1, 0, 100), (1, 0, 80, 20)])
def test_equipment_island_preserves_body_texture_and_skinned_motion(weight, tmp_path):
    h, mesh = actor(weight=weight)
    stage = mesh.find_first(w.W3D_CHUNK_MATERIAL_PASS).find_first(w.W3D_CHUNK_TEXTURE_STAGE)
    uv = stage.find_first(w.W3D_CHUNK_STAGE_TEXCOORDS)
    prior_uv = uv.data
    prior_skin = mesh.find_first(w.W3D_CHUNK_VERTEX_INFLUENCES).data
    entry, = apply(h, mesh, "musauron_skn", tmp_path)["weapons"]
    assert entry["kind"] == "mace"
    assert uv.data[:24] == prior_uv[:24]
    out, = w.parse_chunks(w.write_chunks([mesh]))
    info = w.parse_mesh_info(out)
    ids = list(struct.iter_unpack("<I", stage.find_first(w.W3D_CHUNK_TEXTURE_IDS).data))
    assert ids == [(0,)] + [(1,)]*(info.num_tris-1)
    assert info.textures == ["old.png", TEXTURE]
    assert len(uv.data) == 8*info.num_verts
    assert out.find_first(w.W3D_CHUNK_VERTEX_INFLUENCES).data.startswith(prior_skin)
    assert triangles(w.write_chunks([out]))["BODY"] == info.num_tris
    assert len(out.find_first(w.W3D_CHUNK_TRIANGLES).data) == info.num_tris*32
    assert max(max(t) for t in struct.iter_unpack("<3I20x", out.find_first(w.W3D_CHUNK_TRIANGLES).data)) < info.num_verts
    if min(weight[2:]):
        assert "model" not in entry and info.num_tris == 2
    else:
        assert entry["model"] == "Eight-flanged mace" and info.num_tris == entry["triangles"]+1


@pytest.mark.parametrize("stem,bone,role", [
    ("gucavalry_deda", "MANATARMS01", "sword"),
    ("rurohrm_deda", "RUROHRM01", "lance"),
])
def test_fallen_riders_only_paint_the_separate_thin_weapon(stem, bone, role):
    points = [(0, 0, 0), (24, 0, 0), (24, 12, 4), (0, 6, 0), (15, 6, .5), (15, 7, 0)]
    faces = [(0, 1, 2), (3, 4, 5)]
    assert _selection(stem, bone, [bone]*6, faces, points) == {(role, bone): {1}}


def test_archer_case_shares_bone_local_coordinates_with_unrelated_vertices():
    # A separate triangle on the head has matching local coordinates but
    # no shared indices with the case. Joining by position hides the case.
    points = [(i, i % 2, 0) for i in range(18)]
    faces = [(i, i+1, i+2) for i in range(16)]
    joints = ["BAT_HEAD"] * 9 + ["ROOT DUMMY"] * 9 + ["BAT_HEAD"] * 3
    marked = _selection("eumirkarch_skn", "MIRKWOODARCHER", joints,
                        faces + [(18, 19, 20)], points + points[:3])
    assert marked == {("quiver", "BACK"): set(range(16))}


def test_effects_and_body_names_are_not_weapons(tmp_path):
    h, mesh = actor("FORGED_BLADE")
    original = w.write_chunks([mesh])
    assert not apply(h, mesh, "test_skn", tmp_path)["weapons"]
    assert w.write_chunks([mesh]) == original
    assert not list(tmp_path.iterdir())
    for name in ("BAT_W_SHLDR_L", "SPIKES01", "LANCERHORSE", "SHIELDMAIDEN", "BAT_ELBOW"):
        assert _role("test", name) is None


def test_lod_reuses_atlas_and_reduces_cost(tmp_path):
    for crown in [False, True]:
        high, mid, low = [cap("Rohan", i, tmp_path, crown=crown)[0] for i in range(3)]
        assert len(high.triangles) > len(mid.triangles) > len(low.triangles)
        assert len(high.triangles) <= 170
        assert high.material.texture_name == low.material.texture_name
    assert [f.name for f in tmp_path.iterdir()] == [TEXTURE]


def test_baked_shield_shading_preserves_alpha_and_body_colours(tmp_path):
    h, mesh = actor()
    h.pivots[1].name = "SHIELD"
    surface = mesh.find_first(w.W3D_CHUNK_MATERIAL_PASS)
    dark = bytes((42, 29, 225, 131))
    tint = w.W3DChunk(w.W3D_CHUNK_DCG, False, dark * 6)
    surface.children.append(tint)
    shield, = apply(h, mesh, "gumaarms_skn", tmp_path)["shields"]
    assert shield["faces"] == 1
    assert tint.data == dark * 3 + bytes((192, 192, 225, 131)) * 3


def test_reduced_archer_wraps_both_limbs_but_leaves_the_wrist():
    joints = ["B_HANDL", "B_HANDL", "B_HANDL", "BAT_FARML",
              "BAT_FARML", "B_HANDL", "B_HANDL"]
    points = [(0, 0, 9), (0, 1, 2), (1, 0, 0), (0, 0, -8),
              (.1, 0, 0), (.1, 0, 1), (.1, 1, 1)]
    faces = [(0, 1, 2), (1, 2, 3), (4, 5, 6)]
    assert _selection("muorcarchr_sknm", "ARCHER", joints, faces, points) == {
        ("bow", "B_HANDL"): {0, 1}}


def test_reduced_rigid_shield_gets_an_ordinary_material(tmp_path):
    h, _ = actor()
    mesh = w.build_w3d_mesh_chunk("BAT_SHIELD", "TEST",
        [(0, -1, 0), (0, 1, 0), (0, 0, 2)], [(1, 0, 0)]*3, [], [(0, 1, 2)], w.SimpleMaterial())
    mesh.children.append(w.W3DChunk(w.W3D_CHUNK_SHADER_MATERIALS, True, children=[]))
    report = {"weapons": [], "shields": []}
    dress([mesh], [(1, "TEST.BAT_SHIELD")], h, h.bind_world_transforms(), "gumaarms_sknl",
          tmp_path, report)
    fixed, = w.parse_chunks(w.write_chunks([mesh]))
    assert w.parse_mesh_info(fixed).textures == [TEXTURE]
    assert not fixed.find_first(w.W3D_CHUNK_SHADER_MATERIALS)
    assert len(report["shields"]) == 1


def test_rigid_replacement_preserves_face_channels_and_encloses_vertices(tmp_path):
    h, _ = actor()
    mesh = w.build_w3d_mesh_chunk("AXE", "TEST", [(-3, 0, 0), (9, 1, 0), (9, -1, 0)],
        [(0, 0, 1)] * 3, [(0, 0)] * 3, [(0, 1, 2)], w.SimpleMaterial(texture_name="old.png"))
    report = {"weapons": [], "shields": []}
    dress([mesh], [(1, "TEST.AXE")], h, h.bind_world_transforms(), "rugimli_skn", tmp_path, report)
    assert report["weapons"][0]["model"] == "Hearth cleaver"
    header = mesh.find_first(w.W3D_CHUNK_MESH_HEADER3).data
    assert struct.unpack_from("<I", header, 72) == (1,)
    bounds = struct.unpack_from("<10f", header, 76)
    vertices = struct.iter_unpack("<3f", mesh.find_first(w.W3D_CHUNK_VERTICES).data)
    for vertex in vertices:
        assert all(bounds[i] <= vertex[i] <= bounds[i+3] for i in range(3))


def test_ini_inheritance_and_upgrades():
    class Files:
        entries = {r"data\ini\object\a.ini": b"""
Object Riderless
  KindOf = CAVALRY
  Side = Men
  Draw = W3DScriptedModelDraw DrawHorse
    ModelConditionState = NONE
      Model = TEST_SKN
    IdleAnimationState
      AnimationName = TEST_IDLE
    AnimationState = MOVING
      AnimationName = TEST_WALK
    AnimationState = FIRING_OR_PREATTACK_A
      AnimationName = TEST_ATTACK
    AnimationState = FIRING_OR_PREATTACK_A WEAPONSET_TOGGLE_1
      AnimationName = TEST_ALT
      HideSubObject = BOW
    AnimationState = SPECIAL_POWER_1
      AnimationName = TEST_HORN
      HideSubObject = BLADE
    AnimationState = DYING
      AnimationName = TEST_DIE
  Behavior = SubObjectsUpgrade Mod_Shield
    ShowSubObjects = SHIELD
  WeaponSet
    Conditions = None
    Weapon = PRIMARY Sword
ChildObject Knight Riderless
Object Squadron
  KindOf = HORDE
  InitialPayload = Knight 7
"""}

        def read_path(self, path):
            return self.entries[path]

    items = inventory(Files())
    knight = items["objects"]["Knight"]
    assert knight["hordes"] == {"Squadron": 7}
    assert knight["weapon_sets"][0]["weapons"] == ["PRIMARY Sword"]
    rows = shots(items, variants=True)
    assert rows["test_skn"]["source"] == "Knight"
    assert rows["test_skn"]["poses"]["attack"][0]["hide"] == ["SHIELD"]
    assert rows["test_skn-upgrade"]["poses"]["walk"][0]["hide"] == []
    switch = rows["test_skn-weaponset_toggle_1"]["poses"]["attack"][0]
    assert switch["clip"] == "TEST_ALT" and switch["hide"] == ["BOW", "SHIELD"]
    special, = shots(items, attack_clip="horn")["test_skn"]["poses"]["attack"]
    assert special["clip"] == "TEST_HORN" and special["hide"] == ["BLADE", "SHIELD"]


def test_split_skull_cuff_has_two_local_streams_and_world_bounds():
    from build_christmas_pack import _split_cap
    from glb_to_w3d import W3DPrimitive

    rot = ((1, 0, 0), (0, 1, 0), (0, 0, 1))
    bind = [(rot, (0, -2, 0)), (rot, (0, 2, 0))]
    prim = W3DPrimitive("Hat", [(0, -2, 0), (1, 0, 1), (0, 2, 0)],
                        [(0, 0, 1)]*3, [(0, 0)]*3, [(0, 1, 2)], w.SimpleMaterial())
    mesh = _split_cap(prim, "TEST", 0, 1, bind, (3, 0, 5))
    weights = mesh.find_first(w.W3D_CHUNK_VERTEX_INFLUENCES).data
    assert list(struct.iter_unpack("<4H", weights)) == [(0, 1, 100, 0), (0, 1, 50, 50), (1, 0, 100, 0)]
    assert struct.unpack_from("<3f", mesh.find_first(w.W3D_CHUNK_VERTICES).data, 12) == (4, 2, 6)
    assert struct.unpack_from("<3f", mesh.find_first(w.W3D_CHUNK_VERTICES_2).data, 12) == (4, -2, 6)
    info = w.parse_mesh_info(mesh)
    assert (info.bbox_min, info.bbox_max) == ((3, -2, 5), (4, 2, 6))
    with pytest.raises(RuntimeError, match="missing second skull pivot"):
        _split_cap(prim, "TEST", 0, -1, bind, (3, 0, 5))


def test_house_banner_keeps_texture_stage_and_uses_vertex_dye(tmp_path):
    h, mesh = actor("BANNER")
    surface = mesh.find_first(w.W3D_CHUNK_MATERIAL_PASS)
    stage = surface.find_first(w.W3D_CHUNK_TEXTURE_STAGE).to_bytes()
    report = {"weapons": [], "shields": []}
    dress([mesh], [], h, h.bind_world_transforms(), "ch_test", tmp_path, report, house={"old.png"})
    assert [r["kind"] for r in report["weapons"]] == ["banner"]
    assert w.parse_mesh_info(mesh).textures == ["old.png"]
    assert surface.find_first(w.W3D_CHUNK_TEXTURE_STAGE).to_bytes() == stage
    assert surface.find_first(w.W3D_CHUNK_DCG).data[:4] == bytes([202, 151, 80, 255])


def test_ghost_uses_retail_pass_and_vapour_with_its_own_uvs():
    from pack_common import spectral_material

    _, owner = actor("SPIRIT")
    hat = w.build_w3d_mesh_chunk("HAT", "TEST", [(0, 0, 0), (1, 0, 0), (0, 1, 0)],
                                 [(0, 0, 1)]*3, [(0, 0)]*3, [(0, 1, 2)],
                                 w.SimpleMaterial(texture_name="custom.png"))
    with pytest.raises(RuntimeError, match="SPIRIT: expected two-stage"):
        spectral_material(hat, owner)
    owner.find_first(w.W3D_CHUNK_TEXTURES).children.append(
        w.W3DChunk(w.W3D_CHUNK_TEXTURE, True, children=[
            w.W3DChunk(w.W3D_CHUNK_TEXTURE_NAME, False, b"EXVapor03.tga\0")]))
    source = owner.find_first(w.W3D_CHUNK_MATERIAL_PASS)
    source.children.append(w.W3DChunk(w.W3D_CHUNK_TEXTURE_STAGE, True, children=[
        w.W3DChunk(w.W3D_CHUNK_TEXTURE_IDS, False, struct.pack("<I", 1)),
        w.W3DChunk(w.W3D_CHUNK_STAGE_TEXCOORDS, False, struct.pack("<2f", 1, 1)*6)]))
    info = owner.find_first(w.W3D_CHUNK_MATERIAL_INFO)
    info.data = struct.pack("<4I", 1, 1, 1, 2)
    owner.find_first(w.W3D_CHUNK_SHADERS).data = bytes(range(16))
    spectral_material(hat, owner)
    info.data = struct.pack("<4I", 1, 1, 1, 3)  # A subsequent weapon inlay on the donor.
    assert hat.find_first(w.W3D_CHUNK_MATERIAL_INFO).data == struct.pack("<4I", 1, 1, 1, 2)
    assert hat.find_first(w.W3D_CHUNK_SHADERS).data == bytes(range(16))
    assert w.parse_mesh_info(hat).textures == ["custom.png", "EXVapor03.tga"]
    base, vapour = hat.find_first(w.W3D_CHUNK_MATERIAL_PASS).find_all(w.W3D_CHUNK_TEXTURE_STAGE)
    assert vapour.find_first(w.W3D_CHUNK_TEXTURE_IDS).data == struct.pack("<I", 1)
    assert [s.find_first(w.W3D_CHUNK_STAGE_TEXCOORDS).data for s in (base, vapour)] == [bytes(24)]*2
