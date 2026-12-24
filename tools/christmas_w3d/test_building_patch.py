"""Small invented roofs and animation channels, with no dependency on a game install."""
from pathlib import Path
from types import SimpleNamespace
import struct
import sys

sys.path.insert(0, str(Path(__file__).parent.resolve()))

from building_patch import FORTS, IDENTITY, _group, _patch_building_w3d
from building_pose import final_pose
from building_roster import Use, inventory, roster
from building_surface import UP, Roof, facade, surfaces
from building_switch import FX_ID, _snow_fx, add_switch_snow
from building_trim import Trim
from w3dlib import (
    SimpleMaterial, W3DChunk, W3DHierarchy, W3DPivot, _build_root_hierarchy_chunk,
    _build_simple_hlod_chunk, build_w3d_mesh_chunk, parse_chunks, parse_hlod, parse_mesh_info,
    write_chunks,
)


def test_object_lineage_draws_aliases_and_shared_rubble():
    ini = b"""
    Object Lookout
        KindOf = STRUCTURE
        Behavior = BuildingBehavior BuildingModule
            NightWindowName = N_WINDOW N_GLOW
        End
        Draw = W3DScriptedModelDraw Post
            DefaultModelConditionState
                Model = Planks ; Model = Wrong
            End
            ModelConditionState = DAMAGED
                Model = Broken
            End
            AliasConditionState = NIGHT DAMAGED
            ModelConditionState = RUBBLE
                Model = Broken
            End
        End
        Draw = W3DScriptedModelDraw Gate
            DefaultModelConditionState
                Model = Oak
            End
        End
    End
    ChildObject StonePost Lookout
        RemoveModule Gate
        ReplaceModule Post
            Draw = W3DScriptedModelDraw NewPost
                DefaultModelConditionState
                    Model = Stone
                    HideSubObject = V2 N_WINDOW
                End
                AnimationState = IDLE
                    Animation = Still
                        AnimationName = Stone_Skl.Stone_Idle
                    End
                End
            End
        End
    End
    ObjectReskin SignalPost StonePost
    End
    """
    index = SimpleNamespace(
        entries={r"data\ini\object\goodfaction\structures\men\post.ini": None},
        read_path=lambda _: ini,
        all_w3d_paths=lambda: ["art\\w3d\\"+name+".w3d" for name in ("oak", "planks", "stone", "stonel", "broken")],
    )
    uses = list(inventory(index))
    assert {u.state for u in uses if u.model == "broken"} == {"DAMAGED", "NIGHT DAMAGED", "RUBBLE"}
    assert set(roster(uses)) == {"oak", "planks", "stone", "stonel"}
    assert {u.template for u in uses if u.model == "oak"} == {"Lookout"}
    assert {u.template for u in uses if u.model == "stone"} == {"StonePost", "SignalPost"}
    child = next(u for u in uses if u.template == "SignalPost" and u.model == "stonel")
    assert (child.lod, child.switches, child.clips) == (2, {"n_window", "v2"}, ("stone_skl.stone_idle",))
    assert child.night == ("n_window", "n_glow")


def _roof(z=12, name="STONE", bones=None):
    return build_w3d_mesh_chunk(
        name, "KEEP", [(-20, -54, z), (20, -54, z), (20, -24, z), (-20, -24, z)],
        [UP]*4, [(0, 0), (1, 0), (1, 1), (0, 1)], [(0, 1, 2), (0, 2, 3)],
        SimpleMaterial(texture_name="Roof.tga", alpha_test=True), bone_influences=bones)


def test_only_exposed_edges_and_nearest_support():
    r = Roof(surfaces([_roof(), _roof(15)], None, None, [IDENTITY]))
    assert len(list(r.exposed())) == 2
    assert len(list(r.eaves(r.exposed()))) == 4
    assert r.at(0, -39)[0] == 15
    assert facade(r.faces, (0, -39, 60), (0, 0, -1))[0] == (0, -39, 15)
    assert not facade(r.faces, (50, 0, 60), (0, 0, -1))


def test_rigid_islands_stay_local_and_flexible_joints_are_excluded(tmp_path):
    turns = [IDENTITY, (((0, -1, 0), (1, 0, 0), UP), (40, 0, 2))]
    mesh = _roof(bones=[(1, 0, 100, 0)]*3 + [(1, 0, 75, 25)])
    face, = surfaces([mesh], None, None, turns)
    assert face.bone == 1
    trim = Trim("Men", 0)
    trim.drift(face)
    result, bone = next(trim.export("KEEP", turns, tmp_path))
    assert bone == 1
    x, y, z = struct.unpack_from("<3f", result.find_first(2).data)
    assert (x, y) == (-20, -54) and abs(z-12.34) < 1e-5
    trim.drift(next(surfaces([_roof()], None, None, turns)))
    result, bone = next(trim.export("KEEP", turns, tmp_path))
    assert bone == 0
    assert list(struct.iter_unpack("<4H", result.find_first(14).data)) == (
        [(1, 0, 100, 0)]*3 + [(0, 0, 100, 0)]*3)


def test_full_height_of_raw_and_time_coded_builds():
    hierarchy = W3DHierarchy("KEEP", [
        W3DPivot(0, "ROOT", -1, (0, 0, -50), (0, 0, 0, 1)),
        W3DPivot(1, "ROOF", 0, (0, 0, 3), (0, 0, 0, 1)),
    ])
    header = struct.pack("<I16s16sIHH", 1, b"BUILD", b"KEEP", 3, 30, 0)
    raw = struct.pack("<6H3f", 0, 2, 1, 2, 0, 0, 0, 24, 50) + bytes(4)
    coded = struct.pack("<IHBBIfIf", 2, 0, 1, 2, 0, 0, 0x80000001, 50)
    for kind, data in ((0x200, raw), (0x280, coded)):
        anim = W3DChunk(kind, True, children=[
            W3DChunk(kind+1, False, header), W3DChunk(kind+2, False, data)])
        assert final_pose(hierarchy, anim)[1][1] == (0, 0, 3)


def test_switch_snow_uses_original_visibility_and_material_ids(tmp_path):
    mesh = _roof(name="V2")
    stage = mesh.find_first(0x38)
    coordinates = stage.find_first(0x48).find_first(0x4a)
    ids = W3DChunk(FX_ID, False, bytes(4))
    stage.children = [coordinates, ids]
    mesh.children.append(W3DChunk(0x50, True, children=[_snow_fx("stone.png")]))
    original = {k: mesh.find_first(k).data for k in (2, 3, 0x20, 0x22)}
    uv = coordinates.data
    faces = list(surfaces([mesh], None, None, [IDENTITY]))
    assert add_switch_snow(mesh, faces, [IDENTITY], 0, tmp_path) == 2
    assert all(mesh.find_first(k).data.startswith(v) for k, v in original.items())
    assert coordinates.data.startswith(uv)
    assert struct.unpack("<4I", ids.data) == (0, 0, 1, 1)
    updated = parse_mesh_info(mesh)
    assert (updated.mesh_name, updated.num_tris, updated.num_verts) == ("V2", 4, 10)


def test_festive_group_requires_all_contacts_and_simplifies_for_distance():
    full = Roof(surfaces([_roof(48)], None, None, [IDENTITY]))
    short = Roof(full.faces[:1])
    costs = []
    for lod in range(3):
        trim = Trim("Men", lod)
        _group(trim, short, FORTS["gb"])
        assert not trim.art.faces
        _group(trim, full, FORTS["gb"])
        assert trim.counts["fir"] == trim.counts["snowman"] == 1
        assert trim.counts["gifts"] == 3
        costs.append(len(trim.art.faces)+len(trim.lights.faces))
    assert costs[0] > costs[1] > costs[2]


def test_preserves_original_hierarchy_parts_and_animations(tmp_path):
    mesh = _roof()
    hier = _build_root_hierarchy_chunk("KEEP")
    hlod = _build_simple_hlod_chunk("KEEP", "KEEP", [mesh])
    anim = W3DChunk(0x200, True, children=[W3DChunk(0x201, False, b"verbatim")])
    raw = write_chunks([hier, mesh, hlod, anim])
    use = Use("Lookout", "Men", "draw", "DEFAULT", "lookout", 0, frozenset())
    out = _patch_building_w3d(raw, "lookout", [use], SimpleNamespace(tex_out_dir=tmp_path), {}, {}, None)
    parsed = parse_chunks(out)
    assert write_chunks([parsed[0], parsed[1], parsed[-1]]) == write_chunks([hier, mesh, anim])
    after = parse_hlod(parsed[-2])
    assert after.hierarchy_name == "KEEP"
    assert after.lods[0][0] == parse_hlod(hlod).lods[0][0]
    assert after.lods[0][1].name == "KEEP.XM_DRIFT"


def test_death_skin_needs_its_own_clip_and_no_static_uses():
    def draw(name, state):
        return Use(name, "Men", "draw", state, "keep_d3", 0, frozenset(),
                   "collapse or rubble", ("keep_d3.keep_d3",))

    deaths = [draw("Keep", "RUBBLE"), draw("Tower", "SNOW COLLAPSING")]
    assert list(roster(deaths)) == ["keep_d3"]
    assert not roster(deaths + [draw("Scenery", "DEFAULT")])
    assert not roster(deaths + [draw("Wreck", "POST_RUBBLE")])


def test_collapse_omits_every_decoration_on_a_surviving_pivot():
    bind = [IDENTITY, IDENTITY]
    fall = [(IDENTITY[0], (0, 0, -20)), (IDENTITY[0], (0, 0, -10))]
    trim = Trim("Men", 0)
    for b in (0, 1):
        mesh = _roof(bones=[(b, 0, 100, 0)]*4)
        trim.drift(next(surfaces([mesh], None, None, bind)))
        trim.light(b, (2, 4, 1), (1, 0, 0), .4)
    trim.keep_sinking_parts(bind, fall)
    assert trim.snow.bones == [0]*3 and trim.lights.bones == [0]*4
    assert not trim.above_ground(bind, fall)


def test_snow_fades_only_the_perimeter_and_keeps_the_same_triangle_budget(tmp_path):
    from building_art import snow_uv
    from w3dlib import W3D_CHUNK_SHADERS

    trim = Trim("Men", 0)
    for face in surfaces([_roof()], None, None, [IDENTITY]):
        trim.drift(face)
    layer = trim._snow_edges()
    assert layer.uvs == snow_uv([True, False, True], False, 0) + snow_uv([True, True, False], False, 1)
    a, = trim.export("KEEP", [IDENTITY], tmp_path)
    b, = trim.export("KEEP", [IDENTITY], tmp_path)
    assert a[0].to_bytes() == b[0].to_bytes()
    assert parse_mesh_info(a[0]).num_tris == 2
    shader = a[0].find_first(W3D_CHUNK_SHADERS).data
    assert (shader[1], shader[3], shader[7], shader[12]) == (0, 5, 2, 0)
