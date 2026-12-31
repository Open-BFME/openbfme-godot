"""Build the original Christmas village props with Blender 5.3.

blender --background --factory-startup --python-exit-code 1 --python gen_props.py \
    -- --out-dir ../assets/models [--preview-dir DIR]

Run in a dedicated background process. Each model is built in Blender Z-up at
its ground pivot, exported as one mesh and reloaded into an empty scene.
"""

import argparse
import json
import struct
import sys
from contextlib import contextmanager
from math import cos, pi, radians, sin, tau
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector

X, Y, Z = (Vector(axis) for axis in ((1, 0, 0), (0, 1, 0), (0, 0, 1)))


def rotate(degrees, axis="Z"):
    return Matrix.Rotation(radians(degrees), 4, axis)


def color(hex_rgb):
    def linear(channel):
        c = int(channel, 16) / 255
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

    return tuple(linear(hex_rgb[i:i + 2]) for i in (0, 2, 4)) + (1,)


def material(name, rgb, roughness, metal=0, *, emission=0, coat=0):
    mat = bpy.data.materials.new(name)
    mat.use_backface_culling = True
    shader = mat.node_tree.nodes["Principled BSDF"].inputs
    mat.diffuse_color = shader["Base Color"].default_value = color(rgb)
    shader["Roughness"].default_value = roughness
    shader["Metallic"].default_value = metal
    if emission:
        shader["Emission Color"].default_value = color(rgb)
        shader["Emission Strength"].default_value = emission
    if coat:
        shader["Coat Weight"].default_value = coat
        shader["Coat Roughness"].default_value = 0.12
    return mat


def pattern(mat, width, height, sample):
    """Bake a repeating sRGB swatch in memory. The GLB embeds it as a PNG."""
    img = bpy.data.images.new(mat.name, width=width, height=height, alpha=False)
    pixels = []
    for j in range(height):
        for i in range(width):
            pixels.extend(sample((i + 0.5) / width, (j + 0.5) / height))
            pixels.append(1)
    img.pixels.foreach_set(pixels)
    img.pack()
    nodes = mat.node_tree.nodes
    tex = nodes.new("ShaderNodeTexImage")
    tex.image = img
    mat.node_tree.links.new(tex.outputs["Color"], nodes["Principled BSDF"].inputs["Base Color"])
    return mat


class Model:
    """Loft closed shells from successive cross sections. Bake placement into positions."""

    def __init__(self):
        self.frame = Matrix.Identity(4)
        self.points = []
        self.faces = []
        self.slots = {}
        self.surface = []
        self.creases = set()
        self.uvs = {}

    @contextmanager
    def place(self, origin, rotation=None, size=(1, 1, 1)):
        old = self.frame
        self.frame = old @ Matrix.Translation(origin)
        if rotation is not None:
            self.frame @= rotation
        self.frame @= Matrix.Diagonal((*size, 1))
        try:
            yield
        finally:
            self.frame = old

    def shell(self, rings, mat, *, smooth=True, creased=False, loop=False, uv=None):
        """A singleton ring forms a pole. Material functions receive row and column."""
        first = len(self.faces)
        rows = []
        for ring in rings:
            start = len(self.points)
            self.points.extend(self.frame @ Vector(v) for v in ring)
            rows.append(range(start, len(self.points)))

        def face(indices, row, col, shade):
            surface = mat(row, col) if callable(mat) else mat
            self.surface.append((self.slots.setdefault(surface, len(self.slots)), shade))
            self.faces.append(indices)

        for i, (a, b) in enumerate(zip(rows, rows[1:] + (rows[:1] if loop else []))):
            n = max(len(a), len(b))
            for j in range(n):
                k = (j + 1) % n
                bottom = [a[j], a[k]] if len(a) > 1 else [a[0]]
                top = [b[k], b[j]] if len(b) > 1 else [b[0]]
                face(bottom + top, i, j, smooth)
                if uv:
                    coords = [uv(i, j), uv(i, j+1), uv(i+1, j+1), uv(i+1, j)]
                    if len(a) == 1:
                        del coords[0]
                    if len(b) == 1:
                        coords.pop()
                    self.uvs[len(self.faces) - 1] = coords
                if creased:
                    self.creases.add(tuple(sorted((bottom[0], top[-1]))))
        if not loop:
            if len(rows[0]) > 1:
                face(list(reversed(rows[0])), 0, 0, False)
            if len(rows[-1]) > 1:
                face(list(rows[-1]), len(rows) - 2, 0, False)

        # The sign is also valid for reflected placements and bent or hollow forms.
        volume = 0
        for f in self.faces[first:]:
            a, b, *others = [self.points[j] for j in f]
            for c in others:
                volume += a.dot(b.cross(c))
                b = c
        if volume < 0:
            for index in range(first, len(self.faces)):
                self.faces[index].reverse()
                if index in self.uvs:
                    self.uvs[index].reverse()

    def build(self, name):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(self.points, [], self.faces)
        for mat in self.slots:
            mesh.materials.append(mat)
        for face, (slot, smooth) in zip(mesh.polygons, self.surface):
            face.material_index = slot
            face.use_smooth = smooth
        for edge in mesh.edges:
            edge.use_edge_sharp = edge.key in self.creases
        if self.uvs:
            layer = mesh.uv_layers.new(do_init=False)
            for index, coords in self.uvs.items():
                for corner, texel in zip(mesh.polygons[index].loop_indices, coords, strict=True):
                    layer.uv[corner].vector = texel
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.collection.objects.link(obj)
        return obj


def verify_shells(mesh):
    """Rejoin split normals and material seams on a private copy of the imported mesh."""
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
    bm.normal_update()
    if any(not edge.is_contiguous for edge in bm.edges):
        raise ValueError(f"{mesh.name} has an open seam or reversed face")
    remaining = set(bm.faces)
    while remaining:
        stack = [remaining.pop()]
        volume = 0
        while stack:
            face = stack.pop()
            if face.calc_area() <= 0:
                raise ValueError(f"{mesh.name} has a degenerate triangle")
            volume += face.calc_area() * face.normal.dot(face.verts[0].co)
            for edge in face.edges:
                for neighbor in edge.link_faces:
                    if neighbor in remaining:
                        remaining.remove(neighbor)
                        stack.append(neighbor)
        if volume <= 0:
            raise ValueError(f"{mesh.name} has an inward-facing shell")
    bm.free()


def lathe(model, mat, profile, sides, *, phase=0, smooth=True, shape=None, uv=None):
    rings = []
    for i, (z, r) in enumerate(profile):
        ring = []
        for j in range(sides if r else 1):
            a = phase + tau * j / sides
            point = Vector((r * cos(a), r * sin(a), z))
            ring.append(shape(point, i, a) if shape else point)
        rings.append(ring)
    model.shell(rings, mat, smooth=smooth, uv=uv)


def oval(model, mat, center, radii, sides, levels, **style):
    with model.place(center, size=radii):
        angles = [pi * j / levels for j in range(1, levels)]
        profile = [(-1, 0)] + [(-cos(a), sin(a)) for a in angles] + [(1, 0)]
        lathe(model, mat, profile, sides, **style)


def ribbon(model, mat, path, widths, thickness, *, axis=Y, rolls=None, uv=None):
    """Roll the wide face around a curved centreline. Keep the selvages sharp."""
    points = list(map(Vector, path))
    rings = []
    for i, p in enumerate(points):
        tangent = (points[min(i + 1, len(points) - 1)] - points[max(i - 1, 0)]).normalized()
        side = (axis - tangent * tangent.dot(axis)).normalized()
        if rolls:
            side = rotate(rolls[i], tangent) @ side
        normal = tangent.cross(side) * (thickness / 2)
        side *= widths[i] / 2
        rings.append([p - side - normal, p + side - normal, p + side + normal, p - side + normal])
    model.shell(rings, mat, creased=True, uv=uv)


def box(model, mat, w, d, z0, z1, bevel):
    rings = []
    for z, inset in ((z0, bevel), (z0 + bevel, 0), (z1 - bevel, 0), (z1, bevel)):
        x, y = w / 2 - inset, d / 2 - inset
        b = bevel - inset * 0.53
        rings.append([(u, v, z) for u, v in ((x, y-b), (x-b, y), (-x+b, y), (-x, y-b),
                                             (-x, -y+b), (-x+b, -y), (x-b, -y), (x, -y+b))])
    model.shell(rings, mat, smooth=False)


def loop(model, mat):
    # Pinched at the knot, wide at the shoulder, then curled back to the knot.
    ribbon(model, mat, [(0.045, 0, 0.074), (0.20, -0.015, 0.19), (0.34, 0, 0.236),
                        (0.43, 0.015, 0.196), (0.459, 0.022, 0.121), (0.40, 0.02, 0.060),
                        (0.25, 0, 0.034), (0.052, 0, 0.049)],
           [0.07, 0.15, 0.175, 0.18, 0.185, 0.17, 0.13, 0.075], 0.017,
           rolls=[-18, -9, 7, 10, 2, -5, -12, -5])


def bow(model, mat, size, twist):
    with model.place((0, 0, 0), rotate(twist), (size,) * 3):
        for angle, factor in zip((36, 139, 218, 317), (1, 0.94, 1.03, 0.97)):
            with model.place((0, 0, 0), rotate(angle), (factor, 1, 2-factor)):
                loop(model, mat)
        for angle in (-72, 167):
            with model.place((0, 0, 0), rotate(angle)):
                ribbon(model, mat, [(0.03, 0, 0.05), (0.18, 0.01, 0.027), (0.29, 0, 0.044),
                                    (0.40, -0.036, 0.076), (0.52, -0.045, 0.009)],
                       [0.1, 0.145, 0.155, 0.14, 0.16], 0.016, rolls=[0, 0, 8, 14, 6])
        with model.place((0, 0, 0.095), rotate(90, "Y"), (1, 1.14, 1)):
            lathe(model, mat, [(-0.078, 0.062), (-0.05, 0.089), (0.05, 0.089), (0.078, 0.062)], 7)


def starlight(model, mat, center, size, *, satellites=True):
    """Low-relief foil stamp with two smaller lozenges."""
    with model.place(center, size=(size,) * 3):
        stamps = [(0, 0, 1, 8)]
        if satellites:
            stamps.extend([(0.83, 0.69, 0.29, 4), (-0.79, -0.54, 0.20, 4)])
        for x, z, r, n in stamps:
            contour = []
            for j in range(n):
                t = j * tau / n
                length = r * (0.38 if n == 8 and j % 2 else 1)
                contour.append((x + 0.72 * length * cos(t), -0.024, z + length * sin(t)))
            model.shell([[(x, 0.16, z)], contour, [(x, -0.12, z)]], mat, smooth=False)


def gift(model, paper, satin, w, d, h, twist):
    scale = min(w, d)
    lid = h - 0.185 * scale
    box(model, paper, w, d, 0, lid, 0.028 * scale)
    box(model, paper, w + 0.066, d + 0.066, lid, h, 0.024 * scale)
    for j, span in enumerate((w, d)):
        # Follow both ledges of the lid. Stagger heights at the ribbon crossing.
        a, b = span / 2 + 0.012, span / 2 + 0.045
        top = h + 0.010 * (j + 1)
        side = [(a-0.022, 0.004), (a, 0.025), (a, lid-0.013), (b, lid+0.013),
                (b, top-0.025), (b-0.024, top)]
        outline = side + [(-x, z) for x, z in reversed(side)]
        with model.place((0, 0, 0), rotate(j * 90)):
            model.shell([[(x, y * scale, z) for x, z in outline] for y in (-0.082, 0.082)],
                        satin, smooth=False)
    with model.place((0, 0, h + 0.02)):
        bow(model, satin, scale, twist)
    starlight(model, satin, (-w * 0.29, -d / 2, lid * 0.61), scale * 0.10)
    with model.place((0, 0, 0), rotate(90)):
        starlight(model, satin, (d * 0.25, -w / 2, lid * 0.45), scale * 0.082)


def gifts(model):
    # Half a turn of the cluster gives a different silhouette without losing a bow.
    boxes = [
        (-0.60, 0.76, -7, 1.84, 1.31, 1.36, 6, "CrimsonPaper", "B51032", "GiltSatin", "FFBD44", 0.8),
        (-0.87, -0.82, 14, 1.27, 1.27, 1.03, 12, "ForestPaper", "006944", "FrostSilver", "E5F5FF", 0.76),
        (1.07, 0.66, 10, 0.98, 1.05, 1.79, -9, "SapphirePaper", "1749A9", "IvorySatin", "FFF1D0", 0.18),
        (0.64, -0.62, -9, 0.87, 0.87, 0.83, 7, "AntiqueGold", "DB8921", "RubySatin", "C4062B", 0.26),
    ]
    for x, y, angle, w, d, h, twist, paper, rgb, satin, tint, metal in boxes:
        with model.place((x, y, 0), rotate(angle)):
            gift(model, material(paper, rgb, 0.48), material(satin, tint, 0.28, metal), w, d, h, twist)


def tube(model, mat, path, radii, sides, *, axis=Y, smooth=True, looped=False):
    rings = []
    for i, p in enumerate(path):
        prev = path[i - 1] if looped or i else p
        nxt = path[(i + 1) % len(path)] if looped or i + 1 < len(path) else p
        tangent = (Vector(nxt) - Vector(prev)).normalized()
        u = tangent.cross(axis).normalized()
        v = tangent.cross(u)
        rings.append([Vector(p) + radii[i] * (cos(t) * u + sin(t) * v)
                      for t in (tau * j / sides for j in range(sides))])
    model.shell(rings, mat, smooth=smooth, loop=looped)


def drift(model, snow, radius, ground):
    def edge(p, i, a):
        p.x *= 1 + 0.075 * sin(3*a) - 0.035 * cos(7*a)
        p.y *= 0.91 + 0.086 * cos(5*a)
        if i:
            p.z += 0.03 * sin(3*a + i)
        return p

    lathe(model, snow, [(ground, radius * 0.94), (0.042, radius),
                        (0.147, radius * 0.83), (0.24, 0)], 16, shape=edge)


def snowball(model, snow, center, radii, sides, levels):
    def packed(p, i, a):
        # Restrict dents to broad, shallow undulations so they survive a distant view.
        p *= 1 + 0.014 * sin(i * 1.7 + 4*a) + 0.011 * cos(5*a - i)
        p.x += 0.024 * p.z
        return p

    oval(model, snow, center, radii, sides, levels, shape=packed)


def twig(model, bark, sign):
    rise = 0.18 if sign > 0 else -0.09
    with model.place((0.02, 0, 2.12), size=(sign, 1, 1)):
        joint = Vector((1.45, -0.08, 0.42 + rise))
        tube(model, bark, [(0.57, 0, 0), (0.84, -0.08, 0.14), (1.07, -0.07, 0.16 + rise),
                           (1.31, -0.05, 0.35 + rise), joint, joint + Vector((0.26, -0.10, 0.24)),
                           joint + Vector((0.40, -0.095, 0.39))],
             [0.088, 0.074, 0.085, 0.061, 0.069, 0.042, 0.026], 7)
        for base, elbow, tip in [
            (joint, (0.20, 0.02, 0.035), (0.43, 0.06, 0.14)),
            (joint, (-0.055, 0.065, 0.20), (-0.015, 0.09, 0.38)),
            (Vector((1.08, -0.07, 0.17 + rise)), (0.025, 0, 0.12), (-0.046, -0.035, 0.24)),
        ]:
            tube(model, bark, [base, base + Vector(elbow), base + Vector(tip)],
                 [0.048, 0.04, 0.022], 5)


def coal(model, charcoal, point, radius, seed):
    def chipped(p, i, a):
        p.x *= 1 + 0.085 * cos(3*a + seed)
        p.z *= 1 + 0.12 * sin(2*a + seed + i)
        return p

    with model.place(point, rotate(12 * seed, "Y")):
        oval(model, charcoal, (0, 0, 0), (radius, radius * 0.73, radius * 1.07), 6, 3,
             phase=seed, smooth=False, shape=chipped)


def face(model, charcoal, snow):
    for sign in (-1, 1):
        x = 0.205 * sign
        coal(model, charcoal, (x, -0.55, 0.105), 0.093, sign)
        oval(model, snow, (x - 0.021, -0.607, 0.139), (0.017, 0.011, 0.018), 4, 2)
    for i in range(-2, 3):
        coal(model, charcoal, (i * 0.148, -0.537 + i*i * 0.009, -0.242 + i*i * 0.031),
             0.047 + abs(i) * 0.002, i + 3)

    carrot = material("Carrot", "E86A17", 0.54)
    with model.place((0, -0.54, -0.012), rotate(-18) @ rotate(80, "X")):
        lathe(model, carrot, [(0, 0.099), (0.06, 0.128), (0.14, 0.111), (0.155, 0.096),
                              (0.167, 0.101), (0.27, 0.077), (0.287, 0.063), (0.301, 0.068),
                              (0.463, 0.027), (0.509, 0)], 8)


def leaf(model, mat, origin, direction, width, *, holly=False):
    """Fold the blade along its midrib. The keel gives light and dark facets."""
    end = Vector(direction)
    side = end.cross(Y).normalized() * width
    profile = [(0, 0), (0.22, 0.91), (0.37, 0.54), (0.54, 1), (0.63, 0.52),
               (0.81, 0.78), (0.85, 0.39), (1, 0)] if holly else [(0, 0), (0.42, 1), (1, 0)]
    rings = []
    for t, f in profile:
        p = Vector(origin) + end * t - Y * (sin(pi * t) * width * 0.46)
        rings.append([p + f*side, p + Y * width * 0.17, p - f*side, p - Y * width * 0.46] if f else [p])
    model.shell(rings, mat, smooth=False)


def hat(model, berry, foliage):
    felt = material("MidnightFelt", "24262C", 0.84)
    velvet = material("CrimsonVelvet", "A50926", 0.68)

    def curl(p, i, a):
        p.z += p.xy.length ** 2 * (0.071 * cos(2*a) + 0.018 * sin(3*a))
        return p

    lathe(model, felt, [(-0.035, 0.51), (-0.035, 0.747), (0.008, 0.785), (0.050, 0.751),
                        (0.053, 0.52)], 18, shape=curl)
    lathe(model, felt, [(0, 0.48), (0.19, 0.458), (0.49, 0.496), (0.69, 0.548),
                        (0.735, 0.52), (0.741, 0.46)], 16)
    lathe(model, velvet, [(0.068, 0.479), (0.083, 0.491), (0.231, 0.479), (0.249, 0.456)], 16)
    with model.place((0.265, -0.412, 0.145), rotate(32)):
        for direction in ((-0.268, 0.012, 0.157), (0.098, -0.016, 0.305), (0.31, 0.012, 0.066)):
            leaf(model, foliage, (0, 0, 0), direction, 0.09, holly=True)
        for p in ((-0.053, -0.058, 0.032), (0.04, -0.049, 0.078), (0.051, -0.077, -0.008)):
            oval(model, berry, p, (0.059,) * 3, 6, 3)


def wool(name, rgb):
    base = [int(rgb[i:i+2], 16) / 255 for i in (0, 2, 4)]

    def stitch(u, v):
        # Mirrored yarn arcs meet at the foot of each stockinette stitch.
        x = abs(2*u - 1)
        strand = tau * (v - 0.84*x + 0.074*sin(tau*x))
        light = 0.91 + 0.14*cos(strand) - 0.075*cos(tau*x) + 0.031*sin(5*strand)
        return [c * light for c in base]

    return pattern(material(name, rgb, 0.82), 32, 32, stitch)


def scarf(model):
    red = wool("CranberryWool", "C81635")
    green = wool("EmeraldWool", "09825D")

    def drape(p, i, a):
        p.z += 0.049 * cos(a) + 0.025 * sin(2*a + 0.16*i)
        p.y *= 0.971
        return p

    yarn = [red, red, green, red, red, green, red, red]
    lathe(model, lambda i, _: yarn[i], [(2.398, 0.596), (2.416, 0.666), (2.456, 0.688),
                                        (2.517, 0.683), (2.544, 0.660), (2.606, 0.648),
                                        (2.664, 0.644), (2.707, 0.621), (2.729, 0.566)],
          24, shape=drape, uv=lambda i, j: (j * 4, i * 1.25))
    # Tails sweep round opposite sides of the knot and over the chest.
    tails = [
        [(-0.31, -0.56, 2.59), (-0.425, -0.54, 2.44), (-0.51, -0.533, 2.33),
         (-0.56, -0.532, 2.26), (-0.62, -0.509, 2.16), (-0.65, -0.489, 2.09),
         (-0.691, -0.474, 1.99), (-0.706, -0.474, 1.925), (-0.71, -0.488, 1.87)],
        [(-0.34, -0.60, 2.62), (-0.28, -0.651, 2.43), (-0.237, -0.71, 2.29),
         (-0.223, -0.744, 2.20), (-0.212, -0.762, 2.06), (-0.22, -0.757, 1.965),
         (-0.245, -0.736, 1.835), (-0.255, -0.720, 1.752), (-0.237, -0.712, 1.679)],
    ]
    stripes = [red, red, green, red, green, red, green, red]
    for j, path in enumerate(tails):
        across = Vector((0.69, -0.73, 0)) if j == 0 else Vector((0.97, -0.238, 0))
        ribbon(model, lambda i, _: stripes[i], path, [0.167, 0.248, 0.244, 0.241, 0.235,
                                                       0.235, 0.237, 0.240, 0.239], 0.074, axis=across,
               uv=lambda i, k: ((0, 5, 7, 12, 14)[k], -i * 2.25))
        for i in range(5):
            tip = Vector(path[-1]) + across * (i - 2) * 0.047
            tube(model, green if i % 2 else red,
                 [tip + 0.02 * Z, tip - 0.043 * Z, tip + Vector((0.008 * (i-2), -0.02, -0.118+0.015*(i%2)))],
                 [0.020, 0.023, 0.015], 4)
    with model.place((-0.334, -0.579, 2.52), rotate(-28) @ rotate(25, "Y")):
        oval(model, red, (0, 0, 0), (0.196, 0.139, 0.171), 10, 5, uv=lambda i, j: (j * 2, i * 2))


def snowman(model):
    snow = material("PackedSnow", "F1F6FC", 0.72)
    bark = material("HazelTwig", "4A3120", 0.78)
    charcoal = material("Coal", "27252A", 0.65)
    berry = material("WinterBerry", "DA0826", 0.29)
    foliage = material("Holly", "006237", 0.44)

    drift(model, snow, 1.21, -0.08)
    snowball(model, snow, (0, 0, 0.855), (1.025, 0.99, 0.92), 16, 9)
    snowball(model, snow, (0.035, -0.008, 2.01), (0.78, 0.739, 0.73), 16, 9)
    for sign in (-1, 1):
        twig(model, bark, sign)
    for i, (y, z) in enumerate(((-0.70, 2.269), (-0.736, 1.995), (-0.693, 1.743))):
        coal(model, charcoal, (0.066 - i * 0.018, y, z), 0.094 - 0.004 * i, 2*i + 1)
    scarf(model)
    with model.place((-0.018, -0.046, 3.012), rotate(5) @ rotate(-3, "Y")):
        snowball(model, snow, (0, 0, 0), (0.612, 0.60, 0.57), 18, 10)
        face(model, charcoal, snow)
        with model.place((0.0, 0, 0.381), rotate(-9, "Y") @ rotate(-4, "X")):
            hat(model, berry, foliage)


def peppermint(model):
    def stripe(u, _):
        if u < 0.37 or 0.493 < u < 0.558:
            return (0.796, 0.024, 0.134)
        return (1, 0.979, 0.955)

    lacquer = pattern(material("Peppermint", "FFFFFF", 0.18, coat=0.42), 512, 8, stripe)
    radius, bend, shoulder = 0.225, 0.86, 4.90
    arc = [((0, 0, 0.03), 0, 0.03)]
    for i in range(15):
        a = i * pi / 14
        center = (bend * (1 - cos(a)), 0, shoulder + bend * sin(a))
        arc.append((center, a, shoulder + bend * a))
    arc.append(((2 * bend, 0, 4.63), pi, shoulder + bend * pi + 0.27))
    rings = []
    for center, a, _ in arc:
        across = Vector((cos(a), 0, -sin(a)))
        angles = [tau * j / 16 for j in range(16)]
        rings.append([Vector(center) + radius * (cos(t) * across + sin(t) * Y) for t in angles])

    # The U coordinate accumulates distance along the centreline. Its full turn
    # at the seam keeps both the wide band and the pinstripe continuous.
    def helix(i, j):
        distance = arc[i][2] / 1.22
        return (j / 16 - distance + 0.2, distance)

    model.shell(rings, lacquer, uv=helix)


def sprigs(model):
    velvet = material("CrimsonVelvet", "BC0628", 0.59)
    pine = material("Balsam", "035432", 0.58)
    tips = material("FirTips", "198552", 0.52)
    berry = material("WinterBerry", "E61027", 0.23)
    lathe(model, velvet, [(-0.095, 0.234), (0.095, 0.239)], 12)
    for x, dz in ((-0.86, 0.24), (0.83, 0.31), (-0.54, 0.61), (0.46, 0.65)):
        root = Vector((0, -0.211, 0))
        axis = Vector((x, 0.028, dz))
        lateral = axis.cross(Y).normalized()
        leaf(model, tips, root, axis, 0.078)
        for i in range(4):
            for sign in (-1, 1):
                p = root + axis * (0.145 + 0.155 * i)
                end = axis * 0.335 + sign * lateral * (0.23 - 0.042 * i)
                end.y -= 0.093 * (i % 2)
                leaf(model, pine if i % 2 else tips, p, end, 0.071 - i * 0.009)

    for sign in (-1, 1):
        with model.place((0, -0.294, -0.035), rotate(32, "X") @ rotate(90 - sign*69), (1.32, 1.62, 1.18)):
            loop(model, velvet)
        with model.place((0, -0.302, 0), size=(sign, 1, 1 if sign < 0 else 0.83)):
            ribbon(model, velvet, [(0.025, 0, -0.014), (0.15, -0.046, -0.19),
                                   (0.26, -0.017, -0.347), (0.285, 0.086, -0.49),
                                   (0.345, 0.109, -0.61), (0.46, 0.06, -0.69), (0.488, -0.079, -0.81)],
                   [0.14, 0.22, 0.226, 0.216, 0.224, 0.235, 0.247], 0.025,
                   axis=X, rolls=[0, -6, -10, -26, 0, 19, 32])
        oval(model, berry, (0.115*sign, -0.296, 0.218 + 0.048*sign), (0.112,) * 3, 7, 3)
    with model.place((0, -0.40, 0), rotate(90, "Y"), (1, 0.85, 1)):
        lathe(model, velvet, [(-0.118, 0.115), (-0.08, 0.148), (0.085, 0.148), (0.112, 0.117)], 8)


def suspension(model, iron, brass):
    lathe(model, lambda i, _: brass if i in (0, 3) else iron,
          [(4.54, 0.083), (4.605, 0.192), (4.642, 0.246),
           (4.779, 0.241), (4.813, 0.251), (4.834, 0.221)], 12)
    for z, twist in ((4.451, 46), (4.257, -44)):
        with model.place((0, 0, z), rotate(twist)):
            path = [(0.091*cos(j*tau/10), 0, 0.153*sin(j*tau/10)) for j in range(10)]
            tube(model, iron, path, [0.032] * 10, 4, looped=True)


def lantern(model, iron, brass):
    glass = material("LanternGlow", "FFC65C", 0.36, emission=4.0)
    lathe(model, glass, [(2.665, 0.342), (3.565, 0.418)], 6, smooth=False)
    # Hexagonal eaves, a swept roof and a pendant brass finial.
    lathe(model, lambda i, _: brass if i in (1, 5) else iron,
          [(3.5, 0.488), (3.59, 0.492), (3.626, 0.551), (3.664, 0.579),
           (3.747, 0.412), (3.962, 0.172), (3.995, 0.164), (4.021, 0.104)], 6, smooth=False)
    lathe(model, iron, [(4.0, 0.062), (4.065, 0.103), (4.143, 0.052)], 8)
    lathe(model, lambda i, _: brass if i in (1, 4) else iron,
          [(2.394, 0.075), (2.479, 0.157), (2.52, 0.169), (2.61, 0.419),
           (2.656, 0.429), (2.683, 0.421), (2.714, 0.404)], 6, smooth=False)
    lathe(model, brass, [(2.23, 0), (2.34, 0.099), (2.403, 0.065)], 6, smooth=False)
    for i in range(6):
        with model.place((0, 0, 0), rotate(60*i)):
            with model.place((0, -0.261, 3.846), rotate(-44, "X")):
                starlight(model, brass, (0, 0, 0), 0.104, satellites=False)
            # Forge the corner bars wider where they socket into the rails.
            rings = []
            for z, r, w in ((2.702, 0.351, 0.074), (2.832, 0.363, 0.042),
                            (3.303, 0.407, 0.048), (3.524, 0.424, 0.087)):
                rings.append([(r - w, 0, z), (r, -w, z), (r + w, 0, z), (r, w, z)])
            model.shell(rings, iron, smooth=False)
            # One solid pointed arch per pane, just proud of the glass.
            right = [(0.205, 3.536), (0.190, 3.177), (0.148, 3.333), (0.089, 3.39)]
            profile = right + [(0, 3.46)] + [(-x, z) for x, z in reversed(right)]
            model.shell([[(x, -0.37 + d + 0.073*(3.5-z), z) for x, z in profile]
                         for d in (-0.019, 0.017)], iron, smooth=False)
            model.shell([[(0, -0.374, 3.50)], [(-0.048, -0.387, 3.40), (0, -0.411, 3.40),
                         (0.048, -0.387, 3.40), (0, -0.362, 3.40)], [(0, -0.381, 3.30)]],
                        brass, smooth=False)


def candy_cane(model):
    snow = material("PackedSnow", "F1F6FC", 0.72)
    granite = material("Granite", "6D778B", 0.79)
    iron = material("WroughtIron", "282A30", 0.45, 0.85)
    brass = material("AgedBrass", "D79B42", 0.31, 0.8)
    drift(model, snow, 0.93, -0.15)
    for x, y, angle, r in ((-0.54, -0.28, 36, 0.24), (-0.34, -0.58, 12, 0.15),
                           (0.52, -0.31, -25, 0.216), (0.33, 0.58, 15, 0.18)):
        with model.place((x, y, 0.089), rotate(angle), (r, r*0.82, r*0.71)):
            lathe(model, granite, [(-0.58, 0.92), (0.43, 1), (0.94, 0.64)], 6, smooth=False)
    peppermint(model)
    with model.place((0, 0, 4.612)):
        sprigs(model)
    with model.place((1.72, 0, 0)):
        suspension(model, iron, brass)
        lantern(model, iron, brass)


def studio(obj, output, *, dusk=False):
    """Photograph the imported GLB. Only the mesh emits the warm lantern light."""
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 32
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 5
    scene.render.resolution_percentage = 100
    scene.render.resolution_x = scene.render.resolution_y = 1024
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.world = bpy.data.worlds.new("Studio")
    sky = scene.world.node_tree.nodes["Background"].inputs
    sky["Color"].default_value = color("718ED4" if dusk else "CEE1FF")
    sky["Strength"].default_value = 0.19 if dusk else 0.57
    bpy.ops.mesh.primitive_plane_add(size=300)
    bpy.context.object.data.materials.append(material("Ground", "8DA8C0" if dusk else "B1C7D9", 0.87))

    gift = obj.name == "gift_cluster"
    post = obj.name == "candy_cane_post"
    target = Vector((0.69 if post else 0, 0, 2.95 if post else 0.80 if gift else 2.05))
    for offset, power, size, tint in [
        ((-4, -5, 7), 900, 4, "FFE6CD"), ((5, -2, 4), 430, 3.5, "CBE4FF"),
        ((1, 4, 5), 1200, 3, "DBE8FF"),
    ]:
        bpy.ops.object.light_add(type="AREA", location=target + Vector(offset))
        light = bpy.context.object
        light.rotation_euler = (-Vector(offset)).to_track_quat("-Z", "Y").to_euler()
        light.data.shape = "DISK"
        light.data.size = size
        light.data.energy = power * (0.18 if dusk else 1)
        night_tint = "E8C0B6" if offset[0] < 0 else "92B7FF"
        light.data.color = color(night_tint if dusk else tint)[:3]
    view = Vector((4, -10, 7.3) if gift else (3.2, -11, 3.7 if post else 3.1))
    bpy.ops.object.camera_add(location=target + view)
    camera = scene.camera = bpy.context.object
    camera.rotation_euler = (-view).to_track_quat("-Z", "Y").to_euler()
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = 4.85 if gift else 6.8 if post else 5.15
    scene.render.image_settings.file_format = "PNG"
    scene.render.filepath = str(output)
    if dusk:
        # Soft lens bloom from overbright pixels in the imported glass only.
        comp = bpy.data.node_groups.new("Twilight", "CompositorNodeTree")
        scene.compositing_node_group = comp
        comp.interface.new_socket(name="Image", in_out="OUTPUT", socket_type="NodeSocketColor")
        source = comp.nodes.new("CompositorNodeRLayers")
        bloom = comp.nodes.new("CompositorNodeGlare")
        bloom.inputs["Type"].default_value = "Fog Glow"
        bloom.inputs["Strength"].default_value = 1.15
        bloom.inputs["Size"].default_value = 0.73
        out = comp.nodes.new("NodeGroupOutput")
        comp.links.new(source.outputs["Image"], bloom.inputs["Image"])
        comp.links.new(bloom.outputs["Image"], out.inputs["Image"])
    bpy.ops.render.render(write_still=True)


def export(directory, name, make, budget, ground):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    model = Model()
    make(model)
    obj = model.build(name)
    triangles = len(obj.data.loop_triangles)
    if not budget[0] <= triangles <= budget[1]:
        raise ValueError(f"{name}: {triangles} triangles outside {budget}")
    materials = sorted(m.name for m in obj.data.materials)
    path = directory / (name + ".glb")
    bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", export_yup=True,
                              export_apply=True, export_animations=False, export_extras=False)

    data = path.read_bytes()
    if struct.unpack_from("<4sII", data) != (b"glTF", 2, len(data)) or len(data) >= 1_200_000:
        raise ValueError(f"Invalid GLB header or size for {name}")
    if any(b"/" + root + b"/" in data for root in (b"home", b"Users")):
        raise ValueError(f"Non-portable path in {name}")
    document = json.loads(data[20:20 + struct.unpack_from("<I", data, 12)[0]])
    node, = document["nodes"]
    if any(key in node for key in ("translation", "rotation", "scale", "matrix")):
        raise ValueError(f"Unapplied transform in {name}")
    if any("bufferView" not in img for img in document.get("images", [])):
        raise ValueError(f"External texture in {name}")
    if name == "candy_cane_post":
        glow, = [m for m in document["materials"] if m["name"] == "LanternGlow"]
        intensity = glow["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"]
        if intensity != 4 or any(abs(a-b) > 1e-6 for a, b in zip(glow["emissiveFactor"], color("FFC65C"))):
            raise ValueError("Incorrect lantern emission")

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path))
    obj, = bpy.context.scene.objects
    mesh = obj.data
    verify_shells(mesh)
    if len(mesh.loop_triangles) != triangles or sorted(m.name for m in mesh.materials) != materials:
        raise ValueError(f"Triangle count or materials changed on import of {name}")
    points = [obj.matrix_world @ v.co for v in mesh.vertices]
    bounds = [(min(c), max(c)) for c in zip(*((p.x, p.z, -p.y) for p in points))]
    if abs(bounds[1][0] - ground) > 1e-6:
        raise ValueError(f"Incorrect ground contact for {name}")
    print(f"{name}: {triangles} triangles, {len(data)} bytes, Y-up XYZ {bounds}, {materials}", flush=True)
    return obj


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--preview-dir", type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    args.out_dir.mkdir(parents=True, exist_ok=True)
    models = [
        ("gift_cluster", gifts, (1200, 2600), 0),
        ("snowman", snowman, (1800, 3400), -0.08),
        ("candy_cane_post", candy_cane, (1200, 2600), -0.15),
    ]
    for name, make, budget, ground in models:
        obj = export(args.out_dir.resolve(), name, make, budget, ground)
        if args.preview_dir:
            args.preview_dir.mkdir(parents=True, exist_ok=True)
            studio(obj, args.preview_dir.resolve() / f"{name}_day.png")
            if name == "candy_cane_post":
                bpy.ops.wm.read_factory_settings(use_empty=True)
                bpy.ops.import_scene.gltf(filepath=str(args.out_dir.resolve() / f"{name}.glb"))
                obj, = bpy.context.scene.objects
                studio(obj, args.preview_dir.resolve() / f"{name}_twilight.png", dusk=True)


if __name__ == "__main__":
    main()
