"""Geometry for the three building passes. Positions are in model space until export."""
from __future__ import annotations

from collections import Counter
from copy import copy
from math import cos, dist, pi, sin, tau

from building_art import BANNER, EVIL, GARLAND, ORNAMENT, PINE, WREATH, snow_uv, swatch, texture, uv
from building_surface import UP, add, cross, mix, mul, sub, unit
from w3dlib import SimpleMaterial, build_w3d_mesh_chunk, mat3_transpose, mat3_vec


class Layer:
    """Batch across rigid islands using one local-space influence per vertex."""
    def __init__(self):
        self.points, self.normals, self.uvs, self.bones, self.faces = [], [], [], [], []

    def poly(self, bone, points, tex, normal=None):
        n = normal or unit(cross(sub(points[1], points[0]), sub(points[2], points[0])))
        start = len(self.points)
        self.points.extend(points)
        self.uvs.extend(tex)
        self.normals.extend([n]*len(points))
        self.bones.extend([bone]*len(points))
        for i in range(1, len(points)-1):
            self.faces.append((start, start+i, start+i+1))

    def without_bones(self, omit):
        """Every polygon in this layer is rigid. Keep or remove it as a unit."""
        filtered = Layer()
        indices = {}
        for i, b in enumerate(self.bones):
            if b not in omit:
                indices[i] = len(filtered.points)
                filtered.points.append(self.points[i])
                filtered.normals.append(self.normals[i])
                filtered.uvs.append(self.uvs[i])
                filtered.bones.append(b)
        filtered.faces = [tuple(indices[i] for i in tri) for tri in self.faces if tri[0] in indices]
        return filtered

    def chunk(self, name, container, transforms, material):
        inv = [(mat3_transpose(rot), origin) for rot, origin in transforms]
        pos, norms = [], []
        for p, n, b in zip(self.points, self.normals, self.bones):
            rot, origin = inv[b]
            pos.append(mat3_vec(rot, sub(p, origin)))
            norms.append(mat3_vec(rot, n))
        rigid = len(set(self.bones)) == 1
        influences = None if rigid else [(b, 0, 100, 0) for b in self.bones]
        return (build_w3d_mesh_chunk(name, container, pos, norms, self.uvs, self.faces, material,
                                     bone_influences=influences), self.bones[0] if rigid else 0)


class Trim:
    def __init__(self, style, lod):
        self.style, self.lod = style, lod
        self.snow, self.art, self.lights = Layer(), Layer(), Layer()
        self.counts = Counter()

    def above_ground(self, bind, end):
        """Find pivots with any ornament still visible after a collapse."""
        omit = set()
        inverse = [(mat3_transpose(rot), pos) for rot, pos in bind]
        for layer in (self.snow, self.art, self.lights):
            for p, b in zip(layer.points, layer.bones):
                rot, pos = inverse[b]
                local = mat3_vec(rot, sub(p, pos))
                final_rot, final_pos = end[b]
                if mat3_vec(final_rot, local)[2] + final_pos[2] > -.5:
                    omit.add(b)
        return omit

    def keep_sinking_parts(self, bind, end):
        omit = self.above_ground(bind, end)
        self.counts.clear()
        for name in ("snow", "art", "lights"):
            layer = getattr(self, name).without_bones(omit)
            setattr(self, name, layer)
            if layer.faces:
                self.counts["collapse_"+name+"_tris"] = len(layer.faces)

    def export(self, container, transforms, directory):
        for layer, name in ((self.snow, "XM_DRIFT"), (self.art, "XM_BOUGHS"), (self.lights, "XM_LAMPS")):
            if not layer.faces:
                continue
            if layer is self.lights:
                glow = (248, 163, 61) if self.style != "Angmar" else (170, 216, 249)
                material = SimpleMaterial(ambient=(0, 0, 0), diffuse=(68, 49, 29), emissive=glow,
                                          two_sided=True, cast_shadow=False)
            else:
                snowy = layer is self.snow
                if snowy:
                    layer = self._snow_edges()
                filename = texture(directory, "snow" if snowy else "trim", self.style)
                material = SimpleMaterial(texture_name=filename, alpha_test=not snowy, alpha_blend=snowy,
                                          two_sided=True,
                                          diffuse=(178, 187, 202) if snowy else (222, 217, 210),
                                          ambient=(200, 209, 220), cast_shadow=False,
                                          emissive=(0, 0, 0) if snowy else (62, 53, 41))
            yield layer.chunk(name, container, transforms, material)

    def drift(self, face):
        points = [add(v, (0, 0, .34)) for v in face.vertices]
        self.snow.poly(face.bone, points, [(0, 0)]*3, unit(add(face.normal, (0, 0, .35))))
        self.counts["snow"] += 1

    def _snow_edges(self):
        # Weld by position on the same rigid part. Fade at the true perimeter,
        # never at an internal diagonal or against a different moving piece.
        layer = copy(self.snow)
        layer.normals = self.snow.normals.copy()
        layer.uvs = self.snow.uvs.copy()
        keys = [(bone, *(round(c*8) for c in point)) for bone, point in zip(layer.bones, layer.points)]
        smooth = {}
        for key, normal in zip(keys, layer.normals):
            smooth[key] = add(smooth.get(key, (0., 0., 0.)), normal)
        edges = [[tuple(sorted((keys[f[i-1]], keys[f[i-2]]))) for i in range(3)] for f in layer.faces]
        counts = Counter(e for face in edges for e in face)
        for i, (face, boundary) in enumerate(zip(layer.faces, edges)):
            normal = layer.normals[face[0]]
            coords = snow_uv([counts[e] == 1 for e in boundary], normal[2] < .86, i)
            for vertex, coord in zip(face, coords):
                layer.uvs[vertex] = coord
                layer.normals[vertex] = unit(smooth[keys[vertex]])
        return layer

    def solid(self, bone, points, colour):
        x, y = swatch(colour)
        r = 18/512
        corners = [(x-r, y-r), (x+r, y-r), (x+r, y+r), (x-r, y+r)]
        self.art.poly(bone, points, corners[:len(points)])

    def card(self, bone, pos, width, height, normal, slot):
        u = mul(unit(cross(UP, normal)), .5*width)
        v = mul(cross(normal, unit(u)), .5*height)
        self.art.poly(bone, [add(pos, add(mul(u, a), mul(v, b)))
                             for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))],
                      [uv(slot, s, t) for s, t in ((0, 0), (1, 0), (1, 1), (0, 1))], normal)

    def light(self, bone, pos, outward, r, height=1.25):
        r *= 1.28
        u, v = mul(unit(cross(UP, outward)), r), mul(UP, r*height)
        self.lights.poly(bone, (sub(pos, u), sub(pos, v), add(pos, u), add(pos, v)), [(0, 0)]*4, outward)
        self.counts["lights"] += 1

    def garland(self, bone, a, b, outward, scale=1.0, pennant=False, flare=0.):
        length = dist(a, b)
        sag = min(3.6, .125*length) * scale
        width = min(5.9*scale, length*.36)
        count = (4, 2, 1)[self.lod]

        def along(t):
            p = add(mix(a, b, t), mul(outward, .38+.58*sin(t*pi)))
            return add(p, (0, 0, -.21*width-4*sag*t*(1-t)))

        for i in range(count):
            s, t = i/count, (i+1)/count
            self.art.poly(bone, [add(along(j), (0, 0, width*(v-.58))) for j, v in
                                 ((s, 0), (t, 0), (t, 1), (s, 1))],
                          [uv(GARLAND, j, v) for j, v in ((s, 0), (t, 0), (t, 1), (s, 1))], outward)
        self.counts["garland"] += 1
        lamps = max(2, round(length/4.7)) if self.lod < 2 else 0
        for i in range(lamps):
            t = (i+.5)/lamps
            p = add(add(along(t), mul(outward, .24)), (0, 0, .05*width))
            self.light(bone, p, outward, .64*scale)
        if not self.lod:
            for i, t in enumerate((.04, .125, .84, .9, .95)):
                p = add(mix(a, b, t), mul(outward, .12))
                dx = mul(unit(sub(b, a)), (.23, .34, .37, .28, .35)[i]*scale)
                h = (2.9, 4., 4.3, 2.4, 3.2)[i]*scale*(1.6 if self.style == "Angmar" else 1.)
                self.solid(bone, (sub(p, dx), sub(p, (0, 0, h)), add(p, dx)), 3)
            self.counts["icicles"] += 5
        if pennant and self.lod < 2:
            pos = add(add(along(.5), mul(outward, .02+flare/2)), (0, 0, -4*scale))
            normal = unit(add(outward, mul(UP, flare/(9*scale))))
            self.card(bone, pos, 5.6*scale, 9*scale, normal, BANNER)
            self.counts["banner"] += 1

    def wreath(self, bone, p, outward, size):
        size *= 1.13
        center = add(p, mul(outward, .62))
        self.card(bone, center, size, size, outward, WREATH)
        if not self.lod:
            side = cross(UP, outward)
            for i in range(8):
                a = i*pi/4
                v = add(mul(side, cos(a)), mul(UP, sin(a)))
                self.light(bone, add(add(center, mul(v, .32*size)), mul(outward, .12)), outward, size*.028)
        self.counts["wreath"] += 1

    def cylinder(self, bone, a, b, r, s, colour, sides=6):
        axis = unit(sub(b, a))
        x = unit(cross(axis, (0, 1, 0) if abs(axis[2]) > .9 else UP))
        y = cross(axis, x)

        def ring(i):
            angle = tau*i/sides
            return add(mul(x, cos(angle)), mul(y, sin(angle)))

        for i in range(sides):
            u, v = ring(i), ring(i+1)
            bottom = (add(a, mul(u, r)), add(a, mul(v, r)))
            top = (add(b, mul(v, s)), add(b, mul(u, s)))
            self.solid(bone, bottom + (top if s else top[:1]), colour)

    def lantern(self, bone, p, outward):
        c = add(p, mul(outward, 1.15))
        self.cylinder(bone, p, c, .34, .34, 4, 4)
        self.cylinder(bone, c, add(c, (0, 0, 1.1)), 1.55, .24, 4, 4)
        end = sub(c, (0, 0, 2.6))
        self.cylinder(bone, end, sub(end, (0, 0, .9)), 1.25, .2, 2, 4)
        for v in (outward, cross(UP, outward)):
            self.light(bone, mix(c, end, .5), v, 1.14)
        self.counts["lantern"] += 1

    def parcel(self, bone, pos, size, colour):
        x, y, z = pos
        r = size*.5
        corners = [(x+r*a, y+r*b, z) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        h = (0, 0, size*.82)
        for i, a in enumerate(corners):
            b = corners[i-1]
            self.solid(bone, (b, a, add(a, h), add(b, h)), colour)
            if self.lod < 2:
                axis = sub(a, b)
                dx = mul(unit(cross(axis, UP)), .035)
                p, q = add(mix(b, a, .39), dx), add(mix(b, a, .61), dx)
                self.solid(bone, (p, q, add(q, h), add(p, h)), 2)
                if i < 2:
                    other = sub(corners[(i+1)%4], a)
                    top = add(h, (0, 0, .045+i*.016))
                    self.solid(bone, [add(t, top) for t in (p, q, add(q, other), add(p, other))], 2)
        self.solid(bone, [add(p, h) for p in corners], colour)
        if not self.lod:
            tie = add(add(pos, h), (0, 0, .08))
            for sign in (-1, 1):
                a = add(tie, (sign*r*.53, 0, r*.23))
                b = add(tie, (sign*r*.42, 0, r*.41))
                self.solid(bone, (tie, a, b), 2)

    def snowman(self, bone, pos):
        def point(h):
            return add(pos, (0, 0, h))

        n = (8, 5, 4)[self.lod]
        profile = [(0., 1.35), (2., 2.25), (4., 1.28), (4.6, 1.7), (6.5, 1.14),
                   (7.5, 1.57), (8.6, 1.13)]
        if not self.lod:
            profile = [(0., 1.5), (1.2, 2.2), (2.6, 2.21), (3.9, 1.27), (4., 1.36),
                       (4.6, 1.76), (5.55, 1.75), (6.28, 1.2), (6.5, 1.14), (7.5, 1.57), (8.6, 1.13)]
        for (a, r), (b, s) in zip(profile, profile[1:]):
            self.cylinder(bone, point(a), point(b), r, s, 1 if a == 4. else 3, n)
        self.cylinder(bone, point(8.5), point(8.87), 1.8, 1.8, 4, n)
        self.cylinder(bone, point(8.87), point(10.3), 1., 1.17, 4, n)
        self.cylinder(bone, point(10.3), point(10.55), 1.17, 0, 3, n)
        if not self.lod:
            for z in (4.88, 5.66):
                self.cylinder(bone, add(point(z), (.8, -1.16, 0)), add(point(z), (1.1, -1.55, 0)), .26, 0, 4, 5)
            self.solid(bone, [add(point(z), (x, -1.89, 0)) for x, z in
                              ((-.13, 2.88), (.62, 2.88), (.34, 4.62), (-.46, 4.62))], 1)
            self.cylinder(bone, add(point(7.4), (.7, -1.05, 0)), add(point(7.3), (1.6, -2.44, 0)), .32, 0, 6, 4)
            for sign in (-1, 1):
                p = add(point(7.95), (.79+sign*.4, -1.07+sign*.33, 0))
                self.cylinder(bone, p, add(p, (.15, -.23, 0)), .19, 0, 4, 4)
                self.cylinder(bone, point(5), add(point(6.6), (3.3*sign, 1.5*sign, 0)), .2, .12, 0, 4)

    def fir(self, bone, pos, scale):
        crooked = self.style in EVIL

        def axis(t):
            tilt = (-2.6*t*t+1.1*sin(t*tau)) if crooked else 0.
            return add(pos, (tilt*scale, 0, t*31*scale))

        self.cylinder(bone, pos, axis(.82), scale, .36*scale, 0, 5)
        n, levels = ((11, 6), (8, 5), (6, 4))[self.lod]
        for j in range(levels):
            h = j/(levels-1)
            t = .10+.68*h
            base = axis(t)
            tip = axis(t+.265-.04*h)
            radius = (9.4-6.3*h)*scale
            ring = []
            for i in range(n):
                a = (i+.42*j)*tau/n
                radial = (cos(a), sin(a), 0)
                r = radius*(1+.085*sin(i*1.36+j))
                offset = (0, 0, .66*scale*sin(i*5+j*1.8))
                p = add(add(base, mul(radial, r)), offset)
                ring.append(p)
                if self.lod < 2 and (i+j) % 2 == 0:
                    self.light(bone, mix(p, tip, .14), radial, .44*scale)
            for i, p in enumerate(ring):
                q = ring[i-1]
                tex = [uv(PINE, s, v) for s, v in ((.03, .03), (.97, .03), (.50, .96))]
                self.art.poly(bone, (q, p, tip), tex)
                if self.lod < 2:
                    inner = mix(tip, base, .08)
                    self.solid(bone, (mix(inner, q, .76), mix(inner, p, .76), inner), 5)
        for v in ((1, 0, 0), (0, -1, 0)):
            self.card(bone, axis(1.018), 6.8*scale, 7.8*scale, v, ORNAMENT)
        self.counts["fir"] += 1
