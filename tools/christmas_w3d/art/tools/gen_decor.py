"""Build the three winter decorations with Blender 5.3.

blender --background --factory-startup --python-exit-code 1 --python gen_decor.py \
    -- --out-dir ../assets/models [--preview-dir <outside the project>]

Measurements are in glTF space throughout. Each prop is a single static mesh.
Vertex colors tint the facets of the needles, carvings and gift wrap so these
details don't require textures or a material for each secondary color.
"""

import argparse
import json
import random
import struct
import sys
from functools import lru_cache
from math import cos, cosh, isclose, pi, sin, sinh, tau
from pathlib import Path

import bmesh
import bpy
from mathutils import Vector as V


X, Y, Z = V((1, 0, 0)), V((0, 1, 0)), V((0, 0, 1))
WARM, RED, GOLD, BLUE = ("FairyLight_" + shade for shade in ("Warm", "Red", "Gold", "Blue"))
LANTERN = "LanternGlow"
FIR, PINE, SWAG = "ForestFir", "PineTips", "Balsam"
SNOW, BERRY, CONE = "Hoarfrost", "Winterberry", "Pinecone"
BOW, BELL, RIBBON = "CrimsonVelvet", "BellBrass", "ClothOfGold"
BRASS, HULL, SEAT, TOYS = "GildedBrass", "CrimsonLacquer", "EmeraldVelvet", "ToyWorkshop"

# sRGB, metalness, roughness, emission strength
PALETTE = {
    WARM: ("FFE4A0", 0, 0.2, 3.2),
    RED: ("FF3B30", 0, 0.2, 3.0),
    GOLD: ("FFB82E", 0, 0.2, 3.2),
    BLUE: ("5CC8FF", 0, 0.2, 2.8),
    LANTERN: ("FFC65C", 0, 0.2, 4.0),
    FIR: ("184726", 0, 0.69, 0),
    PINE: ("225C32", 0, 0.66, 0),
    SWAG: ("1A4A28", 0, 0.69, 0),
    SNOW: ("F4FEFF", 0, 0.75, 0),
    BERRY: ("D41624", 0, 0.21, 0),
    CONE: ("B87844", 0, 0.82, 0),
    BOW: ("B81220", 0, 0.46, 0),
    BELL: ("E5B83B", 0.9, 0.24, 0),
    RIBBON: ("E5B63A", 0.74, 0.29, 0),
    BRASS: ("DDA832", 0.88, 0.25, 0),
    HULL: ("9E0F1D", 0, 0.30, 0),
    SEAT: ("16542B", 0, 0.76, 0),
    TOYS: ("FFFFFF", 0, 0.54, 0),
}


@lru_cache(None)
def linear(hex_color):
    def channel(n):
        v = int(hex_color[n:n + 2], 16) / 255
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4

    return tuple(channel(i) for i in (0, 2, 4)) + (1,)


def material(name):
    color, metal, roughness, strength = PALETTE[name]
    mat = bpy.data.materials.new(name)
    mat.use_backface_culling = True
    bsdf = mat.node_tree.nodes["Principled BSDF"].inputs
    bsdf["Base Color"].default_value = linear(color)
    bsdf["Metallic"].default_value = metal
    bsdf["Roughness"].default_value = roughness
    if strength:
        bsdf["Emission Color"].default_value = linear(color)
        bsdf["Emission Strength"].default_value = strength
    return mat


def blender(p):
    return V((p[0], -p[2], p[1]))


def shade(name, value):
    """Linear tint or a swatch of sRGB cloth."""
    return name, linear(value) if isinstance(value, str) else (value, value, value, 1)


def angles(n, offset=0):
    return [offset + i * tau / n for i in range(n)]


def oval(p, u, v, n, offset=0):
    return [p + u * cos(a) + v * sin(a) for a in angles(n, offset)]


class Model:
    """Assemble closed shells, orienting even mirrored pieces by signed volume."""

    def __init__(self):
        self.vertices = []
        self.faces = []
        self.paint = []

    def loft(self, rows, paint, smooth=False, loop=False, fork=False):
        # A row is a ring of points or a single pole. A paint function
        # can select a material and tint per course and facet.
        rings = []
        start = len(self.faces)
        for row in rows:
            rings.append(list(range(len(self.vertices), len(self.vertices) + len(row))))
            self.vertices.extend(row)

        def face(ids, i, j, soft):
            color = paint(i, j) if callable(paint) else paint
            if isinstance(color, str):
                color = shade(color, 1)
            self.faces.append(ids)
            self.paint.append((*color, soft))

        if not loop:
            if len(rings[0]) > 1:
                face(rings[0][::-1], 0, 0, False)
            if fork:
                # The two ends of a V-cut meet along the valley of the notch.
                a, b, c, d = rings[-1]
                face([a, b, d], len(rows) - 2, 0, False)
                face([b, c, d], len(rows) - 2, 1, False)
            elif len(rings[-1]) > 1:
                face(rings[-1], len(rows) - 2, 0, False)
        for i, (a, b) in enumerate(zip(rings, rings[1:] + (rings[:1] if loop else []))):
            count = max(len(a), len(b))
            for j in range(count):
                k = (j + 1) % count
                lower = a if len(a) == 1 else [a[j], a[k]]
                upper = b if len(b) == 1 else [b[k], b[j]]
                if fork:
                    # Match diagonals on opposite sides of the twisting tail.
                    quad = lower + upper
                    if j > 1:
                        quad = quad[1:] + quad[:1]
                    face(quad[:3], i, j, smooth)
                    face([quad[0], quad[2], quad[3]], i, j, smooth)
                else:
                    face(lower + upper, i, j, smooth)

        origin = rows[0][0]
        volume = 0.0
        for f in self.faces[start:]:
            a, *rest = (self.vertices[j] - origin for j in f)
            volume += sum(a.dot(b.cross(c)) for b, c in zip(rest, rest[1:]))
        if abs(volume) < 1e-12:
            raise ValueError(f"Collapsed shell at {origin}")
        if volume < 0:
            for f in self.faces[start:]:
                f.reverse()

    def mesh(self, name):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata([blender(p) for p in self.vertices], [], self.faces)
        # Split normals around tight folds before restoring intentional flat facets.
        mesh.set_sharp_from_angle(angle=1.39)
        slots = {}
        colors = mesh.color_attributes.new("Pigment", "FLOAT_COLOR", "CORNER")
        for poly, (mat, tint, soft) in zip(mesh.polygons, self.paint, strict=True):
            if mat not in slots:
                slots[mat] = len(slots)
                mesh.materials.append(material(mat))
            poly.material_index = slots[mat]
            poly.use_smooth = soft
            for corner in poly.loop_indices:
                p = self.vertices[mesh.loops[corner].vertex_index]
                colors.data[corner].color = tint(p) if callable(tint) else tint
        if mesh.validate(verbose=True):
            raise ValueError(f"Invalid topology in {name}")
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.collection.objects.link(obj)
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)
        return obj

    def bead(self, p, size, paint, sides=5):
        u, v, w = (axis * radius for axis, radius in zip((X, Y, Z), size))
        self.loft([[p - v], oval(p - v * 0.45, u * 0.91, w * 0.91, sides),
                   oval(p + v * 0.45, u * 0.91, w * 0.91, sides, pi / sides),
                   [p + v]], paint, True)

    def tube(self, path, radius, paint, sides=5, axis=X, smooth=True):
        rows = []
        u = axis
        for i, p in enumerate(path):
            t = (path[min(i + 1, len(path) - 1)] - path[max(0, i - 1)]).normalized()
            v = t.cross(u).normalized()
            u = v.cross(t)
            r = radius[i] if isinstance(radius, list) else radius
            rows.append(oval(p, u * r, v * r, sides) if r else [p])
        self.loft(rows, paint, smooth)


def spray(m, p, along, across, depth, green, frost, rng):
    """One ridged, three-pointed fan. Its two valleys separate the needles."""
    tips = [(0, 0), (rng.uniform(0.65, 0.89), -1), (0.49, -0.23),
            (rng.uniform(0.94, 1.08), 0), (0.50, 0.24), (rng.uniform(0.66, 0.91), 1)]
    rim = [p + along * u + across * v + Z * rng.uniform(-0.15, 0.13) * depth
           for u, v in tips]
    spine = p + along * 0.36
    shade_factor = rng.uniform(0.81, 1)
    top = max((1, 3, 5), key=lambda j: rim[j].y)
    tip_color = linear(rng.choice(("B8DAD5", "87B7A8", "EDF8F5")))

    def dusting(vertex):
        if vertex is rim[top]:
            return tip_color if frost else linear("589863")
        return linear("2E6849" if vertex is rim[top - 1] else "194A31")

    def needles(i, j):
        if i and (frost or shade_factor > 0.885) and j in (top - 1, top):
            return SNOW, dusting
        return shade(green, shade_factor * ((0.77, 1)[j % 2] if i else 0.65))

    m.loft([[spine - Z * depth * 0.58], rim, [spine + Z * depth]], needles)


def berries(m, p, r):
    for x, y, z in ((-0.83, 0.29, 0), (0.82, 0.51, 0.22), (0.09, -0.85, 0.49)):
        m.bead(p + V((x, y, z)) * r, (r,) * 3, BERRY)


def bow(m, center, scale, trim):
    """Folded velvet loops, a gathered knot and forked, twisting tails."""
    def point(x, y, z):
        return center + scale * V((side * x, y, z))

    for side in (-1, 1):
        # Cross sections turn back on themselves behind the two flared ears.
        loops = []
        for x, y, z, h, tilt, turn in (
                (0.032, 0, 0, 0.059, 0.0, 0), (0.19, 0.04, 0.022, 0.125, 0.021, 0),
                (0.40, 0.087, 0.025, 0.181, 0.058, 0.15), (0.51, 0.082, -0.014, 0.156, 0.039, 1.27),
                (0.48, 0.062, -0.081, 0.143, 0.04, 2.47), (0.30, 0.02, -0.109, 0.106, 0.012, pi),
                (0.055, -0.013, -0.077, 0.047, 0.0, pi)):
            loops.append([point(x + tilt * f + d * sin(turn), y + f * h, z + d * cos(turn))
                          for f, d in ((-1, -0.006), (-0.42, 0.014), (0.09, 0.002),
                                       (0.65, 0.015), (1, 0), (0, -0.018))])
        m.loft(loops, lambda i, j: shade(BOW, (1, 0.62, 0.85, 1, 0.46, 0.4)[j]), True)
        tails = []
        for x, y, z, w, slope, twist, notch in (
                (0.04, -0.015, -0.055, 0.075, 0.029, -0.02, 0),
                (0.16, -0.149, -0.065, 0.093, 0.023, 0.012, 0),
                (0.192, -0.29, 0.018, 0.11, 0.051, 0.026, 0),
                (0.31, -0.423, 0.004, 0.12, 0.069, -0.012, 0),
                (0.35, -0.534, -0.032, 0.127, 0.052, -0.037, 0.086)):
            tails.append([point(x + f * w, y + f * slope + (1 - abs(f)) * notch,
                                z + f * twist + d)
                          for f, d in ((-1, 0), (0, 0.018), (1, 0), (0, -0.012))])
        m.loft(tails, lambda i, j: shade(BOW, (0.98, 0.76, 0.5, 0.58)[j]), True, fork=True)

    m.loft([oval(center + Y * y * scale, X * w * scale, Z * d * scale, 8)
            for y, w, d in ((-0.108, 0.092, 0.079), (0.0, 0.124, 0.102),
                            (0.11, 0.092, 0.079))], BOW, True)
    m.bead(center + Z * (0.092 * scale), (0.051 * scale,) * 3, trim)


def swag(x):
    # c * (cosh(1/c) - 1) = 0.48. Use the analytic tangent for the braid.
    c = 1.1135771167633157
    y = c * (cosh(x / c) - cosh(1 / c))
    normal = V((-sinh(x / c), 1, 0)).normalized()
    return V((x, y, 0)), normal


def garland():
    m = Model()
    rng = random.Random(143)
    rows = []
    for i in range(13):
        p, up = swag((i - 6) / 6)
        rows.append([p] if i in (0, 12) else oval(p, up * 0.079, Z * 0.082, 4))
    m.loft(rows, shade(SWAG, 0.61))

    for side in (-1, 1):
        for i in range(10):
            p, up = swag(side * (0.966 - i * 0.097))
            tangent = V((-up.y, up.x, 0)) * side
            for k in (-1, 0, 1):
                reach = tangent * rng.uniform(0.144, 0.207) + up * k * rng.uniform(0.067, 0.108)
                width = Z.cross(reach).normalized() * rng.uniform(0.052, 0.088)
                rise = 0.046 if k else 0.088
                spray(m, p + Z * (0.033 if not k else 0.004), reach + Z * rise,
                      width, 0.056, SWAG, k >= 0 and rng.random() < 0.55, rng)

    # A triangular section keeps a flat, glinting face on the spiralling tape.
    spiral = []
    for i in range(49):
        p, up = swag((i - 24) / 26)
        a = tau * (i / 8 + 0.25)
        radial = up * cos(a) + Z * sin(a)
        cross = up.cross(Z) * 0.017 - (Z * cos(a) - up * sin(a)) * 0.008
        mid = p + radial * 0.108
        spiral.append([mid - cross, mid + radial * 0.008, mid + cross])
    m.loft(spiral, RIBBON)
    for side in (-1, 1):
        mount, _ = swag(side * 0.918)
        berries(m, mount + Z * 0.105, 0.036)
    bow(m, V((0, -0.45, 0.144)), 0.385, RIBBON)

    for i, light in enumerate((WARM, RED, BLUE, GOLD, WARM, RED, BLUE)):
        p, _ = swag((i - 3) * 0.284)
        drop = p + Z * 0.047 - Y * (0.29 if i == 3 else 0.188 + 0.035 * (i % 2))
        m.tube([p + Z * 0.047 - Y * 0.042, drop + Y * 0.036, drop + Y * 0.018],
               [0.008, 0.015, 0.021], RIBBON, 4)
        m.bead(drop - Y * 0.018, (0.039, 0.055, 0.039), light)
    return m


def pinecone(m, p, direction):
    # Stagger three flared lips and dark recesses down a tapered cone.
    cross = Z.cross(direction)
    rows = [[p - direction * 0.119]]
    for i, (h, r) in enumerate(((-0.082, 0.077), (-0.058, 0.098), (-0.038, 0.063),
                                (0.012, 0.085), (0.032, 0.046), (0.071, 0.063))):
        rows.append([p + direction * (h + 0.007 * (-1) ** j)
                     + r * (cross * cos(a) + Z * sin(a))
                     for j, a in enumerate(angles(6, i * pi / 12))])
    rows.append([p + direction * 0.13])

    def scales(i, j):
        color = (0.33, 0.9, 0.21, 0.94, 0.2, 1.0, 0.42)[i]
        return shade(CONE, color * (0.6 if j % 2 else 1))

    m.loft(rows, scales)


def bells(m):
    for k in (-1, 0, 1):
        axis = V((k * 0.45, -1, 0.29)).normalized()
        across = V((1, k * 0.45, 0)).normalized()
        out = axis.cross(across)
        p = V((0.151 * k, -1.162 + 0.093 * abs(k), 0.267))
        m.tube([V((0.052 * k, -0.921, 0.29)), p - axis * 0.04], 0.011, BELL, 4)
        profile = [(-0.086, 0.019), (-0.064, 0.051), (-0.009, 0.057),
                   (0.034, 0.084), (0.048, 0.084), (0.042, 0.065)]
        bell = [oval(p + axis * h, across * r, out * r, 6) for h, r in profile]
        m.loft(bell, lambda i, j: shade(BELL, (0.65, 1, 0.88, 1, 0.16)[i]), True)
        m.bead(p + axis * 0.061, (0.028,) * 3, BELL, 4)


def wreath():
    m = Model()
    rng = random.Random(117)

    def radial(a):
        return V((sin(a), cos(a), 0))

    core = [oval(radial(a) * 0.90 + Z * 0.078, radial(a) * 0.17, Z * 0.078, 4)
            for a in angles(20)]
    m.loft(core, shade(FIR, 0.60), loop=True)
    for i, angle in enumerate(angles(29)):
        for lane in (-1, 0, 1):
            a = angle + lane * 0.062 + rng.uniform(-0.024, 0.024)
            out, sweep = radial(a), radial(a + pi / 2)
            p = out * (0.9 + lane * 0.067) + Z * (0.119 if lane else 0.155)
            along = sweep * rng.uniform(0.25, 0.36) + out * lane * (0.20 if lane > 0 else 0.228)
            width = Z.cross(along).normalized() * rng.uniform(0.11, 0.161)
            green = PINE if (i + lane) % 3 else FIR
            spray(m, p, along + Z * rng.uniform(0.036, 0.077), width, 0.066, green,
                  rng.random() < 0.36 + 0.24 * out.y, rng)

    for i, angle in enumerate((-128, -80, -24, 20, 70, 119)):
        a = angle * pi / 180
        p = radial(a) * (0.922 + 0.036 * (-1) ** i) + Z * 0.237
        pinecone(m, p, radial(a + (-1) ** i * 0.84))
    for angle, r in ((-108, 0.93), (-52, 0.84), (-2, 0.953), (43, 0.84), (94, 1), (132, 0.79)):
        berries(m, radial(angle * pi / 180) * r + Z * 0.245, 0.059)
    for i, (angle, r) in enumerate(((-139, 0.973), (-117, 1.061), (-92, 0.786), (-64, 1.009),
                                    (-36, 0.804), (8, 0.796), (34, 1.076), (62, 0.714),
                                    (103, 0.836), (131, 1.028))):
        p = radial(angle * pi / 180) * r + Z * 0.222
        m.bead(p, (0.048, 0.048, 0.059), GOLD if i % 3 == 1 else WARM)
    bow(m, V((0, -0.89, 0.229)), 0.98, BELL)
    bells(m)
    return m


def runners(m, side):
    # Sweep a bevelled blade from the rolled prow to a smaller upturned heel.
    profile = [
        (-3.104, 0.91, 0.035), (-3.00, 1.00, 0.066), (-3.00, 1.15, 0.071),
        (-3.12, 1.26, 0.076), (-3.29, 1.24, 0.078), (-3.41, 1.09, 0.086),
        (-3.41, 0.85, 0.09), (-3.30, 0.60, 0.093), (-3.06, 0.374, 0.098),
        (-2.74, 0.204, 0.102), (-2.28, 0.106, 0.106), (-1.90, 0.102, 0.102),
        (1.92, 0.102, 0.102), (2.37, 0.104, 0.104), (2.81, 0.15, 0.10),
        (3.15, 0.255, 0.086), (3.37, 0.415, 0.077), (3.43, 0.595, 0.066),
        (3.40, 0.74, 0.05), (3.27, 0.83, 0.015),
    ]
    path = [V((side * 1.075, y, z)) for z, y, h in profile]
    blade = []
    for i, p in enumerate(path):
        normal = (path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]).cross(X).normalized()
        h = profile[i][2]
        blade.append([p + X * side * u * (0.039 + 0.74 * h) + normal * v * h
                      for u, v in ((-1, -1), (0.74, -1), (1, -0.61), (1, 0.68),
                                   (0.68, 1), (-1, 1))])
        if i in (11, 12):
            for point in blade[-1][:2]:
                point.y = 0
    m.loft(blade, lambda i, j: shade(BRASS, (0.59, 1, 0.85, 1, 1, 0.76)[j]))
    for end in (-1, 1):
        def scroll(zy):
            return [V((side * 1.075, y, end * z)) for z, y in zy]

        m.tube(scroll([(1.50, 0.13), (1.62, 0.33), (1.84, 0.49), (2.10, 0.48),
                       (2.25, 0.59), (2.27, 0.79), (2.11, 0.92), (1.90, 0.87),
                       (1.85, 0.72), (1.98, 0.67)]),
               [0.12, 0.098, 0.082, 0.075, 0.073, 0.077, 0.081, 0.066, 0.047, 0.02],
               BRASS, 5)
        m.tube(scroll([(0.53, 0.79), (0.94, 0.572), (1.24, 0.306), (1.52, 0.153)]),
               [0.126, 0.076, 0.069, 0.102], BRASS, 5)


# Longitudinal stations. The upper rail flares further than the keel at both ends.
# Each row gives rail Z, rail Y, half beam, lower Z and lower Y.
HULL_PROFILE = (
    (-2.83, 2.09, 1.11, -2.39, 0.99), (-2.58, 2.05, 1.22, -2.16, 0.90),
    (-2.35, 1.90, 1.30, -1.99, 0.82), (-2.06, 1.61, 1.36, -1.76, 0.77),
    (-1.76, 1.45, 1.40, -1.53, 0.75), (-1.33, 1.375, 1.41, -1.22, 0.75),
    (-0.69, 1.34, 1.42, -0.66, 0.75), (0, 1.41, 1.42, 0, 0.75),
    (0.60, 1.58, 1.41, 0.55, 0.75), (1.10, 1.86, 1.40, 1.03, 0.75),
    (1.50, 2.16, 1.38, 1.40, 0.79), (1.91, 2.39, 1.35, 1.76, 0.82),
    (2.27, 2.49, 1.30, 2.03, 0.90), (2.55, 2.49, 1.25, 2.31, 0.99),
    (2.77, 2.40, 1.20, 2.47, 1.12),
)


def flank(side, station, height):
    z, y, w, lower_z, lower_y = HULL_PROFILE[station]
    foot = V((side * (w - 0.17), lower_y, lower_z))
    return foot.lerp(V((side * w, y, z)), height)


def hull(m):
    deck = []
    for z, y, w, lower_z, lower_y in HULL_PROFILE:
        deck.append([V((side * (w - 0.205), lower_y + h, lower_z))
                     for side, h in ((-1, 0), (1, 0), (1, 0.15), (-1, 0.15))])
    m.loft(deck, shade(HULL, 0.34))

    for side in (-1, 1):
        panels, rail, keel = [], [], []
        normal = X * side
        for i in range(len(HULL_PROFILE)):
            base = flank(side, i, 0)
            lip = flank(side, i, 1)
            panels.append([base, lip, lip - normal * 0.139, base - normal * 0.139])
            rail.append(lip - 0.053 * normal)
            keel.append(base - 0.018 * normal + Y * 0.046)
        m.loft(panels, lambda i, j: shade(HULL, (1, 0.89, 0.61, 0.4)[j]), True)
        m.tube(rail, 0.111, BRASS, 6)
        m.tube(keel[::2], 0.079, BRASS, 4)
        for k, i in enumerate((2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13)):
            m.bead(rail[i] + normal * 0.098, (0.058,) * 3, GOLD if k % 2 else WARM, 4)

    for end in (-1, 1):
        z, y, w, low_z, low_y = HULL_PROFILE[0 if end < 0 else -1]
        wall, rail = [], []
        for f in (-1, -0.83, -0.5, 0, 0.5, 0.83, 1):
            peak = (1 - abs(f)) ** 1.6
            top = V((f * (w - 0.045), y + 0.26 * peak, z + end * (1 - f * f) * 0.275))
            foot = V((f * (w - 0.206), low_y, low_z))
            wall.append([foot, top, top - Z * end * 0.132, foot - Z * end * 0.132])
            rail.append(top - Z * end * 0.054)
        m.loft(wall, lambda i, j: shade(HULL, (1, 1, 0.56, 0.59)[j]), True)
        m.tube(rail, 0.122, BRASS, 6, axis=Y)


def star(m, outline, center, normal):
    """Eight-pointed repoussé star, raised high enough to catch the rim light."""
    points = [outline(cos(a) * r, sin(a) * r)
              for a, r in zip(angles(16), (1, 0.29, 0.68, 0.29) * 4)]
    m.loft([[center - normal * 0.055], points, [center + normal * 0.074]], BRASS)


def carving(m):
    for end in (-1, 1):
        row = 0 if end == -1 else -1
        z, y, w, low_z, low_y = HULL_PROFILE[row]
        for side in (-1, 1):
            m.tube([flank(side, row, 0), flank(side, row, 1)], 0.069, BRASS, 5)
        m.tube([flank(-1, row, 0), flank(1, row, 0)], 0.065, BRASS, 4, axis=Y)
        center = V((0, (y + 0.26 + low_y) / 2, (z + 0.275 * end + low_z) / 2))
        up = V((0, y + 0.26 - low_y, z + 0.275 * end - low_z)).normalized()
        star(m, lambda a, b: center + X * a * 0.435 + up * b * 0.537,
             center, X.cross(up) * end)

    for side in (-1, 1):
        def on_panel(t, h):
            i = min(int(t), len(HULL_PROFILE) - 2)
            return flank(side, i, h).lerp(flank(side, i + 1, h), t - i) + X * (side * 0.012)

        # The vine follows the taper of the planks, even across the flare.
        star(m, lambda a, b: on_panel(10.81 + 1.24 * a, 0.533 + 0.293 * b),
             on_panel(10.81, 0.533), X * side)
        scroll = [(10.5, 0.533), (9.52, 0.47), (8.91, 0.413), (8.1, 0.389),
                  (7.1, 0.418), (6, 0.547), (5, 0.592), (4, 0.564),
                  (3, 0.426), (2.14, 0.319), (1.45, 0.312), (0.94, 0.39),
                  (0.85, 0.528), (1.24, 0.611), (1.77, 0.581), (1.86, 0.473), (1.51, 0.443)]
        m.tube([on_panel(t, h) for t, h in scroll],
               [0.006, 0.032, 0.04, 0.046, 0.035, 0.024, 0.027, 0.033, 0.041,
                0.045, 0.046, 0.043, 0.04, 0.034, 0.029, 0.022, 0.007], BRASS, 3, smooth=False)
        for t1, h1, t2, h2, t3, h3 in (
                (11.14, 0.552, 12.25, 0.493, 13.68, 0.35),
                (11.1, 0.559, 11.93, 0.588, 12.9, 0.723),
                (9.5, 0.464, 8.91, 0.556, 8.25, 0.646),
                (4.24, 0.567, 3.38, 0.641, 2.93, 0.77)):
            p = on_panel(t2, h2)
            m.loft([[on_panel(t1, h1)], [on_panel(t2, h2 - 0.056), p + X * side * 0.044,
                                         on_panel(t2, h2 + 0.056), p - X * side * 0.031],
                    [on_panel(t3, h3)]], BRASS)
        # The rolled ends return into the tall rear panels.
        curl = [(2.756, 2.412), (2.906, 2.337), (2.964, 2.179), (2.918, 2.023),
                (2.786, 1.924), (2.646, 1.943), (2.557, 2.055), (2.59, 2.174),
                (2.69, 2.204), (2.759, 2.126)]
        m.tube([V((side * 1.197, y, z)) for z, y in curl],
               [0.109, 0.109, 0.102, 0.092, 0.08, 0.073, 0.065, 0.048, 0.041, 0.016],
               BRASS, 5)


def lantern(m, side):
    """A six-pane coach light with a stepped foot and a peaked, vented crown."""
    origin = V((side * 1.377, 2.425, -2.48))

    def lathe(profile, mat):
        rings = [oval(origin + Y * h, X * r, Z * r, 6) if r else [origin + Y * h]
                 for h, r in profile]
        m.loft(rings, mat)

    lathe([(-0.493, 0.114), (-0.374, 0.063), (-0.285, 0.133), (-0.217, 0.21),
           (-0.178, 0.164)], BRASS)
    lathe([(-0.19, 0.139), (0.19, 0.179)], LANTERN)
    lathe([(0.175, 0.179), (0.213, 0.229), (0.26, 0.18), (0.35, 0.056),
           (0.407, 0.076), (0.528, 0)], BRASS)
    for a in angles(6):
        radial = X * cos(a) + Z * sin(a)
        m.tube([origin - Y * 0.206 + radial * 0.147, origin + Y * 0.209 + radial * 0.187],
               0.018, BRASS, 3, smooth=False)


def bench(m):
    cushion = []
    # The arched front rolls under the seat. The upholstered back slopes
    # away from the footwell, pinched towards the four brass studs.
    for x, r in ((-1.25, 0.68), (-1.13, 1), (0, 1.08), (1.13, 1), (1.25, 0.68)):
        cushion.append([V((x, 1.112 + h * r, -0.328 + z * r))
                        for h, z in ((-0.202, -0.426), (-0.088, -0.549),
                                     (0.117, -0.533), (0.192, -0.41),
                                     (0.192, 0.412), (0.096, 0.51), (-0.202, 0.51))])
    m.loft(cushion, SEAT, True)
    back = []
    for i in range(11):
        x = (i - 5) * 0.246
        y = 2.01 - 0.029 * (x ** 2)
        stud = i in (2, 4, 6, 8)
        back.append([V((x, h, z)) for h, z in (
            (1.075, 0.013), (1.25, -0.006), (1.584, 0.165 if stud else 0.037),
            (y - 0.076, 0.174), (y, 0.267), (y - 0.052, 0.41), (1.075, 0.235))])
        if stud:
            m.bead(V((x, 1.584, 0.136)), (0.05, 0.05, 0.044), BRASS, 4)
    def quilting(p):
        return (0.22, 0.22, 0.22, 1) if 1.57 < p.y < 1.60 and p.z > 0.1 else (1, 1, 1, 1)

    m.loft(back, (SEAT, quilting), True)
    m.tube([V((x, 2.01 - 0.029 * x * x, 0.266)) for x in (-1.23, -0.63, 0, 0.63, 1.23)],
           0.044, BRASS, 4, axis=Y)
    m.tube([V((x, 1.122, z)) for x, z in ((-1.211, -0.748), (-1.107, -0.881),
                                         (0, -0.925), (1.107, -0.881), (1.211, -0.748))],
           0.026, BRASS, 4, axis=Y)


def parcel(m, center, width, height, depth, yaw, lean, wrap, tie):
    """A tilted, lidded box with crossed bands and two folded ribbon loops."""
    v = V((lean, 1, 0.06)).normalized()
    w = (X * cos(yaw) + Z * sin(yaw)).cross(v).normalized()
    u = v.cross(w)
    p = V(center)

    def rectangle(y, x, z):
        return [p + v * y + u * x * i + w * z * j for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]

    x, z = width / 2, depth / 2
    m.loft([rectangle(0, x, z), rectangle(height - 0.11, x, z),
            rectangle(height - 0.105, x + 0.018, z + 0.018), rectangle(height, x + 0.018, z + 0.018)],
           shade(TOYS, wrap))
    for a, b, top in ((0.044, z + 0.02, height + 0.004), (x + 0.02, 0.044, height + 0.009)):
        m.loft([rectangle(0.003, a, b), rectangle(top, a, b)], tie)
    for side in (-1, 1):
        origin = p + v * (height + 0.006)
        far = origin + u * side * width * 0.285 + v * 0.092
        band = [far + v * 0.054, far + w * 0.058, far - v * 0.057, far - w * 0.058]
        m.loft([[origin - v * 0.018], band, [far + u * side * 0.055]], tie, True)


def cargo(m):
    # Alternating gussets gather into a cord, then open into a fluted mouth.
    sack = []
    for y, rx, rz, fold in ((0.934, 0.81, 0.70, 0.025), (1.35, 1.137, 0.958, 0.029),
                            (1.79, 1.116, 0.929, 0.048), (2.15, 0.898, 0.744, 0.084),
                            (2.219, 0.905, 0.749, 0.019), (2.426, 1.076, 0.875, 0.147),
                            (2.375, 0.92, 0.696, 0.125)):
        row = []
        for j, a in enumerate(angles(18)):
            r = 1 if j % 2 else 1 - fold
            row.append(V((cos(a) * rx * r, y + fold * (0.31 * sin(3 * a) + 0.36 * (-1) ** j),
                          1.395 + sin(a) * rz * r)))
        sack.append(row)

    def burlap(i, j):
        cloth = ("8F4821", "AE6132", "D38848", "AF6025", "D99652", "833914")
        return shade(TOYS, cloth[i] if j % 2 else ("B96C35" if i < 5 else "692F1A"))

    m.loft(sack, burlap, True)
    m.loft([oval(V((0, y, 1.395)), X * w, Z * d, 14)
            for y, w, d in ((2.135, 0.915, 0.756), (2.176, 0.95, 0.78), (2.23, 0.923, 0.762))],
           BRASS, True)
    scarlet = shade(TOYS, "DB1E29")
    parcel(m, (-0.413, 2.22, 1.76), 0.65, 0.787, 0.56, 0.13, -0.136, "188466", BRASS)
    parcel(m, (0.319, 2.207, 1.72), 0.59, 0.722, 0.553, -0.133, 0.18, "99205B", BRASS)
    parcel(m, (-0.49, 2.273, 1.181), 0.494, 0.49, 0.49, -0.205, -0.25, "CE1621", BRASS)
    parcel(m, (0, 2.247, 1.01), 0.47, 0.624, 0.47, 0.066, -0.053, "3089C4", shade(TOYS, "FFE9B2"))
    parcel(m, (0.467, 2.294, 1.192), 0.46, 0.434, 0.466, 0.14, 0.247, "F7CD72", scarlet)

    def stripe(i, j):
        return scarlet if i % 2 else shade(TOYS, "FFFAED")

    for sign in (-1, 1):
        base = V((sign * 0.754, 2.316, 1.575))
        stem = V((sign * 0.218, 0.709, 0.024)).normalized()
        bend = V((sign, -0.308, 0)).normalized()
        top = base + stem * 0.731
        points = [base.lerp(top, i / 8) for i in range(8)]
        points += [top + 0.154 * (bend * (1 - cos(a)) + stem * sin(a))
                   for a in (k * pi / 6 for k in range(7))]
        points.append(points[-1] - 0.102 * stem)
        m.tube(points, 0.053, stripe, 5, axis=Z)


def sleigh():
    m = Model()
    for side in (-1, 1):
        runners(m, side)
        lantern(m, side)
    hull(m)
    carving(m)
    bench(m)
    cargo(m)
    return m


def export(name, build, path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    mesh = build().mesh(name).data
    count = sum(len(p.vertices) - 2 for p in mesh.polygons)
    print(f"Building {name} with {count} triangles", flush=True)
    bpy.ops.export_scene.gltf(
        filepath=str(path), export_format="GLB", export_yup=True, export_apply=True,
        export_animations=False, export_texcoords=False, export_vertex_color="ACTIVE",
        export_cameras=False, export_lights=False, use_selection=True, check_existing=False,
    )


def verify_normals(mesh):
    """Weld the glTF seams on a copy and check each separate shell."""
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-6)
        if not all(e.is_manifold and e.is_contiguous for e in bm.edges):
            raise ValueError(f"Open shell or inconsistent winding in {mesh.name}")
        unseen = set(bm.faces)
        while unseen:
            pending = [next(iter(unseen))]
            center = pending[0].verts[0].co
            volume = 0
            while pending:
                face = pending.pop()
                if face in unseen:
                    unseen.remove(face)
                    volume += face.normal.dot(face.verts[0].co - center) * face.calc_area()
                    pending.extend(f for edge in face.edges for f in edge.link_faces if f in unseen)
            if volume <= 0:
                raise ValueError(f"Inverted shell near {center} in {mesh.name}")
    finally:
        bm.free()


def load_prop(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path))
    obj, = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    return obj


def check(path, limits, lights):
    data = path.read_bytes()
    if struct.unpack_from("<4sII", data) != (b"glTF", 2, len(data)) or len(data) >= 1_500_000:
        raise ValueError(f"Invalid GLB header or oversized asset: {path.name}")
    if any(b"/" + part + b"/" in data for part in (b"home", b"Users")):
        raise ValueError(f"Local user path embedded in {path.name}")
    length = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + length])
    if doc["nodes"] != [{"name": path.stem, "mesh": 0}]:
        raise ValueError(f"Unexpected hierarchy or unapplied transform in {path.name}")
    emitted = {mat["name"]: mat for mat in doc["materials"] if "emissiveFactor" in mat}
    if emitted.keys() != lights:
        raise ValueError(f"Unexpected light channels: {list(emitted)}")
    for name, mat in emitted.items():
        color, _, _, power = PALETTE[name]
        strength = mat["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"]
        # Material parameters pass through Blender's single-precision sockets.
        if not all(isclose(a, b, abs_tol=1e-6) for a, b in zip(
                [*mat["emissiveFactor"], strength], (*linear(color)[:3], power), strict=True)):
            raise ValueError(f"Wrong emission for {name}")

    mesh = load_prop(path).data
    verify_normals(mesh)
    count = len(mesh.loop_triangles)
    if not limits[0] <= count <= limits[1]:
        raise ValueError(f"{path.name} exceeded its triangle budget: {count}")
    if not lights.issubset(mat.name for mat in mesh.materials):
        raise ValueError(f"Missing light materials after importing {path.name}")
    vertices = [(v.co.x, v.co.z, -v.co.y) for v in mesh.vertices]
    bounds = [(min(a), max(a)) for a in zip(*vertices)]
    x, y, z = bounds
    if path.stem == "holiday_wreath":
        if z[0] != 0 or z[1] > 0.38 or x[0] > -1.2 or x[1] < 1.2:
            raise ValueError("Wreath must sit flush against the XY plane")
    elif path.stem == "festive_garland_segment":
        if x != (-1, 1) or any((i, 0, 0) not in vertices for i in (-1, 1)):
            raise ValueError("Garland mounts do not tile")
        # The two opposing vertices of the center section straddle the catenary.
        if not all(any((V(p) - V((0, -0.48, d))).length < 1e-6 for p in vertices)
                   for d in (-0.082, 0.082)):
            raise ValueError("Wrong garland drop")
    else:
        glass = [vertices[v] for face in mesh.polygons if mesh.materials[face.material_index].name == LANTERN
                 for v in face.vertices]
        if y[0] != 0 or z[0] > -3.49 or z[1] < 3.49 or max(p[2] for p in glass) >= -2:
            raise ValueError("Check runner contact, length and the -Z prow")
    print(path.name, len(data), count, bounds, [mat.name for mat in mesh.materials], flush=True)


def preview(directory, name, target, eye, width, aspect, twilight=False):
    """Render the imported prop with studio lights and a matte backdrop."""
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 18
    scene.cycles.max_bounces = 4
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 1280
    scene.render.resolution_y = round(1280 / aspect)
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.world = bpy.data.worlds.new("Studio")
    scene.world.color = (0.115, 0.204, 0.44) if twilight else (0.65, 0.69, 0.76)
    center = blender(target)
    camera = bpy.data.objects.new("Portrait", bpy.data.cameras.new("Lens"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = width
    camera.location = center + blender(eye).normalized() * width * 2
    camera.rotation_euler = (center - camera.location).to_track_quat("-Z", "Y").to_euler()

    def area(direction, power, size, color):
        lamp = bpy.data.lights.new("Softbox", "AREA")
        lamp.shape = "DISK"
        lamp.size = size * width
        lamp.energy = power * width ** 2
        lamp.color = color
        obj = bpy.data.objects.new("Softbox", lamp)
        scene.collection.objects.link(obj)
        obj.location = center + blender(direction) * width
        obj.rotation_euler = (center - obj.location).to_track_quat("-Z", "Y").to_euler()

    floor = name == "santa_sleigh"
    front = -1 if floor else 1
    area((-0.65, 0.96, front * 0.74), 14 if not twilight else 2.55,
         0.8, (1, 0.84, 0.64) if not twilight else (0.46, 0.68, 1))
    area((0.68, 0.12, front * 0.78), 7 if not twilight else 1.25, 1.05, (0.78, 0.9, 1))
    area((0.3, 0.87, -0.7 * front), 19 if not twilight else 5, 0.52, (0.66, 0.86, 1))
    if twilight:
        area((-0.78, 0.04, front * 0.48), 1.78, 0.74, (1, 0.66, 0.44))
    bpy.ops.mesh.primitive_plane_add(size=width * 30, location=blender(
        (0, -0.008, 0) if floor else (0, 0, -0.08 if name == "holiday_wreath" else -0.175)),
        rotation=(0 if floor else pi / 2, 0, 0))
    backdrop = bpy.data.materials.new("Backdrop")
    backdrop.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = linear(
        "182443" if twilight else "5D7286")
    bpy.context.object.data.materials.append(backdrop)
    graph = bpy.data.node_groups.new("Soft bloom", "CompositorNodeTree")
    scene.compositor_effects.new("Bloom").node_group = graph
    graph.interface.new_socket(name="Image", in_out="OUTPUT", socket_type="NodeSocketColor")
    source = graph.nodes.new("CompositorNodeRLayers")
    glow = graph.nodes.new("CompositorNodeGlare")
    glow.inputs["Type"].default_value = "Fog Glow"
    glow.inputs["Quality"].default_value = "High"
    glow.inputs["Threshold"].default_value = 0.7 if twilight else 1.85
    glow.inputs["Size"].default_value = 0.51 if twilight else 0.35
    glow.inputs["Strength"].default_value = 2.45 if twilight else 0.22
    output = graph.nodes.new("NodeGroupOutput")
    graph.links.new(source.outputs["Image"], glow.inputs["Image"])
    graph.links.new(glow.outputs["Image"], output.inputs["Image"])
    directory.mkdir(parents=True, exist_ok=True)
    scene.render.filepath = str(directory.resolve() / (name + ("_twilight" if twilight else "") + ".png"))
    bpy.ops.render.render(write_still=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", required=True, type=Path)
    parser.add_argument("--preview-dir", type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    args.out_dir.mkdir(parents=True, exist_ok=True)
    assets = (
        ("holiday_wreath", wreath, (1400, 2800), {WARM, GOLD},
         (0, -0.11, 0.1), (0.055, 0.06, 1), (-0.255, 0.13, 1), 3.05, 1),
        ("festive_garland_segment", garland, (900, 1800), {WARM, GOLD, RED, BLUE},
         (0, -0.398, 0), (0.06, 0.1, 1), (-0.19, 0.115, 1), 2.25, 2.08),
        ("santa_sleigh", sleigh, (2400, 4800), {WARM, GOLD, LANTERN},
         (0, 1.5, 0), (1.35, 0.63, -1), (-1.24, 0.62, -1), 8.7, 1.38),
    )
    for name, build, limits, lights, target, eye, night_eye, width, aspect in assets:
        path = args.out_dir.resolve() / (name + ".glb")
        export(name, build, path)
        check(path, limits, lights)
        if args.preview_dir:
            preview(args.preview_dir, name, target, eye, width, aspect)
            load_prop(path)
            preview(args.preview_dir, name, target, night_eye, width, aspect, twilight=True)


if __name__ == "__main__":
    main()
