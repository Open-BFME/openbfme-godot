"""Build the two original Christmas mounts in Blender 5.3.

blender --background --factory-startup --python-exit-code 1 --python gen_mounts.py \
    -- --out-dir ../assets/models [--preview-dir <outside the project>]

All measurements and control points are in the exported Y-up frame, nose toward -Z.
The two team animals use the same anatomical landmarks with fewer cross sections.
"""

import argparse
import json
import struct
import sys
from functools import lru_cache
from math import cos, isclose, pi, sin, tau
from pathlib import Path

import bmesh
import bpy
from mathutils import Vector as V
from mathutils.bvhtree import BVHTree


X, Y, Z = V((1, 0, 0)), V((0, 1, 0)), V((0, 0, 1))
SIDES = (-1, 1)
RUBY, LAMP, WARM, AMBER = "RudolphGlow", "LanternGlow", "FairyLight_Warm", "FairyLight_Gold"
FUR, HORN, HIDE, EYE = "WinterCoat", "AntlerIvory", "SaddleLeather", "Obsidian"
GOLD, BRASS, STEEL = "BurnishedGold", "BellBrass", "ForgedSteel"
CLOTH, WOOD, PINE = "Velvet", "Ironwood", "FrostedPine"

# sRGB, metallic, roughness and emission strength. White bases use painted vertex colors.
MATERIALS = {
    RUBY:  ("FF2E2E", 0, .18, 2.6),
    LAMP:  ("FFC65C", 0, .20, 4.0),
    WARM:  ("FFE4A0", 0, .20, 3.2),
    AMBER: ("FFB82E", 0, .20, 3.2),
    FUR:   ("FFFFFF", 0, .82, 0),
    HORN:  ("FFFFFF", 0, .54, 0),
    HIDE:  ("FFFFFF", 0, .51, 0),
    EYE:   ("FFFFFF", .09, .18, 0),
    CLOTH: ("FFFFFF", 0, .68, 0),
    BRASS: ("E5B83B", .90, .22, 0),
    GOLD:  ("DDA832", .78, .30, 0),
    STEEL: ("363B42", .85, .35, 0),
    WOOD:  ("8C101C", .13, .33, 0),
    PINE:  ("FFFFFF", 0, .75, 0),
}


@lru_cache(None)
def rgb(code):
    def channel(i):
        c = int(code[i:i + 2], 16) / 255
        return c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4

    return (channel(0), channel(2), channel(4), 1)


def paint(mat, color):
    return mat, rgb(color) if isinstance(color, str) else (color, color, color, 1)


def bands(mat, *shades):
    colors = [paint(mat, c)[1] for c in shades]
    return mat, lambda i, j: colors[i]


def pbr(name):
    code, metal, rough, strength = MATERIALS[name]
    mat = bpy.data.materials.new(name)
    mat.use_backface_culling = True
    inputs = mat.node_tree.nodes["Principled BSDF"].inputs
    inputs["Base Color"].default_value = rgb(code)
    inputs["Metallic"].default_value = metal
    inputs["Roughness"].default_value = rough
    if strength:
        inputs["Emission Color"].default_value = rgb(code)
        inputs["Emission Strength"].default_value = strength
    return mat


def blender(p):
    return V((p[0], -p[2], p[1]))


def ellipse(p, u, v, n, angle=0):
    return [V(p) + u * cos(a) + v * sin(a) for a in (angle + tau * i / n for i in range(n))]


def rect(p, u, v):
    return [V(p) + u * a + v * b for a, b in ((1, 1), (-1, 1), (-1, -1), (1, -1))]


class Model:
    """One mesh per asset, with smooth organic surfaces and flat metalworking."""

    def __init__(self):
        self.points = []
        self.faces = []
        self.coats = []
        self.transform = V

    def loft(self, rows, coat, smooth=False):
        # Each row is a closed contour or a single pole. Give each shell
        # consistent winding even when reflected on the other flank.
        rows = list(rows)
        start = len(self.faces)
        rings = []
        indices = {}
        for i, row in enumerate(rows):
            ring = []
            for j, p in enumerate(row):
                k = len(self.points)
                self.points.append(self.transform(p))
                ring.append(k)
                indices[k] = i, j
            rings.append(ring)

        def face(ids, i, j, soft):
            surface = coat(i, j) if callable(coat) else coat
            mat, color = paint(surface, 1) if isinstance(surface, str) else surface
            self.faces.append(ids)
            self.coats.append((mat, {k: color(*indices[k]) if callable(color) else color
                                      for k in ids}, soft))

        if len(rings[0]) > 1:
            face(rings[0][::-1], 0, 0, False)
        if len(rings[-1]) > 1:
            face(rings[-1][:], len(rings) - 2, 0, False)
        for i, (a, b) in enumerate(zip(rings, rings[1:])):
            n = max(len(a), len(b))
            for j in range(n):
                k = (j + 1) % n
                face(([a[j], a[k]] if len(a) > 1 else a[:]) +
                     ([b[k], b[j]] if len(b) > 1 else b[:]), i, j, smooth)

        volume = 0.0
        origin = self.points[rings[0][0]]
        for f in self.faces[start:]:
            a, *rest = (self.points[i] - origin for i in f)
            volume += sum(a.dot(b.cross(c)) for b, c in zip(rest, rest[1:]))
        if abs(volume) < 1e-12:
            raise ValueError(f"Flat shell at {origin}")
        if volume < 0:
            for f in self.faces[start:]:
                f.reverse()

    def tube(self, path, widths, coat, n=5, axis=X, smooth=True):
        points = list(map(V, path))
        rings = []
        u = axis
        for i, p in enumerate(points):
            tangent = (points[min(i + 1, len(points) - 1)] - points[max(i - 1, 0)]).normalized()
            v = tangent.cross(u).normalized()
            u = v.cross(tangent)
            width = widths[i] if isinstance(widths, list) else widths
            if isinstance(width, tuple):
                rings.append(rect(p, u * width[0], v * width[1]))
            elif width:
                rings.append(ellipse(p, u * width, v * width, n))
            else:
                rings.append([p])
        self.loft(rings, coat, smooth)

    def jewel(self, p, radii, coat, n=6, cuts=2, smooth=True):
        w, h, d = radii
        rows = [[V(p) - Y * h]]
        for i in range(1, cuts + 1):
            a = pi * i / (cuts + 1)
            rows.append(ellipse(V(p) - Y * h * cos(a), X * w * sin(a), Z * d * sin(a), n))
        self.loft([*rows, [V(p) + Y * h]], coat, smooth)

    def box(self, p, half, coat):
        x, y, z = half
        self.loft([rect(V(p) + Y * y * s, X * x, Z * z) for s in SIDES], coat)

    def mesh(self, name):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata([blender(v) for v in self.points], [], self.faces)
        mesh.set_sharp_from_angle(angle=1.47)
        slots = {}
        color = mesh.color_attributes.new("Pigment", "FLOAT_COLOR", "CORNER")
        for f, (mat, colors, smooth) in zip(mesh.polygons, self.coats, strict=True):
            if mat not in slots:
                slots[mat] = len(slots)
                mesh.materials.append(pbr(mat))
            f.material_index = slots[mat]
            f.use_smooth = smooth
            for k in f.loop_indices:
                color.data[k].color = colors[mesh.loops[k].vertex_index]
        if mesh.validate(verbose=True):
            raise ValueError(f"Invalid geometry in {name}")
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.collection.objects.link(obj)
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)


CHESTNUT, CREAM = "5A3A22", "DED4C4"
LEATHER, RUSSET = paint(HIDE, "341B18"), paint(HIDE, "78351F")
RED, WINE = paint(CLOTH, "C0152A"), paint(CLOTH, "69091D")
BLACK, ONYX = paint(HIDE, "22191C"), paint(EYE, "130D12")
BRONZE = paint(GOLD, "D2A784")


def trunk(m, team):
    # Station, underside, topline and transverse radius. Pinch the waist
    # under the rider's knees, then broaden into the near-vertical scapula.
    stations = [
        (.92, 1.013, 1.238, .114), (.83, .827, 1.337, .243),
        (.64, .798, 1.388, .305), (.44, .854, 1.345, .284),
        (.24, .78, 1.312, .285), (-.08, .715, 1.295, .30),
        (-.335, .691, 1.339, .315), (-.542, .707, 1.404, .33),
        (-.73, .772, 1.392, .258), (-.857, .87, 1.306, .155),
        (-.913, .991, 1.182, .073)]
    if team:
        stations = [stations[i] for i in (0, 2, 4, 6, 7, 9)]
    n = 8 if team else 12
    rows = [ellipse((0, (lo + hi) / 2, z), X * w, Y * ((hi - lo) / 2), n)
            for z, lo, hi, w in stations]

    def pelt(i, j):
        h = sin(tau * j / n)
        return rgb("BB9270" if h < -.9 else "493024" if h < -.35 else
                   "805034" if h > .8 else CHESTNUT if i % 3 else "6A4025")

    m.loft(rows, (FUR, pelt), True)
    tail = [(.82, 1.24, .07, .071), (.937, 1.226, .106, .105),
            (1.012, 1.164, .079, .087), (1.05, 1.051, 0, 0)]
    m.loft([ellipse((0, y, z), X * w, Y * h, 5 if team else 9) if w else [(0, y, z)]
            for z, y, w, h in tail], bands(FUR, CHESTNUT, "966644", CREAM, "FFF8E9"), True)

    # Tapered, forward-leaning winter neck. The darker dorsal strip continues
    # the saddle line and the throat has a long pale bib.
    neck = [(.815, -.693, .177, .177), (.971, -.709, .267, .267),
            (1.18, -.749, .285, .341), (1.379, -.795, .242, .358),
            (1.516, -.894, .213, .312), (1.702, -1.01, .174, .257),
            (1.856, -1.084, .151, .198), (1.95, -1.149, .103, .139)]
    if team:
        neck = neck[::2] + neck[-1:]
    n = 8 if team else 12
    rows = [ellipse((0, y, z), X * w, Z * d, n) for y, z, w, d in neck]

    def ruff(i, j):
        a = sin(tau * j / n)
        if a > .52:
            return rgb("51301F" if a > .83 else "8B6044")
        if i == 0:
            return rgb("A77F5B")
        return rgb("F4E8D0" if a < -.4 else CREAM if a <= .1 else "B99873")

    m.loft(rows, (FUR, ruff), True)
    if team:
        for s in SIDES:
            for height, depth, x in ((1.57, -.877, .2), (1.368, -.797, .246), (1.212, -.83, .259)):
                p = V((s * x, height, depth))
                m.loft([[p + Y * .07 - X * (s * .05)],
                        rect(p - Y * .043, X * .048, Z * .104),
                        [p + V((s * .051, -.227, .083))]],
                       bands(FUR, "BE9B71", CREAM, "F7E7C7"), True)
    else:
        # Feather the trailing edge of the ruff in layered, pointed locks.
        for s in SIDES:
            for x, y, z, length in ((.146, 1.815, -.954, .173), (.183, 1.684, -.86, .19),
                                    (.211, 1.548, -.783, .181), (.249, 1.394, -.739, .205),
                                    (.263, 1.233, -.766, .168), (.244, 1.09, -.836, .162),
                                    (.145, 1.197, -.983, .225), (.088, 1.423, -1.067, .214),
                                    (.202, 1.354, -.975, .202), (.237, 1.176, -.87, .154)):
                base = V((s * (x - .043), y, z))
                mid = base + V((s * .042, -.065, .007))
                tip = V((s * (x + .029), y - length, z + (.132 if z > -.9 else -.046)))
                m.loft([ellipse(base, X * .029, Z * .071, 4),
                        ellipse(mid, X * .04, Z * .096, 4), [tip]],
                       bands(FUR, "A7805A", "DFCCB3", "FFF1D8"), True)
        m.tube([(0, 1.506, -1.098), (0, 1.296, -1.085), (0, 1.087, -1.027), (0, .911, -.998)],
               [.078, .104, .125, 0], bands(FUR, CREAM, "F3E4CA", "EEE0C2", "C9AA87"), 8)


def leg(m, s, fore, raised, team):
    # The folded foreleg leads with the carpus. The hind hock folds in
    # the opposite direction. Stations include the fetlock and pastern.
    if fore:
        upper = [(1.295, -.549, .114, .058, .081),
                 (1.178, -.594, .198, .123, .171),
                 (.981, -.624, .21, .134, .197),
                 (.805, -.575, .211, .112, .146),
                 (.686, -.586, .205, .081, .094)]
        if raised:
            knee, ankle, toe = (-.946, .569), (-.756, .355), (-.818, .19)
            upper[-2] = (.834, -.67, .207, .115, .148)
            upper[-1] = (.723, -.815, .202, .086, .109)
        else:
            knee, ankle, toe = (-.572, .466), (-.483, .167), (-.534, 0)
    else:
        upper = [(1.297, .645, .112, .047, .063), (1.23, .629, .169, .139, .198),
                 (1.069, .622, .191, .139, .254), (.901, .573, .192, .129, .237),
                 (.775, .479, .19, .116, .187), (.634, .59, .183, .091, .138)]
        if raised:
            knee, ankle, toe = (.526, .488), (.29, .25), (.199, .089)
            upper[-1] = (.62, .442, .189, .094, .137)
        else:
            knee, ankle, toe = (.819, .454), (.913, .161), (.855, 0)
            upper[-2] = (.768, .578, .192, .114, .199)
            upper[-1] = (.63, .699, .188, .092, .138)
    kz, ky = knee
    az, ay = ankle
    z, bottom = toe
    x = .193 if fore else .182
    top = bottom + .096
    stations = [
        (ky + .06, kz * .8 + upper[-1][1] * .2, x, .062, .079),
        (ky, kz, x, .066, .081 if fore else .088),
        (ky - .072, kz * .79 + az * .21, x, .049, .067),
        (ay + .054, az * .83 + kz * .17, x, .044, .057),
        (ay, az, x, .058, .063),
        (top, z + .028, x, .052, .061),
        (top - .026, z + .012, x, .059, .056)]
    if team:
        upper = [upper[0], upper[2], upper[4]]
        stations = [stations[i] for i in (0, 1, 2, 4, 6)]
    sections = upper + stations
    colors = ["845439", CHESTNUT, "462718"] if team else [
        "845439", "704227", CHESTNUT, "452619", "543224", "3B2620"][:len(upper)]
    colors += (["492D1B", "402822", "24191B", "8D6646", CREAM] if team else
               ["402822", "31211D", "2C201D", "24191B", "836349", "E2C69B", "B29068"])
    m.loft([ellipse((s * a, y, d), X * w, Z * r, 6 if team else 8)
            for y, d, a, w, r in sections], bands(FUR, *colors), True)
    # Two splayed toes. The darker front cleft stays legible at a distance.
    for t in SIDES:
        heel = V((s * x + t * .029, bottom + .082, z + .015))
        sole = V((s * x + t * .037, bottom, z - .011))
        n = 4 if team else 6
        rows = [ellipse(heel, X * .038, Z * .071, n)]
        if not team:
            rows.append(ellipse(sole + V((-t * .003, .036, .005)), X * .038, Z * .084, n))
        rows.append(ellipse(sole, X * .035, Z * .091, n))
        m.loft(rows, bands(HIDE, "51433A", "2F2726", "171517"), True)


def antler(m, s, team):
    # Swept beam, forward brow shovel, bez tine and splayed crown.
    beam = [
        (.083, 2.009, -1.18, .063), (.139, 2.122, -1.152, .061),
        (.227, 2.192, -1.036, .051), (.341, 2.224, -.928, .047),
        (.482, 2.26, -.89, .043), (.577, 2.315, -.945, .041),
        (.648, 2.406, -1.086, .034), (.673, 2.496, -1.275, .027),
        (.646, 2.55, -1.449, .017), (.592, 2.589, -1.584, 0)]
    brow = [(.126, 2.095, -1.168, .043), (.174, 2.147, -1.386, .039),
            (.186, 2.129, -1.588, .03), (.206, 2.11, -1.766, .024),
            (.249, 2.154, -1.941, .016), (.278, 2.229, -2.05, 0)]
    crown = [
        [beam[3][:3] + (.034,), (.372, 2.389, -.81, .025), (.379, 2.536, -.752, 0)],
        [beam[4][:3] + (.036,), (.572, 2.42, -.792, .031),
         (.593, 2.563, -.776, .018), (.58, 2.68, -.811, 0)],
        [beam[5][:3] + (.032,), (.692, 2.392, -.932, .026),
         (.753, 2.509, -.951, .016), (.78, 2.613, -1.022, 0)],
        [beam[7][:3] + (.028,), (.721, 2.573, -1.312, .019), (.75, 2.665, -1.397, 0)],
        [brow[3][:3] + (.023,), (.183, 2.179, -1.814, .018), (.151, 2.256, -1.857, 0)],
        [(.204, 2.169, -1.087, .036), (.247, 2.281, -1.202, .032),
         (.273, 2.352, -1.362, .019), (.277, 2.434, -1.472, 0)]]
    if team:
        # Limit the inside beam to leave daylight between the pair.
        beam = [beam[i] for i in (0, 1, 3, 5, 7, 9)]
        brow = [brow[0], brow[2], (.229, 2.223, -1.74, 0)]
        crown = [crown[i] for i in (1, 2, 3)]
        for i, index in enumerate((2, 3, 4)):
            crown[i][0] = beam[index][:3] + (.037,)
    for i, branch in enumerate([beam, brow, *crown]):
        shades = ["6B4A2E"] * (len(branch) - 2) + ["A48155", "C2A680"]
        if i == 0 and not team:
            shades[4:8] = ["815738", "825936", "936A44", "9F7954"]
        m.tube([(s * x, y, z) for x, y, z, r in branch],
               [r for x, y, z, r in branch], bands(HORN, *shades),
               4 if team else (6 if i == 0 else 4))
    if not team:
        m.tube([(s * .105, 2.05, -1.172), (s * .127, 2.098, -1.157)],
               [.076, .064], BRONZE, 8)


def head(m, team):
    sections = [(-.985, 1.887, .077, .096), (-1.088, 1.895, .151, .159),
                (-1.211, 1.885, .177, .192), (-1.324, 1.866, .157, .185),
                (-1.414, 1.837, .124, .148), (-1.511, 1.795, .094, .112),
                (-1.606, 1.746, .107, .104), (-1.675, 1.726, .109, .099),
                (-1.732, 1.723, .079, .074)]
    if team:
        sections = [sections[i] for i in (0, 2, 3, 5, 7, 8)]
    n = 8 if team else 12

    def mask(i, j):
        h = sin(tau * j / n)
        if i >= len(sections) - 2:
            return rgb("E9D7B8" if h < -.28 else "846043")
        if h < -.75:
            return rgb("D8BF98")
        if h < -.32:
            return rgb("AD7D52")
        return rgb("8F5934" if h > .6 else "654028" if i < 4 else "805030")

    m.loft([ellipse((0, y, z), X * w, Y * h, n) for z, y, w, h in sections],
           (FUR, mask), True)
    for s in SIDES:
        # Flared ears with a pale rim and a folded, darker inner ear.
        root = V((s * .115, 1.954, -1.121))
        mid = V((s * .242, 2.01, -1.028))
        end = V((s * .364, 2.105, -.961))
        a, b = V((-s * .033, .078, 0)), V((s * .019, .01, -.043))

        def ear(i, j):
            return bands(FUR, CHESTNUT, "99533F", "372423") if j in (1, 2) else (
                bands(FUR, "714932", "F1DCB7", "4E2F1F") if j in (0, 3) else
                bands(FUR, "52311D", "764227", "3E261B"))

        sides = 6 if team else 8
        m.loft([ellipse(root, a * .47, b * .71, sides), ellipse(mid, a, b, sides),
                [end]], ear, True)
        eye = V((s * .155, 1.917, -1.321))
        if not team:
            m.jewel(eye - X * (.008 * s), (.021, .044, .07), paint(FUR, "B98356"), 8, 3)
            m.tube([(s * .169, 1.94, -1.262), (s * .171, 1.952, -1.308),
                    (s * .153, 1.936, -1.39)], [.006, .018, 0], paint(FUR, "3F271C"), 5)
        m.jewel(eye, (.024, .032, .05), ONYX, 4 if team else 8, 2 if team else 3)
        m.jewel(eye + V((s * .02, .012, -.01)), (.006, .009, .009),
                paint(EYE, "FFF2CA"), 4 if team else 5, 1)
        if not team:
            m.tube([(s * .087, 1.699, -1.706), (s * .103, 1.692, -1.666),
                    (s * .093, 1.691, -1.612)], [.004, .006, 0], BLACK, 4)
        antler(m, s, team)

    # Rounded dark muzzle and a small cabochon set into a gilt bezel.
    m.jewel((0, 1.753, -1.71), (.104, .068, .07 if team else .05),
            BLACK, 8 if team else 12, 3)
    if not team:
        for s in SIDES:
            m.jewel((s * .067, 1.77, -1.736), (.023, .015, .015), ONYX, 6)
        m.tube([(0, 1.745, -1.746), (0, 1.745, -1.76)], .043, GOLD, 10)
        m.jewel((0, 1.745, -1.755), (.036, .036, .025), RUBY, 12, 3)
    else:
        # Riveted Dwarven brow plate, with a raised keel between the eyes.
        m.loft([[(s * w, y - .46 * w * abs(s), z) for s in (-1, 0, 1)] +
                [(s * w, y - .46 * w * abs(s) - .042, z) for s in (1, 0, -1)]
                for z, y, w in ((-1.188, 2.088, .145), (-1.359, 2.06, .151), (-1.52, 1.916, .033))],
               lambda i, j: BRONZE if i == 0 else GOLD)
        m.jewel((0, 2.052, -1.385), (.05, .037, .068), WOOD, 4, 1, False)


def bridle(m, team):
    for s in SIDES:
        bit = V((s * .112, 1.747, -1.529))
        m.tube([(s * .093, 2.034, -1.131), (s * .166, 1.948, -1.175),
                (s * .179, 1.821, -1.287), bit], (.012, .021), RED if team else LEATHER,
               smooth=False)
        m.tube([bit, (s * .093, 1.838, -1.556), (0, 1.901, -1.572)],
               (.023, .012), RED if team else LEATHER, axis=Z, smooth=False)
        m.jewel(bit, (.023, .036, .037), BRASS, 4 if team else 8, 1)
        if team:
            continue
        m.jewel((s * .184, 1.83, -1.274), (.013, .027, .027), GOLD, 6, 1)
        m.tube([(s * .091, 2.041, -1.168), (s * .151, 1.993, -1.253),
                (s * .11, 1.983, -1.369), (0, 1.99, -1.423)],
               (.016, .014), RUSSET, smooth=False)
        m.tube([bit, (s * .162, 1.622, -1.349), (s * .203, 1.531, -1.173),
                (s * .264, 1.47, -.958), (s * .271, 1.427, -.762),
                (s * .242, 1.413, -.564), (s * .128, 1.457, -.329)],
               (.009, .014), LEATHER, smooth=False)
    if not team:
        m.jewel((0, 1.99, -1.426), (.042, .042, .02), GOLD, 4, 1, False)
        m.jewel((0, 1.993, -1.438), (.024, .025, .016), paint(EYE, "9F1420"), 4, 1, False)


def holly(m, anchor, s):
    for i, (dy, dz) in enumerate(((.102, -.085), (.09, .072), (-.009, .126))):
        stem = V((s * .026, dy, dz))
        wide = V((0, -dz, dy)) * .25
        m.loft([[anchor], rect(anchor + stem * .57, wide, X * .009), [anchor + stem]],
               paint(PINE, ["125336", "30804C", "1C5C31"][i]))
    for dy, dz in ((.023, -.021), (.033, .018), (-.008, .01)):
        m.jewel(anchor + V((s * .018, dy, dz)), (.024,) * 3, paint(EYE, "D61122"), 4, 1)


def bell(m, p, team):
    if team:
        m.jewel(p, (.059, .067, .059), BRASS, 4, 2)
    else:
        m.loft([ellipse(p + Y * y, X * r, Z * r, 6) if r else [p + Y * y]
                for y, r in ((.057, 0), (.018, .054), (-.023, .05), (-.055, 0))],
               BRASS, True)
        m.tube([p + V((0, -.02, -.041)), p + V((0, -.054, -.004)), p + V((0, -.019, .04))],
               [.006, .008, 0], BLACK, n=3, smooth=False)


def breastplate(m, team):
    for s in SIDES:
        line = [(.062, 1.373, -.56), (.226, 1.328, -.563), (.31, 1.216, -.665),
                (.326, 1.12, -.762), (.279, 1.044, -.893), (.164, .995, -.969),
                (0, .975, -1.007)]
        points = [V((s * x, y, z)) for x, y, z in line]
        if team:
            m.tube(points, (.063, .028), lambda i, j: GOLD if j == 3 else RED, axis=Y, smooth=False)
        else:
            m.tube(points, (.062, .022), LEATHER, axis=Y, smooth=False)
            for v in SIDES:
                m.tube([p + Y * v * .05 + V((s * .011, 0, -.013)) for p in points],
                       (.009, .013), GOLD, axis=Y, smooth=False)
        buckle = V((s * .33, 1.162, -.725))
        m.jewel(buckle, (.046, .088, .089), BRONZE, 4 if team else 8, 1 if team else 2, False)
        if not team:
            holly(m, buckle + X * (s * .027), s)
        for i in ((3, 5) if team else (3, 4, 5)):
            bell(m, points[i] + V((s * .016, -.05 if team else -.079, -.015)), team)
    bell(m, V((0, .921 if team else .9, -1.023 if team else -1.035)), team)


def star(m, center, u, v, depth, coat, points=8, inset=.39):
    rim = [V(center) + (u * cos(a) + v * sin(a)) * (1 if i % 2 == 0 else inset)
           for i in range(points * 2) for a in (pi * i / points,)]
    m.loft([[V(center) - depth], rim, [V(center) + depth]], coat)


def saddle(m):
    # A single folded caparison with gold-woven selvedges and low scalloped ends.
    rows = []
    for z, hem, w, top in ((-.387, .975, .319, 1.393), (-.356, .946, .32, 1.38),
                           (-.15, .87, .313, 1.342), (.069, .832, .306, 1.341),
                           (.239, .756, .304, 1.357), (.397, .903, .312, 1.386),
                           (.425, .942, .313, 1.39)):
        side = [(w - .021, hem), (w + .006, hem), (w + .006, hem + .031),
                (w + .003, 1.082), (w * .865, 1.232), (w * .536, top - .033)]
        profile = [(-x, y, z) for x, y in side] + [(0, top, z)]
        profile += [(x, y, z) for x, y in reversed(side)]
        profile += [(w - .056, 1.136, z), (0, top - .123, z), (.056 - w, 1.136, z)]
        rows.append(profile)

    def velvet(i, j):
        if i in (0, 5) or j in (0, 1, 10, 11):
            return GOLD
        return (WINE, RED, RED, RED, WINE, RED)[i]

    m.loft(rows, velvet, True)
    for s in SIDES:
        # An eight-rayed winter sun with a line of smaller lozenges.
        star(m, (s * .316, 1.013, .219), Z * .137, Y * .151, X * .017, GOLD)
        m.jewel((s * .334, 1.013, .219), (.012, .049, .038), WINE, 4, 1, False)
        for y, z in ((.903, .102), (.879, .224), (.932, .342)):
            m.jewel((s * .314, y, z), (.015, .029, .02), BRASS, 4, 1, False)
        for y, z in ((.996, -.119), (.958, -.044), (.926, .031)):
            m.jewel((s * (.323 - (z + .12) * .042), y, z), (.01, .028, .019), GOLD, 4, 1, False)
        m.tube([(s * .115, 1.364, -.23), (s * .275, 1.232, -.241),
                (s * .327, 1.078, -.263), (s * .327, .942, -.258),
                (s * .261, .819, -.239), (s * .153, .735, -.219), (0, .7, -.204)],
               (.045, .012), LEATHER, axis=Z, smooth=False)
        m.jewel((s * .334, 1.076, -.264), (.016, .056, .052), BRONZE, 6, 1, False)
        m.jewel((s * .347, 1.076, -.264), (.01, .024, .023), BRASS, 5, 1)

    # The middle station is the rider contact point, including the padding.
    seat = []
    for z, height, w in ((-.341, 1.487, .164), (-.273, 1.478, .167),
                         (-.191, 1.439, .165), (-.08, 1.42, .192),
                         (.051, 1.448, .21), (.156, 1.518, .225), (.209, 1.526, .202)):
        seat.append([(x * w, y, z) for x, y in (
            (-1, 1.274), (-1, height - .087), (-.86, height - .053), (-.57, height - .018),
            (0, height), (.57, height - .018), (.86, height - .053), (1, height - .087), (1, 1.274))])
    m.loft(seat, lambda i, j: BRONZE if j in (1, 6) else RUSSET if 1 < j < 6 else LEATHER, True)
    for front in (False, True):
        z = -.319 if front else .174
        m.tube([(s * (.165 if front else .221), 1.389 + (1 - abs(s)) * (.096 if front else .14), z)
                for s in (-1, -.67, 0, .67, 1)], .025, BRONZE, 6, axis=Z)
    m.jewel((0, 1.502, -.319), (.057, .043, .051), BRASS, 8)


def stag(m, team=0):
    trunk(m, team)
    for s in SIDES:
        for fore in (False, True):
            leg(m, s, fore, fore == (s == (-team or -1)), team)
    head(m, team)
    bridle(m, team)
    breastplate(m, team)
    if not team:
        saddle(m)


def mount():
    m = Model()
    stag(m)
    return m


def team_animal(m, side):
    # Keep the two antler fans apart. The body and legs retain their width.
    def place(p):
        x, y, z = p
        if side * x < -.36:
            x = -side * (.36 + (abs(x) - .36) * .55)
        # A slight nod on the offside stag breaks the symmetry of the pair.
        if side > 0:
            y -= .056 * min(1, max(0, (y - 1.39) * 4))
        return V((.52 * side + .82 * x, .85 * y, -.95 + (z - 1.05) * (2.55 / 2.83)))

    m.transform = place
    stag(m, side)
    for s in SIDES:
        m.tube([(0, 1.341, -.328), (s * .211, 1.28, -.345),
                (s * .318, 1.085, -.332), (s * .302, .888, -.318),
                (s * .139, .731, -.317), (0, .702, -.308)],
               (.062, .012), RED, axis=Z, smooth=False)
    m.transform = V
    # Trace straps run outside the legs. Hook the front end under the shoulder boss.
    m.tube([(side * .786, .981, -2.548), (side * .808, .879, -2.213),
            (side * .831, .802, -1.422), (side * .895, .715, -.403)],
           (.041, .02), LEATHER, axis=Y, smooth=False)
    m.jewel((side * .817, .88, -2.215), (.028, .079, .076), GOLD, 4, 1, False)


def drawbar(m):
    m.tube([(0, .484, -.383), (0, .726, -.899), (0, .949, -2.302),
            (0, .992, -2.627)], (.069, .078), STEEL, smooth=False)
    m.tube([(-.289, .988, -2.546), (.289, .988, -2.546)], (.067, .056), BRONZE,
           axis=Y, smooth=False)
    for z, y in ((-.858, .703), (-1.648, .843), (-2.487, .969)):
        m.box((0, y, z), (.081, .096, .042), GOLD)


def runner(m, s):
    # A bevelled forging with a flat sole, a curling gilded forefoot,
    # and a central wear strip tucked into the lower edge.
    def section(y, z, ry, rz):
        return [V((s * (.912 + .112 * u), y + ry * v, z + rz * v))
                for u, v in ((-.72, -1), (.72, -1), (1, -.63), (1, 1), (-1, 1), (-1, -.63))]

    skid = [(.202, 2.10, .065, 0), (.091, 1.799, .091, 0),
            (.091, -.182, .091, 0), (.159, -.434, .096, .035),
            (.321, -.644, .062, .081), (.547, -.757, .02, .102),
            (.707, -.752, -.042, .087), (.821, -.652, -.074, .028),
            (.821, -.514, -.046, -.029)]
    m.loft([section(*row) for row in skid],
           lambda i, j: GOLD if i >= 5 or j in (1, 5) else STEEL)
    m.tube([(s * .912, .826, -.53), (s * .912, .744, -.469),
            (s * .912, .664, -.544)], [.087, .064, 0], BRONZE, 5, smooth=False)
    for z in (-.125, .69, 1.507):
        base = V((s * 1.005, .159, z))
        m.loft([rect(base, Y * .067, Z * .158), [base + V((s * .175, .008, -.16))]], STEEL)
    m.loft([rect((s * .916, .444, -.683), X * .079, Y * .077),
            [(s * .956, .527, -.937)]], GOLD)


def shield(m, s, z):
    # A repoussé snow rosette inside a stepped square boss turned on point.
    center = V((s * .987, .646, z))
    rows = [ellipse(center + X * (s * x), Y * h, Z * w, 4)
            for x, h, w in ((-.041, .315, .347), (.034, .361, .388),
                            (.067, .321, .337), (.069, .263, .278))]
    m.loft(rows, lambda i, j: GOLD if i == 1 else STEEL)
    star(m, center + X * (s * .078), Y * .242, Z * .25, X * .042, GOLD, inset=.45)
    m.jewel(center + X * (s * .113), (.02, .091, .083), WOOD, 4, 1, False)


def sidewall(m, s):
    profile = [(.755, .144), (.932, .144), (1.016, .294), (1.016, .346),
               (.992, .383), (.992, .932), (1.024, .979), (1.024, 1.18),
               (.97, 1.25), (.794, 1.25), (.755, 1.193)]
    rows = [[(s * x, y, z + shift * (1 - y / 1.25)) for x, y in profile]
            for z, shift in ((-.464, .22), (2.017, -.135))]
    m.loft(rows, lambda i, j: GOLD if j in (2, 7) else WOOD if j in (4, 6, 10) else STEEL)
    for z in (-.287, .345, 1.086, 1.885):
        rows = [rect((s * x, y, z + offset), X * d, Z * w)
                for x, y, d, w, offset in ((.96, .146, .069, .103, 0),
                                            (1.015, .38, .062, .055, 0),
                                            (1.015, .929, .062, .051, 0),
                                            (.98, 1.25, .104, .098, -.022))]
        m.loft(rows, lambda i, j: STEEL if i != 2 else BRONZE)
        for h in (.324, .839):
            m.jewel((s * 1.072, h, z), (.045, .041, .041), BRASS, 4, 1, False)
    for z in (.027, .717, 1.449):
        shield(m, s, z)


def hull(m):
    # Flush planks share vertices across the entire standing area.
    planks = ("824B2C", "744329", "895431", "774629")
    m.loft([rect((0, .163, z), X * .886, Y * .037) for z in (-.406, -.041, .307, .648, 1.948)],
           lambda i, j: paint(HIDE, planks[i] if j == 0 else "512E1F"))
    # Cargo locker and stern rail stop behind the footwell.
    m.box((0, .517, 1.513), (.784, .33, .49), WOOD)
    m.box((0, .64, 1.967), (.957, .50, .083), WOOD)
    m.box((0, 1.141, 1.95), (.947, .049, .089), GOLD)
    # Sloped ram. The inner face never crosses the forward end of the footwell.
    rows = [rect((0, y, z), X * w, Z * d) for y, z, w, d in (
        (.138, -.302, .84, .045), (.361, -.383, .904, .077),
        (.975, -.436, .971, .098), (1.187, -.464, .956, .132),
        (1.25, -.447, .891, .112))]
    m.loft(rows, lambda i, j: (STEEL, WOOD, STEEL, GOLD)[i])
    for s in SIDES:
        m.tube([(0, .392, -.462), (s * .393, .718, -.511), (s * .844, 1.182, -.588)],
               (.065, .024), GOLD, axis=Y, smooth=False)
    m.loft([[(0, .382, -.44), (.415, .836, -.514), (0, 1.162, -.55),
             (-.415, .836, -.514)], [(0, .852, -.616)]], STEEL)
    star(m, (0, .857, -.588), X * .272, Y * .31, Z * .062, GOLD)
    for s in SIDES:
        sidewall(m, s)


def lantern(m, s):
    # A square bronze cage, pinched glass panes and a high iron roof.
    base = V((s * .862, 1.186, -.434))

    def tier(y, size):
        return rect(base + Y * y, X * size, Z * size)

    m.loft([tier(h, r) for h, r in ((0, .115), (.114, .072), (.165, .161),
                                    (.197, .147), (.469, .16), (.502, .196),
                                    (.541, .171), (.678, .049))],
           lambda i, j: (STEEL, BRONZE, GOLD, LAMP, GOLD, BRONZE, STEEL)[i])
    for x in SIDES:
        for z in SIDES:
            m.tube([base + V((x * d, y, z * d)) for y, d in ((.182, .136), (.486, .153))],
                   (.023, .021), STEEL, smooth=False)
    m.jewel(base + Y * .7, (.069, .119, .069), BRASS, 4, 1, False)
    for direction in (X * s, -Z):
        p = base + direction * .156 + Y * .344
        m.loft([[p + Y * .119], ellipse(p, direction * .018, direction.cross(Y) * .05, 4),
                [p - Y * .119]], BRONZE)


def bow(m, center, size):
    for s in SIDES:
        def loop(x, y, radius, depth):
            return rect(center + V((s * x, y, 0)) * size, Y * (size * radius), Z * (size * depth))

        m.loft([loop(.011, .015, .034, .041), loop(.145, .088, .081, .057),
                loop(.182, .082, .041, .042)], lambda i, j: WINE if j == 2 else RED)
        m.loft([loop(.008, .036, .029, .039), loop(.098, .005, .012, .054),
                [center + V((.211 * s, -.081, -.027)) * size]], RED)
    m.jewel(center + Y * (.037 * size), (.055 * size,) * 3, BRASS, 4, 1, False)


def cargo(m):
    # The stave colors are varied around the circumference between iron hoops.
    c = V((-.379, .837, 1.467))
    profile = [(0, .299), (.096, .333), (.17, .353), (.404, .376),
               (.506, .376), (.742, .354), (.829, .342), (.909, .309), (.926, .27)]
    staves = ["8C4624", "A8612D", "6D3019", "955526", "773B1E"]

    def cooperage(i, j):
        if i in (1, 5):
            return STEEL
        if i == 3:
            return RED
        if i == 7:
            return BRONZE
        return paint(HIDE, staves[j % len(staves)])

    m.loft([ellipse(c + Y * h, X * r, Z * r, 12) for h, r in profile], cooperage)
    # Recessed lid and crossed gift ribbons.
    m.tube([c + Y * .922, c + Y * .937], .264, paint(HIDE, "965129"), 10, smooth=False)
    m.box(c + Y * .938, (.31, .009, .049), RED)
    m.box(c + Y * .941, (.052, .011, .309), RED)
    bow(m, c + Y * .947, 1.39)

    def parcel(p, w, h, d, trim, wrap):
        p = V(p)
        m.box(p, (w, h, d), wrap)
        m.box(p + Y * (h - .032), (w + .012, .039, d + .012), trim)
        m.box(p, (w + .018, h + .011, .047), trim)
        m.box(p, (.037, h + .012, d + .017), trim)
        for s in SIDES:
            m.box(p + X * (s * (w - .024)) - Y * (h - .029), (.035, .032, d + .009), BRONZE)
        m.jewel(p - Z * (d + .018), (.073, .091, .027), BRASS, 4, 1, False)

    parcel((.367, 1.067, 1.463), .358, .226, .38, GOLD, WOOD)
    parcel((.327, 1.545, 1.618), .29, .251, .213, GOLD, RED)
    parcel((.435, 1.475, 1.211), .229, .18, .154, WINE, GOLD)
    bow(m, V((.327, 1.803, 1.618)), .986)
    bow(m, V((.435, 1.661, 1.211)), .78)


def garland(m, start, axis, normal, length, count, dips):
    # Interleaved sprays of fir with bright snow on the upward-facing facets.
    def point(t):
        return start + axis * (length * t) - Y * (.159 * sin(pi * dips * t) ** 2)

    greens = ("125031", "266839", "1C5532", "0D412D")
    for i in range(count):
        a, b = i / count, (i + 1) / count
        p, q = point(a), point(b)
        mid = point((i + .57) / count)
        tip = q + (q - p) * .39 + normal * .052 - Y * (.043 if i % 2 else .023)
        # The two upper facets of each tuft meet at a frosted ridge.
        rise = .066 + .021 * sin(i * 11.71)
        section = [mid + normal * .098 + Y * .024, mid + Y * rise,
                   mid - normal * .084, mid - Y * .091]
        m.loft([[p - (q - p) * .42], section, [tip]],
               lambda k, j: paint(PINE, "D2E8E4" if j == 0 and k == 0 else
                                  "F7FCFF" if j == 1 else greens[(i + j) % 4]))
        for side in SIDES:
            sprig = mid - Y * .039 + normal * (.044 if side > 0 else .015)
            end = mid + axis * (side * (.097 + rise)) - Y * (.12 + .04 * sin(4.4 * i * side))
            leaves = [sprig + normal * .063, sprig + Y * .071, sprig - Y * .079]
            m.loft([[sprig - normal * .087], leaves, [end + normal * .058]],
                   lambda k, j: paint(PINE, greens[(i + k + j + side) % 4]))
        if i % 3 != 1:
            m.jewel(mid + normal * .089 - Y * .045, (.048, .058, .048),
                    WARM if i % 2 else AMBER, 4, 1)


def sled():
    m = Model()
    for s in SIDES:
        runner(m, s)
        team_animal(m, s)
        lantern(m, s)
        garland(m, V((s * 1.039, 1.254, -.296)), Z, s * X, 2.211, 16, 3)
    drawbar(m)
    first = len(m.points)
    hull(m)
    if extents(m.points[first:]) != [(-1.12, 1.12), (.126, 1.25), (-.65, 2.05)]:
        raise ValueError(f"Wrong armored hull bounds {extents(m.points[first:])}")
    cargo(m)
    garland(m, V((-.918, 1.224, 1.958)), X, Z, 1.826, 12, 2)
    return m


def export(name, build, out_dir):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    model = build()
    model.mesh(name)
    path = out_dir / (name + ".glb")
    bpy.ops.export_scene.gltf(
        filepath=str(path), export_format="GLB", export_yup=True, export_apply=True,
        export_animations=False, export_texcoords=False, export_vertex_color="ACTIVE",
        export_cameras=False, export_lights=False, use_selection=True, check_existing=False)
    return path


def load(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path))
    obj, = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    return obj.data


def extents(points):
    # glTF positions are stored as 32-bit floats.
    return [(round(min(a), 6), round(max(a), 6)) for a in zip(*points)]


def verify_normals(mesh):
    # Close the splits made by glTF's vertex normals, materials and color seams.
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
        bm.verts.index_update()
        for e in bm.edges:
            if not e.is_manifold or not e.is_contiguous:
                raise ValueError(f"Open or inconsistently wound edge near {e.verts[0].co}")
        unseen = set(bm.faces)
        parts = []
        coords = [v.co for v in bm.verts]
        while unseen:
            stack = [next(iter(unseen))]
            origin = stack[0].verts[0].co
            volume = 0
            faces = []
            while stack:
                f = stack.pop()
                if f in unseen:
                    unseen.remove(f)
                    volume += f.normal.dot(f.verts[0].co - origin) * f.calc_area()
                    faces.append([v.index for v in f.verts])
                    stack.extend(other for edge in f.edges for other in edge.link_faces if other in unseen)
            if volume <= 0:
                raise ValueError(f"Inward normals near {origin}")
            tree = BVHTree.FromPolygons(coords, faces, all_triangles=True)
            for i, j in tree.overlap(tree):
                if not set(faces[i]).intersection(faces[j]):
                    raise ValueError(f"Folded shell near {origin}")
            parts.append(tree)
        # Separate pieces can overlap at joints. Require a single connected
        # assembly so a dropped bell or an unattached antler fails the build.
        pending = [parts.pop()]
        while pending:
            current = pending.pop()
            for part in parts[:]:
                if current.overlap(part):
                    pending.append(part)
                    parts.remove(part)
        if parts:
            raise ValueError(f"{len(parts)} disconnected parts in {mesh.name}")
    finally:
        bm.free()


def verify_fit(mesh, vertices, single):
    triangles = [tuple(t.vertices) for t in mesh.loop_triangles]
    surface = BVHTree.FromPolygons(vertices, triangles, all_triangles=True)

    def height(x, z):
        hit = surface.ray_cast(V((x, 3, z)), -Y)[0]
        if hit is None:
            raise ValueError(f"No support at {(x, z)}")
        return round(hit.y, 6)

    def contact(material):
        slot = mesh.materials.find(material)
        return [vertices[v] for f in mesh.polygons if f.material_index == slot
                for v in f.vertices if vertices[v].y == 0]

    soles = contact(HIDE)
    if single:
        if not all(any(s * v.z > .4 for v in soles) for s in SIDES):
            raise ValueError("Missing front or rear hoof contact")
        if height(0, -.08) != 1.42 or min(height(0, -.191), height(0, .051)) <= 1.42:
            raise ValueError("Incorrect saddle dip")
        # Check the body under the cloth at the full width of the rider's seat.
        coat = mesh.materials.find(FUR)
        section = [vertices[v] for f in mesh.polygons if f.material_index == coat
                   for v in f.vertices if round(vertices[v].z, 6) == -.08]
        if extents(section)[0] != (-.3, .3):
            raise ValueError("Incorrect barrel width")
        print("Saddle (0, 1.42, -0.08), barrel 0.60, two grounded hooves")
        return

    runners = contact(STEEL)
    for s in SIDES:
        if not any(s * v.x > .8 for v in runners):
            raise ValueError("Missing runner contact")
        if not all(any(s * v.x > 0 and lo < v.z < hi for v in soles)
                   for lo, hi in ((-2.65, -2.15), (-1.4, -.95))):
            raise ValueError("Missing team hoof contact")
    # A conservative triangle-box test protects the entire open column,
    # including faces whose vertices all lie outside the standing rectangle.
    for tri in triangles:
        x, y, z = zip(*(vertices[i] for i in tri))
        if (max(y) > .200001 and min(x) <= .55 and max(x) >= -.55 and
                min(z) <= .95 and max(z) >= -.25):
            raise ValueError(f"Obstruction above deck near {vertices[tri[0]]}")
    for x in (-.55, 0, .55):
        for z in (-.25, .35, .95):
            if height(x, z) != .20:
                raise ValueError("Incorrect deck height")
    print("Clear deck X ±0.55, Z -0.25 to 0.95, Y 0.20, both runners and four grounded hooves")


def check(path):
    data = path.read_bytes()
    if struct.unpack_from("<4sII", data) != (b"glTF", 2, len(data)) or len(data) >= 1_500_000:
        raise ValueError(f"Invalid or oversized GLB {path.name}")
    if any(b"/" + part + b"/" in data for part in (b"home", b"Users")):
        raise ValueError(f"Embedded machine path in {path.name}")
    length = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + length])
    if doc["nodes"] != [{"name": path.stem, "mesh": 0}]:
        raise ValueError(f"Unexpected node transform in {path.name}")
    single = path.stem == "reindeer_mount"
    lights = {RUBY} if single else {AMBER, WARM, LAMP}
    emitted = {mat["name"]: mat for mat in doc["materials"] if "emissiveFactor" in mat}
    if emitted.keys() != lights:
        raise ValueError(f"Wrong light channels {list(emitted)}")
    for name, mat in emitted.items():
        code, _, _, energy = MATERIALS[name]
        strength = mat["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"]
        if not all(isclose(a, b, abs_tol=1e-6) for a, b in zip(
                [*mat["emissiveFactor"], strength], [*rgb(code)[:3], energy], strict=True)):
            raise ValueError(f"Incorrect light output for {name}")

    mesh = load(path)
    count = len(mesh.loop_triangles)
    materials = [mat.name for mat in mesh.materials]
    vertices = [V((v.co.x, v.co.z, -v.co.y)) for v in mesh.vertices]
    bounds = extents(vertices)
    print(path.name, len(data), "bytes", count, "triangles", bounds, materials, flush=True)
    if not lights.issubset(materials) or not mesh.color_attributes:
        raise ValueError(f"Lost materials or vertex colors in {path.name}")
    verify_normals(mesh)
    if single:
        if not 3000 <= count <= 5200 or bounds != [(-.78, .78), (0, 2.68), (-2.05, 1.05)]:
            raise ValueError("Invalid cavalry mesh size")
    elif not 4000 <= count <= 6800 or bounds != [(-1.18, 1.18), (0, 2.278), (-3.5, 2.1)]:
        raise ValueError("Invalid war sled mesh size")
    verify_fit(mesh, vertices, single)


def preview(path, directory, angle, width):
    load(path)
    single = path.stem == "reindeer_mount"
    night = angle == "twilight"
    side = angle == "side"
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 16 if width >= 1000 else 5
    scene.cycles.max_bounces = 4
    scene.cycles.use_denoising = True
    scene.render.resolution_x = width
    scene.render.resolution_y = round(width * (.91 if single else (.56 if side else .68)))
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.world = bpy.data.worlds.new("Studio")
    scene.world.color = (.15, .23, .49) if night else (.51, .58, .72)
    center = blender((0, 1.33, -.5 if side else -.418) if single else (0, 1.08, -.7))
    camera = bpy.data.objects.new("Preview", bpy.data.cameras.new("Lens"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.type = "ORTHO"
    span = (3.6 if side else 3.74) if single else (6.45 if side else 6.94)
    if angle == "deck":
        # Look past the stern cargo into the footwell and along the drawbar.
        center = blender((0, .85, -.61))
        eye = (-.35, 1.86, .11)
        span = 6.52
    elif side:
        eye = (-1, .105 if single else .05, 0)
    elif night:
        eye = (1, .54, -.944)
    else:
        eye = (1, .386, -.83) if single else (-1, .518, -.892)
    camera.data.ortho_scale = span
    camera.location = center + blender(eye).normalized() * span * 4
    camera.rotation_euler = (center - camera.location).to_track_quat("-Z", "Y").to_euler()

    def softbox(position, power, size, color):
        data = bpy.data.lights.new("Softbox", "AREA")
        data.shape = "DISK"
        data.size = span * size
        data.energy = power * span ** 2
        data.color = color
        light = bpy.data.objects.new("Softbox", data)
        scene.collection.objects.link(light)
        light.location = center + blender(position) * span
        light.rotation_euler = (center - light.location).to_track_quat("-Z", "Y").to_euler()

    key = 1 if single and not side else -1
    softbox((.68 * key, .86, -.67), 2.3 if night else 14, .72, (.5, .69, 1) if night else (1, .81, .64))
    softbox((-.78 * key, .3, -.52), 2.55 if night else 7, .91, (.72, .85, 1))
    softbox((-.23 * key, .71, .94), 6.4 if night else 17, .52, (.61, .82, 1))
    softbox((.63 * key, .13, .27), .58 if night else 2.5, .36, (1, .71, .42))
    if night:
        softbox((.39, .24, .67), 2.42, .61, (1, .63, .4))
    bpy.ops.mesh.primitive_plane_add(size=span * 100, location=(0, 0, -.002))
    ground = bpy.data.materials.new("Studio floor")
    ground.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = rgb(
        "16233C" if night else "50647A")
    bpy.context.object.data.materials.append(ground)
    if night:
        graph = bpy.data.node_groups.new("Glow", "CompositorNodeTree")
        scene.compositor_effects.new("Lantern halo").node_group = graph
        graph.interface.new_socket(name="Image", in_out="OUTPUT", socket_type="NodeSocketColor")
        source = graph.nodes.new("CompositorNodeRLayers")
        glow = graph.nodes.new("CompositorNodeGlare")
        for key, val in (("Type", "Fog Glow"), ("Quality", "High"), ("Threshold", .65),
                         ("Size", .49), ("Strength", 2.85)):
            glow.inputs[key].default_value = val
        output = graph.nodes.new("NodeGroupOutput")
        graph.links.new(source.outputs["Image"], glow.inputs["Image"])
        graph.links.new(glow.outputs["Image"], output.inputs["Image"])
    directory.mkdir(parents=True, exist_ok=True)
    scene.render.filepath = str(directory.resolve() / f"{path.stem}_{angle}.png")
    bpy.ops.render.render(write_still=True)


def main():
    builds = {"reindeer_mount": mount, "dwarven_war_sled": sled}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--preview-dir", type=Path)
    parser.add_argument("--preview-width", type=int, default=1440)
    parser.add_argument("--only", choices=builds)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    args.out_dir.mkdir(parents=True, exist_ok=True)
    for name, build in builds.items():
        if args.only and name != args.only:
            continue
        path = export(name, build, args.out_dir)
        check(path)
        if args.preview_dir:
            views = ("side", "hero") if name == "reindeer_mount" else ("side", "hero", "twilight", "deck")
            for view in views:
                preview(path, args.preview_dir, view, args.preview_width)


if __name__ == "__main__":
    main()
