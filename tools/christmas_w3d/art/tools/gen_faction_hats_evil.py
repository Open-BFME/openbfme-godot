"""Original winter headgear for the Christmas mod. Run in Blender 5.3.1.

    blender --background --python gen_faction_hats_evil.py
    blender --background --python gen_faction_hats_evil.py -- --preview-dir "$PREVIEW"

The default output is the mod's assets/models directory. The studio is built
only on request, from freshly imported GLBs. Everything is drawn in object
space, with Blender +Z up and the bend towards +X, +Y (glTF +X, -Z).
"""

import argparse
import json
from math import cos, pi, sin, tau
from pathlib import Path
import struct
import sys

import bmesh
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree
import numpy as np


UP = Vector((0, 0, 1))
V, U = (np.mgrid[:256, :256] + .5) / 256
MODELS = ("mordor_troop", "mordor_hero", "isengard_troop", "isengard_hero",
          "goblins_troop", "angmar_troop", "angmar_hero")


def rgb(code):
    return np.array(list(bytes.fromhex(code)), dtype=float)


def mix(a, b, t):
    return a + (b - a) * np.clip(t, 0, 1)[..., None]


def ridge(x, width):
    return np.exp(-np.square(x / width))


def wrap(x):
    return (x + .5) % 1 - .5


def grain(n, m, seed, u=U, v=V):
    """Smooth periodic noise. A separate seed for each layer keeps dyes independent."""
    table = np.random.default_rng(seed).uniform(-1, 1, (m, n))
    x, y = n * u, m * v
    i, j = np.floor(x).astype(int), np.floor(y).astype(int)
    f, g = x - i, y - j
    f, g = f*f*(3 - 2*f), g*g*(3 - 2*g)
    return sum(wx * wy * table[(j + b) % m, (i + a) % n]
               for a, wx in enumerate((1 - f, f)) for b, wy in enumerate((1 - g, g)))


def stitch(dye, x, y, color, crossed=False):
    """A puckered cut and slanting strands of waxed thread. x is distance to the cut."""
    thickness = (.014 + .005 * np.sin(y * 2)) if crossed else .006
    dye = mix(dye, rgb("310f20"), .83 * ridge(x, thickness) + .29 * ridge(x, .045))
    dye = mix(dye, rgb("ff9670"), .35 * ridge(abs(x) - thickness, .005))
    breadth = .043 if crossed else .019
    d = np.hypot(np.maximum(abs(x) - breadth, 0), wrap(y + x * 6) / 18)
    if crossed:
        d = np.minimum(d, np.hypot(np.maximum(abs(x) - breadth, 0), wrap(y - x * 6) / 18))
    dye = mix(dye, rgb("352124"), ridge(d, .008))
    return mix(dye, rgb(color), 1.26 * ridge(d, .004 if not crossed else .005))


def ragged(dye):
    # Two torn gussets fastened with crossed stitches and a row of burn holes.
    x = U - .51 - .106 * np.sin(tau * V + .4) - .018 * np.sin(20 * V)
    x += .010 * grain(5, 42, 980)
    dye = stitch(dye, x, 13 * V + .2 * np.sin(36 * V), "ecd099", True)
    for u, v, r, slope in [(.22, .29, .082, .8), (.27, .35, .044, .6),
                            (.72, .38, .103, -.7), (.75, .43, .054, -.9),
                            (.81, .54, .055, -.8), (.23, .63, .069, .95)]:
        cut = np.hypot(U-u, 4 * (V-v + slope * (U-u))) / r + .29 * grain(90, 83, 14)
        dye = mix(dye, rgb("e37b52"), .74 * ridge(cut-1.08, .26))
        dye = mix(dye, rgb("392331"), 3 * (.96-cut))
    return dye


def patchwork(dye, light):
    """Alternating, crooked gores and mismatched scraps with running stitches."""
    x = 2 * U + .30 * np.sin(5 * V - .6) + .03 * np.cos(24 * V)
    dye = mix(dye, mix(rgb("0e3738"), rgb("38905a"), light), (x % 2) > 1)
    dye = stitch(dye, wrap(x) * .5, V * 22, "f3cc73")
    for u, v, w, h, angle, color in [(.35, .34, .12, .079, .35, "316846"),
                                       (.634, .502, .144, .089, -.56, "cb3130"),
                                       (.196, .452, .084, .053, -.4, "bd772a"),
                                       (.855, .253, .086, .064, -.2, "ce912c")]:
        a = (U-u) * cos(angle) - (V-v) * sin(angle)
        b = (U-u) * sin(angle) + (V-v) * cos(angle)
        edge = np.maximum(abs(a) - w, abs(b) - h) + .006 * grain(32, 20, 17)
        check = np.cos(182 * b) * np.cos(175 * a)
        swatch = rgb(color) * (.59 + .66 * light + .12 * check)[..., None]
        dye = mix(dye, swatch, .5 - 240 * edge)
        dye = stitch(dye, 1.95 * edge, (a + b) * 26, "ffdd89")
    return dye


def rivet(dye, x, y):
    """Domed iron studs painted over a punched recess."""
    r = np.hypot(x, y)
    sheen = .38 + .19 * y - .2 * x + .56 * ridge(np.hypot(x+.33, y-.4), .35)
    sheen += .48 * ridge(r - .82, .10)
    dye = mix(dye, rgb("211e29"), 1.35 * ridge(r, 1.35))
    return mix(dye, mix(rgb("424454"), rgb("eff8f7"), sheen), 8 * (1 - r))


def snowflake(x, y):
    ice = np.zeros_like(x)
    for i in range(3):
        a = i * pi / 3
        s = abs(x * cos(a) + y * sin(a))
        t = abs(y * cos(a) - x * sin(a))
        barb = ridge(t - s + .38, .044) * (s < .75)
        ice = np.maximum(ice, np.maximum(ridge(t, .042), barb) * (s < 1))
    return ice


def velvet(style):
    # Keep the nap, shadows under the turn, weave and wear in sRGB. The W3D
    # conversion reads the diffuse map, without normal maps or vertex colours.
    bias = U + .041 * np.sin(10 * V + 2 * np.sin(tau * U)) + .013 * grain(4, 6, 91)
    fold = np.cos(tau * 3 * bias + 2 * V) + .56 * np.sin(tau * 7 * bias - 4 * V)
    crease = ridge(V - .287 - .074 * np.sin(tau * U + .6), .022)
    lift = ridge(V - .328 - .074 * np.sin(tau * U + .6), .042)
    light = .54 + .13 * fold - .35 * crease + .22 * lift + .12 * grain(10, 12, 49)
    light += .17 * np.sin(pi * V) - .40 * ridge(V - .10, .09) - .27 * ridge(U, .15)
    light -= .27 * ridge(U - 1, .15)
    dye = mix(rgb("69122a"), rgb("df2b35"), light)
    if style == "mordor_troop":
        dye = ragged(mix(rgb("5c192e"), rgb("cc292a"), light))
    elif style == "mordor_hero":
        # Scorched herringbone embroidery on the raised borders of the velvet.
        line = abs(wrap(U + .036 * np.sin(7 * V) - .23))
        dye = mix(rgb("490f27"), rgb("bc132a"), light)
        border = ridge(line - .078, .005) + ridge(line - .092, .003)
        flame = ridge(abs(wrap(12 * V - line * 5)) - line * 2, .060) * (line < .071)
        dye = mix(dye, rgb("ec803c"), border * .8 + flame * .52)
    elif style == "isengard_troop":
        dye = mix(rgb("4e162f"), rgb("ac193b"), light)
        rib = wrap(2 * U + .16 * V - .52) * .5
        dye = mix(dye, rgb("422632"), (.6 - abs(rib) * 10) * 4)
        dye = mix(dye, rgb("ca8e7c"), .79 * ridge(abs(rib) - .042, .005))
        dye = rivet(dye, rib / .029, wrap(9 * V - .4) / .203)
    elif style == "isengard_hero":
        rib = abs(wrap(U - .18 * np.sin(4 * V) - .126)) - .304
        dye = mix(rgb("58152c"), rgb("ba172c"), light)
        lacquer = mix(rgb("1e1f29"), rgb("423952"), light)
        dye = mix(dye, lacquer, .5 + rib * 260)
        dye = mix(dye, rgb("e4e6ea"), ridge(rib, .008) + .73 * ridge(rib - .030, .004))
        chevron = ridge(abs(wrap(11 * V)) - (rib - .055) * 2.4, .042)
        dye = mix(dye, rgb("a69cbd"), .61 * chevron * (rib > .055))
    elif style == "goblins_troop":
        dye = patchwork(dye, light)
    else:
        frost = .24 * grain(91, 80, 101) + .39 * grain(17, 32, 94)
        ice = mix(rgb("122751"), rgb("377fb5"), light)
        if style == "angmar_troop":
            ice = mix(rgb("1d446f"), rgb("6bbadc"), light)
            panel = abs(wrap(U - .076 * np.sin(7 * V) - .45)) - .213
            ice = mix(ice, dye, .5 - panel * 240)
            edge = ridge(panel + .013, .006) + .8 * ridge(panel - .009, .004)
            ice = mix(ice, rgb("e6faff"), edge)
            rime = .20 - abs(panel - .052) * 2
        else:
            motif = snowflake(wrap(U * 3 + .5) * 2.75, wrap(V * 4.5) * 2.92)
            ice = mix(ice, rgb("c1f5ff"), .79 * motif)
            rime = .31 * ridge(wrap(U * 3), .129)
        dye = mix(ice, rgb("ddfaff"), rime + frost - .13 + .75 * ridge(V - .261, .063))
    warp = np.sin(tau * 91 * U + 1.4 * fold)
    weft = np.sin(tau * (82 * V + 5 * U))
    nap = 6 * warp * weft + 3 * warp + 9 * grain(219, 208, 727)
    return dye + nap[..., None]


def fur(style):
    """Paint staggered locks, then finer windblown hairs along their length."""
    noise = grain(7, 5, 781)
    x = U + .043 * noise + .016 * grain(19, 8, 46) + .022 * np.sin(V * 14)
    y = V + .059 * grain(12, 7, 55)
    pile = .52 + .17 * noise
    for row in range(3):
        a = abs(wrap(13 * x + .44 * row))
        z = y + .307 * a**1.4 - (.16 + row * .218)
        pile += .25 * ridge(z - .033, .052) - .36 * ridge(z + .019, .030)
    hair = grain(95, 9, 1732, x, y)
    pile += .23 * grain(35, 8, 173, x, y) + .16 * hair + .12 * grain(219, 102, 1002, x, y)
    pile += .13 * np.sin(pi * V) - .48 * ridge(V, .26) - .43 * ridge(1 - V, .17)
    shadow, tip = {
        "mordor_troop": ("3e4050", "cecdd1"), "mordor_hero": ("514c5b", "f4f4f8"),
        "isengard_troop": ("96adc6", "fffef0"), "isengard_hero": ("788199", "fafbff"),
        "goblins_troop": ("94604c", "ffeab0"), "angmar_troop": ("79a3ca", "f7ffff"),
        "angmar_hero": ("a5c1dc", "fffefc"),
    }[style]
    dye = mix(rgb(shadow), rgb(tip), pile)
    if style == "mordor_hero" or style.startswith("angmar"):
        snow = .65 * ridge(V - .704, .14) + .52 * grain(38, 40, 82) + .23 * hair
        dye = mix(dye, rgb("fffffb"), (snow - .30) * 1.84)
    return dye


def bell_map(brass):
    # Opposed keyholes, a raised equator and hammer marks on the shoulders.
    x = wrap(U * 4 + .25) * .72
    hole = np.minimum(np.hypot(x, V - .68) - .066, np.hypot(x, V - .287) - .069)
    cut = np.minimum(hole, np.maximum(abs(x) - .018, V - .275))
    rim = abs(V - .485)
    light = (.50 + .33 * np.sin(tau * (V - .25)) + .11 * np.cos(6 * tau * U)
             + .12 * grain(44, 47, 59) + .08 * grain(128, 159, 102))
    light += .39 * ridge(rim - .037, .021) - .42 * ridge(rim - .076, .016)
    light += .46 * ridge(cut - .014, .009) + .55 * ridge(V - .55, .022)
    dark, pale = ("894218", "ffdb65") if brass else ("242534", "a4a7b1")
    metal = mix(rgb(dark), rgb(pale), light)
    return mix(metal, rgb("261c26"), np.clip(.5 - cut * 180, 0, 1))


def hardware(style):
    """The lower half wraps a circlet. The upper half maps to blades and bosses."""
    dark, pale = {
        "mordor_hero": ("242333", "b3afba"),
        "isengard_troop": ("343344", "c3cdda"),
        "isengard_hero": ("363447", "faf9ff"),
        "angmar_troop": ("345279", "deffff"),
        "angmar_hero": ("23497c", "efffff"),
    }[style]
    x, y = U - .5, (V - .255) / .40
    border = abs(y)
    scratch = .083 * grain(126, 145, 75) + .067 * grain(11, 73, 111)
    shine = .16 * np.sin(tau * (2 * U - .21 * y)) + .084 * grain(8, 6, 38)
    light = .32 + .19 * y + shine + scratch
    light += .52 * ridge(border - .419, .043) - .24 * ridge(border - .34, .031)
    light += .34 * ridge(border - .31, .014)
    if style == "mordor_hero":
        scar = abs(x) * .91 + border - .297
        light += .44 * ridge(scar, .023) - .26 * ridge(scar - .035, .025)
        light += .22 * ridge(scar + .128, .014)
    elif style == "isengard_hero":
        # Two over-under loops with a smaller rhombus in the centre.
        for sign in (-1, 1):
            cord = y + sign * .233 * np.cos(tau * U)
            light -= .36 * ridge(cord - .048, .052)
            light += .62 * ridge(cord, .043) + .43 * ridge(abs(cord) - .076, .009)
        light += .49 * ridge(border + 1.2 * abs(x) - .12, .028)
    elif style.startswith("angmar"):
        light += .44 * ridge(border - abs(x) + .071, .025)
        light += .58 * snowflake(3.61 * x, 3.77 * y)
    else:
        light += .16 + .12 * ridge(y, .21)
        light -= .34 * ridge(abs(x) - .415, .009)
    band = mix(rgb(dark), rgb(pale), light)
    band = rivet(band, wrap(U) / .045, y / .126)
    if style == "isengard_troop":
        band = rivet(band, x / .064, y / .172)

    z = (V - .55) / .42
    bevel = abs(2 * x) + abs(2 * z - 1)
    glint = .23 + .46 * z + .15 * np.sign(-x) + .29 * ridge(z - .58, .072)
    glint += .43 * ridge(x, .026) + .4 * ridge(bevel - .916, .045) + scratch
    if style == "mordor_hero":
        glint -= .178 + .18 * ridge(bevel - .78, .055)
    if style.startswith("angmar"):
        glint += .15 + .19 * ridge(bevel - .61, .036)
    blade = mix(rgb(dark), rgb(pale), glint)
    return np.where((V > .51)[..., None], blade, band)


def jewel(ice):
    x, y = U - .5, V - .5
    cut = abs(x) + abs(y)
    level = 1.1 - cut * 2.14 + .164 * np.sign(x * y) + .14 * ridge(cut - .44, .018)
    if ice:
        dye = mix(rgb("0f3ba3"), rgb("4befff"), level)
        rune = np.maximum(ridge(x, .021), ridge(abs(y) + abs(x) - .174, .023))
        return mix(dye, rgb("f1ffff"), rune * (abs(y) < .338))
    dye = mix(rgb("970729"), rgb("ff7223"), level)
    return mix(dye, rgb("fff38c"), ridge(x, .053) * ridge(y, .192))


class Hat:
    """One origin, triangle mesh and UV set. Each material is a W3D surface."""

    def __init__(self, style):
        self.style = style
        self.hero = style.endswith("_hero")
        self.vertices, self.faces, self.uv, self.slots, self.materials = [], [], [], [], []
        self.cloth = self.material("Velvet", velvet(style), .79)
        self.fleece = self.material("Fur", fur(style), .91)

    def material(self, name, dye, rough, metal=0, glow=None):
        image = bpy.data.images.new(name + " dye", width=256, height=256, alpha=False)
        image.colorspace_settings.name = 'sRGB'
        rgba = np.ones((256, 256, 4), dtype=np.float32)
        rgba[..., :3] = np.clip(dye / 255, 0, 1)
        image.pixels.foreach_set(rgba.ravel())
        image.update()
        image.pack()
        mat = bpy.data.materials.new(name)
        mat.use_backface_culling = True
        tree = mat.node_tree
        tex = tree.nodes.new("ShaderNodeTexImage")
        tex.image = image
        shader = tree.nodes['Principled BSDF']
        tree.links.new(tex.outputs["Color"], shader.inputs["Base Color"])
        shader.inputs["Roughness"].default_value = rough
        shader.inputs["Metallic"].default_value = metal
        if glow:
            shader.inputs["Emission Color"].default_value = (*glow, 1.)
            shader.inputs["Emission Strength"].default_value = 1.
        self.materials.append(mat)
        return len(self.materials) - 1

    def vertex(self, pos):
        self.vertices.append(tuple(pos))
        return len(self.vertices) - 1

    def face(self, slot, indices, coords):
        self.faces.append(indices)
        self.slots.append(slot)
        self.uv.extend(coords)

    def loft(self, slot, n, rows, ends=None, repeats=1, loop=1):
        """Stitch polar sections, closing back on the first or ending at two poles."""
        rings = [(v, [self.vertex(sample(tau * i / n)) for i in range(n)]) for v, sample in rows]
        if ends is None:
            rings.append((loop, rings[0][1]))
        else:
            for (v, ring), (w, pos) in zip((rings[0], rings[-1]), ends):
                pole = self.vertex(pos)
                for i in range(n):
                    u, s = repeats * i / n, repeats * (i + 1) / n
                    self.face(slot, (ring[i], ring[(i+1) % n], pole),
                              ((u, v), (s, v), ((u + s) / 2, w)))
        for (v, a), (w, b) in zip(rings, rings[1:]):
            for i in range(n):
                j, u, s = (i+1) % n, repeats * i / n, repeats * (i + 1) / n
                self.face(slot, (a[i], a[j], b[j], b[i]), ((u, v), (s, v), (s, w), (u, w)))

    def export(self, path):
        mesh = bpy.data.meshes.new(path.stem)
        mesh.from_pydata(self.vertices, [], self.faces, shade_flat=False)
        for m in self.materials:
            mesh.materials.append(m)
        for f, slot in zip(mesh.polygons, self.slots):
            f.material_index = slot
        mesh.uv_layers.new().uv.foreach_set("vector", np.asarray(self.uv, dtype=np.float32).ravel())
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bmesh.ops.triangulate(bm, faces=list(bm.faces), quad_method='SHORT_EDGE')
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        bm.normal_update()
        for edge in bm.edges:
            if not edge.is_contiguous:
                raise ValueError("Non-manifold edge in " + path.stem)
            edge.smooth = edge.calc_face_angle() < 1.19
        bm.to_mesh(mesh)
        bm.free()
        if mesh.validate():
            raise ValueError("Malformed geometry in " + path.stem)
        obj = bpy.data.objects.new(path.stem, mesh)
        bpy.context.collection.objects.link(obj)
        bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', export_apply=True,
                                  export_yup=True, export_normals=True, export_image_format='AUTO',
                                  export_animations=False, export_skins=False, export_morph=False,
                                  export_extras=False, check_existing=False)


def radial(a):
    return Vector((cos(a), sin(a), 0))


def cuff(hat):
    # A fixed circular aperture, rolled into an uneven outer pelt.
    goblin = hat.style == "goblins_troop"
    shaggy = hat.style.startswith("mordor")
    count = 28 if hat.hero else 24
    profile = [(.78, 0, .035), (.964, .032, .184), (1.054, .162, .391),
               (1.059, .322, .629), (.977, .438, .826), (.78, .34, .956)]

    def lock(a, r, h):
        if r == .78:
            return r * radial(a) + h * UP
        fold = sin(9 * a + .5 * sin(5 * a) + 4.7 * h) + .55 * sin(11 * a - 2.4 * h)
        z = h + (.026 * fold + .018 * cos(5 * a)) * (.65 if h < .1 else 1.)
        scale = 1. + (.099 if goblin else .031 if hat.hero else 0)
        if goblin:
            z *= 1.30 + .46 * cos(a + .14) + .16 * sin(3 * a)
        if hat.style == "angmar_troop":
            z += .13 * abs(cos(a))**4 * h
        return (r * scale + .032 * fold) * radial(a) + max(.008, z) * UP

    rows = [(v, lambda a, r=r, h=h: lock(a, r, h)) for r, h, v in profile]
    hat.loft(hat.fleece, count, rows, repeats=4, loop=1.025)
    if not shaggy:
        return
    # Isolated, tapered guard hairs break up the orcish silhouette.
    tufts = 18 if hat.hero else 24
    for j in range(tufts):
        a = tau * (j + .25 * sin(5 * j)) / tufts
        out = radial(a)
        side = UP.cross(out)
        level = .26 + .042 * cos(8 * a)
        center = (1.057 if hat.hero else 1.03) * out + level * UP
        tip = ((1.14 + .049 * sin(11 * a)) * out + .094 * sin(3 * a - 7 * j) * side
               + (.058 + .049 * sin(5 * a)) * UP)
        rows = [(.45, lambda t: center + .113 * out * cos(t) + .147 * side * sin(t))]
        hat.loft(hat.fleece, 4 if hat.hero else 5, rows, [(.08, tip), (.81, .928 * out + .407 * UP)])


# Silhouette rails in the plane of the droop. Each cross-section has an
# outside point, an inside point and a transverse half-width. The two rails
# compress at different rates through the return of the fold.
ORC = [
    (-.891, .27, .891, .27, .891),
    (-.89, .47, .83, .46, .861),
    (-.82, .68, .744, .57, .76),
    (-.84, .84, .779, .69, .795),
    (-.76, .99, .60, .86, .66),
    (-.72, 1.28, .53, 1.05, .616),
    (-.61, 1.65, .557, 1.27, .547),
    (-.33, 1.93, .586, 1.432, .46),
    (.044, 2.023, .68, 1.523, .386),
    (.539, 2.016, .785, 1.511, .303),
    (1.034, 1.837, .925, 1.411, .24),
    (1.259, 1.548, 1.025, 1.265, .163),
    (1.353, 1.251, 1.166, 1.184, .091),
]


IRON = [
    (-.885, .28, .885, .28, .885),
    (-.888, .53, .892, .53, .89),
    (-.84, .736, .844, .736, .84),
    (-.84, .926, .787, .82, .79),
    (-.68, 1.093, .73, .95, .74),
    (-.642, 1.36, .632, 1.125, .642),
    (-.442, 1.695, .644, 1.286, .538),
    (-.166, 1.89, .695, 1.371, .453),
    (.282, 1.984, .797, 1.41, .388),
    (.804, 1.911, .923, 1.357, .327),
    (1.232, 1.677, 1.053, 1.237, .241),
    (1.465, 1.309, 1.201, 1.153, .149),
]

HOOD = [
    (-.887, .28, .887, .28, .887),
    (-.883, .53, .883, .53, .883),
    (-.843, .738, .84, .738, .846),
    (-.888, .95, .773, .815, .801),
    (-.84, 1.16, .602, 1.012, .714),
    (-.745, 1.524, .527, 1.204, .618),
    (-.573, 1.915, .507, 1.474, .54),
    (-.237, 2.153, .652, 1.621, .449),
    (.242, 2.245, .827, 1.734, .386),
    (.816, 2.201, 1.013, 1.702, .299),
    (1.301, 2.047, 1.224, 1.613, .229),
    (1.658, 1.787, 1.422, 1.544, .154),
]

WARLORD = [
    (-.896, .28, .896, .28, .896),
    (-.883, .51, .883, .51, .883),
    (-.847, .738, .846, .738, .843),
    (-.837, .948, .767, .867, .802),
    (-.74, 1.064, .68, .981, .748),
    (-.75, 1.255, .661, 1.104, .694),
    (-.63, 1.571, .613, 1.333, .629),
    (-.469, 1.899, .634, 1.539, .537),
    (-.208, 2.146, .672, 1.701, .477),
    (.091, 2.254, .756, 1.775, .42),
    (.583, 2.295, .885, 1.769, .337),
    (1.024, 2.161, 1.024, 1.661, .266),
    (1.39, 1.883, 1.182, 1.495, .205),
    (1.555, 1.546, 1.345, 1.402, .128),
]

WIZARD = [
    (-.888, .28, .888, .28, .888),
    (-.879, .51, .879, .51, .879),
    (-.846, .744, .852, .744, .842),
    (-.902, .958, .69, .887, .79),
    (-.815, 1.154, .596, 1.01, .706),
    (-.873, 1.316, .469, 1.156, .64),
    (-.734, 1.538, .358, 1.33, .57),
    (-.758, 1.76, .355, 1.508, .514),
    (-.59, 2.068, .387, 1.71, .429),
    (-.266, 2.276, .447, 1.842, .375),
    (.128, 2.316, .586, 1.903, .302),
    (.543, 2.304, .706, 1.883, .264),
    (.967, 2.156, .862, 1.783, .192),
    (1.204, 1.855, 1.018, 1.614, .139),
    (1.29, 1.52, 1.129, 1.44, .094),
]

JESTER = [
    (-.89, .223, .89, .223, .89),
    (-.91, .466, .877, .548, .88),
    (-.881, .742, .799, .736, .828),
    (-.665, 1.028, .672, .918, .735),
    (-.453, 1.328, .58, 1.054, .621),
    (-.486, 1.622, .611, 1.293, .52),
    (-.252, 1.867, .762, 1.449, .441),
    (.176, 2.052, .958, 1.481, .369),
    (.847, 2.039, 1.157, 1.408, .313),
    (1.302, 1.846, 1.264, 1.275, .263),
    (1.551, 1.481, 1.322, 1.173, .181),
    (1.595, 1.121, 1.415, 1.085, .106),
]


def drape(hat, rails, angle, n):
    axis = radial(angle)
    across = UP.cross(axis)

    def section(a, j):
        left, high, right, low, width = rails[j]
        t = j / (len(rails) - 1)
        phase = a + .215 * sin(5 * t + a) - .13 * sin(10 * t - 2 * a)
        pinch = .062 * sin(5 * phase - 1.1 * t) + .043 * cos(3 * phase + 6 * t)
        pinch -= .026 * cos(7 * a - 6 * t)
        pinch += .094 * cos(2.6 * j + 1.8 * cos(a)) * max(0., 1. - abs(t - .28) * 5)
        banded = hat.style not in ("mordor_troop", "goblins_troop")
        pinch *= min(1, max(0, j - 2) * .59) if banded else min(1, j * .43)
        mid = .5 * ((right + left) * axis + (high + low) * UP)
        seam = .5 * ((right - left) * axis + (low - high) * UP)
        p = mid + (seam * cos(a) + width * across * sin(a)) * (1 + pinch)
        if not banded or j > 2:
            p += .078 * across * sin(6.4 * t) * sin(pi * t)
            p.z += .040 * sin(2 * a + 3.2 * t) * sin(pi * t)
        if hat.style == "angmar_hero":
            # Pull the hood back over the nape.
            p -= axis * (.207 * sin(pi*t)**3)
            p.z += .031 * sin(pi*t)**4
        return p

    rows = [(.065 + .89 * j / (len(rails) - 1), lambda a, j=j: section(a, j))
            for j in range(len(rails))]
    left, high, right, low, _ = rails[-1]
    end = .5 * ((right + left) * axis + (high + low) * UP)
    hat.loft(hat.cloth, n, rows, [(.01, .66 * UP), (.985, end - .074 * UP)], repeats=2)
    return end


def jingle(hat, mat, knot, size, n):
    # A forged neck buries into both the folded fabric and the bell.
    center = knot
    if n >= 8:
        center = knot - 1.47 * size * UP
        neck = [(.54, lambda a: knot + size * (.23 * radial(a) - .65 * UP)),
                (.64, lambda a: knot + size * (.29 * radial(a) - .16 * UP))]
        hat.loft(mat, 6, neck, [(.46, center), (.76, knot + size * .12 * UP)])
    profile = [(.595, -.78), (.925, -.248), (1.01, -.122), (1.01, .086), (.823, .579)]
    rows = [(.5 + .483 * h, lambda a, r=r, h=h: center + size * (r * radial(a) + h * UP))
            for r, h in profile]
    hat.loft(mat, n, rows, [(.014, center - size * UP), (.984, center + size * UP)])


def pom(hat, knot, size, n, rows):
    center = knot - .87 * size * UP

    def ball(a, t):
        b = (t - .5) * pi
        curl = .091 * sin(5 * a + 5 * b) + .057 * sin(3 * a - 3 * b)
        return center + size * (1 + curl) * (radial(a) * cos(b) + 1.08 * UP * sin(b))

    profile = [(i / (rows + 1), lambda a, t=i / (rows + 1): ball(a, t))
               for i in range(1, rows + 1)]
    hat.loft(hat.fleece, n, profile, [(.028, ball(0, 0)), (.99, ball(0, 1))], repeats=2)


def boss(hat, mat, angle, radius, z, width, below, above, depth, *,
         tilt=0, sweep=0, flare=0, gem=False, sides=4):
    """A closed, ridged lozenge. Slide its shoulders and lean the upper point."""
    out = radial(angle)
    center = radius * out + z * UP
    across = UP.cross(out)
    x = across * cos(tilt) + UP * sin(tilt)
    y = UP * cos(tilt) - across * sin(tilt)
    front = hat.vertex(center + depth * out)
    back = hat.vertex(center - depth * out)
    uv = (.5, .5 if gem else .76)
    ring, tex = [], []
    for j in range(sides):
        a = tau * j / sides
        s, t = cos(a), sin(a)
        pos = center + width * s * x + (above if t > 0 else below) * t * y
        pos += max(t, 0) * (sweep * x + flare * out)
        ring.append(hat.vertex(pos))
        tex.append((.5 + .489 * s, uv[1] + (.489 if gem else .207) * t))
    for i in range(sides):
        j = (i + 1) % sides
        for pole in (front, back):
            hat.face(mat, (pole, ring[i], ring[j]), (uv, tex[i], tex[j]))


def band(hat, metal, n):
    # The lower bevel sinks into the fur. The inner return overlaps the cloth.
    profile = [(.837, .414, .013), (.994, .44, .055), (.95, .707, .455), (.818, .752, .486)]
    rows = [(v, lambda a, r=r, h=h: r * radial(a) + h * UP) for r, h, v in profile]
    hat.loft(metal, n, rows, repeats=8, loop=.01)


def crown(hat, metal):
    ice = hat.style == "angmar_hero"
    gems = hat.material("FrostRune" if ice else "Ember",
                        jewel(ice), .24, .16, (.006, .255, .65) if ice else (.54, .01, .002))
    for j in range(16):
        a = pi / 2 + tau * j / 16
        long = j % 2 == 0
        if ice:
            height = .63 + .18 * cos(4 * a) if long else .354
            boss(hat, metal, a, .937, .71, .18, .23, height, .096, flare=.112 if long else .152)
            if long:
                for side in (-1, 1):
                    boss(hat, metal, a + side * .113, .971, .772, .068, .146, .393,
                         .046, sweep=.149 * side, flare=.114)
        else:
            height = .57 + .19 * cos(4 * a) if long else .24 + .09 * sin(3 * a)
            boss(hat, metal, a, .927, .747, .156, .245, height, .125,
                 sweep=.104 * sin(3 * a + 1.46), flare=.17 if long else .071)
            if long:
                boss(hat, metal, a + .104, .955, .769, .088, .136, height*.67,
                     .058, sweep=.134, flare=.18)
        if long:
            w = .119 if j % 4 == 0 else .081
            boss(hat, gems, a, 1.041, .731, w, .153, .225, .089, gem=True)


def ironwork(hat, mat):
    if hat.hero:
        for i in range(8):
            a = i * pi / 4
            boss(hat, mat, a, .951, .694, .164, .16, .33, .079, flare=.03)
            if i % 2 == 0:
                for layer, tilt in enumerate((0, pi / 3, -pi / 3)):
                    boss(hat, mat, a, 1.011 + .016 * layer, .632, .067, .211, .242, .054,
                         tilt=tilt, flare=.021)
    else:
        for i in range(16):
            a = tau * i / 16
            if i % 2 == 0:
                boss(hat, mat, a, .976, .573, .102, .102, .102, .092, sides=6)
            else:
                boss(hat, mat, a, .923, .71, .136, .179, .248, .092, flare=.028, sides=6)


def rime(hat, mat):
    for j in range(16):
        # Alternate overhanging icicles with upward teeth.
        a = tau * j / 16
        if j % 2 == 0:
            boss(hat, mat, a, .992, .563, .117, .104, .41 + .075 * sin(2 * a),
                 .061, tilt=pi, flare=.175)
        else:
            boss(hat, mat, a, .939, .704, .172, .214, .292, .087, flare=.037)
    # Short swept-back winter horns, narrowing to a tip on each side.
    for side in (-1, 1):
        out = Vector((side, 0, 0))
        across = UP.cross(out)
        profile = [(.884, .60, .174, .51), (1.115, .778, .149, .83), (1.224, 1.06, .094, 1.48)]

        def horn(a, x, h, r, bend):
            s = out * sin(bend) - UP * cos(bend)
            return x * out + h * UP + r * (s * cos(a) + across * sin(a))

        rows = [(.578 + .132 * i, lambda a, p=p: horn(a, *p)) for i, p in enumerate(profile)]
        hat.loft(mat, 5, rows, [(.55, .83 * out + .58 * UP), (.97, 1.073*out + 1.324*UP)])


def goblin(hat, tip):
    metal = hat.material("OldBrass", bell_map(True), .32, .52)
    jingle(hat, metal, tip, .209, 8)
    # The second, shorter lappet curls out from behind the long one.
    axis = radial(2.902)
    across = UP.cross(axis)
    profile = [(.191, 1.093, .379, .78), (.454, 1.307, .409, .62),
               (.739, 1.58, .333, .35), (.978, 1.596, .276, -.14),
               (1.193, 1.457, .23, -.83), (1.338, 1.245, .149, -1.04),
               (1.368, 1.057, .083, -1.58)]

    def curl(a, d, h, r, angle):
        slope = axis * sin(angle) - UP * cos(angle)
        return d * axis + h * UP + r * (slope * cos(a) + across * sin(a))

    rows = [(.26 + .108 * i, lambda a, p=p: curl(a, *p)) for i, p in enumerate(profile)]
    short = axis * 1.368 + UP * 1.057
    hat.loft(hat.cloth, 8, rows, [(.18, .946 * UP), (.966, short - .048 * UP)])
    jingle(hat, metal, short, .166, 8)
    for a in (.893, 2.375):
        jingle(hat, metal, radial(a) * 1.163 + .237 * UP, .107, 5)


def sculpt(style):
    hat = Hat(style)
    cuff(hat)
    rails, angle, sides = {
        "mordor_troop": (ORC, .50, 16), "mordor_hero": (WARLORD, .46, 18),
        "isengard_troop": (IRON, .553, 16), "isengard_hero": (WIZARD, .51, 20),
        "goblins_troop": (JESTER, .373, 16), "angmar_troop": (HOOD, .538, 16),
        "angmar_hero": (WARLORD, .619, 18),
    }[style]
    end = drape(hat, rails, angle, sides)
    if style == "mordor_troop":
        iron = hat.material("BlackIron", bell_map(False), .39, .48)
        jingle(hat, iron, end, .188, 10)
    elif style == "goblins_troop":
        goblin(hat, end)
    else:
        metal = hat.material("FrostSteel" if style.startswith("angmar") else "ForgedIron",
                             hardware(style), .37, .40)
        band(hat, metal, 24 if hat.hero and style != "mordor_hero" else 16)
        if style.startswith("isengard"):
            ironwork(hat, metal)
        elif hat.hero:
            crown(hat, metal)
        else:
            rime(hat, metal)
        pom(hat, end, .281 if hat.hero else .247, 12 if hat.hero else 10, 5)
    return hat


def inspect_shells(mesh):
    """Weld UV breaks on an inspection copy. Accessories must overlap their mount."""
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
    if (len(bm.faces) != len(mesh.polygons) or any(not e.is_contiguous for e in bm.edges)
            or any(not v.is_manifold for v in bm.verts)):
        raise ValueError("Open or collapsed seam on " + mesh.name)
    bm.faces.index_update()
    bm.faces.ensure_lookup_table()
    shell, links = {}, []
    for root in bm.faces:
        if root.index in shell:
            continue
        current = len(links)
        links.append(set())
        pending = [root]
        volume = 0.
        while pending:
            f = pending.pop()
            if f.index in shell:
                continue
            shell[f.index] = current
            a, b, c = (vertex.co for vertex in f.verts)
            volume += a.dot(b.cross(c))
            pending.extend(e.link_faces[1] if e.link_faces[0] == f else e.link_faces[0] for e in f.edges)
        if volume <= 0:
            raise ValueError(f"{mesh.name} has an inverted shell at face {root.index}")

    tree = BVHTree.FromBMesh(bm)
    for i, j in tree.overlap(tree):
        if i >= j:
            continue
        if shell[i] != shell[j]:
            links[shell[i]].add(shell[j])
            links[shell[j]].add(shell[i])
        elif set(bm.faces[i].verts).isdisjoint(bm.faces[j].verts):
            raise ValueError(f"{mesh.name} self-intersection at faces {i}, {j}")
    bm.free()
    connected = {0}
    pending = [0]
    while pending:
        new_neighbors = links[pending.pop()] - connected
        pending.extend(new_neighbors)
        connected.update(new_neighbors)
    if len(connected) != len(links):
        raise ValueError(f"{mesh.name} loose parts {set(range(len(links))) - connected}")


def verify(path):
    raw = path.read_bytes()
    magic, version, size, length, kind = struct.unpack_from("<4sIII4s", raw)
    if (magic, version, size, kind) != (b'glTF', 2, len(raw), b'JSON'):
        raise ValueError("Bad GLB header " + path.name)
    doc = json.loads(raw[20:20+length])
    if any("uri" in item for item in doc["images"] + doc["buffers"]):
        raise ValueError("External resource in " + path.name)
    for mat in doc["materials"]:
        texture = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
        image = doc["images"][doc["textures"][texture]["source"]]
        view = doc["bufferViews"][image["bufferView"]]
        start = 28 + length + view.get("byteOffset", 0)
        if (raw[start:start+8] != b'\x89PNG\r\n\x1a\n'
                or struct.unpack_from(">II", raw, start+16) != (256, 256)):
            raise ValueError("Bad diffuse map in " + path.name)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path), merge_vertices=True)
    obj, = bpy.context.scene.objects
    mesh = obj.data
    count = len(mesh.loop_triangles)
    if not obj.matrix_world.is_identity or count > (1500 if path.stem.endswith("_hero") else 1100):
        raise ValueError(f"{path.name} bad transform or triangle count {count}")
    xyz = np.array([(v.co.x, v.co.z, -v.co.y) for v in mesh.vertices])
    low, high = xyz.min(axis=0), xyz.max(axis=0)
    lip = xyz[xyz[:, 1] == 0]
    if (low[1] != 0 or not 1.9 <= high[1] <= 2.4 or len(lip) < 20
            or not np.allclose(np.hypot(lip[:, 0], lip[:, 2]), .78, atol=1e-6)
            or not np.allclose(lip.min(axis=0) + lip.max(axis=0), 0, atol=1e-6)):
        raise ValueError(f"{path.name} incorrect fit {low} to {high}")
    for f in mesh.polygons:
        if any(f.normal.dot(mesh.corner_normals[i].vector) <= 0 for i in f.loop_indices):
            raise ValueError(f"{path.name} inverted shading normal at face {f.index}")
    inspect_shells(mesh)
    print(f"{path.name}  {count} triangles  {size} bytes  Y up {low.round(3)} to {high.round(3)}", flush=True)


def studio(models, path):
    """Two tiers of actual imports. Light the silver edges against a slate cyclorama."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 10
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.cycles.seed = 17
    scene.view_settings.view_transform = 'Khronos PBR Neutral'
    scene.world = bpy.data.worlds.new("Soft light")
    scene.world.color = (.254, .298, .397)
    scene.render.resolution_x, scene.render.resolution_y = 2496, 1248
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGB'
    scene.render.use_stamp = False
    for name, x, turn in [
        ("mordor_hero", 3.58, -.225), ("isengard_hero", -.14, -.247),
        ("angmar_hero", -3.86, -.408), ("mordor_troop", 4.68, -.296),
        ("isengard_troop", 1.71, -.173), ("goblins_troop", -1.54, -.073),
        ("angmar_troop", -5.01, -.451),
    ]:
        bpy.ops.import_scene.gltf(filepath=str(models[name]))
        hat, = bpy.context.selected_objects
        hat.location = (x, -3.68, 2.03) if name.endswith("_hero") else (x, 0, 0)
        hat.rotation_mode = 'XYZ'
        hat.rotation_euler.z = turn

    profile = [(10, 0), (-1.62, 0), (-1.93, 1.90)]
    for j in range(1, 9):
        a = j * pi / 16
        profile.append((-2.06 + .13 * cos(a), 1.90 + .13 * sin(a)))
    profile.append((-5.32, 2.03))
    for j in range(1, 17):
        a = j * pi / 32
        profile.append((-5.32 - 2 * sin(a), 4.03 - 2 * cos(a)))
    profile.append((-7.32, 15))
    sweep = bpy.data.meshes.new("Slate plinth")
    sweep.from_pydata([(x, y, z) for y, z in profile for x in (20, -20)], [],
                      [(i, i+1, i+3, i+2) for i in range(0, len(profile)*2-2, 2)], shade_flat=False)
    sweep.polygons[0].use_smooth = False
    scene.collection.objects.link(bpy.data.objects.new("Studio", sweep))
    slate = bpy.data.materials.new("Slate")
    paper = slate.node_tree.nodes['Principled BSDF']
    paper.inputs["Base Color"].default_value = (.018, .036, .066, 1)
    paper.inputs["Roughness"].default_value = .84
    sweep.materials.append(slate)

    def aim(data, xyz, target):
        obj = bpy.data.objects.new(data.name, data)
        scene.collection.objects.link(obj)
        obj.location = xyz
        obj.rotation_euler = (Vector(target) - obj.location).to_track_quat('-Z', 'Y').to_euler()
        return obj

    def light(name, xyz, target, size, energy, tint):
        lamp = bpy.data.lights.new(name, 'AREA')
        lamp.shape = 'RECTANGLE'
        lamp.size, lamp.size_y, lamp.energy, lamp.color = *size, energy, tint
        aim(lamp, xyz, target)

    light("Pearl", (3.6, 3.94, 8.65), (0, -1, 1), (7.5, 4.6), 1420, (1, .843, .72))
    light("Snow", (-5.8, 2.5, 6.36), (-1.5, -1, 2), (5, 4.2), 947, (.68, .845, 1))
    light("Edge", (0, -5.81, 7.6), (0, -1, 1.5), (12, 1.71), 1582, (.60, .76, 1))
    cam = bpy.data.cameras.new("Lineup")
    cam.type = 'ORTHO'
    cam.ortho_scale = 13.42
    scene.camera = aim(cam, (0, 15.2, 6.933), (0, -1.84, 2.136))
    path.parent.mkdir(parents=True, exist_ok=True)
    scene.render.filepath = str(path)
    bpy.ops.render.render(write_still=True)
    # Cycles includes render times and dates even with the visible stamp off.
    png = path.read_bytes()
    clean = bytearray(png[:8])
    pos = 8
    while pos < len(png):
        length, tag = struct.unpack_from(">I4s", png, pos)
        end = pos + 12 + length
        if tag not in (b'tEXt', b'zTXt', b'iTXt', b'eXIf'):
            clean.extend(png[pos:end])
        pos = end
    path.write_bytes(clean)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preview-dir", type=Path, help="Save evil_hats.png outside the project")
    args = parser.parse_args(sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else [])
    folder = Path(__file__).resolve().parents[1] / "assets" / "models"
    folder.mkdir(parents=True, exist_ok=True)
    models = {}
    for style in MODELS:
        path = folder / f"hat_{style}.glb"
        bpy.ops.wm.read_factory_settings(use_empty=True)
        sculpt(style).export(path)
        verify(path)
        models[style] = path
    if args.preview_dir:
        studio(models, args.preview_dir.resolve() / "evil_hats.png")


if __name__ == "__main__":
    main()
