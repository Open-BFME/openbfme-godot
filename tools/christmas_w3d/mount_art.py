"""Original Christmas mount art. Model space is W3D (+X forward, +Z up).

Lofts are authored in the rest pose. Each control ring carries one pivot or a
pair of pivots with an explicit blend. The renderer needs *two different* local
coordinate streams for a vertex shared by two bones (WW3D2/w3d_file.h).
"""
from __future__ import annotations

import math
import struct
import zlib
from functools import lru_cache

from pack_common import skinned_mesh
from w3dlib import SimpleMaterial

# Coat, throat, velvet, worked metal, antler, iris. No external textures.
LIVERY = {
    "gondor":   "674438 e5d5b8 15476a e1ebf7 c09b6a 794318",
    "rohan":    "ad5530 fff0cb 246343 ffd576 e5b875 854716",
    "rivendell": "c2ae90 fff9ed 287877 ffdc96 e9d8b8 255354",
    "shadow":   "ece9e0 ffffea 50759d ffe4a0 d2c2a9 436c9b",
    "spirit":   "868686 bababa 585858 aeaeae 999999 686868",
    "wraith":   "292632 777584 751e28 8c91ae 656878 ff3208",
    "angmar":   "665e6a d8e4e5 2b4776 a8d9f6 938797 fda432",
    "isengard": "51423c c5ac8c 921e1b bf9b6c 998575 f79729",
    "harad":    "954934 f2ca96 922227 ffd36c 533833 eca338",
    "mordor":   "413036 b38875 8b2017 ce8a46 776259 ff5010",
    "erebor":   "945535 f6e3c0 134d53 a77b43 ce9953 784019",
    "forest":   "91604b f9ebcd a81c2c f9c772 ddc295 734018",
    "wild":     "433333 c49b79 97162b eaa946 bca17e ffa845",
}
TILES = ("coat", "bib", "face", "leg", "horn", "hoof", "nose", "eye",
         "tack", "trim", "cloth", "saddle", "red", "wood", "steel", "girth")


def _mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def _swatch(style, tile, x, y):
    coat, pale, cloth, metal, horn, iris = style
    u, v = x / 63, y / 63
    # Broken, directional guard hairs and a lighter undercoat. The same atlas
    # paints both sides of the animal, including at the cheaper LODs.
    k = x - y // 3
    grit = ((k * 6811 ^ (y // 5) * 2879 ^ (k * k * 113)) % 113) / 113 - .5
    shade = 1 + grit * .35 + ((x * y * 71 % 41) / 41 - .5) * .08
    dark = (24, 17, 23)
    if tile in ("coat", "face", "leg", "girth"):
        t = max(0., min(1., (v - .68 + .05 * grit) * 5))
        rgb = _mix(coat, pale, t)
        shade *= .64 + .48 * math.sin(2.7 * v)
        if tile == "leg":
            rgb = _mix(coat, dark, .32 + .32 * u)
            if u + .05 * grit > .78:
                rgb = pale
        elif tile == "girth" and .35 < u < .60:
            rgb = metal if u < .39 or u > .56 else (65, 34, 25)
        elif tile == "face":
            if v < .13 + .08 * u:
                rgb = _mix(coat, pale, .75)
            if v > .46 + .13 * math.sin(u * math.pi):
                rgb = _mix(coat, pale, .87)
        elif .26 < v < .53 and ((x + y//9*4) % 15 - 7)**2 + ((y % 9)-4)**2 < 5:
            rgb = _mix(coat, pale, .48)
    elif tile == "bib":
        rgb = _mix(pale, coat, .08 + .72 * (1 - v)**2 + .38 * grit)
        shade *= 1.08
    elif tile == "horn":
        rgb = _mix(horn, pale, .45 * u)
        shade *= .7 + .42 * u + .13 * math.sin(x * 1.8 + y * .4)
    elif tile in ("hoof", "nose"):
        rgb = (47, 32, 35) if tile == "hoof" else (32, 21, 26)
        shade *= 1.5 - .8 * u + .3 * math.cos(12 * v)
        if tile == "hoof" and .485 < v < .515:
            shade *= .24
    elif tile == "eye":
        r = math.hypot(u - .5, v - .5)
        rgb = coat if r > .43 else dark if r < .24 or r > .35 else iris
        if (u - .38)**2 + (v - .33)**2 < .009:
            rgb = (255, 254, 228)
    elif tile in ("tack", "cloth"):
        # Double piping, diamonds, eight-pointed stars and little garnets.
        edge = min(u, 1-u) if tile == "tack" else min(u, 1-u, 1-v)
        dx, dy = abs((v*6 % 1) - .5), abs(u - .5)
        if tile == "cloth":
            dx, dy = abs(u - .5), abs(v - .55)
        line = dx + dy
        rgb = cloth
        if edge < .035:
            rgb = dark
        elif edge < .095 or .13 < edge < .155 or .26 < line < .315:
            rgb = metal
        elif line < .23 and (min(dx, dy) < .034 or abs(dx - dy) < .027):
            rgb = (255, 239, 197)
        if line < .055:
            rgb = (218, 42, 22)
        shade *= .85 + .27 * math.sin(math.pi * u)
    elif tile in ("trim", "steel"):
        rgb = metal if tile == "trim" else (150, 160, 173)
        shade *= .7 + .48 * math.sin(v * 11 + .18 * u) ** 4 + .28 * (1 - v)
    elif tile in ("wood", "saddle"):
        rgb = (124, 54, 32) if tile == "wood" else (85, 42, 31)
        shade *= 1 + .14 * math.sin(53 * v + 4 * math.sin(6 * u)) - .38 * (y % 16 < 2)
    elif tile == "red":
        rgb = (193, 28, 32)
        shade *= .82 + .4 * math.sin(u * math.pi)
    else:
        rgb = pale
    return bytes(max(0, min(255, int(c * shade))) for c in rgb)


@lru_cache(maxsize=None)
def _atlas(livery):
    style = tuple(bytes.fromhex(c) for c in LIVERY[livery].split())
    rows = bytearray()
    for y in range(256):
        rows.append(0)
        for x in range(256):
            rgb = _swatch(style, TILES[(y//64)*4 + x//64], x % 64, y % 64)
            rows.extend(bytes([sum(rgb)//4])*3 if livery == "spirit" else rgb)

    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 256, 256, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def _uv(tile, u, v):
    n = TILES.index("bib" if tile == "snow" else tile)
    return ((n % 4 * 64 + 2 + 60 * u) / 256, 1 - (n // 4 * 64 + 2 + 60 * v) / 256)


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def mul(a, s):
    return tuple(x * s for x in a)


def cross(a, b):
    x, y, z = a
    i, j, k = b
    return y*k - z*j, z*i - x*k, x*j - y*i


def unit(v):
    n = math.hypot(*v)
    if n < 1e-8:
        raise RuntimeError("Collapsed Christmas mount surface")
    return mul(v, 1 / n)


def blend(first, second, percent=50):
    """Percentage on the first joint. Keep the strongest as the primary."""
    if first == second:
        return first
    if percent < 50:
        return second, first, 100-percent, percent
    return first, second, percent, 100-percent


class Skin:
    def __init__(self, bind, livery, lod, texture_dir):
        self.bind = bind
        self.livery = livery
        self.lod = lod
        self.texture_dir = texture_dir
        self.points = []
        self.faces = []
        self.weights = []
        self.uvs = []
        self.normals = []

    def _surface(self, vertices, faces):
        """Smooth a loft across UV seams but keep independent parts sharp."""
        sums = {}
        for face in faces:
            a, b, c = (vertices[i][0] for i in face)
            n = unit(cross(sub(b, a), sub(c, a)))
            for v in (a, b, c):
                sums[v] = add(sums.get(v, (0, 0, 0)), n)
        base = len(self.points)
        self.faces.extend(tuple(base+i for i in face) for face in faces)
        for pt, bone, uv in vertices:
            self.points.append(pt)
            self.weights.append((bone, 0, 100, 0) if isinstance(bone, int) else bone)
            self.uvs.append(uv)
            self.normals.append(unit(sums[pt]))

    def panel(self, points, bone, tile, uv=((0, 0), (1, 0), (1, 1), (0, 1))):
        self._surface([(pt, bone, _uv(tile, *st)) for pt, st in zip(points, uv)],
                      [(0, 1, 2), (0, 2, 3)])

    def loft(self, rings, tiles, sides, axis=None, side=(0, 1, 0), cap=True, phase=0., flat_sole=False):
        """Each ring is (centre, lateral radius, depth, weights). A zero
        radius at the first or last station gives a pointed tip."""
        if isinstance(tiles, str):
            tiles = [tiles] * (len(rings) - 1)
        pts = []
        for i, (centre, width, depth, _) in enumerate(rings):
            d = axis or sub(rings[min(i+1, len(rings)-1)][0], rings[max(i-1, 0)][0])
            if flat_sole and i == len(rings)-1:
                d = (0, 0, -1)
            up = unit(cross(d, side))
            across = unit(cross(up, d))
            pts.append([add(centre, add(mul(across, width * math.sin(a)), mul(up, depth * math.cos(a))))
                        for a in (phase + j * math.tau / sides for j in range(sides))])
        verts, faces, ids = [], [], {}

        def vertex(i, j, tile, u):
            idx = j % sides
            v = (1 - math.cos(phase + idx * math.tau / sides)) * .5
            key = (i, idx, tile, u)
            if key not in ids:
                ids[key] = len(verts)
                verts.append((pts[i][idx], rings[i][3], _uv(tile, u, v)))
            return ids[key]

        for i, tile in enumerate(tiles):
            for j in range(sides):
                a, b = vertex(i, j, tile, 0), vertex(i+1, j, tile, 1)
                if rings[i+1][1]:
                    faces.append((a, b, vertex(i+1, j+1, tile, 1)))
                if rings[i][1]:
                    faces.append((a, vertex(i+1, j+1, tile, 1), vertex(i, j+1, tile, 0)))
        if cap:
            for i, u, tile in ((0, 0, tiles[0]), (len(rings)-1, 1, tiles[-1])):
                if rings[i][1] and (cap is True or cap == ("end" if i else "start")):
                    for j in range(1, sides-1):
                        f = tuple(vertex(i, k, tile, u) for k in (0, j, j+1))
                        faces.append(f[::-1] if i else f)
        self._surface(verts, faces)

    def rod(self, nodes, tile, sides=4, side=(0, 1, 0), cap=True):
        self.loft([(pt, r, r, bone) for pt, r, bone in nodes], tile, sides, side=side, cap=cap)

    def chunk(self, container, name):
        tex = "xm_stag_" + self.livery + ".png"
        dest = self.texture_dir / tex
        if not dest.exists() or dest.read_bytes() != _atlas(self.livery):
            dest.write_bytes(_atlas(self.livery))
        material = SimpleMaterial(name="Yule", texture_name=tex, cast_shadow=self.livery != "spirit")
        return skinned_mesh(name, container, self.points, self.normals, self.uvs,
                            self.faces, material, self.weights, self.bind)
