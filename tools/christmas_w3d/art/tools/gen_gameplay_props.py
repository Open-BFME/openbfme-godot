"""Generate the three Christmas projectile and supply-drop meshes in Blender 5.3.

blender -b --factory-startup --python-exit-code 1 -P gen_gameplay_props.py \
    -- --out-dir ../assets/models [--preview-dir DIR]

Coordinates below use Blender Z-up, with the clasp facing -Y (+Z in Godot).
Each export is a single mesh at the origin. Previews use the reimported GLBs.
"""

import argparse
import json
import struct
import sys
from math import cos, hypot, isclose, pi, sin, sqrt, tau
from pathlib import Path

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector


X, Y, Z = (Vector(axis) for axis in ((1, 0, 0), (0, 1, 0), (0, 0, 1)))
ICE, GOLD, WARM, STAR = "IceSparkle", "FairyLight_Gold", "FairyLight_Warm", "StarTopper"
# Base sRGB, metallic, roughness, emitted sRGB and energy.
LIGHTS = {
    ICE: ("B8E6FF", 0, 0.16, "B8E6FF", 1.6),
    GOLD: ("FFB82E", 0, 0.24, "FFB82E", 3.2),
    WARM: ("FFE4A0", 0, 0.22, "FFE4A0", 3.2),
    STAR: ("FFD860", 0.7, 0.2, "FFE070", 4.0),
}
SNOW = "PackedSnow"
BRASS, IRON, SILK = "HammeredBrass", "BlackIron", "ClothOfGold"
WOOD, RED = "CarvedRosewood", "CrimsonEnamel"
RUBY, IVORY = "RoyalCrimson", "PavilionIvory"


def linear(rgb):
    def channel(n):
        c = int(rgb[n:n + 2], 16) / 255
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

    return tuple(channel(i) for i in (0, 2, 4)) + (1,)


def material(name, color, metal, roughness, emission=None, strength=0):
    mat = bpy.data.materials.new(name)
    mat.use_backface_culling = True
    shader = mat.node_tree.nodes["Principled BSDF"].inputs
    mat.diffuse_color = shader["Base Color"].default_value = linear(color)
    shader["Metallic"].default_value = metal
    shader["Roughness"].default_value = roughness
    if emission:
        shader["Emission Color"].default_value = linear(emission)
        shader["Emission Strength"].default_value = strength
    return mat


def texture(mat, pixels, normal=False):
    """Pack a procedural swatch in memory. No external image files."""
    h, w, _ = pixels.shape
    img = bpy.data.images.new(mat.name, width=w, height=h, alpha=False)
    if normal:
        img.colorspace_settings.name = "Non-Color"
    rgba = np.ones((h, w, 4), dtype=np.float32)
    rgba[:, :, :3] = np.clip(pixels, 0, 1)
    img.pixels.foreach_set(rgba.ravel())
    img.pack()
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    tex = nodes.new("ShaderNodeTexImage")
    tex.image = img
    shader = nodes["Principled BSDF"].inputs
    if normal:
        bump = nodes.new("ShaderNodeNormalMap")
        links.new(tex.outputs["Color"], bump.inputs["Color"])
        links.new(bump.outputs["Normal"], shader["Normal"])
    else:
        links.new(tex.outputs["Color"], shader["Base Color"])
    return mat


def frost():
    # Tileable grain with a few compacted lumps at a coarser frequency.
    rng = np.random.default_rng(938)
    noise = rng.standard_normal((128, 128))
    height = noise * 0.064
    for i in range(12):
        noise = sum(np.roll(noise, j, axis=i % 2) for j in (-1, 0, 1)) / 3
        if i in (1, 5, 11):
            height += noise * (0.27 + i * 0.08)
    dx, dy = (height - np.roll(height, 1, axis=k) for k in (1, 0))
    vectors = np.stack((0.72*dx, 0.72*dy, np.ones_like(dx)), axis=-1)
    return 0.5 + 0.5 * vectors / np.linalg.norm(vectors, axis=-1, keepdims=True)


def angles(count, offset=0):
    return [offset + j * tau / count for j in range(count)]


def ring(center, u, v, count, offset=0):
    return [center + cos(a) * u + sin(a) * v for a in angles(count, offset)]


class Model:
    """Loft closed parts. A row of one vertex is a pole, other rows are rings."""

    def __init__(self):
        self.vertices = []
        self.faces = []
        self.surfaces = []
        self.materials = {}

    def face(self, indices, mat, smooth=False, uv=None):
        self.faces.append(indices)
        self.surfaces.append((mat, smooth, uv))

    def loft(self, rows, mat, *, smooth=False, uv=None, caps=None, ribbon=False):
        rings = []
        for row in rows:
            start = len(self.vertices)
            self.vertices.extend(row)
            rings.append(list(range(start, start + len(row))))
        for i, (lo, hi) in enumerate(zip(rings, rings[1:])):
            count = max(len(lo), len(hi))
            for j in range(count):
                corners = [(i, j), (i, j + 1), (i + 1, j + 1), (i + 1, j)]
                if len(lo) == 1:
                    del corners[0]
                if len(hi) == 1:
                    del corners[2]
                ids = [rings[r][c % len(rings[r])] for r, c in corners]
                coords = [uv(r, c, j) for r, c in corners] if uv else None
                key = mat(i, j) if callable(mat) else mat
                if ribbon:
                    # Match the diagonals across the two faces of twisted
                    # cloth. Independent quad splits can cross on a bend.
                    k = int(j >= 2)
                    ids, coords = ids[k:]+ids[:k], coords[k:]+coords[:k]
                    self.face(ids[:3], key, smooth, coords[:3])
                    self.face(ids[2:]+ids[:1], key, smooth, coords[2:]+coords[:1])
                else:
                    self.face(ids, key, smooth, coords)
        for i, ids in ((0, rings[0][::-1]), (len(rows) - 2, rings[-1])):
            if len(ids) > 1:
                self.face(ids, caps if caps else (mat(i, 0) if callable(mat) else mat))

    def build(self, name, tint=None):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(self.vertices, [], self.faces)
        slots = {}
        uv = mesh.uv_layers.new(do_init=False) if any(s[2] for s in self.surfaces) else None
        colors = mesh.color_attributes.new("Tint", "FLOAT_COLOR", "CORNER") if tint else None
        for f, (key, smooth, coords) in zip(mesh.polygons, self.surfaces, strict=True):
            if key not in slots:
                slots[key] = len(slots)
                mesh.materials.append(self.materials[key])
            f.material_index = slots[key]
            f.use_smooth = smooth
            if coords:
                for k, texel in zip(f.loop_indices, coords, strict=True):
                    uv.uv[k].vector = texel
            if colors:
                for k in f.loop_indices:
                    colors.data[k].color = tint(key, self.vertices[mesh.loops[k].vertex_index])

        # Mirrored details can start with either winding. Orient before export,
        # preserving per-corner UVs and pigment through BMesh's loop reversal.
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        bm.to_mesh(mesh)
        bm.free()
        mesh.set_sharp_from_angle(angle=1.24)
        if mesh.validate(verbose=True):
            raise ValueError(f"Invalid source geometry for {name}")
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.collection.objects.link(obj)
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)
        return obj


def snowball():
    m = Model()
    m.materials[SNOW] = texture(material(SNOW, "EEF5FC", 0, 0.65), frost(), normal=True)
    m.materials[ICE] = material(ICE, *LIGHTS[ICE])
    m.materials["Rime"] = material("Rime", "88BFE7", 0.32, 0.18)

    # Equal-area cube sphere. Offset the lattice between the six axial points,
    # then sculpt broad palm marks and smaller, cooler pits into its surface.
    indices = {}
    radii = []
    for axis, u, v in ((X, Y, Z), (Y, Z, X), (Z, X, Y)):
        for sign in (-1, 1):
            for i in range(-3, 4):
                for j in range(-3, 4):
                    p = sign * 3 * axis + i * u + j * v
                    if tuple(p) not in indices:
                        indices[tuple(p)] = len(m.vertices)
                        a, b, c = p / 3
                        n = Vector((x * sqrt(1 - (y*y + z*z) / 2 + y*y*z*z / 3)
                                    for x, y, z in ((a,b,c), (b,c,a), (c,a,b))))
                        if i or j:
                            n += 0.046 * n.cross(Vector((sin(11*b), sin(13*c), sin(15*a))))
                        n.normalize()
                        x, y, z = n
                        r = (0.028 * sin(7*x-2*z) * cos(6*y+z) + 0.019 * cos(9*z+5*x+2*y)
                             + 0.02 * sin(13*x+8*y-6*z) - 0.04 * max(0, cos(8*y-7*z)*sin(9*x))**3)
                        # Keep the six axial extrema centered on the flight pivot.
                        radii.append(r if i or j else 0.035)
                        m.vertices.append(n)
                    if i > -3 and j > -3:
                        m.face([indices[tuple(q)] for q in (p-u-v, p-v, p, p-u)], SNOW, True,
                               [(a / 2.5, b / 2.5) for a, b in ((i-1,j-1), (i,j-1), (i,j), (i-1,j))])

    mean = sum(radii) / len(radii)
    for k, r in enumerate(radii):
        m.vertices[k] *= 1 + r - mean

    # Set the glints into the skin at the actual surface depth. The darker
    # facets are the exposed cut edges of the seven little ice crystals.
    for x, y, z, roll, scale in (
        (-0.22, -0.68, 0.72, 0.28, 0.90), (0.47, -0.86, 0.12, -0.36, 1.0),
        (0.83, 0.19, 0.56, -0.23, 0.78), (-0.18, 0.42, 0.89, 0.61, 0.86),
        (-0.86, 0.45, -0.38, 0.54, 0.95), (0.09, -0.66, -0.75, 0.26, 0.8),
        (0.39, 0.83, -0.39, -0.49, 1.0),
    ):
        n = Vector((x, y, z)).normalized()
        center = max(m.vertices[:len(radii)], key=lambda p: p.normalized().dot(n))
        n = center.normalized()
        u = Matrix.Rotation(roll, 3, n) @ Z.cross(n).normalized()
        v = n.cross(u)
        points = [scale * r * (cos(a)*u + 1.36*sin(a)*v)
                  for a, r in zip(angles(8), (0.118, 0.036)*4)]
        m.loft([[center - 0.102*n], [center + d + 0.011*n for d in points],
                [center + 0.80*d + 0.037*n for d in points], [center + 0.086*n + 0.014*v]],
               lambda i, j: ICE if i == 2 or (i == 1 and j % 2) else "Rime")

    def dents(key, p):
        shade = min(1, max(0, (1.014 - p.length) * 11)) if key == SNOW else 0
        return 1 - 0.48*shade, 1 - 0.26*shade, 1 - 0.09*shade, 1

    return m.build("snowball", dents)


def grid(width, height):
    v, u = np.mgrid[0:height, 0:width]
    return (u + 0.5) / width, (v + 0.5) / height


def paint(rgb, mask, ink):
    rgb[mask] = np.array(ink) / 255


def panel():
    """Stained horizontal boards, with two inlaid winter-tree devices per face."""
    u, v = grid(512, 320)
    t = 4*v
    grain = t + 0.045*np.sin(14*u+3*t) + 0.009*np.cos(29*u-5*t)
    value = (0.94 + 0.055*np.cos(np.floor(t)*4) + 0.028*np.sin(49*grain)
             + 0.013*np.cos(103*grain) + 0.033*np.sin(13*grain))
    value *= 0.78 + 0.22*np.minimum(1, 8*np.minimum(v, 1-v))
    value[t % 1 < 0.04] *= 0.46
    value[t % 1 > 0.97] *= 1.26
    rgb = value[..., None] * np.array((170, 18, 33)) / 255
    x = np.abs((u % 0.5) - 0.224*(u < 0.5) - 0.276*(u >= 0.5)) * 2
    y = v - 0.5
    bronze = (192, 105, 42)
    gold = (248, 187, 81)
    border = np.minimum(0.33-x, 0.429-abs(y))
    paint(rgb, (abs(border) < 0.007) | (abs(x+abs(y)-0.667) < 0.009), bronze)
    paint(rgb, (abs(x-0.288) + abs(abs(y)-0.38) < 0.035), gold)
    # Tapered branches mirrored on the central stem.
    for i in range(3):
        p = y - 0.125*i + 0.17
        w = 0.232 - 0.048*i
        line = p + 0.109*np.sin(x*2.35/w) - 0.06
        paint(rgb, (x < w) & (abs(line) < 0.028*(1 - x/w)**2 + 0.01), bronze)
        paint(rgb, (x < w) & (abs(line-0.008) < 0.012), gold)
        paint(rgb, (abs(x-w*0.78) + abs(p-0.037) < 0.029), gold)
    paint(rgb, (x < 0.016) & (y > -0.27) & (y < 0.165), gold)
    paint(rgb, (x + 0.75*abs(y-0.244) < 0.067) | (x + abs(y+0.291) < 0.045), gold)
    return rgb


def satin():
    u, v = grid(128, 128)
    x = abs(u-0.5)
    value = 0.94 + 0.067*np.cos(5*pi*u) + 0.014*np.sin(tau*(41*v + 12*u))
    rgb = value[..., None] * np.array((255, 183, 54)) / 255
    paint(rgb, (x > 0.356) | (x < 0.008), (180, 83, 22))
    paint(rgb, (abs(x-0.31) < 0.012) | (abs(x-0.464) < 0.018), (255, 238, 154))
    paint(rgb, abs(x-0.4) + abs(v*4 % 1 - 0.5)*0.12 < 0.036, (255, 206, 77))
    return rgb


def gore(rgb):
    """Silk piping, stitched hem, and a spear-point embroidered into each lobe."""
    u, v = grid(224, 384)
    x = abs(u - 0.5)
    shade = 1 - 0.16*(2*x)**4 + 0.027*np.cos(11*pi*u)*v**2
    cloth = shade[..., None] * np.array(list(bytes.fromhex(rgb))) / 255
    gold = (235, 176, 65)
    paint(cloth, x > 0.467, (117, 47, 27))
    paint(cloth, (x > 0.474) & (x < 0.494), gold)
    y = v + 0.18*x*x
    paint(cloth, (abs(y - 0.097) < 0.021) | (abs(y-0.154) < 0.005), (132, 55, 21))
    paint(cloth, (abs(y - 0.102) < 0.011) | (abs(y-0.161) < 0.005), gold)
    paint(cloth, abs(y-0.251) * 2.7 + x < 0.119, gold)
    paint(cloth, abs(y-0.251) * 2.7 + x < 0.049, (131, 48, 28))
    paint(cloth, (x < 0.023) & (v > 0.27) & (v < 0.367), gold)
    paint(cloth, x + abs(v-0.368) * 1.8 < 0.071, gold)
    for p in (0.0, 0.082):
        curve = 0.19 + p + 0.123*x + 0.027*np.sin(16*x)
        paint(cloth, (x < 0.331 - p) & (abs(v-curve) < 0.008), gold)
        paint(cloth, abs(x-0.33+p) + 2.3*abs(v-0.217-p*1.35) < 0.036, gold)
    return cloth


def gift_materials(m):
    for key in (GOLD, WARM):
        m.materials[key] = material(key, *LIGHTS[key])
    m.materials[BRASS] = material(BRASS, "D99A39", 0.78, 0.29)
    m.materials[IRON] = material(IRON, "3F3031", 0.77, 0.38)
    m.materials[RED] = material(RED, "AD1024", 0.17, 0.31)
    m.materials[WOOD] = texture(material(WOOD, "FFFFFF", 0.085, 0.43), panel())
    m.materials[SILK] = texture(material(SILK, "FFFFFF", 0.61, 0.28), satin())


def chamfer(x, y, cut, z):
    return [Vector((a, b, z)) for a, b in (
        (-x+cut, -y), (x-cut, -y), (x, -y+cut), (x, y-cut),
        (x-cut, y), (-x+cut, y), (-x, y-cut), (-x, -y+cut))]


def chest(m, x, y, base, top, scale, lights=False):
    """The two chests share the same castings, clasp height and ribbon routing."""
    def height(z):
        return base + z * (top - base) / 1.15

    # Each course lists its bottom, how far it stands proud of the wooden
    # panels, and its finish. The two inset iron lines separate lid and base.
    courses = (
        (0, -0.009, BRASS), (0.032, 0.038, IRON), (0.104, 0.038, BRASS),
        (0.137, 0, WOOD), (0.826, 0, BRASS), (0.85, 0.039, IRON),
        (0.903, 0.039, BRASS), (0.916, 0.022, IRON), (0.928, 0.022, BRASS),
        (0.959, 0.051, RED), (1.065, 0.051, BRASS), (1.103, 0.013, RED),
    )
    if lights:
        courses = courses[:-2] + ((0.997, 0.051, BRASS), (1.027, 0.051, RED)) + courses[-2:]
        for out, span, positions in ((Y, y, (0.26, 0.548, 0.836)), (X, x, (0.294, 0.632))):
            for sign in (-1, 1):
                for d in positions:
                    for side in (-1, 1):
                        p = sign*(span + 0.085)*out + side*d*Z.cross(out) + height(1.012)*Z
                        m.loft([[p-0.059*Z], ring(p, 0.046*X, 0.046*Y, 5), [p+0.059*Z]],
                               GOLD if d == positions[-1] else WARM, smooth=True)
    m.loft([chamfer(x+d*scale, y+d*scale, (0.071+d*0.5)*scale, height(z))
            for z, d, _ in courses], lambda i, j: BRASS if j % 2 else courses[i][2],
           uv=lambda i, j, face: (j-face, i-3), caps=RED)

    for side in range(2):
        out, across, span = ((-Y, X, y), (X, Y, x))[side]
        top_z = height(1.127 + 0.023*side)
        edge = [(0.007, 0.004), (0.048, 0.033), (0.048, 0.115),
                (0.016, 0.159), (0.016, 0.817), (0.052, 0.85),
                (0.061, 0.963), (0.061, 1.071)]
        outline = [(span + r*scale, height(h)) for r, h in edge] + [(span + 0.016*scale, top_z)]
        route = outline + [(-r, z) for r, z in reversed(outline)]
        rows = []
        for i, (r, z) in enumerate(route):
            center = r*out + z*Z
            # Miter the two corners over the lid. Keep the ribbon faces flat.
            back = (1 if r > 0 else -1) * out * 0.031*scale
            if i in (len(outline)-1, len(outline)):
                back += 0.037*Z
            width = 0.118*scale*across
            rows.append([center-width, center+width, center+width-back, center-width-back])
        m.loft(rows, SILK, uv=lambda i, j, _: ((0, 1, 1, 0, 0)[j], i*0.75))

    # Folded brass corner brackets flare at the foot and at the lid.
    for sx in (-1, 1):
        for sy in (-1, 1):
            rows = []
            for z, width in ((0.088, 0.18), (0.265, 0.085), (0.748, 0.085), (0.872, 0.174)):
                contour = [(0.023, -width), (0.023, -0.047), (-0.047, 0.023),
                           (-width, 0.023), (-width, -0.021), (-0.021, -width)]
                rows.append([Vector((sx*(x+a*scale), sy*(y+b*scale), height(z))) for a,b in contour])
            m.loft(rows, lambda _, j: IRON if j == 1 else BRASS)
            normal = Vector((sx, sy, 0)).normalized()
            for z in (0.189, 0.787):
                p = Vector((sx*x, sy*y, height(z))) - 0.017*scale*normal
                m.loft([[p - 0.024*scale*normal],
                        ring(p, normal.cross(Z)*0.043*scale, Z*0.064*scale, 4),
                        [p + 0.03*scale*normal]], BRASS)


def medallion(m, center, out, scale):
    tangent = Z.cross(out)

    def circle(r, d):
        return ring(center + d*scale*out, tangent*r*scale, Z*r*scale, 10, pi/10)

    # A gold wax seal in a dark bezel, with a bright faceted compass stamp.
    m.loft([circle(0.17, -0.005), circle(0.17, 0.038), circle(0.148, 0.056),
            circle(0.125, 0.061)], lambda i, _: (IRON, BRASS, GOLD)[i])
    star = [center + 0.066*scale*out + scale*r*(cos(a)*tangent + sin(a)*Z)
            for a, r in zip(angles(8), (0.119, 0.037)*4)]
    m.loft([[center + 0.027*scale*out], star, [center + 0.075*scale*out]], RED)


def canopy(m):
    # Four sections per gore, twelve gores. Each rope meets a high seam at
    # the edge. The lining returns through the interior to a second pole.
    for key, rgb in ((RUBY, "A8111E"), (IVORY, "F5EFE4")):
        m.materials[key] = texture(material(key, "FFFFFF", 0, 0.61), gore(rgb))
    profile = (
        # radius, altitude, outward puff, rise at mid-gore, fabric V
        (0, 4.249, 0, 0, 1), (0.467, 4.19, 0.017, 0.04, 0.82),
        (0.929, 4.04, 0.045, 0.069, 0.625), (1.256, 3.82, 0.087, 0.069, 0.444),
        (1.473, 3.606, 0.135, 0.021, 0.293), (1.53, 3.42, 0.12, -0.129, 0.058),
        (1.525, 3.356, 0.098, -0.129, 0), (1.496, 3.36, 0.098, -0.129, 0),
        (1.362, 3.6, 0.113, 0, 0.28), (0.864, 4.004, 0.044, 0.061, 0.63),
        (0, 4.21, 0, 0, 1),
    )
    rows = []
    for radius, z, puff, scallop, _ in profile:
        row = []
        for j, a in enumerate(angles(48, pi/4)):
            wave = (0, 0.782, 1, 0.782)[j % 4]
            r = radius + puff*wave
            row.append(Vector((r*cos(a), r*sin(a), z + scallop*wave)))
        rows.append(row if radius else row[:1])

    def fabric(i, j):
        if i in (5, 6):
            return BRASS
        return (RUBY, IVORY)[j//4 % 2]

    m.loft(rows, fabric, smooth=True,
           uv=lambda i, j, face: ((j - face//4*4)/4, profile[i][4]))
    # Pendant lights sewn into the low points of the gold valance.
    for point in rows[6][2::4]:
        p = point - 0.011*point.xy.normalized().to_3d()
        m.loft([[p + 0.046*Z], ring(p - 0.015*Z, 0.038*X, 0.038*Y, 4),
                [p - 0.077*Z]], WARM)
    # A faceted finial in a flared brass socket.
    m.loft([ring(4.236*Z, 0.152*X, 0.152*Y, 8),
            ring(4.296*Z, 0.06*X, 0.06*Y, 8),
            ring(4.346*Z, 0.078*X, 0.078*Y, 8), [4.4*Z]], BRASS)

    hemp = "BraidedHemp"
    u, v = grid(48, 64)
    yarn = 0.84 + 0.156*np.cos(tau*(u*3-v)) + 0.034*np.sin(tau*(12*u-4*v))
    m.materials[hemp] = texture(material(hemp, "FFFFFF", 0.1, 0.59),
                               yarn[..., None] * np.array((1, 0.76, 0.388)))
    for a in angles(4, pi/4):
        axis = cos(a)*X + sin(a)*Y
        start = axis*0.724 + 1.077*Z
        end = axis*1.51 + 3.395*Z
        across = Z.cross(axis)
        normal = (end-start).normalized().cross(across)
        sections = [(0, 0.059), ((1.15-start.z)/(end.z-start.z), 0.036),
                    ((3.15-start.z)/(end.z-start.z), 0.029), (1, 0.046)]
        m.loft([ring(start.lerp(end, t), r*across, r*normal, 5) for t, r in sections],
               lambda i, _: hemp if i == 1 else BRASS, smooth=True,
               uv=lambda i, j, _: (j/5, sections[i][0]*22))


def parachute_gift():
    m = Model()
    gift_materials(m)
    chest(m, 0.55, 0.55, 0, 1.15, 1)
    for direction in (X, Y, -X, -Y):
        medallion(m, 0.55*direction + 0.494*Z, direction, 1)
    canopy(m)
    return m.build("parachute_gift")


def ribbon(m, path, axis):
    """Roll the selvages about the tangent of a broad, curled strip of satin."""
    rows = []
    distance = [0]
    for i, (center, width, roll) in enumerate(path):
        tangent = (path[min(i+1, len(path)-1)][0] - path[max(0, i-1)][0]).normalized()
        u = (axis - tangent*axis.dot(tangent)).normalized()
        u = Matrix.Rotation(roll, 3, tangent) @ u
        v = 0.014*tangent.cross(u)
        u *= width/2
        rows.append([center-u-v, center+u-v, center+u+v, center-u+v])
        if i:
            distance.append(distance[-1] + (center-path[i-1][0]).length)
    m.loft(rows, SILK, smooth=True, ribbon=True,
           uv=lambda i, j, _: ((0, 1, 1, 0, 0)[j], 3*distance[i]), caps=BRASS)


def bow(m, base):
    # Each loop opens at a different angle. Pinch both ends into the knot,
    # with the back pair slightly taller to frame the star from the front.
    loop = (
        (0.053, 0.00, 0.139, 0.11, -0.34), (0.281, -0.018, 0.288, 0.26, -0.19),
        (0.487, -0.032, 0.373, 0.339, 0.01), (0.617, -0.032, 0.391, 0.352, 0.16),
        (0.722, -0.018, 0.362, 0.358, 0.245), (0.789, 0.002, 0.309, 0.351, 0.28),
        (0.824, 0.026, 0.226, 0.342, 0.295), (0.796, 0.039, 0.142, 0.33, 0.248),
        (0.682, 0.049, 0.067, 0.31, 0.12), (0.477, 0.043, 0.036, 0.25, -0.01),
        (0.275, 0.02, 0.047, 0.21, -0.18), (0.045, 0, 0.075, 0.125, -0.12),
    )
    for a, reach, lift, twist in ((0.6, 1.12, 1.14, 1), (2.54, 1.04, 1.19, -1),
                                  (3.51, 1.13, 1.0, -1), (5.82, 1.08, 0.91, 1)):
        axis = X*cos(a) + Y*sin(a)
        side = Z.cross(axis)
        ribbon(m, [(reach*r*axis + offset*twist*side + (base+lift*z)*Z, width, twist*roll)
                   for r, offset, z, width, roll in loop], side)
    for sign in (-1, 1):
        # Two shorter waves spill forward from under the knot.
        path = ((0.045, 0, 0.064, 0.105, 0), (0.277, 0.091, 0.044, 0.17, 0.09),
                (0.444, 0.193, 0.073, 0.234, 0.29), (0.651, 0.322, 0.127, 0.249, 0.26),
                (0.798, 0.404, 0.071, 0.257, -0.17), (0.891, 0.442, -0.043, 0.271, -0.35))
        ribbon(m, [(sign*x*X - r*Y + (base+z)*Z, w, sign*roll)
                   for r, x, z, w, roll in path], X)
    m.loft([ring(x*X + (base+0.132)*Z, r*Y, r*0.79*Z, 8)
            for x, r in ((-0.15, 0.119), (-0.09, 0.186), (0.084, 0.19), (0.149, 0.133))],
           SILK, smooth=True, uv=lambda i, j, _: (i/3, j/3))


def topper(m):
    m.materials[STAR] = material(STAR, *LIGHTS[STAR])
    # Lean the eight-point star back towards the overhead strategy camera.
    angle = 0.38
    out = -Y*cos(angle) + Z*sin(angle)
    up = out.cross(X)
    center = Vector((0, 0.035, 2.3 - 0.29*up.z))
    edge = [r*(X*cos(a)+up*sin(a)) for a, r in zip(angles(16), (0.29, 0.104, 0.211, 0.104)*4)]
    m.loft([[center - 0.093*out], [center + 0.84*d - 0.021*out for d in edge],
            [center + d for d in edge], [center + 0.84*d + 0.021*out for d in edge],
            [center + 0.093*out]], lambda i, _: STAR if i in (0, 3) else BRASS)
    m.loft([ring(z*Z, r*X, r*Y, 6) for z, r in ((1.56, 0.074), (1.675, 0.044),
                                                (1.929, 0.029))], BRASS)


def holly(m, center):
    leaf, fruit = "WinterHolly", "RowanBerry"
    u, v = grid(128, 64)
    vein = abs(v-0.5)
    value = 0.71 + 0.52*u + 0.16*(v > 0.5)
    green = value[..., None] * np.array((12, 116, 67)) / 255
    paint(green, abs((u - 0.41*vein)*4 % 1 - 0.5) < 0.055, (41, 145, 71))
    paint(green, vein < 0.038, (107, 168, 64))
    m.materials[leaf] = texture(material(leaf, "FFFFFF", 0.04, 0.36), green)
    m.materials[fruit] = material(fruit, "E80B25", 0.11, 0.18)
    m.loft([ring(center - d*Y, r*X, 1.14*r*Z, 8, pi/8) for d, r in
            ((-0.053, 0.211), (0.03, 0.237), (0.071, 0.213), (0.077, 0.161))],
           lambda i, _: (IRON, BRASS, RED)[i])
    root = center - 0.086*Y
    for sx in (-1, 1):
        for dz, dx, w in ((0.246, 0.361, 0.105), (-0.116, 0.407, 0.095)):
            along = Vector((sx*dx, 0.017, dz))
            across = along.cross(Y).normalized()
            # Alternate sharp tips and scallops along the leaf margin.
            contour = [(0, 0), (0.24, 0.93), (0.36, 0.69), (0.52, 1.13),
                       (0.62, 0.56), (0.79, 0.67), (1, 0)]
            contour += [(t, -r) for t, r in contour[-2:0:-1]]
            edge = [root + t*along + w*r*across + 0.009*r*Y for t, r in contour]
            mid = root + 0.47*along
            coords = [(t, 0.5+0.43*r) for t, r in contour]
            m.loft([[mid + 0.019*Y], edge, [mid - 0.047*Y]], leaf,
                   uv=lambda i, j, _: coords[j % len(edge)] if i == 1 else (0.47, 0.5))
    for x, z in ((-0.079, 0.062), (0.073, 0.052), (0, -0.066)):
        p = root + x*X - 0.06*Y + z*Z
        m.loft([[p-0.091*Z], ring(p-0.039*Z, 0.081*X, 0.081*Y, 8),
                ring(p+0.039*Z, 0.081*X, 0.081*Y, 8, pi/8), [p+0.091*Z]], fruit, smooth=True)


def drift(m):
    m.materials[SNOW] = texture(material(SNOW, "EEF5FC", 0, 0.65), frost(), normal=True)
    rows = []
    for z, factor, ripple in ((0, 0.958, 0), (0.056, 1, 0.019), (0.166, 0.873, 0.046)):
        row = []
        for a in angles(24):
            d = (cos(a)**4 + sin(a)**4)**0.25
            x, y = 1.4*cos(a), 1.19*sin(a)
            r = (1 + sin(2*a)*(0.036*cos(7*a) + 0.024*sin(11*a))) / d
            r = factor * min(r, 1.5 / hypot(x, y), 1 / max(abs(cos(a)), abs(sin(a))))
            row.append(Vector((x*r, y*r, z + ripple*sin(5*a))))
        rows.append(row)
    rows.append([0.214*Z])
    m.loft(rows, SNOW, smooth=True,
           uv=lambda i, j, _: tuple(rows[i][j % len(rows[i])][:2]))


def giant_present_crate():
    m = Model()
    gift_materials(m)
    drift(m)
    x, y = 0.994, 0.811
    chest(m, x, y, 0.078, 1.35, 1.52, lights=True)
    holly(m, -0.849*Y + 0.752*Z)
    bow(m, 1.35)
    topper(m)
    return m.build("giant_present_crate")


def verify_shells(mesh):
    """Weld the imported material and normal seams on a disposable mesh."""
    bm = bmesh.new()
    try:
        bm.from_mesh(mesh)
        bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
        bm.normal_update()
        if not all(e.is_manifold and e.is_contiguous for e in bm.edges):
            raise ValueError(f"Open or inconsistently wound surface in {mesh.name}")
        unseen = set(bm.faces)
        while unseen:
            stack = [unseen.pop()]
            volume = 0
            while stack:
                f = stack.pop()
                if f.calc_area() <= 0:
                    raise ValueError(f"Degenerate triangle in {mesh.name}")
                volume += f.calc_area() * f.normal.dot(f.verts[0].co)
                for edge in f.edges:
                    for neighbor in edge.link_faces:
                        if neighbor in unseen:
                            stack.append(neighbor)
                            unseen.remove(neighbor)
            if volume <= 0:
                raise ValueError(f"Inverted shell in {mesh.name}")
    finally:
        bm.free()


def load(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(path))
    obj, = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    return obj


def check(path, count, limits, lights):
    data = path.read_bytes()
    if struct.unpack_from("<4sII", data) != (b"glTF", 2, len(data)) or len(data) >= 1_000_000:
        raise ValueError(f"Bad header or oversized {path.name}")
    if any(b"/" + part + b"/" in data for part in (b"home", b"Users")):
        raise ValueError(f"Private path in {path.name}")
    doc = json.loads(data[20:20 + struct.unpack_from("<I", data, 12)[0]])
    if doc["nodes"] != [{"mesh": 0, "name": path.stem}]:
        raise ValueError(f"Unexpected hierarchy or unapplied transforms in {path.name}")
    if any("uri" in item for item in doc["images"] + doc["buffers"]):
        raise ValueError(f"External dependency in {path.name}")
    emitted = {a["name"]: a for a in doc["materials"] if "emissiveFactor" in a}
    if emitted.keys() != lights:
        raise ValueError(f"Wrong emissive channels in {path.name}")
    for key, props in emitted.items():
        color, metal, roughness, emission, strength = LIGHTS[key]
        pbr = props["pbrMetallicRoughness"]
        actual = [*pbr["baseColorFactor"], pbr.get("metallicFactor", 1), pbr["roughnessFactor"],
                  *props["emissiveFactor"], props["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"]]
        expected = [*linear(color), metal, roughness, *linear(emission)[:3], strength]
        if not all(isclose(a, b, abs_tol=1e-6) for a, b in zip(actual, expected, strict=True)):
            raise ValueError(f"Unexpected material values for {key}")

    obj = load(path)
    mesh = obj.data
    if obj.matrix_world != Matrix.Identity(4) or not lights.issubset(mesh.materials.keys()):
        raise ValueError(f"Pivot or light mismatch after reimport of {path.name}")
    if len(mesh.loop_triangles) != count or not limits[0] <= count <= limits[1]:
        raise ValueError(f"{count} triangles outside {limits} or changed during export")
    verify_shells(mesh)
    points = [(v.co.x, v.co.z, -v.co.y) for v in mesh.vertices]
    bounds = [(min(values), max(values)) for values in zip(*points)]
    # Account for the float32 round-trip when comparing design dimensions.
    def dimensions(actual, expected):
        if not all(isclose(a, b, abs_tol=1e-6) for a, b in zip(actual, expected, strict=True)):
            raise ValueError(f"Dimensions of {path.name} changed: {actual} vs {expected}")

    if path.stem == "snowball":
        body = {tuple(mesh.vertices[k].co) for f in mesh.polygons
                if mesh.materials[f.material_index].name == SNOW for k in f.vertices}
        radius = sum(Vector(p).length for p in body) / len(body)
        dimensions([lo + hi for lo, hi in bounds], [0, 0, 0])
        if not isclose(radius, 1, abs_tol=1e-6) or max(abs(c) for p in points for c in p) > 1.08:
            raise ValueError(f"Snowball radius {radius} or bounds {bounds} out of range")
    elif path.stem == "parachute_gift":
        dimensions(bounds[1], [0, 4.4])
        box = [p for p in points if p[1] <= 1.15 + 1e-6]
        dimensions([v for col in zip(*box) for v in (min(col), max(col))],
                   [-0.625, 0.625, 0, 1.15, -0.625, 0.625])
    else:
        dimensions([*bounds[1], max(hypot(x, z) for x, _, z in points)], [0, 2.3, 1.5])
    print(f"Verified {path.name} {len(data)} bytes, {count} triangles, Y-up {bounds}, "
          f"materials {mesh.materials.keys()}", flush=True)


def preview(directory, name, night):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 20
    scene.cycles.max_bounces = 5
    scene.cycles.use_denoising = True
    scene.render.resolution_x = scene.render.resolution_y = 1080
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.world = bpy.data.worlds.new("Sky")
    scene.world.color = (0.045, 0.088, 0.19) if night else (0.59, 0.68, 0.83)
    scale = 2.78
    target = Vector((0, 0, 0))
    eye = Vector((0.36 if night else 0.62, -1, 0.38))
    floor = -1.21
    if name == "parachute_gift":
        scale = 5.36
        target.z = 2.22
        eye = Vector((-0.49 if night else 0.41, -1, 0.115 if night else 0.246))
        scene.render.resolution_y = 1350
        floor = -0.21
    elif name == "giant_present_crate":
        scale = 3.56
        target.z = 0.99
        eye = Vector((-0.44 if night else 0.58, -1, 0.34 if night else 0.5))
        floor = -0.003
    cam = bpy.data.objects.new("Portrait", bpy.data.cameras.new("Lens"))
    scene.collection.objects.link(cam)
    scene.camera = cam
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = scale
    cam.location = target + eye.normalized() * scale * 2.5
    cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()

    def softbox(offset, energy, size, tint):
        lamp = bpy.data.lights.new("Silk", "AREA")
        lamp.shape = "DISK"
        lamp.size = scale * size
        lamp.color = tint
        lamp.energy = energy * scale**2
        light = bpy.data.objects.new("Silk", lamp)
        scene.collection.objects.link(light)
        light.location = target + Vector(offset) * scale
        light.rotation_euler = (target - light.location).to_track_quat("-Z", "Y").to_euler()

    softbox((-0.72, -0.69, 0.93), 2.3 if night else 12, 0.75,
            (0.52, 0.69, 1) if night else (1, 0.86, 0.72))
    softbox((0.76, -0.53, 0.24), 0.85 if night else 5, 0.91, (0.65, 0.8, 1))
    softbox((0.46, 0.78, 0.91), 6 if night else 17, 0.55, (0.58, 0.78, 1))
    if night:
        softbox((-0.54, -0.68, 0.19), 1.6, 0.66, (1, 0.68, 0.45))
    bpy.ops.mesh.primitive_plane_add(size=100, location=(0, 0, floor))
    bpy.context.object.data.materials.append(material("Slate", "233653" if night else "59708C", 0, 0.91))

    graph = bpy.data.node_groups.new("Studio bloom", "CompositorNodeTree")
    scene.compositor_effects.new("Glow").node_group = graph
    graph.interface.new_socket(name="Image", in_out="OUTPUT", socket_type="NodeSocketColor")
    source = graph.nodes.new("CompositorNodeRLayers")
    bloom = graph.nodes.new("CompositorNodeGlare")
    for key, value in (("Type", "Fog Glow"), ("Quality", "High"), ("Threshold", 0.7 if night else 2),
                       ("Size", 0.58 if night else 0.4), ("Strength", 2.15 if night else 0.22)):
        bloom.inputs[key].default_value = value
    output = graph.nodes.new("NodeGroupOutput")
    graph.links.new(source.outputs["Image"], bloom.inputs["Image"])
    graph.links.new(bloom.outputs["Image"], output.inputs["Image"])
    directory.mkdir(exist_ok=True, parents=True)
    suffix = "twilight" if night else "daylight"
    scene.render.filepath = str(directory.resolve() / f"{name}_{suffix}.png")
    bpy.ops.render.render(write_still=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", required=True, type=Path)
    parser.add_argument("--preview-dir", type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    args.out_dir.mkdir(parents=True, exist_ok=True)
    for build, limits, lights in (
        (snowball, (320, 680), {ICE}),
        (parachute_gift, (1200, 2400), {GOLD, WARM}),
        (giant_present_crate, (1000, 2000), {GOLD, WARM, STAR}),
    ):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        obj = build()
        count = len(obj.data.loop_triangles)
        path = args.out_dir.resolve() / (obj.name + ".glb")
        print(f"Generating {path.name} with {count} triangles", flush=True)
        bpy.ops.export_scene.gltf(
            filepath=str(path), export_format="GLB", use_selection=True, check_existing=False,
            export_yup=True, export_apply=True, export_animations=False, export_cameras=False,
            export_lights=False, export_vertex_color="ACTIVE",
        )
        check(path, count, limits, lights)
        if args.preview_dir:
            preview(args.preview_dir, path.stem, False)
            load(path)
            preview(args.preview_dir, path.stem, True)


if __name__ == "__main__":
    main()
