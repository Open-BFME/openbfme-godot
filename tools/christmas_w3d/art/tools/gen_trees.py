"""Build the two Christmas spruces with Blender 5.3 in background mode.

blender --background --factory-startup --python-exit-code 1 --python gen_trees.py \
    -- --out-dir ../assets/models [--preview-dir PREVIEWS]

All parts of a tree share a single mesh and a ground-level origin. Textures are
drawn in memory and embedded in the GLB. Previews use the re-import.
"""

import argparse
import json
import math
import random
import struct
import sys
from math import cos, pi, sin, tau
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector

Z = Vector((0, 0, 1))
PINE = "SpruceNeedles"
SNOW = "Snow"
BARK = "SpruceBark"
TRIM = "GoldTinsel"
STAR = "StarTopper"
RED = "Ruby"
GOLD = "Gold"
SILVER = "Silver"
BLUE = "Sapphire"
VELVET = "Velvet"
WARM = "FairyLight_Warm"
RUBY = "FairyLight_Red"
AMBER = "FairyLight_Gold"
ICE = "FairyLight_Blue"
LIGHTS = {
    WARM: ("FFE4A0", 3.2), RUBY: ("FF3B30", 3.0),
    AMBER: ("FFB82E", 3.2), ICE: ("5CC8FF", 2.8), STAR: ("FFE070", 4.0),
}
# (tip height, reach, fronds)
GRAND = [(1.67, 3.78, 15), (2.57, 3.44, 14), (3.42, 3.09, 13),
         (4.31, 2.64, 12), (5.16, 2.24, 11), (5.99, 1.81, 10),
         (6.88, 1.33, 8), (7.68, .86, 6)]
WILD = [(1.68, 3.11, 11), (2.85, 2.73, 10), (4.01, 2.28, 9),
        (5.17, 1.86, 8), (6.35, 1.40, 7), (7.51, .88, 5)]


def polar(angle, radius=1, height=0):
    return Vector((radius * cos(angle), radius * sin(angle), height))


def rgba(hex_color):
    def linear(byte):
        c = byte / 255
        return c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4

    return (*map(linear, bytes.fromhex(hex_color)), 1.0)


def needles():
    """Paint layers of feathered spruce shoots, with cutouts at the fringe."""
    rng = random.Random(194)
    w, h = 384, 512
    y, x = np.mgrid[0:h, 0:w]
    v = y / h
    half = .36 - np.maximum(v - .66, 0) * 1.01
    mask = np.abs(x / w - .5) < half - .04 * np.sin(49 * v)
    pixels = np.zeros((h, w, 4), dtype=np.float32)
    pixels[:, :, :3] = (14, 45, 29)
    pixels[:, :, 3] = mask * 255

    def stroke(p, q, width, color):
        # Taper the strokes to a point at the end of each needle.
        x0, y0 = p
        x1, y1 = q
        left = max(0, int(min(x0, x1) - width))
        right = min(w, math.ceil(max(x0, x1) + width))
        bottom = max(0, int(min(y0, y1) - width))
        top = min(h, math.ceil(max(y0, y1) + width))
        if right <= left or top <= bottom:
            return
        area = np.s_[bottom:top, left:right]
        dx, dy = x1 - x0, y1 - y0
        u, t = x[area] - x0, y[area] - y0
        f = np.clip((u * dx + t * dy) / (dx * dx + dy * dy), 0, 1)
        inside = (u - dx*f)**2 + (t - dy*f)**2 < (width * (1 - .86*f))**2
        pixels[area][inside] = (*color, 255)

    # The overlapping rows darken towards the branch crotch. Needles get
    # longer at the silhouette so individual sprays still read at RTS scale.
    for row in range(14, -1, -1):
        for side in (-1, 1):
            base = row * .055 + rng.uniform(-.015, .015)
            start = Vector((w * .5, h * base))
            spread = min(.515, 1.41 * (.915 - base))
            end = Vector((w*(.5 + side * spread * rng.uniform(.87, 1.03)),
                          h*(base + rng.uniform(.13, .20))))
            direction = (end - start).normalized()
            perp = Vector((-direction.y, direction.x))
            stroke(start, end, 13, (15, 51, 30))
            for i in range(33):
                f = i / 35
                point = start.lerp(end, f)
                length = rng.uniform(16, 33) * (1.15 - .35*f)
                for sign in (-1, 1):
                    tip = point + length * (direction + perp * sign * rng.uniform(.26, .91))
                    value = rng.uniform(.68, 1.19) * (.78 + .34*base + .29*f)
                    color = (30*value, 78*value, 48*value)
                    stroke(point, tip, rng.uniform(2, 5), color)
                    if rng.random() < .35:
                        stroke(point.lerp(tip, .43), tip, 1.6,
                               (76*value, 126*value, 84*value))
    # A dusting of frost beyond the big snow cushions.
    lit = (pixels[:, :, 1] > 102) & (v > .55)
    ice = (.5 + .5*np.sin(172*v + .036*x)) * v * lit
    pixels[:, :, :3] += ice[:, :, None] * (90, 73, 104)
    return packed_image("SpruceSpray", pixels)


def quilt():
    """Diamond quilting, running stitches and tiny embroidered gold stars."""
    y, x = np.mgrid[-1:1:512j, -1:1:512j]
    r = np.hypot(x, y)
    a = np.arctan2(y, x) * 12/pi
    u = (a + r*6) % 1 - .5
    v = (a - r*6) % 1 - .5
    d = np.minimum(.5 - abs(u), .5 - abs(v))
    pixels = np.full((512, 512, 4), 255, dtype=np.float32)
    pixels[:, :, :3] = (1 - .36*np.exp(-24*d))[:, :, None] * (174, 13, 40)
    seams = ((d < .033) & ((a*9) % 1 < .6)) | (np.abs(r-.853) < .006)
    stars = (np.sqrt(abs(u)) + np.sqrt(abs(v)) < .49) & (r > .54)
    pixels[seams | stars, :3] = (249, 185, 76)
    return packed_image("Quilt", pixels)


def packed_image(name, pixels):
    h, w, _ = pixels.shape
    image = bpy.data.images.new(name, w, h, alpha=True)
    image.pixels.foreach_set((pixels / 255).ravel())
    image.pack()
    return image


def material(name):
    finishes = {
        BARK: ("3E2718", 0, .94), SNOW: ("EEF5FC", 0, .65),
        TRIM: ("E6B83E", .85, .28), STAR: ("FFD860", .7, .2),
        RED: ("C91828", .78, .16), GOLD: ("E8B938", .85, .21),
        SILVER: ("DDE6F0", .88, .14), BLUE: ("2058B8", .76, .17),
        VELVET: ("A50D2A", 0, .85), PINE: ("FFFFFF", 0, .85),
    }
    if name in finishes:
        color, metal, roughness = finishes[name]
    else:
        color, metal, roughness = LIGHTS[name][0], 0, .25
    mat = bpy.data.materials.new(name)
    mat.use_backface_culling = True
    tree = mat.node_tree
    sockets = tree.nodes.get("Principled BSDF").inputs
    sockets["Base Color"].default_value = rgba(color)
    sockets["Metallic"].default_value = metal
    sockets["Roughness"].default_value = roughness
    if name == VELVET:
        cloth = tree.nodes.new("ShaderNodeTexImage")
        cloth.image = quilt()
        tree.links.new(cloth.outputs["Color"], sockets["Base Color"])
    if name == PINE:
        img = tree.nodes.new("ShaderNodeTexImage")
        img.image = needles()
        img.extension = 'EXTEND'
        cutout = tree.nodes.new("ShaderNodeMath")
        cutout.operation = 'GREATER_THAN'
        cutout.inputs[1].default_value = .4
        tree.links.new(img.outputs["Color"], sockets["Base Color"])
        tree.links.new(img.outputs["Alpha"], cutout.inputs[0])
        tree.links.new(cutout.outputs[0], sockets["Alpha"])
    if name in LIGHTS:
        emission, strength = LIGHTS[name]
        sockets["Emission Color"].default_value = rgba(emission)
        sockets["Emission Strength"].default_value = strength
    return mat


class Spruce:
    """Assemble closed solids in mesh space. One surface per shared material."""

    def __init__(self, grand):
        self.grand = grand
        self.name = "christmas_tree_" + ("grand" if grand else "wild")
        self.tiers = GRAND if grand else WILD
        self.rng = random.Random(1225 if grand else 1218)
        self.verts, self.uv, self.faces, self.finish = [], [], [], []

    def solid(self, vertices, faces, mat, smooth=False, uv=None):
        # Check winding locally, before Blender splits vertices at hard edges,
        # UV seams and material boundaries. Each call adds one closed shell.
        edges = set()
        volume = 0
        origin = vertices[0]
        for a, b, c in faces:
            for edge in ((a, b), (b, c), (c, a)):
                if edge in edges:
                    raise ValueError(f"Inconsistent winding on {mat} at {edge}")
                edges.add(edge)
            normal = (vertices[b] - vertices[a]).cross(vertices[c] - vertices[a])
            if normal.length_squared < 1e-14:
                raise ValueError(f"Degenerate triangle on {mat}")
            volume += normal.dot(vertices[a] - origin)
        if not all((b, a) in edges for a, b in edges) or abs(volume) < 1e-9:
            raise ValueError(f"Open or flat shell on {mat}")
        offset = len(self.verts)
        self.verts.extend(vertices)
        self.uv.extend(uv or [(0, 0)] * len(vertices))
        for i, f in enumerate(faces):
            face = f if volume > 0 else f[::-1]
            self.faces.append(tuple(offset + k for k in face))
            self.finish.append((mat if isinstance(mat, str) else mat[i], smooth))

    def build(self):
        mesh = bpy.data.meshes.new(self.name)
        mesh.from_pydata(self.verts, [], self.faces)
        uv = mesh.uv_layers.new()
        for loop in mesh.loops:
            uv.data[loop.index].uv = self.uv[loop.vertex_index]
        # Limit normal interpolation to the curved faces. Sharp folds at
        # the tips must not blend the top normals with the undersides.
        mesh.set_sharp_from_angle(angle=math.radians(55))
        slots = {}
        for face, (name, smooth) in zip(mesh.polygons, self.finish):
            if name not in slots:
                slots[name] = len(slots)
                mesh.materials.append(material(name))
            face.material_index = slots[name]
            face.use_smooth = smooth
        # Give the cushions a rounder profile than the split needles.
        # Keep the rim normals in the outward hemisphere even at folds.
        normals = [(0, 0, 0)] * len(mesh.loops)
        for face in mesh.polygons:
            if face.material_index == slots[SNOW]:
                for i in face.loop_indices:
                    normal = mesh.vertices[mesh.loops[i].vertex_index].normal
                    blend = .17 if normal.dot(face.normal) > 0 else .56
                    normals[i] = normal.lerp(face.normal, blend).normalized()
        mesh.normals_split_custom_set(normals)
        if mesh.validate(verbose=True):
            raise ValueError("Invalid source mesh")
        obj = bpy.data.objects.new(self.name, mesh)
        bpy.context.collection.objects.link(obj)
        print(self.name, len(self.faces), "triangles", flush=True)


def strips(sides, rows):
    """Triangle pairs between consecutive cross sections, wrapping each ring."""
    faces = []
    for j in range(rows - 1):
        for i in range(sides):
            a = j * sides + i
            b = j * sides + (i + 1) % sides
            faces.extend([(a, b, a + sides), (b, b + sides, a + sides)])
    return faces


def spindle(tree, center, profile, sides, mat, smooth=False, twist=0):
    """Turn a sequence of (height, radius) rings between two poles."""
    rings = profile[1:-1]
    verts = [center + polar(tau*i / sides + twist*j, r, z)
             for j, (z, r) in enumerate(rings) for i in range(sides)]
    n, end = len(verts), len(verts) - sides
    verts += [center + Z * profile[0][0], center + Z * profile[-1][0]]
    faces = strips(sides, len(rings))
    for i in range(sides):
        b = (i + 1) % sides
        faces.extend([(n, b, i), (n + 1, end + i, end + b)])
    tree.solid(verts, faces, mat, smooth)


def tube(tree, path, radius, mat, sides=3, twist=0, closed=False):
    verts = []
    for j, point in enumerate(path):
        before = path[j-1] if closed or j else path[0]
        after = path[(j+1) % len(path)] if closed else path[min(len(path)-1, j+1)]
        tangent = (after - before).normalized()
        if j == 0:
            u = tangent.cross(Z).normalized()
        else:
            u = (u - u.dot(tangent) * tangent).normalized()
        v = tangent.cross(u)
        for i in range(sides):
            a = tau * i / sides + j * twist
            verts.append(point + radius * (u * cos(a) + v * sin(a)))
    if closed:
        faces = [tuple(i % len(verts) for i in tri) for tri in strips(sides, len(path)+1)]
    else:
        faces = strips(sides, len(path))
        end = len(verts) - sides
        for i in range(1, sides-1):
            faces.extend([(0, i+1, i), (end, end+i, end+i+1)])
    tree.solid(verts, faces, mat)


def base(tree):
    rng = tree.rng
    n = 12 if tree.grand else 7
    rings = [(0 if tree.grand else -.25, .56), (.48, .39), (1.51, .34), (4.2, .21)]
    verts = []
    for j, (z, radius) in enumerate(rings):
        for i in range(n):
            r = radius * rng.uniform(.83, 1.14)
            if j == 0 and i % 2:
                r *= 1.34
            verts.append(polar(tau*i/n + .18*j, r, z) + polar(j, .06*j))
    verts.extend([Z*rings[0][0], Z*8.84])
    faces = strips(n, len(rings))
    for i in range(n):
        b = (i+1) % n
        faces.extend([(4*n, b, i), (4*n+1, 3*n+i, 3*n+b)])
    tree.solid(verts, faces, BARK)
    if not tree.grand:
        return

    # Offset rings pleat the fabric into diamonds. Each raised lozenge meets
    # a gold band and the scalloped hem sinks down to touch the ground.
    n = 24
    rings = [(.31, .32), (1.06, .16), (1.73, .10), (2.08, .067),
             (2.19, .072), (2.30, .034), (2.30, 0)]
    verts = []
    for j, (r, z) in enumerate(rings):
        for i in range(n):
            fold = i % 2
            a = tau * (i + (.5 if j == 1 else 0)) / n
            ripple = .026*cos(5*a) + .044*fold
            height = z + (.048 * fold + .016*sin(5*a) if j < 6 else 0)
            verts.append(polar(a, r + ripple, height))
    verts.extend([Z*.36, Z*0])
    faces = strips(n, len(rings))
    mats = [m for m in (VELVET, VELVET, VELVET, TRIM, VELVET, TRIM) for _ in range(2*n)]
    for i in range(n):
        b = (i+1) % n
        faces.extend([(7*n, b, i), (7*n+1, 6*n+i, 6*n+b)])
        mats.extend([VELVET, VELVET])
    uv = [(.5 + p.x/4.8, .5 + p.y/4.8) for p in verts]
    tree.solid(verts, faces, mats, uv=uv)


def frond(tree, a, length, z, width, rise, snow, crown):
    """Fold a forked outline over a bent dorsal ridge and an underside keel."""
    rng = tree.rng
    forward, across = polar(a), polar(a + pi/2)
    sweep = rng.uniform(-.34, .34) * width
    roll = rng.uniform(-.18, .18)
    upturn = rng.uniform(.085, .32)
    root = min(z + rise, crown)
    scale = (root - z) / 2
    high_tier = z > 6.05
    if high_tier:
        width *= .82
        upturn += .12

    def point(u, side, h):
        return (forward * (u * length) + across * (side * width + sweep * u * (1-u))
                + Z * (z + scale * (h + roll * side)))

    outline = [(.43, .94, .39), (.74, 1.31, -.37), (.67, .68, -.02),
               (.907, .72, -.22), (.855, .32, -.065)]
    if not tree.grand:
        outline.pop()
    # The two sides have independently weighted and pitched branchlets.
    verts, uv = [point(0, 0, 2)], [(.5, 0)]
    for side in (1, -1):
        for u, w, h in outline:
            verts.append(point(u + rng.uniform(-.021, .021),
                               side*w*rng.uniform(.89, 1.09), h + rng.uniform(-.11, .11)))
            uv.append((.5 + side*w*.375, u if u < .9 else .86))
    n = len(outline)
    tip = len(verts)
    verts.extend([point(1, 0, upturn), point(.45, 0, .99),
                  point(.71, 0, .38), point(.47, 0, -.02)])
    uv.extend([(.5, .975), (.5, .45), (.5, .71), (.5, .47)])
    high, low, keel = tip+1, tip+2, tip+3
    faces = []
    for side in range(2):
        p = [0] + list(range(1 + side*n, 1 + (side+1)*n)) + [tip]
        half = [(high, low, p[3])]
        for j, (s, t) in enumerate(zip(p, p[1:])):
            half.extend([(high if j < 3 else low, t, s), (keel, s, t)])
        faces.extend(f[::-1] if side else f for f in half)
    tree.solid(verts, faces, PINE, smooth=True, uv=uv)

    if snow:
        # Vary the uneven melting edge and the weight on either side. Tuck
        # the underside into the frond to leave narrow green lips exposed.
        spread = rng.uniform(.48, .93) * (.68 if high_tier else 1)
        fall = rng.uniform(.79, .96)
        cap = [point(.13, 0, 1.74)]
        for side in (1, -1):
            w = spread * side * rng.uniform(.76, 1.11)
            cap.extend([point(.41, .86*w, .79),
                        point(rng.uniform(.58, .69), 1.07*w, rng.uniform(.12, .35)),
                        point(fall-.066, .55*w, rng.uniform(.03, .31))])
        cap.extend([point(fall, spread * rng.uniform(-.09, .09), upturn + .05),
                    point(.435, 0, 1.30), point(.67, 0, .66),
                    point(.5, 0, .27)])
        faces = []
        for side, p in enumerate(([0, 1, 2, 3, 7], [0, 4, 5, 6, 7])):
            half = [(8, 9, p[2])]
            for j, (s, t) in enumerate(zip(p, p[1:])):
                half.extend([(8 if j < 2 else 9, t, s), (10, s, t)])
            faces.extend(f[::-1] if side else f for f in half)
        tree.solid(cap, faces, SNOW, smooth=True)
    return verts[tip], verts[4], verts[4+n]


def foliage(tree):
    rng = tree.rng
    anchors = []
    phase = -.4
    crown = 8.83 if tree.grand else 9.11
    for row, (height, radius, count) in enumerate(tree.tiers):
        phase += pi/count + .15
        tier = []
        top = row == len(tree.tiers)-1
        for i in range(count):
            angle = phase + tau * (i + rng.uniform(-.12, .12)) / count
            length = radius * rng.uniform(.90 if tree.grand else .82, 1.016)
            if i == 0:
                length = radius
            width = radius * pi/count * rng.uniform(1.05, 1.37)
            variance = .19 if tree.grand else .33
            z = height + rng.uniform(-variance, variance)
            if top:
                z += .36 if i % 2 else -.11
            rise = rng.uniform(2.01, 2.43) * (1 if tree.grand else 1.27)
            if row == len(tree.tiers)-2:
                rise *= .70
            has_snow = i % 3 != 1 if top else rng.random() < (.83 if tree.grand else .88)
            tier.append(frond(tree, angle, length, z, width, rise, has_snow, crown))
        anchors.append(tier)
    return anchors


def topper(tree):
    # The front and reverse have the same relief. Alternate facets catch the
    # light as polished gold, preserving the ridges even when bloom is on.
    grand = tree.grand
    rays = 8 if grand else 5
    center = Z * (9.425 if grand else 9.49)
    normal = polar(-1.26)
    axis = polar(-1.26 + pi/2)
    depth = .234 if grand else .172
    verts = [center + depth * normal, center - depth * normal]
    for i in range(2*rays):
        a = i * pi/rays
        if i % 2:
            r = .239 if grand else .258
        elif grand:
            r = [.84, .54, .74, .54, .73, .54, .74, .54][i//2]
        else:
            r = .58
        verts.append(center + (Z * cos(a) + axis * sin(a)) * r)
    faces, mats = [], []
    for i in range(2*rays):
        a, b = i + 2, (i+1) % (2*rays) + 2
        faces.extend([(0, a, b), (1, b, a)])
        mats.extend([STAR, TRIM] if i % 2 else [TRIM, STAR])
    tree.solid(verts, faces, mats)
    if grand:
        # A filigree ring behind the rays and a winding wire socket.
        path = [center + (Z*cos(tau*i/28) + axis*sin(tau*i/28))*.425
                for i in range(28)]
        tube(tree, path, .026, TRIM, closed=True)
        path = [polar(tau*i/8, .113 - .0018*i, 8.53 + .018*i) for i in range(25)]
        tube(tree, path, .032, TRIM)
    spindle(tree, Vector(), [(8.34, 0), (8.75 if grand else 9.04, .084),
                             (9.31, 0)], 7, TRIM)


def swags(tree, tiers):
    """Spiral up via real branch tips with suspended spans between them."""
    grand = tree.grand
    spans = 15 if grand else 10
    for k in range(2 if grand else 1):
        path = []
        for j in range(spans + 1):
            row = round((len(tiers)-1.3) * j/spans)
            angle = (-.8 if grand else -.49) + pi*k + j*(.63 if grand else .89)
            ideal = polar(angle, tree.tiers[row][1], tree.tiers[row][0])
            anchor = min((t[0] for t in tiers[row]), key=lambda p: (p-ideal).length)
            if j:
                if anchor == previous:
                    continue
                dist = (anchor - previous).length
                dip = min(.62 if grand else .49, .235 * dist)
                steps = 5 if dist > 2.10 else 4
                for m in range(1, steps):
                    f = m / steps
                    # Slightly bow each span out around the intervening tips.
                    p = previous.lerp(anchor, f)
                    drop = (math.cosh(2*f-1)-math.cosh(1)) / (math.cosh(1)-1)
                    radius = (1-f)*previous.xy.length + f*anchor.xy.length
                    p.xy = p.xy.normalized() * (radius - (.074 if grand else .066)*drop)
                    p.z += dip * drop
                    path.append(p)
            path.append(anchor)
            previous = anchor
        tube(tree, path, .049 if grand else .036, TRIM, twist=.39)


def bauble(tree, point, radius, finish, drop):
    # Stagger the latitudes of round ornaments. Leave cut glass drops flat.
    if drop:
        profile = [(-1.45, 0), (-.37, .91), (.23, .85), (1.28, 0)]
        sides = 5
    elif tree.grand:
        profile = [(-1, 0), (-.58, .83), (0, 1), (.58, .83), (1, 0)]
        sides = 6
    else:
        profile = [(-1, 0), (-.45, .89), (.45, .89), (1, 0)]
        sides = 5
    offset = profile[-1][0] * radius
    center = point - Z * (offset + (.064 if tree.grand else 0))
    spindle(tree, center, [(z*radius, r*radius) for z, r in profile], sides, finish,
            smooth=not drop, twist=0 if drop else pi/sides)
    if tree.grand:
        spindle(tree, point, [(-.12, 0), (-.077, radius*.34), (.035, 0)], 4, TRIM)


def decorate(tree, tiers):
    rng = tree.rng
    grand = tree.grand
    baubles = [8, 7, 7, 6, 5, 4, 3, 2] if grand else [5, 4, 3, 3, 2, 1]
    lamps = [10, 9, 8, 8, 7, 5, 4, 3] if grand else [6, 5, 4, 4, 3, 2]
    glass = [RED, GOLD, BLUE, RED, SILVER, GOLD, RED, BLUE] if grand else [RED, GOLD]
    bulbs = [WARM, RUBY, AMBER, WARM, ICE, AMBER, RUBY, ICE, WARM] if grand else [
        WARM, AMBER, WARM, RUBY, AMBER, WARM]
    for row, tier in enumerate(tiers):
        count = len(tier)
        phase = rng.random()
        used = set()
        for j in range(baubles[row]):
            b = int((j + phase)*count / baubles[row])
            used.add(b)
            point = tier[b][0]
            r = rng.uniform(.18, .234) * (1 - .044 * row)
            if not grand:
                r *= .93
            bauble(tree, point, r, glass[(j + row*3) % len(glass)], grand and (j+row)%3 == 1)
        for j in range(lamps[row]):
            b = int((j + (phase+.5) % 1)*count / lamps[row])
            point = tier[b][1 + (j+row) % 2] if b in used else tier[b][0]
            r = rng.uniform(.085, .112) * (1 - .032 * row)
            light = bulbs[(j + row*4) % len(bulbs)]
            spindle(tree, point - Z*.80*r, [(-1.22*r, 0), (-.14*r, r), (1.27*r, 0)],
                    5 if grand else 4, light, smooth=True)
    swags(tree, tiers)
    topper(tree)


def verify(path, tree):
    data = path.read_bytes()
    if struct.unpack_from("<4sII", data) != (b"glTF", 2, len(data)) or len(data) >= 1_500_000:
        raise ValueError(f"Bad glTF header or size for {path.name}")
    length, chunk = struct.unpack_from("<I4s", data, 12)
    doc = json.loads(data[20:20+length])
    if chunk != b"JSON" or any("uri" in item for item in doc["images"] + doc["buffers"]):
        raise ValueError("Expected a self-contained GLB")
    if len(doc["nodes"]) != 1 or set(doc["nodes"][0]) != {"mesh", "name"}:
        raise ValueError("Expected one mesh with identity transform")
    mats = {m["name"]: m for m in doc["materials"]}
    if set(mats) != {name for name, _ in tree.finish} or mats[PINE]["alphaMode"] != "MASK":
        raise ValueError("Incorrect material slots")
    for name in [WARM, RUBY, AMBER, STAR] + ([ICE] if tree.grand else []):
        color, energy = LIGHTS[name]
        material = mats[name]
        actual = material["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"]
        # Export converts the linear components and strengths to float32.
        if not math.isclose(actual, energy, abs_tol=1e-6) or not np.allclose(
                material["emissiveFactor"], rgba(color)[:3], atol=1e-6, rtol=0):
            raise ValueError(f"Incorrect emission for {name}")

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path))
    obj, = bpy.context.scene.objects
    mesh = obj.data
    if {m.name for m in mesh.materials} != set(mats):
        raise ValueError("Material names changed on import")
    count = len(mesh.loop_triangles)
    minimum, maximum = (3800, 7500) if tree.grand else (1500, 2800)
    if count != len(tree.faces) or not minimum <= count <= maximum:
        raise ValueError(f"Triangle budget exceeded or geometry changed: {count}")

    # Blender returns to Z-up on load. Measure each re-imported vertex in
    # glTF axes, including the embedded part of the wild tree trunk.
    coords = np.array([obj.matrix_world @ v.co for v in mesh.vertices])[:, (0, 2, 1)]
    coords[:, 2] *= -1
    lo, hi = coords.min(axis=0), coords.max(axis=0)
    if lo[1] != (0 if tree.grand else -.25) or not 9.95 <= hi[1] <= 10.4:
        raise ValueError(f"Bad ground or star height: {lo[1]}, {hi[1]}")
    for tri in mesh.loop_triangles:
        if any(tri.normal.dot(mesh.corner_normals[i].vector) <= 0 for i in tri.loops):
            raise ValueError(f"Reversed shading normal on {mesh.materials[tri.material_index].name}")
    r = np.linalg.norm(coords[:, (0, 2)], axis=1).max()
    needles_slot = mesh.materials.find(PINE)
    branch_ids = [v for f in mesh.polygons if f.material_index == needles_slot for v in f.vertices]
    reach = np.linalg.norm(coords[branch_ids][:, (0, 2)], axis=1).max()
    if abs(reach - tree.tiers[0][1]) > .10:
        raise ValueError(f"Bad crown radius: {reach}")
    print(f"{path.name}  {len(data)} bytes  {count} tris  Y-up min {lo}  max {hi}"
          f"  radius {r:.5f} (pine {reach:.5f})\nMaterials {', '.join(mats)}", flush=True)


def generate(grand, out):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    tree = Spruce(grand)
    base(tree)
    anchors = foliage(tree)
    decorate(tree, anchors)
    tree.build()
    path = out / (tree.name + ".glb")
    bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', export_yup=True,
                              export_apply=True, export_animations=False, export_extras=False,
                              export_lights=False, export_cameras=False, check_existing=False)
    verify(path, tree)
    return tree.name


def preview(name, folder):
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 16
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 5
    scene.cycles.diffuse_bounces = 2
    scene.render.resolution_x = 1080
    scene.render.resolution_y = 1280
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGB'
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'
    scene.world = bpy.data.worlds.new("Winter")
    ambient = scene.world.node_tree.nodes.get("Background").inputs

    # A seamless curved studio wall outside the exported scene.
    steps = [(-30, -.002), (7, -.002)] + [
        (7 + 6*sin(i*pi/24), 6 - 6*cos(i*pi/24)) for i in range(1, 13)] + [(13, 45)]
    mesh = bpy.data.meshes.new("Cyclorama")
    mesh.from_pydata([(x, y, z) for y, z in steps for x in (-40, 40)], [],
                     [(i, i+1, i+3, i+2) for i in range(0, 2*len(steps)-2, 2)])
    mesh.shade_smooth()
    backdrop = bpy.data.objects.new("Backdrop", mesh)
    scene.collection.objects.link(backdrop)
    floor = bpy.data.materials.new("Studio")
    floor.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = .87
    mesh.materials.append(floor)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.lens = 65
    target = Z * 4.97

    def area(position, size, color):
        light = bpy.data.lights.new("Softbox", 'AREA')
        light.shape = 'DISK'
        light.size = size
        light.color = color
        obj = bpy.data.objects.new("Softbox", light)
        obj.location = Vector(position)
        obj.rotation_euler = (target - obj.location).to_track_quat('-Z', 'Y').to_euler()
        scene.collection.objects.link(obj)
        return light

    key = area((-5, -7, 13), 6, (1, .86, .67))
    edge = area((2, 5, 12), 4.5, (.42, .68, 1))
    fill = area((7, -3, 6), 4, (.66, .81, 1))
    comp = bpy.data.node_groups.new("Fairy glow", 'CompositorNodeTree')
    scene.compositor_effects.new("Bloom").node_group = comp
    comp.interface.new_socket(name="Image", in_out='OUTPUT', socket_type='NodeSocketColor')
    source = comp.nodes.new("CompositorNodeRLayers")
    glow = comp.nodes.new("CompositorNodeGlare")
    glow.inputs["Type"].default_value = 'Fog Glow'
    glow.inputs["Quality"].default_value = 'High'
    glow.inputs["Size"].default_value = .62
    out = comp.nodes.new("NodeGroupOutput")
    comp.links.new(source.outputs["Image"], glow.inputs["Image"])
    comp.links.new(glow.outputs["Image"], out.inputs["Image"])
    for twilight in (False, True):
        angle = -1.86 if twilight else -.92
        camera.location = polar(angle, 22.5, 11.6 if twilight else 9.4)
        camera.rotation_euler = (target - camera.location).to_track_quat('-Z', 'Y').to_euler()
        ambient["Color"].default_value = rgba("6D95E2" if twilight else "BFDBFE")
        ambient["Strength"].default_value = .29 if twilight else .67
        surface = floor.node_tree.nodes["Principled BSDF"].inputs
        surface["Base Color"].default_value = rgba("2E466A" if twilight else "9FBFD9")
        key.energy, edge.energy, fill.energy = (225, 975, 126) if twilight else (1460, 1900, 690)
        glow.inputs["Threshold"].default_value = .65 if twilight else 2.3
        glow.inputs["Strength"].default_value = 2.45 if twilight else .5
        suffix = "twilight" if twilight else "hero"
        scene.render.filepath = str(folder / f"{name}_{suffix}.png")
        bpy.ops.render.render(write_still=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", required=True, type=Path)
    parser.add_argument("--preview-dir", type=Path)
    options = parser.parse_args(sys.argv[sys.argv.index("--")+1:])
    options.out_dir.mkdir(parents=True, exist_ok=True)
    if options.preview_dir:
        options.preview_dir.mkdir(parents=True, exist_ok=True)
    for grand in (True, False):
        name = generate(grand, options.out_dir.resolve())
        if options.preview_dir:
            preview(name, options.preview_dir.resolve())


if __name__ == "__main__":
    main()
