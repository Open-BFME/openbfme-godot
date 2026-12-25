"""Build and check the Christmas arms in Blender 5.3.

blender --background --factory-startup --python-exit-code 1 --python gen_weapons.py \
    -- --out-dir ../assets/models [--preview-dir <external directory>]

Coordinates below are glTF metres, Y up, Z facing the viewer. One static
mesh per weapon. Stripes, inlays and small ornaments use the same geometry
and corner colors at runtime as they do in the optional studio renders.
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
from mathutils import Matrix, Vector as V


X, Y, Z = V((1, 0, 0)), V((0, 1, 0)), V((0, 0, 1))
GOLD, STEEL, EDGE, IRON = "BurnishedGold", "FrostSteel", "IceEdge", "BluedIron"
MINT, RUBY, HIDE = "Peppermint", "RubyLacquer", "OxbloodLeather"
OAK, FIR, SNOW, BOW = "WinterOak", "Evergreen", "Hoarfrost", "CrimsonSatin"
STAR, LIGHT = "StarTopper", "FairyLight_Warm"

# sRGB base, metallic, roughness, optional sRGB emission and strength.
FINISH = {
    GOLD: ("DDA832", 0.88, 0.25),
    STEEL: ("DCE4EE", 0.88, 0.22),
    EDGE: ("C6D2E0", 0.88, 0.26),
    IRON: ("384455", 0.80, 0.31),
    MINT: ("FFF6E7", 0.07, 0.21),
    RUBY: ("E0162D", 0.18, 0.23),
    HIDE: ("9B1623", 0, 0.51),
    OAK: ("3D2818", 0, 0.60),
    FIR: ("26734D", 0, 0.61),
    SNOW: ("EFFAFF", 0, 0.71),
    BOW: ("E2142A", 0.14, 0.36),
    STAR: ("FFD860", 0.7, 0.2, "FFE070", 4.0),
    LIGHT: ("FFE4A0", 0, 0.2, "FFE4A0", 3.2),
}


@lru_cache(None)
def linear(rgb):
    def channel(i):
        c = int(rgb[i:i + 2], 16) / 255
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

    return tuple(channel(i) for i in (0, 2, 4)) + (1,)


def material(name):
    color, metal, rough, *light = FINISH[name]
    mat = bpy.data.materials.new(name)
    mat.use_backface_culling = True
    shader = mat.node_tree.nodes["Principled BSDF"].inputs
    shader["Base Color"].default_value = linear(color)
    shader["Metallic"].default_value = metal
    shader["Roughness"].default_value = rough
    if light:
        shader["Emission Color"].default_value = linear(light[0])
        shader["Emission Strength"].default_value = light[1]
    return mat


def tint(name, value):
    """Multiply the material by a linear value or an sRGB swatch."""
    return name, linear(value) if isinstance(value, str) else (value, value, value, 1)


def blender(p):
    return V((p[0], -p[2], p[1]))


def ring(p, u, v, n, phase=0):
    return [p + u * cos(phase + tau * i / n) + v * sin(phase + tau * i / n) for i in range(n)]


class Model:
    def __init__(self):
        self.points = []
        self.faces = []
        self.coats = []

    def loft(self, rows, paint, smooth=False, folded=False):
        """Join successive rings, finishing each end with a cap or a pole.

        A paint callback receives the longitudinal interval and facet index.
        Each shell is wound separately so mirrored details can share profiles.
        """
        first = len(self.faces)
        rings = []
        for row in rows:
            rings.append(list(range(len(self.points), len(self.points) + len(row))))
            self.points.extend(row)

        def add(face, i, j, soft=False):
            coat = paint(i, j) if callable(paint) else paint
            self.faces.append(face)
            self.coats.append((tint(coat, 1) if isinstance(coat, str) else coat,
                               soft(i, j) if callable(soft) else soft))

        if len(rings[0]) > 1:
            add(rings[0][::-1], 0, 0)
        if folded:
            # Split the end along the notch. Match both sides of the cloth
            # below so Blender cannot choose diagonals that cross the fold.
            a, b, c, d = rings[-1]
            add([a, b, d], len(rings) - 2, 0)
            add([b, c, d], len(rings) - 2, 1)
        elif len(rings[-1]) > 1:
            add(rings[-1], len(rings) - 2, 0)
        for i, (a, b) in enumerate(zip(rings, rings[1:])):
            count = max(len(a), len(b))
            for j in range(count):
                k = (j + 1) % count
                if folded:
                    quad = [a[j], a[k], b[k], b[j]]
                    if j >= 2:
                        quad = quad[1:] + quad[:1]
                    add(quad[:3], i, j)
                    add([quad[0], quad[2], quad[3]], i, j)
                else:
                    add((a if len(a) == 1 else [a[j], a[k]]) +
                        (b if len(b) == 1 else [b[k], b[j]]), i, j, smooth)

        volume = 0
        origin = rows[0][0]
        for f in self.faces[first:]:
            a, *rest = (self.points[j] - origin for j in f)
            volume += sum(a.dot(b.cross(c)) for b, c in zip(rest, rest[1:]))
        if abs(volume) < 1e-12:
            raise ValueError(f"Collapsed shell at {origin}")
        if volume < 0:
            for f in self.faces[first:]:
                f.reverse()

    def turn(self, profile, sides, paint, smooth=False, phase=0):
        """Lathe around the haft. Profile entries are (height, radius)."""
        self.loft([ring(Y * y, X * r, Z * r, sides, phase) if r else [Y * y]
                   for y, r in profile], paint, smooth)

    def gem(self, p, size, paint=RUBY, sides=5, smooth=True):
        u, v, w = (a * r for a, r in zip((X, Y, Z), size))
        self.loft([[p - w], ring(p - 0.37 * w, u, v, sides),
                   ring(p + 0.48 * w, u * 0.92, v * 0.92, sides, pi / sides),
                   [p + w]], paint, smooth)

    def mesh(self, name):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata([blender(p) for p in self.points], [], self.faces)
        mesh.set_sharp_from_angle(angle=1.52)
        pigment = mesh.color_attributes.new("Pigment", "FLOAT_COLOR", "CORNER")
        slots = {}
        for poly, ((finish, color), soft) in zip(mesh.polygons, self.coats, strict=True):
            if finish not in slots:
                slots[finish] = len(slots)
                mesh.materials.append(material(finish))
            poly.material_index = slots[finish]
            poly.use_smooth = soft
            for corner in poly.loop_indices:
                p = self.points[mesh.loops[corner].vertex_index]
                pigment.data[corner].color = color(p) if callable(color) else color
        if mesh.validate(verbose=True):
            raise ValueError(f"Invalid mesh in {name}")
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.collection.objects.link(obj)
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)
        return len(mesh.loop_triangles)


def bell(m, center, radius, sides=4):
    """Four keyhole slots flare open below a rolled brass equator."""
    rows = [[center - radius * Y]]
    for y, r, slot in ((-0.86, 0.53, 0.083), (-0.63, 0.79, 0.050),
                       (-0.48, 0.89, 0.19), (-0.31, 0.96, 0.066),
                       (-0.08, 1.045, 0.12), (0.08, 1.045, 0.12),
                       (0.16, 0.96, 0.12), (0.65, 0.77, 0.12), (0.94, 0.38, 0.12)):
        row = []
        for i in range(4):
            for j in range(sides):
                a = i * pi / 2 + (-slot if j == 0 else slot + (j - 1) * (pi / 2 - 2 * slot) / (sides - 1))
                row.append(center + radius * (Y * y + (Z * cos(a) + X * sin(a)) * r))
        rows.append(row)

    def paint(i, j):
        if i < 4 and j % sides == 0:
            return tint(IRON, 0.08)
        return tint(GOLD, 0.52 if i in (4, 6) else 1)

    m.loft(rows, paint, True)


def sword():
    m = Model()
    # From one cutting edge to the other, the two sloping enamel facets
    # meet a recessed steel channel between very narrow gilt shoulders.
    half = [(-1, 0), (-0.745, 0.031), (-0.128, 0.048), (-0.084, 0.040)]
    section = half + [(-x, z) for x, z in reversed(half)]
    section += [(-x, -z) for x, z in section[1:-1]]
    rows, bands = [], []

    def course(y, skew, width, shade):
        rows.append([V((x * width, y + skew * x * (1 if z > 0 else -1 if z < 0 else 0),
                        z * (0.5 + 3.5 * width))) for x, z in section])
        bands.append(shade)

    red = tint(MINT, "DC1029")
    course(0.27, 0, 0.149, tint(STEEL, 0.56))
    for i in range(7):
        stripes = [(0, red), (0.125, MINT)]
        if i % 2:
            stripes += [(0.154, red), (0.176, MINT)]
        for offset, coat in stripes:
            y = 0.46 + 0.306 * i + offset
            course(y, 0.092, 0.151 - y * 0.016, coat)
    course(2.59, 0.036, 0.094, STEEL)
    rows.append([Y * 2.85])

    def stripe(i, j):
        facet = j % 7
        if facet in (0, 6):
            return STEEL
        if facet in (2, 4):
            return GOLD
        if facet == 3:
            return tint(STEEL, 0.29)
        return bands[i]

    m.loft(rows, stripe)

    # Swaged gold holly leaves, with a dark fold under each thorn.
    for hand in (-1, 1):
        leaf = [(0.018, 0.292, 0.115, 0.086, 0.060),
                (0.085, 0.291, 0.096, 0.119, 0.074),
                (0.121, 0.284, 0.126, 0.145, 0.072),
                (0.155, 0.258, 0.049, 0.048, 0.050),
                (0.21, 0.25, 0.055, 0.065, 0.061),
                (0.277, 0.235, 0.107, 0.107, 0.059),
                (0.302, 0.226, 0.041, 0.040, 0.038),
                (0.373, 0.214, 0.046, 0.041, 0.046),
                (0.435, 0.222, 0.083, 0.080, 0.044),
                (0.444, 0.225, 0.031, 0.034, 0.030)]
        rows = [[V((hand * x, y + up, 0)), V((hand * x, y, d)),
                 V((hand * x, y - down, 0)), V((hand * x, y, -d))]
                for x, y, up, down, d in leaf]
        m.loft(rows + [[V((hand * 0.52, 0.27, 0))]],
               lambda i, j: tint(GOLD, (1, 0.49, 0.93, 0.62)[j] if i % 3 != 2 else 0.54))
        for face in (-1, 1):
            # Dark green cloisonné inset running along the spine.
            inlay = []
            for x, y, d, w in ((0.06, 0.288, 0.070, 0), (0.12, 0.283, 0.073, 0.033),
                               (0.155, 0.258, 0.052, 0.013), (0.214, 0.25, 0.062, 0.021),
                               (0.28, 0.235, 0.059, 0.028), (0.302, 0.226, 0.040, 0.008),
                               (0.434, 0.222, 0.044, 0)):
                p = V((hand * x, y, face * d))
                inlay.append([p + Y * w - Z * face * w * 0.33, p + Z * face * 0.008,
                              p - Y * w - Z * face * w * 0.33, p - Z * face * 0.023] if w else [p])
            m.loft(inlay, lambda i, j: tint(MINT, "19634B") if j == 0 else GOLD)

    for face in (-1, 1):
        center = V((0, 0.30, face * 0.060))
        bezel = [(0, 0.29), (0.052, 0.113), (0.154, 0.024), (0.105, -0.036),
                 (0, -0.133), (-0.105, -0.036), (-0.154, 0.024), (-0.052, 0.113)]
        m.loft([[center - Z * face * 0.065],
                [center + X * x + Y * y - Z * face * 0.022 for x, y in bezel],
                [center + (X * x + Y * y) * 0.76 + Z * face * 0.018 for x, y in bezel],
                [center + Z * face * 0.050]], lambda i, j: (IRON, GOLD, tint(GOLD, 0.46))[i])
        for x, y in ((0, 0.072), (-0.051, -0.01), (0.051, -0.01)):
            m.gem(center + X * x + Y * y + Z * face * 0.035, (0.049, 0.052, 0.045), RUBY, 5)

    grip = [(-0.235, 0.056)]
    for i in range(8):
        y = -0.216 + i * 0.058
        r = 0.060 + 0.008 * (y / 0.22) ** 2
        grip.extend([(y, r + 0.008), (y + 0.039, r)])
    m.turn(grip, 8, lambda i, j: tint(HIDE, 0.44 if i % 2 == 0 else 1), True)
    for sign in (-1, 1):
        m.turn([(sign * y, r) for y, r in ((0.189, 0.067), (0.200, 0.082), (0.218, 0.078),
                                            (0.228, 0.093), (0.261, 0.079))],
               10, lambda i, j: IRON if i == 1 else GOLD)
    bell(m, Y * -0.346, 0.104, 3)
    return m


def spiral(m, low, high, turns, surface, section, colors, steps=8):
    """Sweep a ribbon along the actual shaft. Section pairs are axial and radial offsets."""
    rows = []
    for i in range(round(turns * steps) + 1):
        a = pi + tau * i / steps
        radial = X * sin(a) + Z * cos(a)
        y = low + (high - low) * i / (turns * steps)
        rows.append([surface(y + dy, radial) + radial * dr for dy, dr in section])
    m.loft(rows, lambda i, j: colors[j], lambda i, j: 1 <= j < len(colors) - 2)


def pine(m, base, axis, width, depth, shade, frost=False):
    """Three rigid tips with a raised spine and shaded undersides."""
    outline = [(0, 0), (0.73, -1), (0.54, -0.24), (1, 0), (0.50, 0.25), (0.83, 1)]
    rim = [base + axis * a + width * b for a, b in outline]
    mid = base + axis * 0.45

    def paint(i, j):
        if frost and i == 1 and j in (1, 2, 4):
            return SNOW
        return tint(FIR, shade * (0.48 if not i else (1, 0.54, 1, 0.79, 0.66, 0.91)[j]))

    m.loft([[mid - depth * 0.85], rim, [mid + depth]], paint)


def streamer(m, center, side, scale, length):
    """Folded pennant with a gilt hem and swallowtail cut."""
    rows = []
    for x, y, z, w, rise in ((0.028, 0.03, 0, 0.036, 0.008), (0.117, -0.083, 0.043, 0.049, 0.023),
                              (0.159, -0.182, 0.012, 0.055, 0.009),
                              (0.197, -0.252, 0.029, 0.067, 0.019),
                              (0.205, -0.266, 0.031, 0.069, 0.021),
                              (0.248, -0.351, 0.026, 0.080, 0.025)):
        p = center + V((side * x, y * length, z)) * scale
        cross = V((side * w, rise, rise * 0.5)) * scale
        notch = Y * (0.055 * scale * length) if y < -0.34 else V()
        rows.append([p - cross, p + notch + Z * (0.016 * scale), p + cross,
                     p + notch - Z * (0.016 * scale)])
    m.loft(rows, lambda i, j: GOLD if i == 3 else tint(BOW, (0.68, 1, 0.53, 0.40)[j]), folded=True)


def axe_head(m, side):
    # The socket, bevel and inlaid cheek have independent contours so that
    # the two swept horns stay sharp where the wide cheek turns inward.
    outline = [(0.04, 0.160), (0.235, 0.18), (0.340, 0.285), (0.336, 0.336),
               (0.454, 0.416), (0.51, 0.580), (0.725, 0.44),
               (0.852, 0.236), (0.9, 0)]
    cheek = [(0.07, 0.117), (0.257, 0.131), (0.39, 0.245), (0.414, 0.306),
             (0.50, 0.37), (0.532, 0.465), (0.626, 0.336),
             (0.712, 0.18), (0.742, 0)]

    def contour(profile, scale, depth):
        return [V((side * (0.503 + (x - 0.503) * scale), 2.05 + y * scale, depth))
                for x, y in profile + [(x, -y) for x, y in reversed(profile[:-1])]]

    courses = [contour(cheek, 0.72, 0.091), contour(cheek, 0.82, 0.098),
               contour(cheek, 0.915, 0.089), contour(cheek, 1, 0.095)]
    middle = contour(outline, 1, 0)
    finishes = [tint(RUBY, 0.54), GOLD, IRON, EDGE]
    rows = [[V((side * 0.503, 2.05, 0.117))]] + courses + [middle]
    rows.extend([[V((p.x, p.y, -p.z)) for p in row] for row in reversed(rows[:-1])])

    def bevel(i, j):
        band = min(i, 9 - i)
        if band == 4:
            return EDGE if 5 <= j <= 10 else tint(EDGE, 0.52)
        return finishes[band]

    m.loft(rows, bevel)

    # Engraved angular script. Each folded stroke has a dark counterface.
    for face in (-1, 1):
        for x, y, sx, sy in ((0.411, 0, 0.130, 0.090),
                             (0.564, 0.144, 0.073, 0.096), (0.564, -0.144, 0.073, -0.096)):
            p = V((side * x, 2.05 + y, face * (0.119 if x == 0.411 else 0.112)))
            u, v, d = X * side * sx, Y * sy, Z * face * 0.011
            m.loft([[p - u * 0.43 - v - d],
                    [p + u * 0.68, p + u * 0.42 + d, p + u * 0.04, p + u * 0.42 - d * 2],
                    [p - u * 0.43 + v - d]], GOLD)
        for x, u, v in ((0.356, X * 0.163, Y * 0.016), (0.553, Y * 0.241, X * 0.019)):
            p = V((side * x, 2.05, face * 0.111))
            m.loft([[p - Z * face * 0.030], ring(p, u, v, 4), [p + Z * face * 0.018]], GOLD)
        p = V((side * 0.563, 2.05, face * 0.115))
        m.loft([[p - Z * face * 0.028], ring(p, X * 0.061, Y * 0.080, 4),
                [p + Z * face * 0.037]], GOLD)


def battleaxe():
    m = Model()
    # Iron heel, bare winter oak, ivory inlay and the reinforced top socket.
    profile = [(-0.65, 0.048), (-0.588, 0.116), (-0.55, 0.108), (-0.521, 0.114),
               (-0.49, 0.088), (-0.337, 0.080), (-0.309, 0.093), (-0.282, 0.080),
               (1.30, 0.080), (1.328, 0.096), (1.365, 0.091), (1.51, 0.09), (1.74, 0.102)]
    coats = [IRON, EDGE, GOLD, IRON, OAK, IRON, GOLD, MINT, GOLD, IRON, OAK, IRON]
    m.turn(profile, 8, lambda i, j: coats[i], True)
    spiral(m, -0.239, 1.255, 5, lambda y, r: Y * y + r * 0.08,
           [(-0.064, -0.009), (-0.063, 0.0035), (0.065, 0.0035), (0.066, -0.009)],
           [RUBY, tint(MINT, "E00922"), RUBY, RUBY])
    for side in (-1, 1):
        axe_head(m, side)
    socket = [(1.58, 0.122), (1.64, 0.162), (1.705, 0.125), (1.74, 0.151),
              (1.816, 0.126), (2.269, 0.126), (2.305, 0.153), (2.35, 0.128),
              (2.384, 0.068), (2.432, 0.118), (2.65, 0)]
    coats = [IRON, GOLD, IRON, GOLD, IRON, GOLD, IRON, GOLD, EDGE, EDGE]
    m.turn(socket, 8, lambda i, j: coats[i])
    for face in (-1, 1):
        p = V((0, 2.05, face * 0.118))
        m.loft([[p - Z * face * 0.10], ring(p, X * 0.19, Y * 0.26, 4),
                ring(p + Z * face * 0.052, X * 0.12, Y * 0.189, 4),
                [p + Z * face * 0.064]], lambda i, j: (IRON, GOLD, IRON)[i])
        m.gem(p + Z * face * 0.055, (0.087, 0.136, 0.043), RUBY, 4, False)
        for side in (-1, 1):
            for i in range(3):
                base = V((side * 0.019, 1.573 - i * 0.027, face * 0.068))
                along = V((side * (0.223 + i * 0.037), 0.171 - 0.116 * i, face * 0.042))
                across = V((side * (0.05 - 0.03 * i), -0.10, 0.009))
                pine(m, base, along, across, Z * face * 0.053, (0.80, 0.49, 1)[i])
        for x, y in ((0, 1.619), (-0.078, 1.573), (0.078, 1.573)):
            m.gem(V((x, y, face * 0.137)), (0.044, 0.048, 0.045))
    for side in (-1, 1):
        streamer(m, V((0, 1.48, 0.098)), side, 0.98, 1.08 if side > 0 else 0.81)
    m.turn([(1.404, 0.093), (1.427, 0.12), (1.502, 0.117), (1.526, 0.094)],
           8, lambda i, j: BOW if i == 1 else GOLD)
    m.gem(V((0, 1.473, 0.125)), (0.091, 0.075, 0.055), BOW)
    return m


def winter_star(m, center, radii, depth, face, light=False):
    """Eight chased rays with ridges running from the boss to the tips."""
    rim = []
    for i in range(16):
        a = i * pi / 8
        radius = radii[i // 2] if i % 2 == 0 else min(radii) * 0.48
        rim.append((Y * cos(a) + X * sin(a)) * radius)
    rows = [[center - Z * depth * 0.74], [center + p for p in rim],
            [center + p * 0.86 + Z * depth * 0.24 for p in rim],
            [center + Z * depth]]
    if light:
        rows.insert(1, [center + p * 0.86 - Z * depth * 0.22 for p in rim])

    def chase(i, j):
        if light and i in (0, 3):
            return STAR if j % 2 == (0 if i else 1) else GOLD
        if not light and i == 2:
            return tint(face, 1 if j % 2 == 0 else 0.57)
        return tint(GOLD, 0.60 if j % 2 else 1)

    m.loft(rows, chase)


def crown(m):
    # The side tines sweep around the long rays. Two shorter tines turn in
    # front and behind, catching the foot of the star between their tips.
    for k in range(4):
        side = k % 2 == 0
        span = [(1.35, 0.070, -0.91, 0.051), (1.51, 0.15, -0.63, 0.076),
                (1.635, 0.285, -0.41, 0.054), (1.84, 0.408, -0.18, 0.043),
                (2.09, 0.458, 0.05, 0.036), (2.295, 0.419, 0.25, 0.028),
                (2.428, 0.308, 0.48, 0.023), (2.466, 0.201, 0.68, 0)]
        if not side:
            span = [(1.35, 0.07, -0.91, 0.051), (1.52, 0.15, -0.67, 0.060),
                    (1.68, 0.25, -0.53, 0.043), (1.81, 0.229, -0.31, 0.039),
                    (1.911, 0.12, 0.12, 0.029), (1.926, 0.022, 0.4, 0)]
        rows, path = [], []
        for y, r, twist, width in span:
            a = k * pi / 2 + twist
            radial = X * cos(a) + Z * sin(a)
            path.append(Y * y + radial * r)
        for i, ((y, r, twist, w), p) in enumerate(zip(span, path)):
            if not w:
                rows.append([p])
                continue
            tangent = (path[i + 1] - path[max(0, i - 1)]).normalized()
            a = k * pi / 2 + twist
            u = tangent.cross(X * -sin(a) + Z * cos(a)).normalized()
            v = tangent.cross(u)
            rows.append(ring(p, u * w, v * w, 5, 0.48 + 0.24 * i))
        m.loft(rows, lambda i, j: GOLD if j == 2 or i == len(span) - 2 else IRON)
        for j in range(1, 5 if side else 4):
            p, q = path[j], path[j + 1]
            outward = (p - Y * p.y).normalized()
            forward = Y.cross(outward)
            axis = (q - p) * 0.78 + outward * 0.111 + Y * 0.096
            cross = Y.cross(forward).normalized() * 0.076 + Y * 0.045
            pine(m, p, axis, cross, forward * 0.048, 1 if j % 2 else 0.69, True)
            if side:
                pine(m, p.lerp(q, 0.4), axis * 0.61 + outward * 0.066 + Z * 0.083,
                     cross * 0.84, Z * 0.043, 0.92, j % 2 == 0)

    for hand in (-1, 1):
        # Brass drops hung from opposite shoulders. A dark lower rim
        # separates the clapper from the flared bell.
        p = V((hand * 0.33, 1.43, -hand * 0.099))
        rows = [ring(p + Y * y, X * r, Z * r, 7) for y, r in
                ((-0.069, 0.069), (-0.05, 0.084), (-0.012, 0.057),
                 (0.043, 0.047), (0.067, 0.019), (0.28, 0.009))]
        m.loft(rows, lambda i, j: tint(GOLD, 0.52 if i == 0 else 1), True)
        m.gem(p - Y * 0.068, (0.029, 0.031, 0.029), GOLD, 4)
        m.gem(p + Y * 0.174, (0.024, 0.052, 0.024), GOLD, 4, False)

    m.turn([(1.446, 0.080), (1.535, 0.105), (1.635, 0.042), (1.831, 0.019)],
           6, lambda i, j: GOLD if i != 1 else IRON)
    winter_star(m, Y * 2.142, [0.558, 0.287, 0.375, 0.263, 0.474, 0.263, 0.375, 0.287],
                0.13, GOLD, light=True)


def staff():
    m = Model()
    # Height, lateral offset, fore-aft offset, thickness. Keep the grip
    # straight as the oak twists around knots near the root and crown.
    knots = [(-1.97, 0, 0, 0.065), (-1.81, 0, 0, 0.068), (-1.59, 0.039, 0.020, 0.056),
             (-1.46, 0.042, 0.039, 0.079), (-1.34, 0.013, 0.043, 0.061),
             (-0.98, -0.038, 0.016, 0.058), (-0.85, -0.034, -0.008, 0.070),
             (-0.52, 0, 0, 0.067), (-0.20, 0, 0, 0.062), (0.20, 0, 0, 0.062),
             (0.41, 0.026, 0.017, 0.080), (0.55, 0.011, 0.040, 0.070),
             (0.81, -0.052, 0.047, 0.083), (0.935, -0.068, 0.024, 0.106),
             (1.06, -0.036, 0.010, 0.086), (1.21, 0.016, 0, 0.099),
             (1.37, 0, 0, 0.118), (1.455, 0, 0, 0.096)]

    def wood(y, radial):
        for (a, x, z, r), (b, u, v, s) in zip(knots, knots[1:]):
            if a <= y <= b:
                f = (y - a) / (b - a)
                return V((x + f * (u - x), y, z + f * (v - z))) + radial * (r + f * (s - r))
        raise ValueError(f"Ribbon outside oak at {y}")

    def bark(i, j):
        return tint(OAK, (0.83, 1, 0.54, 0.97, 0.69, 0.44, 0.86, 0.61)[j])

    rows = []
    for i, (y, x, z, r) in enumerate(knots):
        rows.append([wood(y, radial * (1 + 0.075 * sin(i + j * 7)))
                     for j, radial in enumerate(ring(V(), X, Z, 8, i * 0.228))])
    m.loft(rows, bark)
    # Raised knots lean out of the grain. A cap of old snow breaks
    # irregularly over the cut end of each twig.
    for y, a, length in ((-1.50, 1.24, 0.82), (-0.80, -1.03, 0.70),
                         (0.384, 1.30, 0.81), (1.047, -1.32, 1.23), (0.88, 3.01, 0.96)):
        radial = X * sin(a) + Z * cos(a)
        u = Y.cross(radial)
        rows = [[wood(y - 0.222 * length, radial * 0.65)]]
        for dy, r, out in ((-0.108, 0.032, 0.004), (-0.059, 0.044, 0.019),
                           (-0.019, 0.046, 0.032), (0.007, 0.025, 0.032)):
            p = wood(y + dy * length, radial) + radial * out * length
            row = ring(p, u * r * length, (radial - Y * 0.21) * r * length, 5)
            if dy == -0.019:
                row[1] -= Y * 0.020 * length
                row[3] -= Y * 0.009 * length
            rows.append(row)
        rows.append([wood(y + 0.023 * length, radial) + radial * 0.032 * length])
        m.loft(rows, lambda i, j: SNOW if i >= 3 else tint(OAK, 0.53 if j % 2 else 1))

    spiral(m, -1.782, 1.305, 5, wood,
           [(-0.058, -0.028), (-0.059, 0.017), (0.037, 0.018), (0.060, 0.016), (0.058, -0.028)],
           [tint(BOW, 0.34), BOW, GOLD, GOLD, BOW])
    m.turn([(-2.10, 0.032), (-2.02, 0.083), (-1.924, 0.087), (-1.904, 0.095),
            (-1.873, 0.089), (-1.824, 0.079)], 8, lambda i, j: GOLD if i in (0, 3) else IRON)
    m.turn([(1.25, 0.105), (1.297, 0.145), (1.35, 0.143), (1.38, 0.161), (1.424, 0.127)],
           8, lambda i, j: GOLD if i != 1 else IRON)
    crown(m)
    return m


def holly(m, p, axis, cross):
    """Serrated holly leaf with a folded, waxy upper surface."""
    half = [(0, 0), (0.31, 1.10), (0.43, 0.57), (0.74, 0.91), (0.71, 0.35), (1, 0)]
    outline = half + [(u, -v) for u, v in reversed(half[1:-1])]
    rim = [p + axis * a + cross * b for a, b in outline]
    mid = p + axis * 0.52
    m.loft([[mid - Z * 0.026], rim, [mid + Z * 0.042]],
           lambda i, j: tint(FIR, (0.87 if j % 2 else 0.57) if i else 0.33))


def shield_bow(m):
    center = V((0, 0.871, 0.231))
    for side in (-1, 1):
        streamer(m, center - Z * 0.032, side, 1.05, 1.10 if side == 1 else 0.92)
        rows = []
        for x, y, w, d, rise in ((0.02, 0, 0.052, 0.021, 0), (0.159, 0.035, 0.104, 0.053, 0.004),
                                 (0.282, 0.045, 0.144, 0.062, -0.019),
                                 (0.298, 0.043, 0.141, 0.061, -0.020),
                                 (0.347, 0.043, 0.132, 0.046, -0.024),
                                 (0.375, 0.042, 0.091, 0.011, -0.033)):
            p = center + V((side * x, y, rise))
            rows.append([p - Y * w, p - Y * w * 0.35 + Z * d, p + Y * w * 0.1 + Z * d * 0.54,
                         p + Y * w * 0.61 + Z * d * 0.89, p + Y * w, p - Z * d])
        m.loft(rows, lambda i, j: GOLD if i == 2 else tint(BOW, (0.64, 1, 0.51, 1, 0.38, 0.34)[j]))
    m.gem(center + Z * 0.017, (0.105, 0.112, 0.064), BOW, 5)


def shield():
    m = Model()
    arc = [(0, 1.10), (0.347, 1.061), (0.678, 0.961), (0.884, 0.781), (0.950, 0.520),
           (0.946, 0.137), (0.892, -0.208), (0.765, -0.544), (0.575, -0.819),
           (0.318, -1.037), (0, -1.2)]
    outline = [V((x, y, 0)) for x, y in arc + [(-x, y) for x, y in reversed(arc[1:-1])]]
    profile = [(0.969, 0.09), (1, 0.112), (1, 0.137), (0.972, 0.161), (0.885, 0.161),
               (0.861, 0.151), (0.673, 0.176), (0.649, 0.184)]
    rows = [[p * scale + Z * depth for p in outline] for scale, depth in profile] + [[Z * 0.206]]
    coats = [IRON, tint(IRON, 0.63), EDGE, IRON, GOLD, tint(FIR, 0.30), GOLD, RUBY]

    def heraldry(i, j):
        if i == 7:
            return tint(RUBY, (0.60, 0.72, 0.53, 0.68, 0.63)[j % 5])
        return coats[i]

    m.loft(rows, heraldry)
    # A bowed leather handstrap rises into the plate at either end. Its
    # back lies on Z=0 through the grip, leaving the attachment at origin.
    grip = []
    for y, z, w in ((-0.32, 0.095, 0.092), (-0.226, 0, 0.065),
                    (0.226, 0, 0.065), (0.32, 0.095, 0.092)):
        grip.append([V((a * w, y, z + b)) for a, b in ((1, 0), (-1, 0), (-1, 0.041), (1, 0.041))])
    m.loft(grip, lambda i, j: HIDE if i == 1 else IRON)
    for a, b in zip(outline[1:], outline[2:]):
        p = (a + b) * 0.464 + Z * 0.164
        m.loft([[p - Z * 0.02], ring(p, X * 0.032, Y * 0.032, 4), [p + Z * 0.021]], GOLD, True)

    # Eight gold lozenges echo the faceted winter star.
    winter_star(m, Z * 0.206, [0.572, 0.412, 0.552, 0.423, 0.684, 0.423, 0.552, 0.412],
                0.114, GOLD)
    for i in range(8):
        a = pi / 8 + i * pi / 4
        v = X * sin(a) + Y * cos(a)
        p = v * 0.442 + Z * 0.192
        m.loft([[p - Z * 0.022], ring(p, v * 0.096, v.cross(Z) * 0.024, 4),
                [p + Z * 0.026]], GOLD)

    def sprig(t):
        i = int(t)
        return outline[i % 20].lerp(outline[(i + 1) % 20], t - i)

    # The wreath follows the heater outline all the way around the point.
    for i in range(24):
        t = i * 20 / 24
        p = sprig(t)
        tangent = (sprig(t + 0.46) - sprig(t + 19.54)).normalized()
        normal = Z.cross(tangent)
        for side in (-1, 1):
            root = p * 0.772 - tangent * (0.145 + side * 0.032) + Z * 0.152
            along = tangent * (0.328 + 0.043 * sin(i * 4)) + normal * side * 0.083 + Z * 0.086
            across = normal * 0.094 - tangent * side * 0.048 + Z * 0.018
            if side < 0 and i % 4 == 1:
                holly(m, root, along * 1.11, across)
            else:
                pine(m, root, along, across, Z * 0.045, (0.67, 1, 0.48, 0.83)[(i + side) % 4])
    for hand in (-1, 1):
        for t in (2.73, 5.39, 8.20):
            p = sprig(20 - t if hand < 0 else t) * 0.774 + Z * 0.227
            m.loft([[p - Z * 0.075], ring(p + Z * 0.017, X * 0.045, Y * 0.045, 6),
                    [p + Z * 0.062]], LIGHT, True)
        for t in (1.53, 4.0, 6.79, 9.32):
            p = sprig(20 - t if hand < 0 else t) * 0.768 + Z * 0.221
            for dx, dy in ((-0.042, 0.009), (0.035, 0.036), (0.017, -0.046)):
                q = p + X * dx * hand + Y * dy
                m.loft([[q - Z * 0.074], ring(q, X * 0.045, Y * 0.045, 5, 0.38),
                        [q + Z * 0.045]], RUBY, True)
    shield_bow(m)
    return m


def check_shells(mesh):
    """Weld only the export seams on a disposable copy. Check each shell."""
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
        for edge in bm.edges:
            if not edge.is_manifold or not edge.is_contiguous:
                raise ValueError(f"Bad seam or winding at {edge.verts[0].co}")
        unseen = set(bm.faces)
        while unseen:
            queue = [unseen.pop()]
            origin = queue[0].verts[0].co
            volume = 0
            while queue:
                face = queue.pop()
                area = face.calc_area()
                if area <= 0:
                    raise ValueError(f"Collapsed triangle at {face.verts[0].co}")
                volume += face.normal.dot(face.verts[0].co - origin) * area
                for edge in face.edges:
                    for other in edge.link_faces:
                        if other in unseen:
                            queue.append(other)
                            unseen.remove(other)
            if volume <= 0:
                raise ValueError(f"Inward normals at {origin}")
    finally:
        bm.free()


def export(path, build):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    count = build().mesh(path.stem)
    print(f"{path.name} | {count} triangles", flush=True)
    bpy.ops.export_scene.gltf(
        filepath=str(path), export_format="GLB", export_yup=True, export_apply=True,
        export_animations=False, export_texcoords=False, export_vertex_color="ACTIVE",
        export_cameras=False, export_lights=False, use_selection=True, check_existing=False,
    )
    return count


def load(path):
    bpy.ops.import_scene.gltf(filepath=str(path))
    obj, = [o for o in bpy.context.selected_objects if o.type == "MESH"]
    return obj


def verify(path, count, limits, bounds, lights):
    data = path.read_bytes()
    if struct.unpack_from("<4sII", data) != (b"glTF", 2, len(data)) or len(data) >= 1_000_000:
        raise ValueError(f"Wrong GLB header or size in {path.name}")
    if any(b"/" + part + b"/" in data for part in (b"home", b"Users")):
        raise ValueError(f"User path in {path.name}")
    length = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + length])
    if doc["nodes"] != [{"name": path.stem, "mesh": 0}]:
        raise ValueError(f"Unexpected node or transform in {path.name}")
    emitted = {mat["name"]: mat for mat in doc["materials"] if "emissiveFactor" in mat}
    if emitted.keys() != lights:
        raise ValueError(f"Wrong light channels in {path.name}")
    for name, mat in emitted.items():
        color, metal, rough, emission, power = FINISH[name]
        pbr = mat["pbrMetallicRoughness"]
        strength = mat["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"]
        output = (*pbr["baseColorFactor"], pbr["metallicFactor"], pbr["roughnessFactor"],
                  *mat["emissiveFactor"], strength)
        expected = (*linear(color), metal, rough, *linear(emission)[:3], power)
        # Blender stores positions and socket values at single precision.
        if any(not isclose(a, b, abs_tol=1e-6) for a, b in zip(output, expected, strict=True)):
            raise ValueError(f"Wrong PBR values on {name}: {output}")

    bpy.ops.wm.read_factory_settings(use_empty=True)
    obj = load(path)
    mesh = obj.data
    check_shells(mesh)
    for poly in mesh.polygons:
        if any(mesh.corner_normals[i].vector.dot(poly.normal) < 0 for i in poly.loop_indices):
            raise ValueError(f"Shading normal faces into {path.name} at {poly.center}")
    if len(mesh.loop_triangles) != count or not limits[0] <= count <= limits[1]:
        raise ValueError(f"Unexpected triangle count in {path.name}: {count}")
    names = [mat.name for mat in mesh.materials]
    if not lights.issubset(names) or not obj.matrix_world.is_identity:
        raise ValueError(f"Missing lights or displaced grip on {path.name}")
    coords = [(v.co.x, v.co.z, -v.co.y) for v in mesh.vertices]
    actual = [(round(min(c), 6), round(max(c), 6)) for c in zip(*coords)]
    print(path.name, len(data), count, actual, names, flush=True)
    if actual != bounds:
        raise ValueError(f"Expected {bounds} for {path.name}")


def studio(directory, name, width, height, twilight=False):
    """Photograph the imported meshes against a light-absorbing slate panel."""
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 14
    scene.cycles.max_bounces = 4
    scene.cycles.use_denoising = True
    scene.render.resolution_x = round(width * 310)
    scene.render.resolution_y = round(height * 310)
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.world = bpy.data.worlds.new("Studio")
    scene.world.color = (0.133, 0.211, 0.42) if twilight else (0.55, 0.63, 0.75)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Lens"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = max(width, height)
    camera.location = blender((0, 0, 10))
    camera.rotation_euler = (pi / 2, 0, 0)

    def softbox(location, energy, size, color):
        lamp = bpy.data.lights.new("Reflector", "AREA")
        lamp.shape = "RECTANGLE"
        lamp.size, lamp.size_y = size
        lamp.energy = energy
        lamp.color = color
        obj = bpy.data.objects.new("Reflector", lamp)
        scene.collection.objects.link(obj)
        obj.location = blender(location)
        obj.rotation_euler = (-obj.location).to_track_quat("-Z", "Y").to_euler()

    softbox((-3.4, 4.8, 3.8), 130 if twilight else 540, (5, 3),
            (0.43, 0.58, 1) if twilight else (1, 0.86, 0.68))
    softbox((3.5, 1.4, 2.2), 45 if twilight else 195, (1.4, 5), (0.64, 0.82, 1))
    softbox((-3, -1.7, 1.8), 50 if twilight else 78, (1, 3), (1, 0.57, 0.25))
    softbox((0.8, 3.4, -0.20), 170 if twilight else 235, (4, 1), (0.40, 0.67, 1))
    if twilight:
        softbox((0.8, 0.7, 5.2), 49, (4, 6), (0.64, 0.75, 1))
    bpy.ops.mesh.primitive_plane_add(size=35, location=blender((0, 0, -0.47)), rotation=(pi / 2, 0, 0))
    panel = bpy.data.materials.new("Slate")
    inputs = panel.node_tree.nodes["Principled BSDF"].inputs
    inputs["Base Color"].default_value = linear("15244D" if twilight else "324359")
    inputs["Roughness"].default_value = 0.87
    bpy.context.object.data.materials.append(panel)
    graph = bpy.data.node_groups.new("Glow", "CompositorNodeTree")
    scene.compositor_effects.new("Bloom").node_group = graph
    graph.interface.new_socket(name="Image", in_out="OUTPUT", socket_type="NodeSocketColor")
    source = graph.nodes.new("CompositorNodeRLayers")
    glow = graph.nodes.new("CompositorNodeGlare")
    glow.inputs["Type"].default_value = "Fog Glow"
    glow.inputs["Quality"].default_value = "High"
    glow.inputs["Threshold"].default_value = 1.08 if twilight else 2.1
    glow.inputs["Size"].default_value = 0.53 if twilight else 0.31
    glow.inputs["Strength"].default_value = 2.45 if twilight else 0.14
    output = graph.nodes.new("NodeGroupOutput")
    graph.links.new(source.outputs["Image"], glow.inputs["Image"])
    graph.links.new(glow.outputs["Image"], output.inputs["Image"])
    directory.mkdir(parents=True, exist_ok=True)
    scene.render.filepath = str(directory.resolve() / (name + ".png"))
    bpy.ops.render.render(write_still=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", required=True, type=Path)
    parser.add_argument("--preview-dir", type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    args.out_dir.mkdir(parents=True, exist_ok=True)
    assets = (
        ("candy_cane_sword", sword, (900, 1800),
         [(-0.52, 0.52), (-0.45, 2.85), (-0.14, 0.14)], set()),
        ("peppermint_battleaxe", battleaxe, (1000, 2000),
         [(-0.9, 0.9), (-0.65, 2.65), (-0.216, 0.216)], set()),
        ("northpole_staff", staff, (1000, 2000),
         [(-0.602113, 0.602113), (-2.1, 2.7), (-0.352545, 0.352545)], {STAR}),
        ("wreath_shield", shield, (1000, 1800),
         [(-0.95, 0.95), (-1.2, 1.1), (0, 0.32)], {LIGHT}),
    )
    for name, build, limits, bounds, lights in assets:
        path = args.out_dir.resolve() / (name + ".glb")
        verify(path, export(path, build), limits, bounds, lights)
    if args.preview_dir:
        for twilight in (False, True):
            bpy.ops.wm.read_factory_settings(use_empty=True)
            # Frame the short shield and tall staff for legibility. These
            # transforms only affect the imported copies in the photograph.
            layout = [(-2.996, 1.2, 1.09, -0.095, -0.14), (-1.373, 1.0, 1.065, 0.026, 0.105),
                      (0.362, 0.30, 0.795, -0.036, -0.125), (2.18, -0.05, 1.25, 0, -0.119)]
            for (name, *_), (x, y, scale, lean, yaw) in zip(assets, layout, strict=True):
                obj = load(args.out_dir.resolve() / (name + ".glb"))
                turn = -yaw * 1.50 if twilight else yaw
                obj.matrix_world = (Matrix.Translation(X * x) @ Matrix.Rotation(lean, 4, "Y") @
                                    Matrix.Rotation(turn, 4, "Z") @ Matrix.Scale(scale, 4) @
                                    Matrix.Translation(-Z * y))
            studio(args.preview_dir, "weapons_twilight" if twilight else "weapons_studio",
                   7.44, 4.28, twilight)


if __name__ == "__main__":
    main()
