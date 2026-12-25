"""Build the three static Christmas W3D accessories in Blender 5.3.1.

    blender --background --python gen_w3d_mount_and_building_extras.py
    blender --background --python gen_w3d_mount_and_building_extras.py -- --preview /path/to/lineup.png

All control points are in glTF coordinates. The mount looks down -Z, the
wall piece faces +Z and the courtyard tree stands on the XZ plane. Only
the preview moves or scales objects. No texture files are needed on disk.
"""

import argparse
import json
from math import cos, pi, sin, tau
from pathlib import Path
import struct
import sys

import bpy
from mathutils import Vector as V
import numpy as np


X, Y, Z = V((1, 0, 0)), V((0, 1, 0)), V((0, 0, 1))
SIDES = (-1, 1)
NOSE, LAMP = "RudolphGlow", "LanternGlow"
WARM, GOLD, STAR = "FairyLight_Warm", "FairyLight_Gold", "StarTopper"
LIGHTS = {
    NOSE: ("FF2E2E", 2.8),
    LAMP: ("FFC65C", 4.0),
    WARM: ("FFE4A0", 3.2),
    GOLD: ("FFB82E", 3.2),
    STAR: ("FFE070", 4.0),
}
TILES = (
    "fir", "pine", "snow", "antler",
    "velvet", "braid", "bell", "gilt",
    "ruby", "frost", "candy", "cone",
    "parcel_red", "parcel_blue", "parcel_cream", "jewels",
)


def rgb(code):
    return np.array(tuple(bytes.fromhex(code))) / 255.


def atlas():
    """One shared 256-square sRGB atlas. W3D reads UV0 but drops vertex colors."""
    pixels = np.ones((256, 256, 4), dtype=np.float32)
    y, x = np.mgrid[0:56, 0:56] / 55.
    grain = np.random.default_rng(2312).uniform(-1, 1, x.shape)

    def tile(name, paint):
        row, col = divmod(TILES.index(name), 4)
        # Extrude the edge colors into four texels of gutter for mip filtering.
        pixels[row*64:row*64+64, col*64:col*64+64, :3] = np.pad(
            paint, ((4, 4), (4, 4), (0, 0)), mode="edge")

    def blend(a, b, amount):
        return rgb(a) + (rgb(b) - rgb(a)) * np.clip(amount, 0, 1)[..., None]

    def ridge(t, width):
        return np.exp(-(t / width) ** 2)

    # Herringbone sprays following each individual bough, pale new growth at its tip.
    d = abs(x - .5)
    sprays = abs((2*x) % 1 - .5)
    needles = np.sin(tau * (13*y - 9*sprays + .11*np.sin(11*y + 19*sprays)))
    shoots = .23 + .38*y + .19*needles + .091*grain + .26*ridge(sprays, .026)
    shoots += .13*np.cos(tau*(8*y + 10*x))
    fir = blend("052D2A", "48AB69", shoots)
    tile("fir", fir)
    tile("pine", blend("03211F", "238252", shoots))
    ice = blend("9ACAE7", "F7FFFF", .15 + .85*y + .09*grain + .065*np.sin(18*x + 12*y))
    tile("snow", ice)
    # A ragged, shaded snow edge breaks up the silhouette of each needle spray.
    rim = y - .638 + .095*np.cos(11*x + .4) + .053*np.sin(21*x + 4.4) + .025*grain
    snow = np.clip(22*rim, 0, 1)[..., None]
    tile("frost", fir*(1-snow) + ice*snow*(1-.27*ridge(rim, .099))[..., None])
    streak = .05*np.sin(101*x + 1.4*np.cos(61*x + 9*y)) + .025*grain
    tile("antler", blend("623219", "FFF2CF", .13 + 1.04*y + streak))

    # Velvet and a double twisted gold border framing a line of lozenges.
    nap = .58 + .18*np.sin(19*x + 3*np.sin(6*y)) + .08*grain
    velvet = blend("700922", "F21B39", nap + .14*np.cos(8*y))
    tile("velvet", velvet)
    thread = blend("C17521", "FFF19B", .6 + .36*np.sin(95*y + 45*d))
    diamond = abs((y*5) % 1 - .5) + 1.65*d
    stitch = (abs(d - .408) < .042) | (abs(diamond - .334) < .043) | (diamond < .116)
    tile("braid", np.where(stitch[..., None], thread, velvet))
    metal = .52 + .26*np.sin(9*y) + .37*ridge(y - .68, .15) + .042*grain
    tile("gilt", blend("AD5313", "FFED83", metal))
    # Pierced sound holes, slots and a raised equatorial bead on each jingle.
    slot = ((x * 4) % 1 - .5) * 1.95
    holes = (np.hypot(slot, y - .305) < .071) | ((abs(slot) < .023) & (y < .31))
    holes |= np.hypot(slot, y - .732) < .047
    brass = blend("9F4712", "FFE87B", .69 + .26*np.cos(7*y) + .36*ridge(y - .74, .16)
                  + .49*ridge(y - .5, .048) - .22*ridge(abs(y - .5) - .065, .022))
    tile("bell", np.where(holes[..., None], rgb("3B1716"), brass))
    tile("ruby", blend("9C001A", "FF2A38", .21 + .74*y + .04*grain))
    stripe = (x + 3*y) % 1
    red = np.maximum(.21 - abs((stripe+.29) % 1 - .5), .043 - abs(stripe-.55))
    tile("candy", blend("FFF2D6", "E5152B", .5 + 17*red))
    scales = np.zeros_like(y)
    for row in range(-1, 7):
        dx = (6*x + .5*row) % 1 - .5
        edge = y*6 - row + .3 - 2.24*dx**2
        scales = np.where(edge >= 0, .78 - .56*edge + .28*ridge(edge-.114, .094), scales)
    tile("cone", blend("3C1610", "E49D5B", scales + .045*grain))

    # Gift paper, folded lid edging and crossed tape on the top face.
    for name, paper, tape in (("red", "C40D29", "FFCD4B"), ("blue", "05646A", "F3C349"),
                              ("cream", "FFE7AE", "D41937")):
        u, v = abs((3*x) % 1 - .5), abs((3*y) % 1 - .5)
        sprig = ((u < .044) & (v < .24)) | ((v < .044) & (u < .24)) | ((abs(u-v) < .04) & (u < .16))
        dye = blend(paper, "FFEDA7", .49*sprig + .025*grain - .05)
        dye[y > .86] *= .73
        dye[y > .91] = rgb(paper)
        dye[(d < .105) | (abs(d - .146) < .017)] = rgb(tape)
        tile("parcel_" + name, dye)

    for k, (code, _) in enumerate([*LIGHTS.values(), ("212631", 0)]):
        r, c = divmod(k, 3)
        pixels[192+32*r:224+32*r, 192+21*c:213+21*c, :3] = rgb(code)
    image = bpy.data.images.new("WinterGold", 256, 256, alpha=False)
    image.colorspace_settings.name = "sRGB"
    image.pixels.foreach_set(pixels.clip(0, 1).ravel())
    image.update()
    image.pack()
    return image


def uv(tile, u, v):
    if tile in LIGHTS or tile == "iron":
        r, c = divmod([*LIGHTS, "iron"].index(tile), 3)
        return ((197 + c*21 + 10*u)/256, (197 + r*32 + 21*v)/256)
    r, c = divmod(TILES.index(tile), 4)
    return ((4.5 + c*64 + 55*u)/256, (4.5 + r*64 + 55*v)/256)


def material(name, image):
    mat = bpy.data.materials.new(name)
    mat.use_backface_culling = True
    tree = mat.node_tree
    inputs = tree.nodes["Principled BSDF"].inputs
    paint = tree.nodes.new("ShaderNodeTexImage")
    paint.image = image
    tree.links.new(paint.outputs["Color"], inputs["Base Color"])
    inputs["Roughness"].default_value = .67
    if name == "Goldwork":
        inputs["Metallic"].default_value = .60
        inputs["Roughness"].default_value = .27
    if name in LIGHTS:
        code, energy = LIGHTS[name]
        c = rgb(code)
        linear = np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055) ** 2.4)
        inputs["Emission Color"].default_value = (*linear, 1)
        inputs["Emission Strength"].default_value = energy
        inputs["Roughness"].default_value = .23
    return mat


def ring(p, u, v, n, phase=0):
    return [V(p) + cos(a)*u + sin(a)*v for a in (phase + j*tau/n for j in range(n))]


def rect(p, u, v):
    return [V(p) + a*u + b*v for a, b in ((1, 1), (-1, 1), (-1, -1), (1, -1))]


class Model:
    """Closed lofts. A single vertex can have different UVs on adjacent faces."""

    def __init__(self):
        self.points = []
        self.faces = []
        self.finish = []

    def loft(self, rows, paint, *, smooth=False, panel=False, levels=None, loop=False):
        rows = list(rows)
        start = len(self.faces)
        ids = []
        for row in rows:
            ids.append(list(range(len(self.points), len(self.points) + len(row))))
            self.points.extend(map(V, row))
        if loop:
            ids.append(ids[0])
        steps = len(ids) - 1
        if levels is None:
            levels = [i/steps for i in range(steps+1)]

        def face(indices, tex, i, j, soft):
            tile = paint(i, j) if callable(paint) else paint
            self.faces.append(indices)
            self.finish.append((tile, [uv(tile, u, v) for u, v in tex], soft))

        for i, (a, b) in enumerate(zip(ids, ids[1:])):
            n = max(len(a), len(b))
            for j in range(n):
                k = (j+1) % n
                u, v = (0, 1) if panel else (j/n, (j+1)/n)
                def section(row, t):
                    if len(row) == 1:
                        return row, [((u+v)/2, t)]
                    return [row[j], row[k]], [(u, t), (v, t)]
                # Restart the texture on whole-repeat boundaries of the crook.
                offset = int(min(levels[i], levels[i+1]))
                aa, ta = section(a, levels[i] - offset)
                bb, tb = section(b, levels[i+1] - offset)
                face(aa + bb[::-1], ta + tb[::-1], i, j, smooth)

        if not loop:
            for end, band in ((0, 0), (-1, steps-1)):
                rim = ids[end]
                if len(rim) > 1:
                    cap = [(.5 + .49*cos(tau*j/len(rim)), .5 + .49*sin(tau*j/len(rim)))
                           for j in range(len(rim))]
                    if len(rim) == 4:
                        cap = [(1, 1), (0, 1), (0, 0), (1, 0)]
                    if end == 0:
                        rim, cap = rim[::-1], cap[::-1]
                    face(rim, cap, band, 0, False)

        # A reflection across the brow or a reversed path can flip the entire shell.
        # Test signed volume locally, before adjoining it to any other ornament.
        volume = 0.
        origin = self.points[ids[0][0]]
        for f in self.faces[start:]:
            a, *rest = [self.points[k] - origin for k in f]
            volume += sum(a.dot(b.cross(c)) for b, c in zip(rest, rest[1:]))
        if abs(volume) < 1e-10:
            raise ValueError(f"Flat loft near {origin}")
        if volume < 0:
            for f, (_, tex, _) in zip(self.faces[start:], self.finish[start:]):
                f.reverse()
                tex.reverse()

    def tube(self, path, widths, paint, n=6, axis=X, **options):
        points = list(map(V, path))
        rows = []
        u = axis
        for i, p in enumerate(points):
            tangent = (points[min(i+1, len(points)-1)] - points[max(0, i-1)]).normalized()
            v = tangent.cross(u).normalized()
            u = v.cross(tangent)
            w = widths[i] if isinstance(widths, list) else widths
            if isinstance(w, tuple):
                rows.append(rect(p, w[0]*u, w[1]*v))
            elif w == 0:
                rows.append([p])
            else:
                rows.append(ring(p, w*u, w*v, n))
        self.loft(rows, paint, **options)

    def orb(self, p, radii, paint, n=6, cuts=2, smooth=True):
        w, h, d = radii
        p = V(p)
        rows = [[p - h*Y]]
        for i in range(1, cuts+1):
            a = pi*i/(cuts+1)
            rows.append(ring(p - h*cos(a)*Y, w*sin(a)*X, d*sin(a)*Z, n))
        self.loft([*rows, [p + h*Y]], paint, smooth=smooth)

    def spin(self, p, profile, paint, n=6, **options):
        self.loft([ring(V(p) + y*Y, r*X, r*Z, n) if r else [V(p) + y*Y]
                   for y, r in profile], paint, **options)

    def mesh(self, name):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata([(p.x, -p.z, p.y) for p in self.points], [], self.faces)
        uv_layer = mesh.uv_layers.new(name="UV0")
        image = atlas()
        slots = {}
        for f, (tile, tex, soft) in zip(mesh.polygons, self.finish, strict=True):
            key = tile if tile in LIGHTS else ("Goldwork" if tile in ("bell", "gilt", "iron", "ruby")
                                              else "WinterCraft")
            if key not in slots:
                slots[key] = len(slots)
                mesh.materials.append(material(key, image))
            f.material_index = slots[key]
            f.use_smooth = soft
            for i, coord in zip(f.loop_indices, tex, strict=True):
                uv_layer.data[i].uv = coord
        if mesh.validate(verbose=True):
            raise ValueError(f"Invalid mesh in {name}")
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.collection.objects.link(obj)
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)
        return mesh


def jingle(m, p, size, segments=7):
    # A folded lip wraps the joint between the hemispheres.
    m.spin(p, [(h*size, r*size) for h, r in
               ((-1, 0), (-.58, .81), (-.08, .98), (.04, 1.09),
                (.17, .96), (.74, .67), (1.06, 0))], "bell", segments,
           levels=[0, .29, .43, .5, .59, .77, 1], smooth=True)


def antler(m, s):
    """Swept beam, forward brow tine and four forks in different planes."""
    def horn(spec, n):
        m.tube([(s*x, y, z) for x, y, z, _ in spec], [r for _, _, _, r in spec],
               "antler", n, axis=Z, smooth=True,
               levels=[min(.98, max(.02, (y-.21)/1.42)) for _, y, _, _ in spec])

    horn([(.438, .105, .002, .105), (.492, .304, .028, .12),
          (.619, .525, .086, .105), (.852, .693, .152, .102),
          (1.101, .785, .217, .09), (1.319, .928, .278, .078),
          (1.465, 1.15, .304, .062), (1.531, 1.435, .294, .046),
          (1.504, 1.646, .219, .025), (1.425, 1.769, .154, 0)], 6)
    horn([(.551, .43, .065, .08), (.467, .648, -.128, .064),
          (.399, .807, -.241, .041), (.419, .996, -.288, 0)], 5)
    horn([(.807, .663, .143, .08), (.772, .955, .025, .068),
          (.695, 1.165, -.014, .043), (.727, 1.392, .046, 0)], 5)
    horn([(1.103, .787, .21, .081), (1.077, 1.088, .172, .08),
          (1.144, 1.329, .09, .064), (1.148, 1.58, -.012, .039),
          (1.067, 1.813, -.05, 0)], 6)
    horn([(1.092, 1.162, .141, .051), (.955, 1.354, .236, .036),
          (.918, 1.514, .247, 0)], 5)
    horn([(1.352, .996, .286, .065), (1.61, 1.068, .41, .054),
          (1.788, 1.214, .472, .038), (1.862, 1.417, .401, 0)], 5)

    # Snow pillows collect in the crooks, leaving the polished points visible.
    for x, y, z, w, h in ((.688, .645, .055, .178, .095), (.934, .815, .149, .188, .082),
                          (1.260, .982, .228, .162, .092), (1.543, 1.137, .357, .145, .072)):
        m.orb((s*x, y, z), (w, h, .112), "snow", 5, 2)
    m.tube([(.425*s, .111, .002), (.456*s, .21, .015), (.488*s, .266, .018)],
           [.153, .126, .149], "gilt", 8, axis=Z)


def mount():
    m = Model()
    # The open ends sit behind the temples. The central run rests just above
    # the head pivot and the two brass sockets ride on the upper edge.
    brow = []
    for i in range(-6, 7):
        a = 1.84*i/6
        center = V((.559*sin(a), .155 - .243*(i/6)**2, .135 - .354*cos(a)))
        normal = V((sin(a), 0, -cos(a)))
        brow.append(rect(center, .11*Y, .052*normal))
    m.loft(brow, "braid", panel=True)
    for s in SIDES:
        antler(m, s)
        jingle(m, (.48*s, .003, -.195), .116)
        m.orb((.285*s, .126, -.212), (.052, .056, .043), "gilt", 5, 1, False)
        m.orb((.605*s, .048, .095), (.037, .052, .052), "gilt", 5, 1, False)

    # Gold-edged facepiece down to a crescent noseband with a ruby in a bezel.
    m.tube([(0, .17, -.216), (0, .128, -.378), (0, -.009, -.626),
            (0, -.156, -.866), (0, -.193, -1.025), (0, -.289, -1.146)],
           [(.108, .036), (.082, .03), (.061, .022), (.061, .022),
            (.091, .026), (.083, .038)], "braid", panel=True)
    m.loft([rect((.351*sin(a), -.491 + .309*cos(a), -.961 + .046*abs(sin(a))),
                 .072*Z, .031*V((sin(a), cos(a), 0)))
            for a in (i*1.94/4 for i in range(-4, 5))], "braid", panel=True)
    jingle(m, (0, .191, -.328), .11)
    m.tube([(0, -.318, -1.028), (0, -.334, -1.095), (0, -.35, -1.161)],
           [.117, .186, .196], "gilt", 10)
    m.orb((0, -.35, -1.25), (.21, .19, .196), NOSE, 12, 5)
    return m


def lantern(m, p, scale):
    """Four tapered glass panes, corner irons, stepped eaves and a gilded drop."""
    p = V(p)
    sections = [(-.39, 0), (-.318, .054), (-.275, .05), (-.232, .174),
                (-.203, .178), (-.173, .143), (.139, .17), (.161, .209),
                (.196, .211), (.215, .228), (.248, .172), (.365, .048), (.395, .047)]
    bands = ("gilt", "iron", "iron", "gilt", "iron", LAMP, "iron",
             "gilt", "iron", "snow", "iron", "gilt")
    m.loft([rect(p + h*scale*Y, a*scale*X, a*scale*Z) if a else [p + h*scale*Y]
            for h, a in sections], lambda i, j: bands[i])
    for s in SIDES:
        for t in SIDES:
            edge = s*X + t*Z
            m.tube([p + scale*(.14*edge - .189*Y), p + scale*(.17*edge + .163*Y)],
                   (.021*scale, .021*scale), "iron")
    for s in SIDES:
        m.orb(p + s*.157*scale*Z, (.045*scale, .107*scale, .024*scale), "gilt", 4, 1, False)


def ribbon(m, s):
    # The fabric turns back on itself behind a rolled lip.
    knot = V((0, .895, .392))
    loop = [(.018, 0, .022), (.228, .06, .052), (.391, .087, .032),
            (.458, .078, -.043), (.373, .063, -.127), (.171, .007, -.081)]
    rows = []
    for k, (x, h, z) in enumerate(loop):
        p = knot + V((s*x, h, z))
        # Follow the cloth around the rolled end, retaining the central pleat.
        angle = (0, .04, .50, 1.61, 2.76, pi)[k]
        v = sin(angle)*s*X + cos(angle)*Z
        w = (.061, .134, .182, .162, .143, .067)[k]
        d = (.035, .052, .043, .037, .032, .027)[k]
        rows.append([p + a*w*Y + b*d*v for a, b in
                     ((1, .6), (.21, 1.5), (-.14, .25), (-1, .96), (-1, -.77), (1, -.66))])
    m.loft(rows, lambda i, j: "gilt" if j in (3, 5) else "velvet", panel=True)
    tail = [(.02, -.018, -.025), (.212, -.104, -.035), (.343, -.279, .01), (.426, -.392, -.018)]
    m.loft([rect(knot + V((s*x, y, z)), V((s*w, w*.47, 0)), .024*Z)
            for (x, y, z), w in zip(tail, (.045, .074, .089, .103))], "braid", panel=True)
    jingle(m, (s*.123, .667, .461), .121, 6)


def wreath():
    m = Model()
    center = V((0, .105, 0))
    # Flat annular back against the wall. Three interlocking ranks of fir
    # sprays conceal the binding around the front and inside of the ring.
    count = 18
    bed = []
    for k in range(count):
        a = tau*k/count
        normal = cos(a)*X + sin(a)*Y
        bed.append([center + r*normal + z*Z for r, z in
                    ((.593, 0), (.924, 0), (.992, .135), (.784, .282), (.513, .154))])
    m.loft(bed, "pine", loop=True, panel=True)
    for k in range(count):
        a = tau*k/count
        r = cos(a)*X + sin(a)*Y
        t = -sin(a)*X + cos(a)*Y
        for layer, (radius, slope, width, depth) in enumerate(
                ((.845, .244, .149, .148), (.678, -.256, .139, .166), (.756, .042, .192, .243))):
            p = center + radius*r + depth*Z + (.073*layer - .111)*t
            mid = p + .104*t + .39*slope*r
            u = (r - 1.37*slope*t).normalized()*width
            tip = p + (.364 + .045*cos(k*7.5+layer))*t + slope*r + (.063 + .041*sin(k*2))*Z
            base = p - .207*t - .059*Z
            snow = (k*5 + layer*7) % 9 < 5
            shade = "pine" if (k+layer) % 3 == 0 else "fir"
            m.loft([[base], [mid+u, mid+.112*Z, mid-u, mid-.087*Z], [tip]],
                   lambda i, j: "frost" if snow and j in (0, 1) else shade,
                   panel=True)
    for s in SIDES:
        ribbon(m, s)
        # Russet cones between clusters of berries.
        for a in (.30, -.83):
            p = center + V((s*.765*cos(a), .765*sin(a), .304))
            axis = V((s*.44, -.81, .20)).normalized()
            m.tube([p + axis*h for h in (-.148, -.086, .031, .126, .191)],
                   [0, .099, .103, .061, 0], "cone", 7, smooth=True)
            for t in SIDES:
                m.orb(p + V((t*.111, t*s*.088, .02)), (.065, .072, .061), "ruby", 5, 1)
        for a in (-1.28, -.28, .72):
            p = center + V((s*.732*cos(a), .732*sin(a), .284))
            m.orb(p, (.088, .092, .085), "ruby", 5, 2)
            m.orb(p + V((s*.091, .061, .051)), (.052, .056, .052), "gilt", 5, 1)
    m.orb((0, .897, .443), (.131, .142, .112), "velvet", 7, 2, False)
    m.orb((0, .901, .546), (.066, .104, .053), "gilt", 4, 1, False)

    # Wrought bail turns out from the lower rim to the lantern.
    m.tube([(-.111, -.555, .265), (-.074, -.439, .323), (0, -.404, .37),
            (.074, -.439, .323), (.111, -.555, .265)], .023, "gilt", 4, axis=Z)
    m.tube([(0, -.446, .346), (0, -.618, .368)], .038, "iron", 5)
    lantern(m, (0, -.932, .366), .925)
    return m


def parcel(m, center, angle, dims, color):
    p = V(center)
    w, h, d = dims
    u = cos(angle)*X + sin(angle)*Z
    v = cos(angle)*Z - sin(angle)*X
    m.loft([rect(p + h*y*Y, w*r*u, d*r*v) for y, r in
            ((0, 1), (.862, 1), (.88, 1.048), (1, 1.048))],
           "parcel_" + color, panel=True, levels=[0, .85, .93, 1])
    ribbon = "ruby" if color == "cream" else "gilt"
    for s in SIDES:
        start = p + (h+.012)*Y
        m.loft([[start - s*.025*u], rect(start + s*w*.40*u + .075*Y, .07*Y, .079*v),
                [start + s*w*.724*u + .125*Y]], ribbon)
    m.orb(p + (h+.043)*Y, (.077, .082, .076), ribbon, 4, 1, False)


def post(m):
    foot = V((1.068, 0, .617))
    m.spin(foot, [(0, .216), (.128, .216), (.161, .176), (.339, .134), (.402, .16)],
           lambda i, j: "iron" if i in (0, 2) else "gilt")
    # Run the red diagonal stripe continuously around the crook.
    side = V((.82, 0, -.572)).normalized()
    spring = foot + 3.05*Y
    hook = [spring + .38*((1-cos(a))*side + sin(a)*Y) for a in (k*pi/7 for k in range(8))]
    tip = hook[-1] - .158*Y
    m.tube([foot + .27*Y, foot + 1.66*Y, *hook, tip], .119, "candy", 6, axis=side, smooth=True,
           levels=[0, 1, *[2 + .126*k for k in range(8)], 3])
    m.spin(tip, [(-.078, .08), (-.019, .146), (.071, .137)], "gilt", 6)
    lantern(m, tip - .523*Y, 1.25)


def spruce_tier(m, center, level, height, reach, count):
    """Scalloped hems, a broken snow line, then a drape following the boughs."""
    base = center + height*Y
    hem, lip, ridge, lights, wire = [], [], [], [], []
    for j in range(2*count):
        a = j*pi/count + .37*level
        r = sin(a)*X + cos(a)*Z
        notch = j % 2
        radius = reach*(.991 - .236*notch + .032*sin(3*j + level))
        drop = .252*notch + .108*cos(j*5.07 + level)
        hem.append(base + radius*r + drop*Y)
        lip.append(base + radius*.947*r + (drop + .144)*Y)
        crest = base + radius*.82*r + (drop + .37 + .052*sin(3.71*j))*Y
        ridge.append(crest)
        if level % 2 == 0:
            hook = crest + .019*r
            wire.append(ring(hook, .029*r, .031*Y, 3))
            if not notch:
                lights.append((hook + .046*r, WARM if (j//2 + level//2) % 2 else GOLD))
        elif not notch:
            lights.append((lip[-1] + .046*r, "ruby" if j % 6 else "gilt"))

    def needles(i, j):
        if i == 2 and (j//2 + level*2) % 4:
            return "frost"
        if i == 0 or (j+level) % 3 == 0:
            return "pine"
        return "fir"

    peak = base + (1.87 - .069*level)*Y
    m.loft([[base + .34*Y], hem, lip, ridge, [peak]], needles, panel=True,
           levels=[.05, 1, .856, .477, 0])
    if wire:
        m.loft(wire, "gilt", loop=True)
    for p, coat in lights:
        if coat in LIGHTS:
            m.orb(p, (.088, .109, .088), coat, 4, 1, False)
        else:
            m.orb(p, (.145, .17, .145), coat, 6, 1)


def courtyard():
    m = Model()
    center = V((-.277, 0, -.207))
    # An irregular snow bank ties all three gifts, the trunk and the post together.
    bank = []
    for k in range(14):
        a = k*tau/14
        bank.append((1.732 + .102*sin(5*a))*(sin(a)*X + cos(a)*Z) + .143*Z)
    m.loft([bank, [.835*p + .145*Y for p in bank], [.222*Y]], "snow", panel=True)
    m.spin(center, [(.044, .291), (1.66, .173)], "cone", 7)
    for i, (height, reach, count) in enumerate(((1.016, 1.58, 10), (1.806, 1.368, 9),
                                                (2.596, 1.178, 8), (3.443, .92, 7),
                                                (4.273, .661, 6))):
        spruce_tier(m, center, i, height, reach, count)
    # A five-point cut-glass star with a raised centre and a gold edge.
    crest = center + 6.03*Y
    rim = [crest + (.47 if j % 2 == 0 else .211)*(sin(j*pi/5)*X + cos(j*pi/5)*Y)
           for j in range(10)]
    m.loft([[crest - .18*Z], [p - .043*Z for p in rim], [p + .043*Z for p in rim],
            [crest + .18*Z]], lambda i, j: "gilt" if i == 1 else STAR)
    post(m)
    parcel(m, (-1.165, .054, .895), -.31, (.319, .729, .325), "blue")
    parcel(m, (-.353, .092, 1.343), .171, (.428, .554, .324), "red")
    parcel(m, (.514, .071, 1.122), -.19, (.311, .669, .316), "cream")
    return m


def verify(path, count, lights):
    """Check the packed result the W3D converter will read, including axis conversion."""
    data = path.read_bytes()
    magic, version, size, length, kind = struct.unpack_from("<4sIII4s", data)
    if (magic, version, size, kind) != (b"glTF", 2, len(data), b"JSON"):
        raise ValueError(f"Invalid GLB header on {path.name}")
    doc = json.loads(data[20:20+length])
    node, = doc["nodes"]
    if node["mesh"] != 0 or any(key in node for key in ("matrix", "translation", "scale", "rotation")):
        raise ValueError(f"Expected a single mesh with an identity transform in {path.name}")
    image, = doc["images"]
    view = doc["bufferViews"][image["bufferView"]]
    png = 28 + length + view.get("byteOffset", 0)
    if (any("uri" in item for item in doc["buffers"] + doc["images"])
            or image["mimeType"] != "image/png" or data[png:png+8] != b"\x89PNG\r\n\x1a\n"
            or struct.unpack_from(">II", data, png+16) != (256, 256)):
        raise ValueError(f"Expected one embedded 256x256 PNG in {path.name}")

    indices = 0
    bounds = {}
    for primitive in doc["meshes"][0]["primitives"]:
        attrs = primitive["attributes"]
        indices += doc["accessors"][primitive["indices"]]["count"]
        mat = doc["materials"][primitive["material"]]
        tex = mat["pbrMetallicRoughness"]["baseColorTexture"]
        if "TEXCOORD_0" not in attrs or "NORMAL" not in attrs or doc["textures"][tex["index"]]["source"] != 0:
            raise ValueError(f"Missing UVs, normals or atlas on {mat['name']}")
        pos = doc["accessors"][attrs["POSITION"]]
        bounds[mat["name"]] = np.array([pos["min"], pos["max"]])
        if mat["name"] in lights:
            color, strength = LIGHTS[mat["name"]]
            linear = np.array(mat["emissiveFactor"])
            code = np.where(linear <= .0031308, 12.92*linear, 1.055*linear**(1/2.4)-.055)
            energy = mat["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"]
            if bytes(np.rint(255*code).astype("uint8")) != bytes.fromhex(color) or round(energy, 5) != strength:
                raise ValueError(f"Incorrect emission on {mat['name']}")
    if indices != count*3 or set(bounds) != lights | {"WinterCraft", "Goldwork"}:
        raise ValueError(f"Geometry or materials changed during export of {path.name}")

    if NOSE in lights:
        if tuple(bounds[NOSE].mean(axis=0).round(6)) != (0, -.35, -1.25):
            raise ValueError("Incorrect muzzle attachment")
    elif STAR in lights:
        if min(b[0, 1] for b in bounds.values()) != 0 or bounds[STAR][1, 1] != 6.5:
            raise ValueError("Incorrect tree height or ground contact")
    elif min(b[0, 2] for b in bounds.values()) != 0:
        raise ValueError("Wreath must sit flush against the facade")


def build(name, make, budget, lights):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    mesh = make().mesh(name)
    count = len(mesh.loop_triangles)
    print(f"{name}  {count}/{budget} triangles", flush=True)
    if count > budget:
        raise ValueError(f"Triangle budget exceeded for {name}")
    path = Path(__file__).resolve().parents[1] / "assets" / "models" / (name + ".glb")
    path.parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.export_scene.gltf(
        filepath=str(path), check_existing=False, use_selection=True, export_format="GLB",
        export_yup=True, export_apply=True, export_animations=False, export_texcoords=True,
        export_normals=True, export_image_format="AUTO", export_cameras=False, export_lights=False)
    verify(path, count, lights)
    return path


def studio(paths, preview):
    """Photograph the exported meshes. Scale each to show the details at game distance."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 12
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.render.image_settings.file_format = "PNG"
    scene.render.resolution_x = 2160
    scene.render.resolution_y = 960
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "Standard"
    scene.view_settings.exposure = -.82
    scene.world = bpy.data.worlds.new("Winter sky")
    scene.world.color = (.19, .235, .36)

    layout = [(-5.19, 2.46, 1.89, pi+.298), (.87, 3.32, 2.34, -.16), (6.015, 0, 1, .205)]
    for path, (x, z, scale, yaw) in zip(paths, layout, strict=True):
        bpy.ops.import_scene.gltf(filepath=str(path))
        obj, = bpy.context.selected_objects
        obj.location = (x, 0, z)
        obj.rotation_mode = "XYZ"
        obj.rotation_euler.z = yaw
        obj.scale = (scale,)*3
    target = V((0, 0, 3.05))
    camera = bpy.data.objects.new("Lineup", bpy.data.cameras.new("Orthographic"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = 18.45
    camera.location = (0, -25, 9.91)
    camera.rotation_euler = (target-camera.location).to_track_quat("-Z", "Y").to_euler()

    def softbox(p, size, power, color):
        light = bpy.data.lights.new("Studio panel", "AREA")
        light.shape = "RECTANGLE"
        light.size, light.size_y = size
        light.energy = power
        light.color = color
        obj = bpy.data.objects.new("Studio panel", light)
        scene.collection.objects.link(obj)
        obj.location = p
        obj.rotation_euler = (target-obj.location).to_track_quat("-Z", "Y").to_euler()

    softbox((-6, -7, 11), (9, 6), 1410, (1, .84, .68))
    softbox((7, -6, 7), (6, 4), 770, (1, .91, .78))
    softbox((1, 4, 8.5), (16, 3), 1600, (.37, .66, 1))
    bpy.ops.mesh.primitive_plane_add(size=120)
    floor = bpy.data.materials.new("Midnight slate")
    inputs = floor.node_tree.nodes["Principled BSDF"].inputs
    inputs["Base Color"].default_value = (.017, .033, .062, 1)
    inputs["Roughness"].default_value = .69
    bpy.context.object.data.materials.append(floor)

    graph = bpy.data.node_groups.new("Lantern haze", "CompositorNodeTree")
    scene.compositor_effects.new("Soft light").node_group = graph
    graph.interface.new_socket(name="Image", in_out="OUTPUT", socket_type="NodeSocketColor")
    source = graph.nodes.new("CompositorNodeRLayers")
    glow = graph.nodes.new("CompositorNodeGlare")
    glow.inputs["Type"].default_value = "Fog Glow"
    glow.inputs["Quality"].default_value = "High"
    glow.inputs["Threshold"].default_value = 1.15
    glow.inputs["Strength"].default_value = .72
    glow.inputs["Size"].default_value = .39
    out = graph.nodes.new("NodeGroupOutput")
    graph.links.new(source.outputs["Image"], glow.inputs["Image"])
    graph.links.new(glow.outputs["Image"], out.inputs["Image"])
    preview.parent.mkdir(parents=True, exist_ok=True)
    scene.render.filepath = str(preview.resolve())
    bpy.ops.render.render(write_still=True)
    # Blender adds wall-clock timestamps and render durations in PNG text chunks.
    # Leave the actual image data and color profile untouched.
    data = preview.read_bytes()
    clean = bytearray(data[:8])
    pos = 8
    while pos < len(data):
        length, kind = struct.unpack_from(">I4s", data, pos)
        end = pos + 12 + length
        if kind != b"tEXt":
            clean.extend(data[pos:end])
        pos = end
    preview.write_bytes(clean)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preview", type=Path)
    args = parser.parse_args(sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else [])
    if args.preview and args.preview.suffix.lower() != ".png":
        parser.error("--preview must specify a PNG file")
    paths = [
        build("mount_reindeer_gear", mount, 1400, {NOSE}),
        build("building_snow_wreath_lantern", wreath, 1600, {LAMP}),
        build("building_festive_corner_tree", courtyard, 1800, {LAMP, WARM, GOLD, STAR}),
    ]
    if args.preview:
        studio(paths, args.preview)


if __name__ == "__main__":
    main()
