"""Pins of the facts the GPU particles' fog rests on (stop S-198; engine/src/Libraries/WWVegas/WW3D2/fxshadergen.cpp): which pixel program technique
`Default` of gpuparticle.fxo draws a particle with when the map's fog is on, and what the programs do. The tests run only when ROTWK_INSTALL and
BFME2_INSTALL are set, once for each game's own Shaders.big; nothing of them is stored.

The program of an array place is read from the effect's object table, not taken from the order of the programs in the file: after the techniques come the
string count and the resource count, then per string {object id, size, bytes} and per resource {technique, pass (or parameter), element, state, usage,
size, bytes}, as Wine's d3dx9 effect parser reads them. The value of a shader array parameter is its elements' object ids; a state with usage 2 names an
array and brings the expression that computes the index.
"""
from __future__ import annotations

import os
import struct
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "fx"))
sys.path.insert(0, str(ROOT / "render"))

from fxo_effect import Effect, code, evaluate_selector  # noqa: E402

pytestmark = pytest.mark.skipif(not (os.environ.get("ROTWK_INSTALL") and os.environ.get("BFME2_INSTALL")),
                                reason="ROTWK_INSTALL / BFME2_INSTALL not set")

STATE_PIXEL_SHADER = 147
USAGE_ARRAY_SELECTOR = 2


@pytest.fixture(scope="module", params=["ROTWK_INSTALL", "BFME2_INSTALL"])
def effect(request):
    """One game's own gpuparticle.fxo (bigfs.Mount alone would answer with RotWK's)."""
    import bigfs

    with pytest.MonkeyPatch.context() as patch:
        patch.setattr(bigfs, "POLICIES", [p for p in bigfs.POLICIES if p[0] == request.param])
        return Effect(bigfs.Mount().read("shaders\\compiled\\gpuparticle.fxo"))


def _tables(effect):
    """({object id: file offset of its bytes}, [((technique, pass, element, state, usage), file offset, size)], [[state numbers] of each technique's pass])"""
    u = effect._u32
    p = struct.unpack_from("<I", effect.data, 4)[0]
    parameters, techniques = u(p), u(p + 4)
    p += 16
    for _ in range(parameters):
        p += 16 + 8 * u(p + 12)
    states = []
    for _ in range(techniques):
        passes = u(p + 8)
        assert passes == 1
        p += 12 + 8 * u(p + 4)
        count = u(p + 8)
        p += 12 + 8 * u(p + 4)
        states.append([u(p + 16 * k) for k in range(count)])
        p += 16 * count
    strings, resources = u(p), u(p + 4)
    p += 8
    objects, uses = {}, []
    for _ in range(strings):
        size = u(p + 4)
        objects[u(p)] = effect.base + p + 8
        p += 8 + (size + 3) // 4 * 4
    for _ in range(resources):
        size = u(p + 20)
        uses.append((tuple(u(p + 4 * k) for k in range(5)), effect.base + p + 24, size))
        p += 24 + (size + 3) // 4 * 4
    assert effect.base + p == len(effect.data)  # the layout holds to the last byte
    return objects, uses, states


def _default_pixel_programs(effect):
    """(the programs of PS_Array in the order of its places, the lines of the expression that picks one)"""
    objects, uses, states = _tables(effect)
    assert effect.techniques[0].name == "Default"
    picks = [(at, size) for (technique, _pass, _element, state, usage), at, size in uses
             if technique == 0 and usage == USAGE_ARRAY_SELECTOR and states[0][state] == STATE_PIXEL_SHADER]
    assert len(picks) == 1
    at, size = picks[0]
    length = struct.unpack_from("<I", effect.data, at)[0]
    assert effect.data[at + 4:at + 4 + length].split(b"\0")[0] == b"PS_Array"
    selectors = [lines for offset, lines in effect.selector_expressions().items() if at <= offset < at + size]
    assert len(selectors) == 1
    array = effect.parameter("PS_Array")
    assert array.elements == 3
    by_offset = {offset: index for index, (offset, _lines) in enumerate(effect.blobs())}
    places = [by_offset[objects[effect._u32(array.value_offset + 4 * k)]] for k in range(array.elements)]
    return places, selectors[0]


def test_the_places_of_the_array_are_the_three_programs(effect):
    places, _selector = _default_pixel_programs(effect)
    assert places == [6, 7, 8]
    blobs = effect.blobs()
    texel = ["texld r2, t0, s0", "texld r1, t3, s1", "lrp r0, t3.z, r1, r2"]
    assert code(blobs[6][1]) == texel + ["mul r0, r0, v0", "mov oC0, r0"]  # no fog
    # toward the fog colour (c1 = Fog[1]): (tex * colour - fog) * factor + fog
    assert "// c0..1 = Fog" in blobs[7][1]
    assert code(blobs[7][1]) == texel + ["mad r1.xyz, r0, v0, -c1", "mul r0.w, r0.w, v0.w", "mov_sat r0.xyz, t1", "mad r0.xyz, r0, r1, c1", "mov oC0, r0"]
    # toward black: tex * colour * factor
    assert code(blobs[8][1]) == texel + ["mul r0, r0, v0", "mov_sat r1.xyz, t1", "mul r0.xyz, r0, r1", "mov oC0, r0"]


def test_the_additive_shader_types_take_the_fade_to_black(effect):
    _places, selector = _default_pixel_programs(effect)
    lines = [line.replace("Draw[6].x", "ShaderType.x") for line in selector]
    index = {(shader, fog): evaluate_selector(lines, {"ShaderType": shader, "Fog": fog}) for shader in range(11) for fog in (0, 1)}
    # FXParticleSystem::ParticleShader: 1 ADDITIVE, 2 ADDITIVE_ALPHA_TEST, 3 ALPHA, 5 MULTIPLY
    assert index == {(shader, fog): 0 if not fog else 2 if shader in (1, 2) else 1 for shader in range(11) for fog in (0, 1)}


def test_the_factor_is_the_eye_range_between_start_and_end(effect):
    vertex = effect.blobs()[12][1]
    assert vertex[0] == "vs_2_0"
    for line in ("// c72..74 = Fog", "// c78..80 = ViewI", "  pre neg t1.w, Fog[2].x", "  pre add t0.w, t1.w, Fog[3].x", "  pre rcp c11.x, t0.w"):
        assert line in vertex
    at = -1
    for line in ("mov r2.x, c78.w", "mov r2.y, c79.w", "mov r2.z, c80.w", "add r0.xyz, r1, -r2", "dp3 r0.x, r0, r0", "rsq r1.w, r0.x", "rcp r1.w, r1.w",  # range
                 "add r1.w, r1.w, -c74.x", "mul r1.w, r1.w, c11.x", "max r1.w, r1.w, c87.y", "min r1.w, r1.w, c87.x",  # (range - start) / (end - start), 0 .. 1
                 "mov r6.w, c87.x", "mad oT1.xyz, c72.x, -r1.w, r6.w"):  # 1 - enable * that
        at = vertex.index(line, at + 1)
    assert any(line.startswith("def c87, 1, 0,") for line in vertex)
