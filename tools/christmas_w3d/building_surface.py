"""Bind-pose roof and facade queries, in SAGE's Z-up model space."""
from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass
from math import floor, hypot, sqrt
import re
import struct

from w3dlib import (
    W3D_CHUNK_MESH, W3D_CHUNK_TRIANGLES, W3D_CHUNK_VERTEX_INFLUENCES,
    W3D_CHUNK_VERTICES, W3D_CHUNK_VERTICES_2, mat3_vec, parse_mesh_info,
)

UP = (0., 0., 1.)


def add(a, b):
    return a[0]+b[0], a[1]+b[1], a[2]+b[2]


def sub(a, b):
    return a[0]-b[0], a[1]-b[1], a[2]-b[2]


def mul(v, s):
    return v[0]*s, v[1]*s, v[2]*s


def dot(a, b):
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]


def cross(a, b):
    return a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]


def unit(v):
    return mul(v, 1 / max(1e-10, sqrt(dot(v, v))))


def mix(a, b, t):
    return add(a, mul(sub(b, a), t))


@dataclass
class Face:
    part: str
    bone: int
    vertices: tuple
    normal: tuple
    area: float
    center: tuple


# Alpha test is used on solid buildings too, including garrison towers.
# Reject actual foliage, FX, night windows and figures inside building skins.
# Upgrade toggles are handled separately, on the switched subobject itself.
EXCLUDE = re.compile(
    r"^(?:stick|rope|webs|alphaobjects|ebfortress4$|lchain|meat|stonehook|creep|debr[iy])|"
    r"^(?:p[1-9]$|fire|flame|fx|icemun|glow|crops|hoe$|spear$|fireglow|eyes|house.?color|pick|lava|"
    r"icewall|arrow(?:\d+|$)|particle|spark|smoke|spray|n_|water|splash|man_|wmn_|manatarms|rupeas|"
    r".*(?:banner|flag|leaves|leaf|_glow|window|torch|lights|transparen|blood|mist|water|bib|"
    r"peasant|worker|invisible|dummy|villager|splash|flames|steam|dust|shadow|flaming))")
CREW = re.compile(r"(?:^bip|bat_|b_head|finger|spine|clavicle|forearm|thigh|pelvis)", re.I)


def surfaces(chunks, hlod, hierarchy, transforms):
    bindings = {s.name.lower().split(".")[-1]: s.bone_index for s in hlod.lods[-1]} if hlod else {}
    crew = {p.index for p in hierarchy.pivots if CREW.search(p.name)} if hierarchy else set()
    for mesh in chunks:
        if mesh.chunk_id != W3D_CHUNK_MESH:
            continue
        info = parse_mesh_info(mesh)
        part = info.mesh_name.lower()
        base_map = info.textures[0].lower() if info.textures else ""
        if (info.is_hidden or (hlod and part not in bindings) or EXCLUDE.match(part)
                or not base_map or re.match(r"(?:ex|fx|dummy|ptgrass|ebtree)", base_map)
                or (base_map.startswith("pg0") and part not in ("gbccenter", "box01")
                    and not info.container_name.lower().startswith("gbccenter"))
                or (re.match(r"[gremdiwku]u", base_map)
                    and not base_map.startswith(("ruintwr", "guherostat", "gurngrtent", "muorctent",
                                                 "iuorctent", "mugenhartnt", "iuscaff"))
                    and part != "totem")
                or re.search("horses|alpha|lava|water|sorceryfx|bib", base_map)):
            continue
        primary = mesh.find_first(W3D_CHUNK_VERTICES)
        triangles = mesh.find_first(W3D_CHUNK_TRIANGLES)
        if not primary or not triangles:
            continue
        weights = mesh.find_first(W3D_CHUNK_VERTEX_INFLUENCES)
        other = mesh.find_first(W3D_CHUNK_VERTICES_2)
        points, bones = [], []
        for i, local in enumerate(struct.iter_unpack("<3f", primary.data)):
            bone = bindings.get(part, 0)
            if info.is_skin and weights:
                bone, second, w0, w1 = struct.unpack_from("<4H", weights.data, 8*i)
                # Only rigid islands. A rigid decoration on a flexing joint
                # would bridge independently animated pieces during collapse.
                if w0 and w1 and bone != second:
                    bone = -1
                elif w1 > w0:
                    bone = second
                    if other:
                        local = struct.unpack_from("<3f", other.data, 12*i)
            if bone in crew or not 0 <= bone < len(transforms):
                bones.append(-1)
                points.append(None)
                continue
            rot, pos = transforms[bone]
            points.append(add(mat3_vec(rot, local), pos))
            bones.append(bone)
        for i, j, k in struct.iter_unpack("<3I20x", triangles.data):
            if bones[i] < 0 or bones[i] != bones[j] or bones[i] != bones[k]:
                continue
            a, b, c = points[i], points[j], points[k]
            v = cross(sub(b, a), sub(c, a))
            area = sqrt(dot(v, v)) * .5
            if area > .025:
                yield Face(part, bones[i], (a, b, c), mul(v, .5 / area), area,
                           mul(add(add(a, b), c), 1/3))


class Roof:
    """Spatially indexed downward rays and real open edges of the snow layer."""
    def __init__(self, faces):
        self.grid = defaultdict(list)
        self.faces = []
        for f in faces:
            if f.normal[2] < .12 or f.center[2] < 3:
                continue
            self.faces.append(f)
            a, b, c = f.vertices
            x, y = zip(a[:2], b[:2], c[:2])
            for i in range(floor(min(x)/12), floor(max(x)/12)+1):
                for j in range(floor(min(y)/12), floor(max(y)/12)+1):
                    self.grid[i, j].append(f)

    def at(self, x, y):
        top, face = -1e6, None
        for f in self.grid.get((floor(x/12), floor(y/12)), ()):
            a, b, c = f.vertices
            dx, dy = x-a[0], y-a[1]
            s = dx*(c[1]-a[1]) - dy*(c[0]-a[0])
            t = dy*(b[0]-a[0]) - dx*(b[1]-a[1])
            if min(s, t) < -.001 or s+t > f.normal[2]*2*f.area+.001:
                continue
            z = a[2] - (dx*f.normal[0]+dy*f.normal[1])/f.normal[2]
            if z > top:
                top, face = z, f
        return top, face

    def exposed(self):
        for f in self.faces:
            x, y, z = f.center
            if z >= 4.5 and f.normal[2] > .36 and self.at(x, y)[0] <= z+.6:
                yield f

    def eaves(self, exposed):
        # Weld UV and normal seams by *position*, then reject internal
        # diagonals, ridges and sheltered ledges. W3D faces wind CCW.
        seen = {}
        for f in exposed:
            p = f.vertices
            keys = [tuple(round(c*8) for c in v) for v in p]
            for i, a in enumerate(p):
                b = p[i-1]
                d = sub(a, b)
                length = hypot(d[0], d[1])
                if length < 3.2 or abs(d[2]) > .23*length or min(a[2], b[2]) < 7:
                    continue
                key = tuple(sorted((keys[i], keys[i-1])))
                seen[key] = None if key in seen else (f, b, a, (d[1]/length, -d[0]/length, 0.), length)
        for edge in seen.values():
            if not edge:
                continue
            f, a, b, outward, length = edge
            mid = mix(a, b, .5)
            outside = add(mid, mul(outward, 1.15))
            z, _ = self.at(*outside[:2])
            if z < mid[2]-3.0 and dot(f.normal, outward) >= -.12:
                yield edge


def facade(faces, origin, direction, distance=1e4):
    """Closest front-facing surface on a ray cast *in* from the exterior."""
    hit = None
    for f in faces:
        cosine = dot(f.normal, direction)
        if cosine >= -.1:
            continue
        a, b, c = f.vertices
        t = dot(f.normal, sub(a, origin)) / cosine
        if not 0 <= t < distance:
            continue
        p = add(origin, mul(direction, t))
        if all(dot(cross(sub(v, u), sub(p, u)), f.normal) >= -.001
               for u, v in ((a, b), (b, c), (c, a))):
            hit, distance = (p, f), t
    return hit
