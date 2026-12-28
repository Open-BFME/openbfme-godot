"""Pins of the facts the FX materials' lower techniques rest on (stops S-3402, S-023; engine/src/Libraries/WWVegas/WW3D2/fxtechnique.h,
w3dshadergen.cpp): the technique lists of the compiled effects in Shaders.big, whose order a W3D material's technique byte indexes, and what
normalmapped.fxo's Default_L and Default_M compute. The file facts run only when ROTWK_INSTALL and BFME2_INSTALL are set, the image fact only when
RW_GAME_DAT is set (the path of the RotWK game.dat). Each assertion is read from the files, so other files or a wrong citation fail loudly.
"""
from __future__ import annotations

import os
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "rw_object_model"))
sys.path.insert(0, str(ROOT / "fx"))
sys.path.insert(0, str(ROOT / "render"))

needs_binary = pytest.mark.skipif(not os.environ.get("RW_GAME_DAT"), reason="RW_GAME_DAT not set (path of the RotWK game.dat)")
needs_installs = pytest.mark.skipif(not (os.environ.get("ROTWK_INSTALL") and os.environ.get("BFME2_INSTALL")),
                                    reason="ROTWK_INSTALL / BFME2_INSTALL not set")

from fxo_effect import Effect, code  # noqa: E402


@pytest.fixture(scope="module", params=["ROTWK_INSTALL", "BFME2_INSTALL"])
def effects(request):
    """One game's own Shaders.big (bigfs.Mount alone would answer every name with RotWK's)."""
    import bigfs

    with pytest.MonkeyPatch.context() as patch:
        patch.setattr(bigfs, "POLICIES", [p for p in bigfs.POLICIES if p[0] == request.param])
        mount = bigfs.Mount()
    return lambda name: Effect(mount.read(f"shaders\\compiled\\{name}.fxo"))


@needs_binary
def test_rotwk_has_the_same_suffix_table():
    # BFME2 0xBD3B44, which the chooser 0x55288F walks: "_L", "_M", "", "_U", four bytes each. Searched, not addressed: RotWK's chooser itself was not read
    from rwimage import Image

    assert Image().data.count(b"_L\0\0_M\0\0\0\0\0\0_U\0\0") == 1


@needs_installs
def test_technique_lists(effects):
    names = {e: [t.name for t in effects(e).techniques] for e in ("normalmapped", "simple", "vegetation", "riverwater", "gpuparticle")}
    assert names == {
        "normalmapped": ["Default_L", "Default_M", "Default", "_CreateShadowMap"],  # fxtechnique.cpp's list
        "simple": ["Default"],  # the same at every level
        "vegetation": ["Default", "Default_L", "_CreateShadowMap"],  # Medium takes Default_L
        "riverwater": ["Default_M", "Default_L"],
        "gpuparticle": ["Default", "Default_L", "_CreateShadowMap"],
    }


@needs_installs
def test_normalmapped_default_l_is_the_texel_times_the_vertex_light(effects):
    blobs = effects("normalmapped").blobs()
    assert blobs[28][1][0] == "ps_1_1"
    assert code(blobs[28][1]) == ["tex t0", "mul r0.xyz, t0, v0", "mul r0.w, t0.w, v0.w"]
    vertex = blobs[30][1]
    # constants: Light.Color / Light.Direction of lights 0 .. 2 in c7 .. c12, DiffuseColor c24, c5 = AmbientLightColor * AmbientColor
    assert "// c7..12 = DirectionalLight" in vertex and "// c24 = DiffuseColor" in vertex
    for line in ("dp3 r1.x, r3, c10", "mul r1.xyz, r0.w, c9",       # light 1
                 "dp3 r2.x, r3, c8", "mad r2.xyz, c7, r0.w, r1",    # + light 0
                 "dp3 r5.x, r3, c12", "mad r2.xyz, c11, r0.w, r2",  # + light 2
                 "mad r1.xyz, r1, r2, c5", "mul oD0.xyz, r1, c27.z"):
        assert line in vertex
    assert "def c27, 1, 0, 0.5, 0" in vertex  # the half the pixel shader's doubling takes back
    assert not any("color0" in line for line in vertex)  # no vertex colour


@needs_installs
def test_normalmapped_default_m_lights_light_1_per_pixel_and_highlights_light_0(effects):
    blobs = effects("normalmapped").blobs()
    vertex, pixel = blobs[26][1], blobs[24][1]
    assert "// c7..12 = DirectionalLight" in vertex and "// c0..2 = DirectionalLight" in pixel
    # vertex: L of light 1 (c10) to t2, view + L of light 0 (c8) to t3, lights 0 and 2 in t4, not saturated
    for line in ("dp3 oT2.x, c10, -r1", "dp3 oT2.y, c10, -r6", "dp3 oT2.z, c10, r3", "mad r5.xyz, r4, r0.w, c8", "mul oT3.xyz, r1, r0.w",
                 "dp3 r0.x, r3, c12", "mul r1.xyz, r0.w, c11", "mad r1.xyz, c7, r1.w, r1", "mad oT4.xyz, r0, r1, c5"):
        assert line in vertex
    # pixel: c2 = light 1's colour, c7 = light 0's colour * SpecularColor, c4 = DiffuseColor, c5 = SpecularExponent
    assert any(line.strip() == "pre mul c7.xyz, DirectionalLight.xyz, SpecularColor.xyz" for line in pixel)
    body = [line for line in code(pixel) if not line.strip().startswith(("pre", "def"))]
    assert body == [
        "texld r1, t0, s1", "texld r0, t0, s0",
        "mad r2.xyz, c8.x, r1, c8.y", "mul r2.xy, r2, c3.x", "nrm r1.xyz, r2",
        "dp3 r3.x, r1, t3", "cmp r4.w, -r3.x, c8.z, c8.w",
        "dp3 r2.x, r1, t2", "pow r2.w, r3.x, c5.x", "cmp r1.w, -r2.x, c8.z, c8.w",
        "mul r1.xyz, r0, c2", "mul r3.w, r2.x, r1.w", "mul r1.xyz, r1, c4",
        "mul r1.w, r4.w, r1.w", "mul r1.xyz, r3.w, r1", "mul r1.w, r2.w, r1.w",
        "mad r0.xyz, t4, r0, r1", "mul r0.w, r0.w, c6.x", "mad r0.xyz, c7, r1.w, r0", "mov oC0, r0",
    ]
