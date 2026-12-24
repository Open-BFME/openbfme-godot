"""Make the six Good faction caps with Blender 5.3.1.

    blender --background --python-exit-code 1 --python tools/gen_faction_hats_good.py
    # Append -- --preview-dir DIRECTORY to photograph the exported set.

Author in Blender Z-up with the brow at +Y. The glTF exporter maps these to
+Y and -Z. All cloth, trim and hardware use only diffuse paint for detail so
the same UVs work in the W3D diffuse pass. No external images or fonts.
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


MODELS = Path(__file__).resolve().parents[1] / "assets" / "models"
UP = Vector((0, 0, 1))
V, U = (np.mgrid[:256, :256] + .5) / 256


def radial(a):
    return Vector((sin(a), cos(a), 0))


def mix(a, b, t):
    return a + (b - a) * np.clip(t, 0, 1)[..., None]


def rgb(code):
    return np.array(tuple(bytes.fromhex(code)), dtype=float) / 255


def ramp(t, *colors):
    shades = [rgb(c) for c in colors]
    out = shades[0]
    for i, color in enumerate(shades[1:]):
        out = mix(out, color, t * (len(shades) - 1) - i)
    return out


def ridge(x, width):
    return np.exp(-(x / width) ** 2)


def grain(seed):
    return np.random.default_rng(seed).standard_normal(U.shape)


def fleece(warm):
    """Layered scallops of shearling, with finer individual hairs across each lock."""
    noise = grain(42)
    x = U * 7 + .17 * np.sin(tau * (U * 3 + V * 2)) + .04 * np.sin(33 * V)
    y = V * 5 + .26 * np.sin(tau * (U * 2 - V)) + .05 * noise
    hair = .08 * np.sin(71 * x + 3 * np.sin(14 * y)) + .062 * noise
    pile = .52 + .09 * np.cos(tau * x) + hair
    for k in range(2):
        arc = (y + .5 * k + .31 * np.cos(tau * (x + .5 * k))) % 1
        pile += .16 * ridge(arc - .68, .15) - .21 * ridge(arc - .88, .09)
    pile += .088 * np.sin(tau * (U * 3 + .15 * np.sin(12 * V)))
    colors = ("a36034", "efbf7a", "fff1cd") if warm else ("ae8373", "f4e4d1", "fffdf7")
    return ramp(pile - .28 * ridge(V - .18, .09), *colors)


def metal(gold):
    """Broad reflected bands and fine chasing baked into the polished edges."""
    tones = ("9a4019", "d77b1a", "ffc440", "fff4ad") if gold else (
        "436196", "83afcc", "d3efed", "ffffff")
    s = V + .034 * np.sin(tau * U * 3)
    value = (.49 + .12 * np.sin(tau * U * 5) + .095 * np.sin(tau * U * 12)
             + .29 * np.sin(s * tau * 2) + .23 * ridge(s - .86, .05) + .023 * grain(8))
    return ramp(value, *tones)


def star(x, y, size):
    x, y = abs(x) / size, abs(y) / size
    return np.clip((1 - (x ** .55 + y ** .55)) * 11 + .44, 0, 1)


def strokes(*paths, width):
    """Distance to the nearest thread, measured in the coordinates of one repeat."""
    d = np.full_like(U, 2)
    for path in paths:
        for (x, y), (sx, sy) in zip(path, path[1:]):
            dx, dy = sx - x, sy - y
            t = np.clip(((U - x) * dx + (V - y) * dy) / (dx * dx + dy * dy), 0, 1)
            d = np.minimum(d, (U - x - dx * t) ** 2 + (V - y - dy * t) ** 2)
    return np.clip((width - np.sqrt(d)) * 240 + .5, 0, 1)


def white_tree():
    """A little silver winter orchard. Forked limbs mirror around the central bud."""
    branches = [
        [(.50, .72), (.49, .56), (.51, .43), (.49, .28), (.50, .21)],
        [(.49, .31), (.425, .235), (.33, .21), (.31, .23)],
        [(.50, .27), (.455, .20), (.397, .175)],
        [(.50, .43), (.414, .49), (.325, .475), (.243, .55), (.226, .63)],
        [(.325, .475), (.282, .45), (.214, .456), (.172, .50)],
        [(.423, .49), (.369, .54), (.365, .61), (.32, .65)],
        [(.50, .57), (.438, .625), (.416, .72)],
        [(.44, .625), (.395, .65), (.354, .729)],
        [(.50, .67), (.465, .718), (.475, .76)],
    ]
    branches.extend([[(1 - x, y) for x, y in path] for path in branches[1:]])
    tree = strokes(*branches, width=.0135)
    for x in (.13, .235, .337, .5, .663, .765, .87):
        z = .81 - 1.52 * (x - .50) ** 2
        tree += star((U - x) * 1.35, V - z, .071 if x == .5 else .052)
    tree += star(np.minimum(U, 1 - U) * 1.4, V - .5, .167)
    return tree


def knot():
    """Two strands cross alternately. Leave a narrow shadow below each bridge."""
    x = U * tau
    p, q = V - .5 - .224 * np.sin(x), V - .5 + .224 * np.sin(x)
    a = ridge(p, .063) * (1 - ridge(q, .115) * (np.cos(x) > 0))
    b = ridge(q, .063) * (1 - ridge(p, .115) * (np.cos(x) < 0))
    return np.maximum(a, b) * 1.9 + .52 * (ridge(abs(p) - .1, .013) + ridge(abs(q) - .1, .013))


def runes():
    # Alternating stepped axe heads and a diamond cut into the centre.
    rune = strokes([(.29, .5), (.50, .795), (.71, .5), (.5, .205), (.29, .5)],
                   [(.04, .70), (.19, .70), (.19, .55), (.425, .235)],
                   [(.96, .30), (.81, .30), (.81, .45), (.575, .765)],
                   [(.20, .23), (.12, .35), (0, .35)],
                   [(.80, .77), (.88, .65), (1, .65)], width=.034)
    return rune + np.clip((.115 - abs(U - .5) * 1.45 - abs(V - .5)) * 140, 0, 1)


def tracery():
    x = U - .5
    bow = .5 + .245 * np.cos(tau * x)
    filigree = ridge(V - bow, .021) + ridge(V - 1 + bow, .021)
    leaf = abs(V - .5) - .13 * np.cos(tau * x)
    filigree += ridge(leaf, .014) * (abs(x) > .10)
    filigree += star(x * 1.33, V - .5, .32) + star((.5 - abs(x)) * 1.33, V - .5, .196)
    return filigree + ridge(np.hypot(x * 1.47, V - .5) - .155, .014)


def ribbon(faction, hero):
    """A repeat of the embroidery between two corded selvedges."""
    gold = (hero and faction == "men") or faction == "dwarves"
    y = abs(V - .5)
    if faction == "men":
        motif = white_tree()
        ground = ("771337", "be2c36") if hero else ("11325a", "2e7191")
    elif faction == "elves":
        motif = tracery()
        ground = ("10405a", "117f85")
    else:
        motif = knot() if hero else runes()
        ground = ("682335", "b94e24")
    twill = .055 * np.sin(79 * tau * U + 34 * tau * V)
    base = ramp(.22 + .47 * np.sin(pi * V) + .038 * grain(11) + twill, *ground)
    edge = .5 - y
    cord = .81 + .19 * np.cos(tau * (U * 34 + 4 * y))
    motif = np.maximum(motif, ridge(edge - .121, .012) + cord * ridge(edge - .067, .037))
    raised = np.clip(motif, 0, 1)
    shadow = np.roll(raised, -4, axis=0)
    glint = .63 + .32 * (raised - shadow) + .13 * np.sin(tau * U * 3) + twill
    thread = ramp(glint, *(("a23b17", "ffad21", "fff9ac") if gold else
                          ("5985a6", "cbeffe", "ffffff")))
    return mix(base * (1 - .29 * shadow[..., None]), thread, raised)


def jersey():
    """Interlocked V stitches. The paired loops have opposite fibre directions."""
    x = (U * 17) % 1 - .5
    y = (V * 22 + .96 * abs(x) + .016 * grain(23)) % 1
    strand = ridge(y - .46, .33) * ridge(abs(x) - .25, .22)
    cable = .067 * np.sin(tau * (4 * y + 5 * abs(x)))
    return .52 * strand + .09 * ridge(y - .38, .13) + cable - .118


def cloth(faction, hero):
    """The vertical coordinate runs along the bend. Two repeats encircle the cap."""
    x = U + .025 * np.sin(V * 10 + tau * U) - .042 * np.sin(7 * V)
    roll = np.cos(tau * (3 * x + .51 * V)) + .54 * np.cos(tau * (5 * U - .57 * V))
    gather = np.cos(39 * V + 4 * np.sin(tau * U + V * 5))
    nap = grain(121)
    value = (.50 + .163 * roll + .072 * np.sin(tau * (U * 7 - V * 3))
             + .13 * gather * ridge(V - .31, .18) + .042 * nap
             - .26 * ridge(V - .18, .094) + .1 * ridge(V - .66, .2))
    palette = ("890f32", "c71733", "ff5346") if hero else ("940c2d", "dd1730", "ff5b48")
    if faction == "dwarves":
        knit = .86 * jersey()
        yarn = ramp(value + knit, "921330", "d82622", "ff7440")
        # Stranded chevrons travelling around the turn-up.
        chain = abs((U * 10) % 1 - .5)
        seam = V - .268 - chain * .105
        mask = ridge(seam, .013) + ridge(seam + .04, .008) + ridge(V - .352, .005)
        return mix(yarn, ramp(.51 + knit, "d06522", "ffbe37", "fff6a5"), mask * (.97 if hero else .68))

    if faction == "elves":
        # Brocade panels expand towards the bend and taper away at the bell.
        s = U * 2 + .18 * np.sin(6 * V) + V * .37
        arc = abs(s % 1 - .5)
        border = .114 + .068 * np.sin(2 * pi * V + .6)
        green = ("074254", "047363", "28c597") if hero else ("085055", "098668", "49dca9")
        pine = ramp(value + .08 * np.sin(11 * tau * x), *green)
        silk = mix(pine, ramp(value, *palette), .5 + (border - arc) * 150)
        edge = ridge(border - arc, .014) + .61 * ridge(border - arc + .042, .008)
        # Offset whole star rows to keep the four points aligned to the weave.
        col = (s * 3) % 1 - .5
        row = (V + np.floor(s * 3) * .074) % .222 - .111
        shimmer = star(col * .314, row, .045)
        if hero:
            shimmer += .49 * ridge(np.hypot(col * .253, row), .033)
            shimmer += star((arc - .28) * .91, V % .19 - .095, .034)
            edge += ridge(border - arc - .040, .009) * (.5 + .5 * np.cos(100 * pi * V))
        silver = ramp(value + .14, "6ea9cc", "c8fcff", "ffffff")
        return mix(silk, silver, edge + shimmer * (.99 if hero else .68))

    # Scalloped chain stitch at the base and tiny stars hanging from its cusps.
    pleat = (x * 3 - .27 * V + .15 * np.sin(8 * V)) % 1
    tuck = ridge(pleat - .38, .059) * ridge(V - .47, .33)
    sheen = ridge(pleat - .49, .091) * ridge(V - .53, .35)
    red = ramp(value - .31 * tuck + .16 * sheen, *palette)
    arc = .26 + .021 * np.cos(tau * U * 5)
    seam = ridge(V - arc, .006) + .7 * ridge(V - arc - .019, .004)
    stars = star(((U * 5) % 1 - .5) * .19, V - .306, .036)
    if hero:
        satin = ramp(.59 + .16 * roll + .05 * nap, "cf561e", "ffbc30", "fffabd")
        stars += star(((U * 6) % 1 - .5) * .188, (V + .054 * (-1) ** np.floor(6 * U)) % .24 - .135,
                      .024) * (V > .37) * (V < .83)
        return mix(red, satin, seam + stars)
    return mix(red, rgb("ffbe91"), .31 * (stars + seam))


class Tailor:
    def __init__(self):
        self.points = []
        self.faces = []
        self.slots = []
        self.uv = []
        self.materials = []
        self.faceted = set()

    def dye(self, name, paint, rough=.72, metallic=0):
        img = bpy.data.images.new(name, 256, 256, alpha=False)
        rgba = np.ones((256, 256, 4), dtype=np.float32)
        rgba[:, :, :3] = np.clip(paint, 0, 1)
        img.colorspace_settings.name = 'sRGB'
        img.pixels.foreach_set(rgba.ravel())
        img.update()
        img.pack()
        mat = bpy.data.materials.new(name)
        mat.use_backface_culling = True
        nt = mat.node_tree
        bsdf = nt.nodes['Principled BSDF']
        bsdf.inputs['Roughness'].default_value = rough
        bsdf.inputs['Metallic'].default_value = metallic
        tex = nt.nodes.new('ShaderNodeTexImage')
        tex.image = img
        nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
        self.materials.append(mat)
        return len(self.materials) - 1

    def point(self, p):
        self.points.append(Vector(p))
        return len(self.points) - 1

    def face(self, mat, indices, uvs):
        self.faces.append(indices)
        self.slots.append(mat)
        self.uv.extend(uvs)

    def loft(self, mat, sides, sections, repeats=1, *, caps=None, offset=0):
        """Join sampled hoops, wrapping back to the first hoop for open-centred rolls."""
        rows = [(v, [self.point(sample(i * tau / sides)) for i in range(sides)])
                for v, sample in sections]
        if caps is None:
            rows.append(rows[0])
        for (v, lo), (w, hi) in zip(rows, rows[1:]):
            for i in range(sides):
                j = (i + 1) % sides
                u, t = offset + i * repeats / sides, offset + (i + 1) * repeats / sides
                self.face(mat, (lo[i], lo[j], hi[j], hi[i]), ((u, v), (t, v), (t, w), (u, w)))
        if caps is not None:
            for (v, ring), (pole, w) in zip((rows[0], rows[-1]), caps):
                centre = self.point(pole)
                for i in range(sides):
                    u = offset + i * repeats / sides
                    t = u + repeats / sides
                    self.face(mat, (ring[i], ring[(i + 1) % sides], centre),
                              ((u, v), (t, v), ((u + t) * .5, w)))

    def turn(self, mat, origin, sides, profile, *, flutes=0):
        rings = []
        for j, (radius, height) in enumerate(profile):
            def spun(a, r=radius, z=height):
                wave = cos(flutes * a) if flutes else 0
                return origin + radial(a) * (r * (1 + .12 * wave)) + UP * (z + r * .084 * wave)
            rings.append(((j + 1) / (len(profile) + 1), spun))
        self.loft(mat, sides, rings, caps=[
            (origin + UP * (profile[0][1] - .015), 0),
            (origin + UP * (profile[-1][1] + .015), 1)])

    def relief(self, mat, anchor, normal, outline, rise, back, *, tilt=0, curve=0, bevel=0):
        """A closed, chased ornament with a raised front and recessed back."""
        along = normal.cross(UP)
        right = along * cos(tilt) + UP * sin(tilt)
        high = UP * cos(tilt) - along * sin(tilt)
        width = max(abs(x) for x, y in outline)
        height = max(abs(y) for x, y in outline)
        # Isolate a single reflection for the facets of the chased metalwork.
        polished = self.materials[mat].name in ("Sterling", "Gilt")
        center, extent = ((.245, .56), (.038, .119)) if polished else ((.5, .5), (.47, .47))

        def rim(scale, lift):
            loop = []
            for x, y in outline:
                p = scale * (x * right + y * high)
                offset = lift - curve * p.dot(along) ** 2
                uv = (center[0] + extent[0] * scale * x / width,
                      center[1] + extent[1] * scale * y / height)
                loop.append((self.point(anchor + p + normal * offset), uv))
            return loop

        base = rim(1, 0)
        inner = rim(1 - bevel, rise * .65) if bevel else base
        for loop, lift in [(base, -back), (inner, rise)]:
            peak = self.point(anchor + normal * lift)
            for i, (p, a) in enumerate(loop):
                q, b = loop[i - 1]
                self.face(mat, (p, q, peak), (a, b, center))
        if bevel:
            for i, (p, a) in enumerate(base):
                q, b = base[i - 1]
                r, c = inner[i - 1]
                s, d = inner[i]
                self.face(mat, (p, q, r, s), (a, b, c, d))

    def export(self, path):
        mesh = bpy.data.meshes.new(path.stem)
        mesh.from_pydata(self.points, [], self.faces, shade_flat=False)
        for material in self.materials:
            mesh.materials.append(material)
        for poly, slot in zip(mesh.polygons, self.slots):
            poly.material_index = slot
            poly.use_smooth = slot not in self.faceted
        layer = mesh.uv_layers.new()
        layer.uv.foreach_set("vector", np.asarray(self.uv, dtype=np.float32).ravel())
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bmesh.ops.triangulate(bm, faces=list(bm.faces), quad_method='BEAUTY')
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        bm.normal_update()
        for edge in bm.edges:
            edge.smooth = edge.calc_face_angle() < 1.28
        bm.to_mesh(mesh)
        bm.free()
        if mesh.validate():
            raise ValueError(f"{path.name}: invalid topology")
        obj = bpy.data.objects.new(path.stem, mesh)
        bpy.context.collection.objects.link(obj)
        bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', export_yup=True,
                                  export_apply=True, export_normals=True, export_texcoords=True,
                                  export_animations=False, export_skins=False, export_morph=False,
                                  export_extras=False, check_existing=False)


# Pairs of far and near outlines in the vertical bend plane, plus the depth
# normal to it. The inner outline gathers underneath the sweep of the tail.
MEN = [
    (-.88, .26, .88, .26, .88),
    (-.91, .58, .91, .58, .91),
    (-.85, .70, .85, .70, .84),
    (-.81, .77, .81, .78, .83),
    (-.77, .93, .79, .87, .77),
    (-.68, 1.02, .68, .99, .69),
    (-.62, 1.33, .65, 1.20, .64),
    (-.44, 1.65, .61, 1.36, .53),
    (-.19, 1.92, .65, 1.49, .43),
    (.15, 2.06, .74, 1.56, .36),
    (.60, 2.07, .88, 1.56, .30),
    (1.02, 1.90, .99, 1.47, .226),
    (1.30, 1.59, 1.12, 1.31, .158),
    (1.42, 1.27, 1.23, 1.21, .094),
]

ELVES = [
    (-.83, .205, .83, .205, .83),
    (-.88, .46, .88, .46, .88),
    (-.813, .69, .793, .65, .79),
    (-.71, .91, .68, .83, .735),
    (-.605, 1.12, .637, 1.025, .656),
    (-.54, 1.22, .63, 1.144, .59),
    (-.35, 1.53, .68, 1.37, .516),
    (-.109, 1.84, .785, 1.53, .425),
    (.235, 2.022, .942, 1.658, .336),
    (.613, 2.121, 1.092, 1.694, .277),
    (1.009, 2.115, 1.231, 1.69, .218),
    (1.38, 1.985, 1.39, 1.633, .179),
    (1.595, 1.799, 1.513, 1.535, .129),
    (1.696, 1.555, 1.564, 1.475, .077),
]

DWARVES = [
    (-.95, .29, .95, .29, .95),
    (-1.018, .51, 1.018, .51, 1.018),
    (-.998, .767, .998, .767, .998),
    (-.94, .891, .931, .864, .921),
    (-.92, .955, .855, .94, .88),
    (-.91, 1.105, .827, 1.09, .876),
    (-.78, 1.34, .79, 1.218, .764),
    (-.627, 1.563, .808, 1.326, .665),
    (-.32, 1.819, .854, 1.41, .568),
    (.132, 1.96, .94, 1.461, .45),
    (.617, 1.972, 1.016, 1.45, .349),
    (1.051, 1.879, 1.109, 1.379, .286),
    (1.414, 1.663, 1.223, 1.244, .208),
    (1.58, 1.304, 1.35, 1.186, .134),
]


def drape(hat, mat, faction, hero):
    shape, angle = {"men": (MEN, 1.22), "elves": (ELVES, .917),
                    "dwarves": (DWARVES, 1.09)}[faction]
    axis = radial(angle - .087 * hero)
    side = UP.cross(axis)
    last = len(shape) - 1
    rows = []
    for i, (x, z, u, h, w) in enumerate(shape):
        t = i / last
        centre = .5 * (axis * (x + u) + UP * (z + h))
        radius = .5 * (axis * (u - x) + UP * (h - z))

        def hoop(a, c=centre, r=radius, depth=w, j=i, v=t):
            wave = a - .27 * sin(v * 6) + .14 * sin(2 * a + 6 * v)
            fluting = (.056 * cos(wave * 6 + v * pi) + .033 * cos(4 * a - 6 * v)
                       + .023 * sin(3 * wave + v * 7))
            pinch = cos(2.25 * j + 2 * sin(a + .3) + cos(2 * a))
            strength = min(1, max(0, (j - 1) * .5))
            if faction == "dwarves":
                strength *= min(1, max(0, j - 2))
            if faction == "elves":
                strength *= .64
            crease = (.065 * pinch * max(0, 1 - abs(j - 4) / 3) + fluting) * strength
            p = c + (cos(a) * r + sin(a) * depth * side) * (1 + crease)
            p.z += strength * .047 * sin(2 * a - v * 6) * sin(pi * v)
            if hero:
                p += UP * .079 * (p.z - .25)
            return p

        rows.append((.03 + .949 * t, hoop))
    if hero:
        centre += UP * .079 * (centre.z - .25)
    hat.loft(mat, 16, rows, 2, caps=[(.61 * UP, .01), (centre - .066 * UP, .998)])
    return centre


def brim(hat, fur, trim, faction, hero):
    roll = [(.780, 0), (.975, .036), (1.049, .130), (1.050, .305),
            (.896, .425), (.780, .365)]

    if faction == "elves":
        roll = [(.780, 0), (.931, .032), (.99, .11), (.972, .186),
                (.846, .349), (.78, .27)]
        band = [(.84, .246), (.991, .293), (.873, .597), (.77, .535)]
        repeats = 12
    elif faction == "dwarves":
        roll = [(.780, 0), (1.025, .06), (1.156, .19), (1.155, .346),
                (1.016, .541), (.78, .481)]
        band = [(.969, .404), (1.192, .443), (1.065, .808), (.93, .778)]
        repeats = 10
    else:
        band = [(.846, .362), (1.014, .388), (.912, .70), (.80, .656)]
        repeats = 8

    def tuft(a, r, h):
        m = min(1, (r - .78) * 5)
        lock = (.67 * cos(11 * a + h * 3) + .33 * cos(7 * a - h * 5))
        d = m * (.05 * lock + .017 * sin(5 * a + 8 * h))
        d *= min(1, (roll[4][1] - h) * 9)
        if faction == "elves":
            d *= .49
        return (r + d) * radial(a) + UP * (h + d * (h - .165) * 2.35)

    def edging(a, r, z):
        if faction == "elves":
            r -= .033 * abs(sin(a))
            z += .069 * abs(sin(a)) - .052 * cos(a)
        return r * radial(a) + z * UP

    hat.loft(fur, 24 if faction == "elves" else 28,
             [(v, lambda a, r=r, h=h: tuft(a, r, h))
              for v, (r, h) in zip((.04, .22, .36, .67, .87, .96), roll)], 6)
    hat.loft(trim, 24 if hero or faction == "elves" else 20,
             [(v, lambda a, r=r, z=z: edging(a, r, z))
              for v, (r, z) in zip((.046, .028, .949, .927), band)], repeats, offset=.5)


def pom(hat, fur, trim, tip, hero):
    hat.turn(trim, tip, 8, [(.195, -.145), (.12, -.044), (.155, .057)], flutes=4)
    center = tip - (.402 if hero else .371) * UP
    rows = []
    for j in range(1, 6):
        t = j / 6
        def puff(a, t=t):
            theta = pi * t
            wave = .069 * cos(5 * a + 8 * t) + .041 * sin(4 * a - 14 * t) + .028 * cos(3 * a)
            direction = sin(theta) * radial(a + .39 * t) - cos(theta) * UP
            return center + direction * ((.355 if hero else .32) * (1 + wave))
        rows.append((t, puff))
    hat.loft(fur, 10, rows, 2, caps=[(center - .326 * UP, 0), (center + .311 * UP, 1)])


def jewel(hat, icy=False):
    colors = ("23b6dd", "81f2ff", "efffff") if icy else ("a40e3b", "fc1630", "ff9684")
    cut = V * .77 + .19 * np.sin(tau * U * 4 - V * 3) + .31 * ridge(V - .73, .088)
    paint = ramp(cut, *colors)
    paint = mix(paint, rgb("fffcee"), .84 * ridge(np.hypot(U - .34, V - .74), .081))
    return hat.dye("Glacier" if icy else "Ruby", paint, .19, .19)


def men_crown(hat, gold):
    stone = jewel(hat)
    # Each lily overlaps the next at the band. Alternate high and low tips.
    for j in range(8):
        normal = radial(j * tau / 8)
        top = .407 if j == 0 else (.31 if j % 2 == 0 else .228)
        lily = [(-.366, -.063), (-.36, .019), (-.16, .053), (-.155, .166),
                (-.085, .117), (0, top), (.085, .117), (.155, .166),
                (.16, .053), (.36, .019), (.366, -.063)]
        hat.relief(gold, .94 * normal + .673 * UP, normal, lily, .065, .095, curve=.56)
        if j == 0:
            gem = [(0, .118), (.066, 0), (0, -.072), (-.066, 0)]
            hat.relief(stone, .988 * normal + .74 * UP, normal, gem, .05, .053, bevel=.32)

    # Toothed holly leaves, with the central vein and secondary veins painted in.
    line = abs(U - .5)
    veins = ridge(line, .026) + ridge((V * 4 - 1.96 * line) % 1 - .5, .061)
    green = ramp(.51 + .24 * V + .09 * np.sin(13 * U) + .04 * grain(2),
                 "03452f", "04844c", "4dc95a")
    leaf = hat.dye("Holly", mix(green, rgb("c2df65"), .72 * veins), .38)
    normal = radial(-.78)
    pin = .966 * normal + UP * .628
    half = [(.104, .163), (.068, .038), (.118, -.05), (.067, -.107)]
    blade = [(0, .269), *half, (0, -.228), *((-x, y) for x, y in reversed(half))]
    for tilt in (.27, 1.38, -1.18):
        stem = UP * cos(tilt) - normal.cross(UP) * sin(tilt)
        hat.relief(leaf, pin + .192 * stem + .037 * normal, normal, blade,
                   .058, .045, tilt=tilt, curve=.55)
    for side, z in [(-.079, -.028), (.088, -.04), (.004, .102)]:
        p = pin + side * normal.cross(UP) + z * UP + .107 * normal
        hat.turn(stone, p, 6, [(.072, -.049), (.095, 0), (.068, .061)])


def bell(hat, silver, tip, crystal):
    if crystal is None:
        hat.turn(silver, tip, 10, [(.174, -.441), (.208, -.417), (.211, -.383),
                                   (.157, -.344), (.137, -.219), (.076, -.132), (.089, .027)])
        hat.turn(silver, tip, 7, [(.066, -.523), (.065, -.438)])
    else:
        hat.turn(silver, tip, 10, [(.233, -.249), (.162, -.12), (.109, -.102),
                                   (.086, -.035), (.11, .049)], flutes=5)
        hat.turn(crystal, tip, 10, [(.038, -.603), (.194, -.393), (.235, -.306),
                                    (.196, -.216), (.109, -.143)], flutes=5)


def diadem(hat, silver, crystal):
    # Pairs of swept leaves fan out from the morning star.
    leaf = [(0, -.225), (-.068, -.136), (-.091, -.044), (-.069, .11),
            (0, .314), (.038, .107), (.079, .009), (.072, -.101)]
    for sign in (-1, 1):
        for i, angle in enumerate((.25, .50, .78, 1.074, 1.38, 1.691)):
            normal = radial(sign * angle)
            pin = .918 * normal + (.525 + .065 * sin(angle) + .017 * i) * UP
            hat.relief(silver, pin, normal, leaf, .078, .155, tilt=-sign * (1.01 - .085 * i),
                       curve=.57)
    points = []
    for i in range(16):
        a = i * pi / 8
        r = .137 if i % 2 else (.323 if i % 4 else .449)
        points.append((.85 * r * sin(a), r * cos(a) * (1 if cos(a) > 0 else .71)))
    normal = radial(0)
    pin = 1.021 * normal + .711 * UP
    hat.relief(silver, pin, normal, points, .086, .277, bevel=.24)
    hat.relief(crystal, pin + .081 * normal, normal, [(0, .19), (.104, 0), (0, -.147), (-.104, 0)],
               .085, .083, bevel=.4)


def tassel(hat, gold, tip):
    threads = .17 * np.sin(tau * 19 * U + 2 * np.sin(V * 7)) + .053 * grain(45)
    strands = ramp(.439 + .282 * V + threads, "a03d13", "ff9e18", "fff38b")
    tassel_mat = hat.dye("Gold cord", strands, .51, .2)
    hat.turn(gold, tip, 10, [(.184, -.232), (.178, -.16), (.11, -.106), (.158, .035)])
    hat.turn(tassel_mat, tip, 16, [(.178, -.733), (.255, -.719), (.219, -.539),
                                   (.142, -.273), (.158, -.195)], flutes=8)


def brow_plate(hat, gold):
    red = jewel(hat)
    hat.faceted.add(red)
    wing = [(-.194, .114), (.18, .146), (.171, .04), (.109, -.022),
            (.109, -.092), (.023, -.161), (-.194, -.111)]
    for sign in (-1, 1):
        normal = radial(sign * .387)
        plate = 1.163 * normal + .633 * UP
        hat.relief(gold, plate, normal, [(sign * x, y) for x, y in wing],
                   .066, .105, curve=.46, bevel=.17)
        for angle in (.657, 1.038, 1.335, 1.81, 2.256, 2.79):
            normal = radial(sign * angle)
            stud = [(0, .076), (.071, 0), (0, -.076), (-.071, 0)]
            hat.relief(gold, 1.148 * normal + .618 * UP, normal, stud, .06, .069)

    plate = [(0, .425), (.269, .197), (.258, .097), (.31, .046), (.31, -.046),
             (.214, -.11), (.214, -.183), (0, -.322)]
    plate.extend([(-x, y) for x, y in reversed(plate[1:-1])])
    normal = radial(0)
    base = 1.185 * normal + .646 * UP
    hat.relief(gold, base, normal, plate, .131, .171, bevel=.185)
    border = [(0, .266), (.183, .064), (.183, -.064), (0, -.193), (-.183, -.064), (-.183, .064)]
    hat.relief(gold, base + .117 * normal, normal, border, .082, .093, bevel=.18)
    stone = [(0, .182), (.123, .04), (.11, -.056), (0, -.127), (-.11, -.056), (-.123, .04)]
    hat.relief(red, base + .194 * normal, normal, stone, .086, .073, bevel=.33)


def build(faction, hero):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    hat = Tailor()
    fabric = hat.dye("Cloth", cloth(faction, hero))
    fleece_mat = hat.dye("Shearling", fleece(faction == "dwarves"), .94)
    trim = hat.dye("Embroidery", ribbon(faction, hero), .41, .21)
    gold = faction == "dwarves" or (faction == "men" and hero)
    alloy = hat.dye("Gilt" if gold else "Sterling", metal(gold), .28, .48)
    if hero:
        hat.faceted.add(alloy)
    tip = drape(hat, fabric, faction, hero)
    brim(hat, fleece_mat, trim, faction, hero)
    if faction == "elves":
        crystal = jewel(hat, True) if hero else None
        if hero:
            hat.faceted.add(crystal)
            diadem(hat, alloy, crystal)
        bell(hat, alloy, tip, crystal)
    elif hero and faction == "dwarves":
        brow_plate(hat, alloy)
        tassel(hat, alloy, tip)
    else:
        pom(hat, fleece_mat, alloy, tip, hero)
        if hero:
            men_crown(hat, alloy)
    path = MODELS / f"hat_{faction}_{'hero' if hero else 'troop'}.glb"
    hat.export(path)
    return path


def check(path):
    """Reimport the actual GLB and check each closed component after welding UV seams."""
    raw = path.read_bytes()
    size, = struct.unpack_from("<I", raw, 12)
    doc = json.loads(raw[20:20 + size])
    if any(token in raw for token in (b"file://", b"/" + b"home/", b"/" + b"Users/")):
        raise ValueError(f"Private path in {path.name}")
    if any("uri" in r for r in doc["buffers"] + doc["images"]):
        raise ValueError(f"External resource in {path.name}")
    for material in doc["materials"]:
        texture = material["pbrMetallicRoughness"]["baseColorTexture"]["index"]
        image = doc["images"][doc["textures"][texture]["source"]]
        view = doc["bufferViews"][image["bufferView"]]
        start = 28 + size + view.get("byteOffset", 0)
        if raw[start:start+8] != b"\x89PNG\r\n\x1a\n" or struct.unpack_from(">II", raw, start+16) != (256, 256):
            raise ValueError(f"Invalid diffuse map in {path.name}")

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path), merge_vertices=True)
    obj, = bpy.context.scene.objects
    mesh = obj.data
    count = len(mesh.loop_triangles)
    if not obj.matrix_world.is_identity or count > (1500 if "hero" in path.stem else 1100):
        raise ValueError(f"{path.name}: transform or triangle budget ({count})")
    points = np.array([v.co[:] for v in mesh.vertices])
    z = points[:, 2]
    lip = points[z == 0, :2]
    if z.min() != 0 or not 1.9 <= z.max() <= 2.3 or len(lip) < 20:
        raise ValueError(f"{path.name}: invalid cuff or height {z.min()} to {z.max()}")
    if np.max(abs(np.linalg.norm(lip, axis=1) - .78)) > 1e-6 or np.linalg.norm(lip.mean(axis=0)) > 1e-6:
        raise ValueError(f"{path.name}: off-centre opening")
    for face in mesh.polygons:
        if any(face.normal.dot(mesh.corner_normals[j].vector) <= 0 for j in face.loop_indices):
            raise ValueError(f"{path.name}: inverted shading normal on face {face.index}")

    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
    if len(bm.faces) != count or any(not e.is_contiguous for e in bm.edges):
        raise ValueError(f"{path.name}: open or inconsistent edges")
    bm.faces.index_update()
    bm.faces.ensure_lookup_table()
    component = {}
    for face in bm.faces:
        if face.index in component:
            continue
        volume = 0
        stack = [face]
        while stack:
            f = stack.pop()
            if f.index in component:
                continue
            component[f.index] = face.index
            p, q, r = (v.co for v in f.verts)
            volume += p.dot(q.cross(r))
            stack.extend(g for e in f.edges for g in e.link_faces if g.index not in component)
        if volume <= 0:
            raise ValueError(f"{path.name}: inside-out shell at face {face.index}")

    # Components may overlap at attachment seams. The body must reach every accessory.
    shells = set(component.values())
    joins = {s: set() for s in shells}
    tree = BVHTree.FromBMesh(bm)
    for i, j in tree.overlap(tree):
        if i >= j:
            continue
        a, b = component[i], component[j]
        if a == b and set(bm.faces[i].verts).isdisjoint(bm.faces[j].verts):
            raise ValueError(f"{path.name}: self-intersection at {i}/{j}")
        joins[a].add(b)
        joins[b].add(a)
    connected = {component[0]}
    while True:
        step = set().union(*(joins[s] for s in connected)) - connected
        if not step:
            break
        connected.update(step)
    if connected != shells:
        raise ValueError(f"{path.name}: floating parts at {shells - connected}")
    bm.free()
    print(f"{path.name}  {count} tris  {len(shells)} closed shells  {z.max():.3f} tall", flush=True)


def studio(paths, folder, percentage=100):
    """Photograph the imported meshes on two tiers in a midnight-blue light box."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 16
    scene.cycles.seed = 25
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.view_settings.view_transform = 'Khronos PBR Neutral'
    scene.world = bpy.data.worlds.new("Sky")
    scene.world.color = (.32, .39, .52)
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGB'
    scene.render.resolution_x = 2160
    scene.render.resolution_y = 1380
    scene.render.resolution_percentage = percentage
    for name in dir(scene.render):
        if name.startswith('use_stamp_'):
            setattr(scene.render, name, False)

    for i, path in enumerate(paths):
        bpy.ops.import_scene.gltf(filepath=str(path))
        obj, = bpy.context.selected_objects
        obj.location = ((1 - i % 3) * 3.24 - .27, -1.72 if i < 3 else 1.72, 2.16 if i < 3 else 0)
        obj.rotation_mode = 'XYZ'
        obj.rotation_euler.z = -.32 if "elves" in path.stem else -.19

    # Rounded front of the riser and a continuous sweep into the background.
    profile = [(8, 0), (0, 0), (0, 2.07), (-.01, 2.121), (-.046, 2.151), (-.09, 2.16)]
    for i in range(17):
        a = pi * i / 32
        profile.append((-3.2 - 1.9 * sin(a), 4.06 - 1.9 * cos(a)))
    profile.append((-5.1, 10))
    set_mesh = bpy.data.meshes.new("Riser")
    set_mesh.from_pydata([(x, y, z) for y, z in profile for x in (-20, 20)], [],
                         [(i, i + 2, i + 3, i + 1) for i in range(0, len(profile) * 2 - 2, 2)])
    for poly in set_mesh.polygons[2:]:
        poly.use_smooth = True
    scene.collection.objects.link(bpy.data.objects.new("Riser", set_mesh))
    paper = bpy.data.materials.new("Ink blue")
    shader = paper.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = (.022, .055, .104, 1)
    shader.inputs["Roughness"].default_value = .81
    set_mesh.materials.append(paper)

    def place(data, position, target):
        obj = bpy.data.objects.new(data.name, data)
        scene.collection.objects.link(obj)
        obj.location = position
        obj.rotation_euler = (Vector(target) - obj.location).to_track_quat('-Z', 'Y').to_euler()
        return obj

    def softbox(name, xyz, energy, size, color):
        lamp = bpy.data.lights.new(name, 'AREA')
        lamp.energy, lamp.size, lamp.color = energy, size, color
        lamp.shape = 'DISK'
        place(lamp, xyz, (0, 0, 1.7))

    softbox("Soft gold", (4.4, 4.8, 8.3), 1030, 5.7, (1, .83, .68))
    softbox("Winter", (-5, 5.1, 5.8), 720, 4.4, (.7, .87, 1))
    softbox("Rim", (0, -3.55, 7.7), 940, 4, (.62, .83, 1))
    softbox("Bounce", (0, 6, 1.4), 238, 5.3, (.8, .91, 1))
    camera = bpy.data.cameras.new("Lineup")
    camera.type = 'ORTHO'
    camera.ortho_scale = 9.92
    scene.camera = place(camera, (0, 15, 6.1), (0, 0, 2.04))
    folder.mkdir(parents=True, exist_ok=True)
    output = folder / "good_hats.png"
    scene.render.filepath = str(output)
    bpy.ops.render.render(write_still=True)

    # Cycles stores wall-clock timings even with render stamps disabled.
    # Preserve Blender's encoded pixels and colour profile verbatim.
    png = output.read_bytes()
    stable = bytearray(png[:8])
    pos = 8
    while pos < len(png):
        size, kind = struct.unpack_from(">I4s", png, pos)
        if kind not in (b"tEXt", b"eXIf"):
            stable.extend(png[pos:pos + size + 12])
        pos += size + 12
    output.write_bytes(stable)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preview-dir", type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    MODELS.mkdir(parents=True, exist_ok=True)
    paths = []
    for hero in (False, True):
        for faction in ("men", "elves", "dwarves"):
            path = build(faction, hero)
            check(path)
            paths.append(path)
    if args.preview_dir:
        studio(paths, args.preview_dir.resolve())


if __name__ == "__main__":
    main()
