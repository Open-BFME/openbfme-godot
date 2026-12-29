"""Build the Christmas mod's original, static headgear meshes in Blender 5.3.

From the mod directory, run

    blender --background --factory-startup --python-exit-code 1 \
        --python tools/gen_headgear.py -- --out-dir assets/models

Pass --preview-dir with a directory outside the project to photograph the GLBs.
All parts are built in object space. Blender +Y faces forward (glTF -Z).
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
FRONT = Vector((0, 1, 0))
RIGHT = Vector((1, 0, 0))


def rgb(code):
    return np.array(tuple(bytes.fromhex(code))) / 255.0


def linear(code):
    c = rgb(code)
    return tuple(np.where(c < .04045, c / 12.92, ((c + .055) / 1.055) ** 2.4))


def maps(name, albedo, relief, strength):
    """Bake periodic height derivatives as OpenGL tangent normals, entirely in memory."""
    def image(suffix, data, space):
        h, w = data.shape[:2]
        img = bpy.data.images.new(name + suffix, w, h, alpha=False)
        img.colorspace_settings.name = space
        rgba = np.ones((h, w, 4), dtype=np.float32)
        rgba[:, :, :3] = np.clip(data, 0, 1)
        img.pixels.foreach_set(rgba.ravel())
        img.update()
        img.pack()
        return img

    def slope(axis):
        return (np.roll(relief, 1, axis) - np.roll(relief, -1, axis)) * strength

    normals = np.stack((slope(1), slope(0), np.ones_like(relief)), axis=-1)
    normals /= np.linalg.norm(normals, axis=-1, keepdims=True)
    return image(" dye", albedo, 'sRGB'), image(" relief", normals * .5 + .5, 'Non-Color')


V, U = np.mgrid[0:256, 0:256] / 256.0


def noise(rng, freq, u=U, v=V):
    """Tileable value noise. The coordinates can be warped by a coarser octave."""
    grid = rng.uniform(-1, 1, (freq, freq))
    x, y = u * freq, v * freq
    i, j = np.floor(x).astype(int), np.floor(y).astype(int)
    a, b = x - i, y - j
    a, b = a * a * (3 - 2 * a), b * b * (3 - 2 * b)
    return sum(wx * wy * grid[(j + dy) % freq, (i + dx) % freq]
               for dx, wx in enumerate((1 - a, a)) for dy, wy in enumerate((1 - b, b)))


def fleece():
    rng = np.random.default_rng(509)
    u = U + .028 * noise(rng, 9) + .008 * noise(rng, 31)
    v = V + .028 * noise(rng, 9) + .008 * noise(rng, 31)
    locks = noise(rng, 19, u, v)
    curls = np.sin(7 * locks + 2 * noise(rng, 36, u, v))
    pile = .45 * locks + .16 * curls + .30 * noise(rng, 67, u, v) + .21 * noise(rng, 193)
    return maps("Fleece", rgb("faf6f0") + .095 * pile[:, :, None], pile, .63)


def velvet(code, wrapped=False):
    rng = np.random.default_rng(876)
    nap = noise(rng, 8) + .55 * noise(rng, 23) + .38 * noise(rng, 75)
    warp = np.cos(tau * 77 * U + 1.7 * nap)
    weft = np.sin(tau * 77 * V + .8 * nap)
    pile = .26 * warp * weft + .17 * warp + .4 * noise(rng, 198)
    if wrapped:
        seam = (3 * V - U + .5) % 1 - .5
        pile += 1.10 * np.exp(-((seam + .090) / .075) ** 2) - 2.45 * np.exp(-(seam / .041) ** 2)
    return maps("Velvet", rgb(code) * (1 + .055 * nap + .106 * pile)[:, :, None], pile, .27)


def goldwork():
    """One repeat of the raised diamond braid between two twisted gold cords."""
    def ridge(distance, width):
        return np.exp(-(distance / width) ** 2)

    x, y = abs(U - .5), abs(V - .5)
    cord = ridge(y - .37, .037) * (.84 + .16 * np.cos(tau * (U * 42 + 6 * y)))
    outer = ridge(x * .80 + y - .285, .027)
    inner = ridge(x * .80 + y - .195, .017)
    stud = np.maximum(0, 1 - (x / .115 + y / .15))
    knot = ridge(np.hypot((x - .5) * 1.56, y) - .084, .037)
    curls = ridge(y - .206 + .082 * np.cos(2 * tau * x), .016) * (x > .24)
    thread = np.maximum.reduce([outer, inner, stud * 1.65, knot, curls, cord])
    relief = thread + .39 * ridge(y - .301, .014) + .26 * ridge(y - .442, .018)
    light = np.clip(.18 + relief + .17 * np.cos(24 * pi * U) ** 2, 0, 1)
    dye = rgb("995214") + light[:, :, None] * (rgb("ffe074") - rgb("995214"))
    return maps("Brocade", dye, relief, 1.65)


def grain():
    """Long shallow striations following the beam and each tine."""
    rng = np.random.default_rng(381)
    u = U + .021 * noise(rng, 3) + .007 * noise(rng, 10)
    lines = noise(rng, 29, u, V * 3 / 29)
    grooves = np.minimum(0, lines - .12) + .26 * noise(rng, 57, u, V * 6 / 57)
    height = grooves + .16 * noise(rng, 95)
    return maps("Antler", (.954 + .157 * height)[:, :, None], height, .39)


def veins():
    # Bend the secondary veins towards the serrations. Fade at the outer edges.
    x = abs(U - .5)
    stem = np.exp(-(x / .017) ** 2)
    rib = np.sin(pi * (V - .33 * x - .36 * x * x - .002) * 4)
    height = stem + .53 * np.exp(-(rib / .145) ** 2) * (1 - 2 * x)
    dye = rgb("1c642e") + height[:, :, None] * rgb("3c4610")
    return maps("Holly", dye, height, .83)


def brass():
    """Stamp the two rows of sound holes and lower slots into the jingle bells."""
    x = ((U + .125) % .25 - .125) * 2.75
    top = np.hypot(x, V - .707) - .059
    bottom = np.hypot(x, V - .302) - .060
    slit = np.maximum(abs(x) - .016, V - .302)
    cut = np.minimum.reduce([top, bottom, slit])
    height = np.clip(cut * 85, -1, 1) + .46 * np.exp(-((abs(V - .5) - .07) / .017) ** 2)
    dye = rgb("e8b93a") * np.clip(.55 + .52 * height, .039, 1.15)[:, :, None]
    return maps("Jingle", dye, height, .63)


class Model:
    """A single static mesh with one surface per material and welded UV seams."""

    def __init__(self):
        self.points, self.tints, self.faces, self.uv, self.slots = [], [], [], [], []
        self.materials = []

    def material(self, name, roughness, color="ffffff", metal=0, textures=None):
        mat = bpy.data.materials.new(name)
        mat.use_backface_culling = True
        tree = mat.node_tree
        shader = tree.nodes.get('Principled BSDF')
        shader.inputs['Base Color'].default_value = (*linear(color), 1)
        shader.inputs['Roughness'].default_value = roughness
        shader.inputs['Metallic'].default_value = metal
        if textures:
            dye, relief = (tree.nodes.new('ShaderNodeTexImage') for _ in textures)
            dye.image, relief.image = textures
            normal = tree.nodes.new('ShaderNodeNormalMap')
            tree.links.new(dye.outputs['Color'], shader.inputs['Base Color'])
            tree.links.new(relief.outputs['Color'], normal.inputs['Color'])
            tree.links.new(normal.outputs['Normal'], shader.inputs['Normal'])
        self.materials.append(mat)
        return len(self.materials) - 1

    def vertex(self, point, tint=1.0):
        self.points.append(tuple(point))
        self.tints.append((tint,) * 3 if np.isscalar(tint) else tint)
        return len(self.points) - 1

    def face(self, material, indices, uv):
        self.faces.append(indices)
        self.uv.extend(uv)
        self.slots.append(material)

    def stitch(self, material, a, b, v, w, repeats=1, skip=()):
        sides = len(a)
        for i in range(sides):
            if i in skip:
                continue
            j = (i + 1) % sides
            u, t = repeats * i / sides, repeats * (i + 1) / sides
            self.face(material, (a[i], a[j], b[j], b[i]), ((u, v), (t, v), (t, w), (u, w)))

    def cap(self, material, ring, v, point, tint, w, repeats=1):
        pole = self.vertex(point, tint)
        sides = len(ring)
        for i in range(sides):
            u, t = repeats * i / sides, repeats * (i + 1) / sides
            self.face(material, (ring[i], ring[(i + 1) % sides], pole),
                      ((u, v), (t, v), ((u + t) * .5, w)))

    def loft(self, material, sides, rows, repeats=1, *, loop=None, caps=None):
        """Join cross sections. Each row supplies a V coordinate and a polar sampler."""
        rings = []
        for v, sample in rows:
            ring = [self.vertex(*sample(tau * i / sides)) for i in range(sides)]
            rings.append((v, ring))
        if loop is not None:
            rings.append((loop, rings[0][1]))
        for (v, a), (w, b) in zip(rings, rings[1:]):
            self.stitch(material, a, b, v, w, repeats)
        if caps is not None:
            for (v, ring), end in zip((rings[0], rings[-1]), caps):
                self.cap(material, ring, v, *end, repeats)

    def export(self, path):
        mesh = bpy.data.meshes.new(path.stem)
        mesh.from_pydata(self.points, [], self.faces, shade_flat=False)
        for mat in self.materials:
            mesh.materials.append(mat)
        for face, slot in zip(mesh.polygons, self.slots):
            face.material_index = slot
        uv = mesh.uv_layers.new()
        uv.uv.foreach_set("vector", np.asarray(self.uv, dtype=np.float32).ravel())
        colors = mesh.color_attributes.new("Tint", 'BYTE_COLOR', 'POINT')
        for item, tint in zip(colors.data, self.tints):
            item.color = (*tint, 1)
        mesh.color_attributes.render_color_index = 0
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        # Thin ribbon and leaf edges need distinct front and back shading normals.
        bm.normal_update()
        for edge in bm.edges:
            if edge.calc_face_angle() > 1.78:
                edge.smooth = False
        bm.to_mesh(mesh)
        bm.free()
        if mesh.validate():
            raise ValueError(f"{path.stem} needed mesh repairs")
        obj = bpy.data.objects.new(path.stem, mesh)
        bpy.context.collection.objects.link(obj)
        bpy.ops.export_scene.gltf(
            filepath=str(path), export_format='GLB', export_yup=True, export_apply=True,
            export_normals=True, export_tangents=True, export_vertex_color='ACTIVE',
            export_image_format='AUTO', export_animations=False, export_skins=False,
            export_morph=False, export_extras=False, check_existing=False)


def puff(model, mat, center, size, sides=16, count=8):
    """Roll a fleece tuft into lobes of uneven sizes, shading their roots."""
    locks = []
    for j in range(18):
        angle = j * 2.399963   # Golden angle distributes locks around the pom.
        z = (j - 8.5) / 9
        r = (1 - z * z) ** .5
        locks.append(Vector((r * cos(angle), r * sin(angle), z)) * (1 + .019 * sin(5 * j)))

    def sample(a, b):
        x, y, z = cos(a) * cos(b), sin(a) * cos(b), sin(b)
        direction = Vector((x, y, z))
        root = 1 - max(direction.dot(lock) for lock in locks)
        p = center + Vector((x * size[0], y * size[1], z * size[2])) * (1.092 - 1.46 * root)
        return p, min(1, 1.07 - 2.24 * root)

    rows = [(j / (count + 1), lambda a, b=pi * (j / (count + 1) - .5): sample(a, b))
            for j in range(1, count + 1)]
    model.loft(mat, sides, rows, 2, caps=[(*sample(0, -pi / 2), 0), (*sample(0, pi / 2), 1)])


def cuff(model, wool, hero):
    # The inner lip stays circular at the attachment point, independently of the fleece.
    profile = [(.780, .058), (.862, 0), (1.008, .040), (1.051, .190),
               (1.041, .333), (.985, .417), (.800, .391)]

    def strand(a, r, h):
        weight = min(1, (r - .78) * 4.9)
        phase = 13 * a + .48 * sin(4 * a + 3 * h) + .71 * sin(9 * a - 5 * h) + 2 * h
        tuck = ((1 + cos(phase)) / 2) ** 2
        fluff = .014 * sin(7 * a + 6 * h) + .016 * sin(18 * a - 4 * h)
        radius = r + weight * (.024 - .064 * tuck + fluff + (.047 if hero else 0))
        height = h + weight * ((h - .19) * (.14 - .31 * tuck) + .011 * sin(5 * a))
        if h == 0:
            height = 0
        shade = (.79 + .21 * weight) * (1 - .25 * tuck)
        return (radius * cos(a), radius * sin(a), height * (1.15 if hero else 1)), shade

    rows = [(i * .16, lambda a, r=r, h=h: strand(a, r, h)) for i, (r, h) in enumerate(profile)]
    model.loft(wool, 52 if hero else 44, rows, 8, loop=1.5)


# Pairs of silhouette rails in the bend plane, then the transverse half-width.
# The inner rail is shorter so the velvet compresses under the turn of the hat.
TROOP = [
    (-.765, .465, .765, .465, .765),
    (-.870, .260, .870, .260, .870),
    (-.854, .485, .853, .490, .846),
    (-.768, .708, .753, .650, .765),
    (-.745, .818, .774, .755, .744),
    (-.674, .947, .692, .867, .667),
    (-.588, 1.223, .638, 1.108, .613),
    (-.478, 1.530, .618, 1.305, .560),
    (-.299, 1.828, .642, 1.461, .468),
    (-.020, 2.034, .679, 1.564, .395),
    (.322, 2.137, .760, 1.626, .341),
    (.701, 2.114, .864, 1.624, .279),
    (1.024, 1.965, .966, 1.555, .225),
    (1.268, 1.718, 1.054, 1.430, .163),
    (1.364, 1.395, 1.150, 1.295, .105),
]

HERO = [
    (-.765, .510, .765, .510, .765),
    (-.915, .305, .915, .305, .915),
    (-.889, .504, .889, .504, .889),
    (-.854, .700, .854, .700, .854),
    (-.837, .826, .845, .788, .825),
    (-.752, .968, .755, .938, .747),
    (-.770, 1.061, .770, 1.026, .752),
    (-.667, 1.325, .681, 1.218, .658),
    (-.576, 1.683, .623, 1.424, .583),
    (-.388, 2.023, .637, 1.637, .491),
    (-.062, 2.273, .700, 1.777, .422),
    (.368, 2.394, .795, 1.838, .361),
    (.780, 2.362, .928, 1.811, .316),
    (1.148, 2.188, 1.049, 1.719, .245),
    (1.418, 1.881, 1.170, 1.581, .178),
    (1.517, 1.538, 1.306, 1.461, .093),
]


def crown(model, cloth, hero):
    rails = HERO if hero else TROOP
    axis = Vector((.78, -.626, 0)).normalized()
    side = UP.cross(axis)

    def drape(a, j):
        left, high, right, low, width = rails[j]
        t = j / (len(rails) - 1)
        phase = a + .34 * sin(t * 5 + a) + .18 * sin(t * 10 - a)
        pleat = (.050 * cos(5 * phase + 3 * t) - .026 * sin(8 * a - 7 * t)
                 + .040 * cos(3 * a + 7 * t) + .021 * sin(7 * a + 8 * t))
        # Pull a bias fold from the lower seam towards the gathered inside edge.
        bias = cos((j - (5.7 if hero else 4.7)) * 2.10 + 2.2 * cos(a) + .65 * sin(2 * a))
        fold = pleat + bias * .091 * max(0, 1 - abs(t - .39) * 3.65)
        fold *= min(1, max(0, (t - (.22 if hero else .04)) * 7)) * (1.22 if hero else 1)
        x = cos(a) * (1 + fold)
        y = sin(a) * (1 + fold)
        center = (left + right) / 2 * axis + (high + low) / 2 * UP
        radial = (right - left) / 2 * axis + (low - high) / 2 * UP
        point = center + x * radial + y * width * side
        if j > (3 if hero else 2):
            point += side * (.082 * sin(t * 7) * sin(t * pi))
            point.z += .054 * sin(2 * a + 5 * t) * sin(t * pi)
        shade = min(1, max(.4, .885 + 2.65 * fold - .11 * cos(a) * sin(pi * t)))
        if j < 2:
            shade = .32 if j == 0 else .48
        return point, (shade, shade ** 1.55, shade ** 1.23)

    rows = [(i * .23, lambda a, i=i: drape(a, i)) for i in range(len(rails))]
    last = rails[-1]
    end = axis * ((last[0] + last[2]) * .5) + UP * ((last[1] + last[3]) * .5)
    model.loft(cloth, 24, rows, 5, caps=[(.73 * UP, .30, -.35), (end - UP * .08, .75, rows[-1][0] + .15)])
    return end


def holly(model, gold):
    emerald = model.material("Winter holly", .35, textures=veins())
    scarlet = model.material("Scarlet berries", .20, "d91424")
    radial = Vector((-.37, .929, 0)).normalized()
    along = radial.cross(UP)
    pin = .975 * radial + .615 * UP

    # Pairs of short and long teeth flank a raised central vein. The three blades
    # curl around the headband and turn their faces to the light at different angles.
    def leaf(angle, length, width, twist):
        def blade(t, s, depth):
            x = length * t * cos(angle) - width * s * sin(angle)
            z = length * t * sin(angle) + width * s * cos(angle)
            r = depth + .045 * sin(t * pi) + twist * s - x * x * .46 - max(z, 0) * .15
            r -= .068 * max(0, 1 - 3 * t)  # Tuck the stems behind the gold band.
            return pin + x * along + z * UP + r * radial

        base = model.vertex(blade(0, 0, 0), .38)
        tip = model.vertex(blade(1, 0, .029), .95)
        spine = []
        uv = {base: (.5, 0), tip: (.5, 1)}
        for t, w in [(.13, .44), (.17, .98), (.35, .61), (.44, 1.11),
                     (.56, .60), (.72, .89), (.79, .36)]:
            spine.append([model.vertex(blade(t, -w, 0), (.51, .74, .43)),
                          model.vertex(blade(t, 0, .05), (.93, 1, .71)),
                          model.vertex(blade(t, w, 0), (.39, .58, .43)),
                          model.vertex(blade(t, 0, -.018), .34)])
            for index, u in zip(spine[-1], (-w, 0, w, 0)):
                uv[index] = (.5 + .44 * u, t)

        def panel(*indices):
            model.face(emerald, indices, [uv[k] for k in indices])

        for i in range(4):
            j = (i + 1) % 4
            panel(base, spine[0][i], spine[0][j])
            for p, q in zip(spine, spine[1:]):
                panel(p[i], p[j], q[j], q[i])
            panel(tip, spine[-1][i], spine[-1][j])

    leaf(1.96, .453, .121, -.027)
    leaf(.545, .446, .127, .019)
    leaf(3.15, .428, .118, .012)
    for x, z, depth in ((-.084, -.048, .083), (.083, -.036, .091), (-.006, .092, .097)):
        berry = pin + x * along + z * UP + depth * radial
        rows = [(t, lambda a, t=t: (berry + .087 * (sin(pi * t) * (cos(a) * along + sin(a) * UP)
                                                    - cos(pi * t) * radial), .60 + .4 * t))
                for t in (.22, .5, .78)]
        model.loft(scarlet, 9, rows, caps=[(berry - .088 * radial, .55, 0), (berry + .084 * radial, 1, 1)])
    # A little star-shaped pin at the join of the three berries.
    star = pin + .172 * radial
    model.loft(gold, 8, [(.5, lambda a: (star + (.042 + .016 * cos(4 * a)) *
                                                 (cos(a) * along + sin(a) * UP), .9))],
               caps=[(star - radial * .055, .65, 0), (star + radial * .031, 1, 1)])


def regalia(model, tip):
    braid = model.material("Gold brocade", .28, metal=.88, textures=goldwork())
    gold = model.material("Burnished gold", .28, "e0b038", .88)
    profile = [(.873, .427, 0), (.956, .462, .07), (.960, .499, .17),
               (.917, .673, .84), (.896, .704, .96), (.832, .689, 1)]
    rows = [(v, lambda a, r=r, h=h: ((r * cos(a), r * sin(a), h + .009 * cos(3 * a)), 1))
            for r, h, v in profile]
    model.loft(braid, 32, rows, 16, loop=1.12)
    holly(model, gold)

    stem = Vector((.29, -.22, -.932)).normalized()
    x = FRONT.cross(stem).normalized()
    y = stem.cross(x)
    profile = [(-.034, .109), (-.014, .138), (.026, .126), (.095, .169)]
    rows = [(j / 4, lambda a, d=d, r=r:
             (tip + stem * d + (x * cos(a) + y * sin(a)) * r, .94)) for j, (d, r) in enumerate(profile)]
    model.loft(gold, 12, rows, caps=[(tip - stem * .052, .60, -.1), (tip + stem * .135, .86, 1)])
    return tip + stem * .372


def hat(hero):
    model = Model()
    cloth = model.material("Royal velvet" if hero else "Crimson velvet", .72,
                           textures=velvet("a00c1b" if hero else "c81825"))
    wool = model.material("Ermine fleece" if hero else "Ivory fleece", .92, textures=fleece())
    cuff(model, wool, hero)
    tip = crown(model, cloth, hero)
    if hero:
        puff(model, wool, regalia(model, tip), (.344, .337, .350))
    else:
        puff(model, wool, tip + Vector((.051, -.055, -.203)), (.307, .297, .307))
    return model


# Each row is a beam centre and radius. The keys designate the fork segments
# that donate two adjacent quads to the root of a tine.
BEAM = [
    (.568, .050, .401, .102), (.609, .031, .555, .136),
    (.647, .011, .634, .114), (.772, -.018, .744, .112),
    (.864, -.072, .816, .102), (.970, -.114, .912, .104),
    (1.074, -.168, 1.057, .094), (1.134, -.205, 1.175, .080),
    (1.178, -.236, 1.317, .079), (1.190, -.264, 1.442, .066),
    (1.187, -.301, 1.573, .053), (1.203, -.322, 1.711, .040),
    (1.234, -.318, 1.836, .022), (1.245, -.312, 1.900, 0),
]
TINES = {
    2: [(.573, .042, .823, .084), (.461, .104, .883, .074),
        (.363, .166, .966, .060), (.310, .234, 1.069, .045),
        (.294, .289, 1.181, .023), (.298, .311, 1.235, 0)],
    5: [(.869, -.108, 1.098, .076), (.772, -.072, 1.152, .065),
        (.682, -.044, 1.244, .054), (.638, -.021, 1.376, .042),
        (.643, -.005, 1.501, .024), (.664, .016, 1.579, 0)],
    8: [(1.046, -.270, 1.431, .062), (.981, -.296, 1.484, .055),
        (.924, -.330, 1.561, .043), (.901, -.356, 1.660, .031),
        (.898, -.375, 1.745, .020), (.883, -.376, 1.803, 0)],
}


def antler(model, horn, side):
    dark, light = np.array(linear("6b4a2e")), np.array(linear("b89872"))

    def branch(path, root=None):
        centers = [Vector(row[:3]) for row in path]
        if side < 0:
            for j, p in enumerate(centers):
                t = j / (len(centers) - 1)
                p.x += .031 * sin(6 * p.z) * t
                p.y += .068 * sin(7 * p.x) * t
                p.z -= (.048 if root is None else .076 * cos(7 * p.x)) * t

        def mirror(p):
            return (side * p.x, p.y, p.z)

        n = 8 if root is None else 6
        prev = root
        for j, p in enumerate(centers[:-1]):
            tang = (centers[j + 1] - centers[max(0, j - 1)]).normalized()
            inward = tang.cross(FRONT).normalized()
            forward = inward.cross(tang)
            axis = -inward if root is None else inward
            radius = path[j][-1]
            shade = max(0, (.119 - radius) / .119)
            ring = []
            for i in range(n):
                a = tau * i / n
                ridge = sin(3 * a + .54 * j)
                offset = (axis * cos(a) + forward * .944 * sin(a)) * radius * (1 + .066 * ridge)
                tint = (dark + (light - dark) * shade ** 1.32) * (.94 + .09 * ridge)
                if root is None and j - 1 in TINES and i == 4:
                    # Raise the inside web of the fork to round the crotch.
                    offset += tang * (.60 * radius)
                ring.append(model.vertex(mirror(p + offset), tint))
            v = (j + 1) / len(path)
            if prev is None:
                model.cap(horn, ring, v, mirror(p - .043 * UP), dark, 0)
            elif root is None and j - 1 in TINES:
                model.stitch(horn, prev, ring, v - 1 / len(path), v, skip=(3, 4))
                # Share this six-edge loop with the tine, even across the UV seam.
                fork = [prev[4], prev[3], ring[3], ring[4], ring[5], prev[5]]
                branch(TINES[j - 1], fork)
            else:
                model.stitch(horn, prev, ring, v - 1 / len(path), v)
            prev = ring
        model.cap(horn, prev, v, mirror(centers[-1]), light, 1)

    branch(BEAM)


def headband(model, velvet_wrap):
    half_arc = 1.48

    def wrap(a, t):
        angle = (2 * t - 1) * half_arc
        center = Vector((.863 * sin(angle), .078 * cos(angle), .033 + .47 * cos(angle)))
        normal = Vector((.47 * sin(angle), 0, .863 * cos(angle))).normalized()
        seam = cos(16 * pi * t + a)
        offset = .089 * cos(a) * normal + .128 * sin(a) * FRONT
        return center + offset * (1 - .05 * seam), .855 - .14 * seam

    rows = [(i / 4, lambda a, t=i / 16: wrap(a, t)) for i in range(17)]
    model.loft(velvet_wrap, 8, rows, caps=[((-.868, 0, 0), .55, -.10), ((.868, 0, 0), .55, 4.1)])


def bow(model, satin, center):
    # A length of folded ribbon returns behind each flared loop to meet the knot.
    # Each row gives distance from the knot, depth, rise, width, and turn angle.
    loop = [(.028, .006, 0, .031, 0), (.128, .043, .029, .082, -.25),
            (.210, .029, .055, .097, .43), (.237, -.009, .052, .091, 1.57),
            (.211, -.060, .046, .091, 2.82), (.128, -.078, .022, .075, 3.33),
            (.028, -.043, 0, .028, 3.14)]
    for side in (-1, 1):
        def ribbon(a, section):
            x, y, z, w, angle = section
            bulge = .019 * sin(a)
            p = Vector((side * (x + bulge * sin(angle)), y + bulge * cos(angle), z + w * cos(a)))
            return center + p, .79 + .17 * sin(a) + .04 * cos(a)

        rows = [(i / 7, lambda a, section=section: ribbon(a, section)) for i, section in enumerate(loop)]
        join = center + RIGHT * (.008 * side)
        model.loft(satin, 4, rows, caps=[(join, .68, -.1), (join - .034 * FRONT, .48, 1)])

        # A mitred cut and a raised fold at each loose end.
        edge = [(.009, -.019), (.079, -.017), (.194, -.177), (.122, -.149), (.081, -.225)]
        front, back = [], []
        for x, z in edge:
            p = center + Vector((x * side, -.015 + .095 * z, z))
            front.append(model.vertex(p + .009 * FRONT, .93))
            back.append(model.vertex(p - .009 * FRONT, .60))
        model.stitch(satin, front, back, 0, 1)
        ridge = center + Vector((.088 * side, -.025, -.105))
        model.cap(satin, front, .40, ridge + .033 * FRONT, .63, .60)
        model.cap(satin, back, .40, ridge - .022 * FRONT, .44, .60)

    rows = [(z, lambda a, z=z, r=r: (center + Vector((cos(a) * r, sin(a) * r, z)), .92))
            for z, r in [(-.056, .049), (0, .074), (.056, .053)]]
    model.loft(satin, 6, rows, caps=[(center - UP * .068, .61, -.07), (center + UP * .068, 1, .07)])


def bell(model, metal, knot):
    link = knot + .011 * FRONT - .088 * UP
    rows = [(v, lambda a, r=r, y=y: (link + Vector((r * cos(a), y, 1.32 * r * sin(a))), 1))
            for r, y, v in [(.028, -.007, .82), (.059, -.007, .85), (.045, .019, .88)]]
    model.loft(metal, 8, rows, loop=.91)
    ball = knot + .019 * FRONT - .226 * UP
    profile = [(.053, -.096, .11), (.103, -.036, .37), (.117, -.013, .46),
               (.117, .011, .54), (.101, .055, .68), (.065, .093, .86)]
    rows = [(v, lambda a, r=r, z=z: (ball + Vector((r * cos(a), r * sin(a), z)), 1))
            for r, z, v in profile]
    model.loft(metal, 10, rows, caps=[(ball - .109 * UP, .84, 0), (ball + .106 * UP, 1, 1)])


def antlers():
    model = Model()
    band = model.material("Wrapped velvet", .72, textures=velvet("b71321", wrapped=True))
    wool = model.material("Snow tufts", .92, textures=fleece())
    horn = model.material("Polished antler", .55, textures=grain())
    satin = model.material("Red satin", .31, "ce1025")
    metal = model.material("Jingle brass", .22, metal=.9, textures=brass())
    headband(model, band)
    for side in (-1, 1):
        antler(model, horn, side)
        puff(model, wool, Vector((.594 * side, .040, .472)), (.224, .206, .161), 10, 5)
        center = Vector((.595 * side, .254, .461))
        bow(model, satin, center)
        bell(model, metal, center)
    return model


def verify(path, budget, height):
    data = path.read_bytes()
    magic, version, size, length, kind = struct.unpack_from('<4sIII4s', data)
    if (magic, version, size, kind) != (b'glTF', 2, len(data), b'JSON') or size >= 1_200_000:
        raise ValueError(f"Invalid GLB or file size: {path.name}")
    if any(b"/" + root + b"/" in data for root in (b"home", b"Users")):
        raise ValueError(f"Private path in {path.name}")
    gltf = json.loads(data[20:20 + length])
    if any('uri' in entry for entry in gltf['images'] + gltf['buffers']):
        raise ValueError(f"External resource in {path.name}")
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path), merge_vertices=True)
    obj, = bpy.context.scene.objects
    if not obj.matrix_world.is_identity:
        raise ValueError(f"Unapplied transform on {obj.name}")
    mesh = obj.data
    coords = np.asarray([(v.co.x, v.co.z, -v.co.y) for v in mesh.vertices])
    low, high = coords.min(axis=0), coords.max(axis=0)
    count = len(mesh.loop_triangles)
    if not budget[0] <= count <= budget[1]:
        raise ValueError(f"{count} triangles outside {budget}")
    if low[1] != 0 or abs(high[1] - height) > .06:
        raise ValueError(f"Wrong vertical bounds {low}, {high}")
    if any(f.normal.dot(mesh.corner_normals[i].vector) <= 0 for f in mesh.polygons for i in f.loop_indices):
        raise ValueError(f"Inverted shading normal on {obj.name}")
    if path.stem.startswith("santa"):
        brim = coords[coords[:, 1] < .22, ::2]
        radii = np.linalg.norm(brim, axis=1)
        target = 1.10 if "hero" in path.stem else 1.05
        if abs(radii.min() - .78) > .01 or abs(radii.max() - target) > .07:
            raise ValueError(f"Incorrect cuff radii {radii.min()}, {radii.max()}")
        contact = brim[radii < .79]
    else:
        if abs(high[0] - low[0] - 2.5) > .10:
            raise ValueError(f"Incorrect antler span {low}, {high}")
        contact = coords[coords[:, 1] == 0, ::2]
    if not np.allclose(contact.min(axis=0) + contact.max(axis=0), 0, atol=1e-6):
        raise ValueError(f"Off-centre attachment on {obj.name}")

    # Weld only for this inspection. Check edge winding and signed volume per shell,
    # so a small inverted accessory cannot hide in a larger positive volume.
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
    if len(bm.faces) != count or any(not e.is_contiguous for e in bm.edges):
        raise ValueError(f"Collapsed, open or inconsistently wound edges on {obj.name}")
    bm.faces.index_update()
    bm.faces.ensure_lookup_table()
    shell = {}
    pending = set(bm.faces)
    while pending:
        start = pending.pop()
        stack = [start]
        volume = 0
        while stack:
            face = stack.pop()
            shell[face.index] = start.index
            a, b, c = (vert.co for vert in face.verts)
            volume += a.dot(b.cross(c))
            for edge in face.edges:
                for neighbor in edge.link_faces:
                    if neighbor in pending:
                        pending.remove(neighbor)
                        stack.append(neighbor)
        if volume <= 0:
            raise ValueError(f"Inside-out shell on {obj.name}")
    # Accessories nest inside the main body, but each shell must be simple.
    tree = BVHTree.FromBMesh(bm)
    for i, j in tree.overlap(tree):
        if i < j and shell[i] == shell[j] and set(bm.faces[i].verts).isdisjoint(bm.faces[j].verts):
            raise ValueError(f"Self-intersection on {obj.name}, faces {i} and {j}")
    bm.free()
    print(f"{obj.name}: {count} tris, {size} bytes, Y-up {low} to {high}, origin {tuple(obj.location)}, "
          f"materials {[m.name for m in mesh.materials]}", flush=True)


def studio(paths, folder):
    """Light a fresh import, keeping the set and cameras out of the exports."""
    folder.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 12
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 5
    scene.view_settings.view_transform = 'Khronos PBR Neutral'
    scene.world = bpy.data.worlds.new('Winter')
    scene.world.color = (.22, .27, .38)
    scene.render.image_settings.file_format = 'PNG'
    scene.render.resolution_percentage = 100
    scene.render.resolution_x = 940 * len(paths)
    scene.render.resolution_y = 960
    for i, path in enumerate(paths):
        bpy.ops.import_scene.gltf(filepath=str(path))
        obj, = bpy.context.selected_objects
        obj.location.x = ((len(paths) - 1) * .5 - i) * 2.92
        obj.rotation_euler.z = .48 if i == 0 else .28 if i == 1 else -.06

    # A seamless midnight-blue paper sweep catches the rim lights and contact shadows.
    profile = [(10, 0), (-2, 0)]
    for j in range(1, 17):
        a = pi * j / 32
        profile.append((-2 - 2 * sin(a), 2 - 2 * cos(a)))
    profile.append((-4, 12))
    backdrop = bpy.data.meshes.new("Backdrop")
    backdrop.from_pydata([(x, y, z) for y, z in profile for x in (-20, 20)], [],
                         [(i, i + 2, i + 3, i + 1) for i in range(0, 2 * len(profile) - 2, 2)],
                         shade_flat=False)
    scene.collection.objects.link(bpy.data.objects.new("Sweep", backdrop))
    paper = bpy.data.materials.new("Midnight")
    mat = paper.node_tree.nodes['Principled BSDF']
    mat.inputs['Base Color'].default_value = (*linear("172e4b"), 1)
    mat.inputs['Roughness'].default_value = .93
    backdrop.materials.append(paper)

    def place(data, xyz, target):
        obj = bpy.data.objects.new(data.name, data)
        scene.collection.objects.link(obj)
        obj.location = xyz
        obj.rotation_euler = (Vector(target) - obj.location).to_track_quat('-Z', 'Y').to_euler()
        return obj

    def light(name, xyz, power, diameter, tint):
        lamp = bpy.data.lights.new(name, 'AREA')
        lamp.energy, lamp.shape, lamp.size, lamp.color = power, 'DISK', diameter, tint
        place(lamp, xyz, (0, 0, 1))

    light("Warm softbox", (3.8, 4, 6.8), 660, 4.2, (1, .81, .65))
    light("Ice fill", (-4.8, 3.2, 3.9), 414, 3.8, (.60, .77, 1))
    light("Moon rim", (.2, -3, 5), 800, 3.6, (.65, .81, 1))
    cam = bpy.data.cameras.new("Studio")
    cam.type = 'ORTHO'
    cam.ortho_scale = len(paths) * 3.15
    scene.camera = place(cam, (0, 12, 4.1), (0, 0, 1.03))
    scene.render.filepath = str(folder / "headgear.png")
    bpy.ops.render.render(write_still=True)
    scene.camera = place(cam, (0, 7, 11), (0, 0, 1.00))
    scene.render.resolution_percentage = 45
    scene.render.filepath = str(folder / "headgear_elevated.png")
    bpy.ops.render.render(write_still=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out-dir', type=Path, required=True)
    parser.add_argument('--preview-dir', type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else [])
    args.out_dir.mkdir(parents=True, exist_ok=True)
    paths = []
    for name, build, budget, height in [
        ("santa_hat_troop", lambda: hat(False), (800, 1600), 2.15),
        ("santa_hat_hero", lambda: hat(True), (1400, 2600), 2.40),
        ("reindeer_antlers", antlers, (1000, 2000), 1.90),
    ]:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        path = args.out_dir.resolve() / (name + ".glb")
        build().export(path)
        verify(path, budget, height)
        paths.append(path)
    if args.preview_dir:
        studio(paths, args.preview_dir.resolve())


if __name__ == "__main__":
    main()
