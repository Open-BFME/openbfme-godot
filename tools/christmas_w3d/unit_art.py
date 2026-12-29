"""Original low-poly headgear and enamel patterns for the W3D unit pack.

Everything here is generated locally from dimensions and colours. The 4x4
atlas uses padded tiles, so sampling the lower mips doesn't turn the red and
white stripes into pink borders. Texture coordinates use W3D's bottom origin.
"""
from __future__ import annotations

import math
import struct
import zlib
from functools import lru_cache

from glb_to_w3d import W3DPrimitive
from w3dlib import SimpleMaterial

TEXTURE = "xm_yule_arms.png"
RED = (202, 16, 37)
RUBY = (122, 9, 33)
WINE = (71, 8, 29)
FROST = (249, 246, 218)
MINT = (164, 222, 207)
GOLD = (255, 179, 45)
LIGHT = (255, 228, 112)
GREEN = (8, 116, 71)
HOLLY = (3, 61, 45)
MIDNIGHT = (18, 37, 66)
ICE = (72, 155, 213)
IRON = (50, 51, 62)
PLUM = (93, 32, 79)
# Each row of the final tile is a row in this colour palette.
PALETTE = [RED, RUBY, WINE, FROST, MINT, GOLD, LIGHT, GREEN, HOLLY, MIDNIGHT, ICE, IRON, PLUM]


def texcoord(tile, u, v):
    return ((tile % 4 + 0.055 + 0.89 * u) / 4, 1.0 - (tile // 4 + 0.945 - 0.89 * v) / 4)


def dye(colour):
    index = PALETTE.index(colour)
    return texcoord(15, (index % 4 + .5) / 4, (index // 4 + .5) / 4)


def _pattern(tile, u, v):
    x, y = 2*u-1, 2*v-1
    if tile == 15:
        return PALETTE[min(12, int(3.999*u) + 4*int(3.999*v))]
    if tile < 5:
        # Fir wreaths with gold inner braid, four berry clusters and a star.
        r = math.hypot(x, y)
        a = math.atan2(y, x)
        field = [MIDNIGHT, GREEN, WINE, RUBY, PLUM][tile]
        edge = (max(abs(x), abs(y)) if tile == 0 else
                abs(x)*.65+abs(y)*.75 if tile == 3 else r)
        if edge > .93:
            return GOLD if edge < .98 else field
        if .80 < r < .84 or .49 < r < .53:
            return GOLD
        if .52 <= r <= .81:
            if abs(math.sin(4*a)) < .42 and .59 < r < .74:
                return RED if r > .65 else LIGHT
            return GREEN if (a*24/math.pi + abs(r-.66)*5) % 2 < 1 else HOLLY
        if r < .16:
            return LIGHT if r > .1 else RED
        if r < .28 + .15 * math.cos((6 if tile != 3 else 8)*a):
            return FROST if tile in (0, 4) else GOLD
        if r > .84 and math.cos(16*a) > .946:
            return LIGHT
        return field
    if tile == 14:
        # Knitted cuff with a repeating stepped diamond and braid.
        border = min(u, 1-u)
        if border < .1:
            return FROST
        if border < .17:
            return GOLD
        return LIGHT if abs(v-.5) + .9*abs(u-.5) < .24 else GREEN
    if tile == 13:
        # Claret wool, fir-green medallion and fine antique-gold couching.
        r = abs(x)+abs(y)
        if max(abs(x), abs(y)) > .945 or .56 < r < .61:
            return (158, 104, 44)
        if r < .17 or (r < .39 and min(abs(x), abs(y)) < .045):
            return (194, 148, 73)
        if r < .56:
            return (13, 70, 49)
        return WINE if abs(x) > .83 or abs(y) > .84 else (145, 16, 37)
    # Normalised along the weapon, with a brass ferrule at either end.
    if v < .055 or v > .945:
        return GOLD if tile not in (7, 9) else FROST
    if v < .09 or v > .91:
        return HOLLY
    if tile == 6 and abs(x) > .74:
        return FROST if abs(x) > .83 else GOLD
    if tile == 8 and v > .65:
        return (GOLD, RUBY, RED, GOLD)[int((x+1)*5) % 4]
    if tile == 11 and v > .62:
        return FROST if abs(x) > .74 else (GOLD if abs(x) > .60 else RED)
    if tile == 12 and abs(x) > .83:
        return GOLD
    count = {5: 6, 6: 5, 7: 8, 8: 6, 9: 4, 10: 9, 11: 4, 12: 5}[tile]
    phase = (v*count + x*(.21 if tile != 7 else .12)) % 1
    if phase < .055:
        return GOLD
    if phase < .48:
        return (FROST if phase > .12 else MINT) if tile != 12 else LIGHT
    if tile == 10 and phase < .69:
        return GREEN
    return (RUBY if phase < .58 else RED) if tile != 12 else GREEN


@lru_cache(maxsize=2)
def _atlas(ghost=False):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag+data))

    tile_size = 192
    size = 4 * tile_size
    scan = bytearray()
    coords = [min(1, max(0, ((i+.5)/tile_size - .055)/.89)) for i in range(tile_size)]
    for y in range(size):
        scan.append(0)
        v = 1 - coords[y % tile_size]
        for x in range(size):
            u = coords[x % tile_size]
            tile = x//tile_size + 4*(y//tile_size)
            c = _pattern(tile, u, v)
            if ghost:
                # The retail base is greyscale. Its material supplies the hue.
                c = (55 + sum(c)//5,)*3
            # Gentle hammered metal / wool variation keeps broad fields legible.
            noise = ((x*17+y*29 + x*y*3) % 13 - 6) if tile != 15 else 0
            scan.extend(max(0, min(255, k+noise)) for k in c)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(scan), 8)) + chunk(b"IEND", b""))


def atlas(tex_dir, ghost=False):
    path = tex_dir / ("xm_ghost_arms.png" if ghost else TEXTURE)
    if not path.exists() or path.stat().st_size != len(_atlas(ghost)) or path not in _written:
        path.write_bytes(_atlas(ghost))
        _written.add(path)
    return path.name


_written = set()


class Ornament:
    """One material, independent vertices at seams, smooth rings and flat facets."""
    def __init__(self):
        self.points, self.normals, self.uvs, self.faces = [], [], [], []

    def vertex(self, v, n, col):
        self.points.append(v)
        self.normals.append(n)
        self.uvs.append(dye(col) if len(col) == 3 else col)
        return len(self.points)-1

    def band(self, a, b, sides, colour):
        # (radius, height, x offset, tilt). Tilt bends the tail round the ear.
        start = len(self.points)
        slope = math.atan2(a[0]-b[0], b[1]-a[1])
        for i in range(sides+1):
            angle = 2 * math.pi*i/sides
            x, y = math.cos(angle), math.sin(angle)
            for j, (r, z, off, tilt) in enumerate((a, b)):
                nz = math.sin(slope) if not tilt else .32
                nr = math.sqrt(max(0, 1-nz*nz))
                c, s = math.cos(tilt), math.sin(tilt)
                p = (off+r*x*c, r*y, z-r*x*s)
                n = (nr*x*c+nz*s, nr*y, nz*c-nr*x*s)
                self.vertex(p, n, texcoord(14, j, i % 2) if colour is None else colour)
            if i:
                k = start + 2*i
                self.faces.extend([(k-2, k, k-1), (k-1, k, k+1)])

    def jewel(self, center, radii, colour, sides=6):
        start = len(self.points)
        for n in [(0, 0, 1), (0, 0, -1)] + [
                (math.cos(i * math.tau/sides), math.sin(i * math.tau/sides), 0) for i in range(sides)]:
            self.vertex(tuple(p+r*d for p,r,d in zip(center, radii, n)), n, colour)
        for i in range(sides):
            a, b = start + 2+i, start+2+(i+1)%sides
            self.faces.extend([(start, a, b), (start+1, b, a)])

    def primitive(self, tex_dir, ghost):
        return W3DPrimitive("Yule", self.points, self.normals, self.uvs, self.faces,
                            SimpleMaterial(name="Yule", texture_name=atlas(tex_dir, ghost), two_sided=not ghost,
                                           cast_shadow=not ghost))


def cap(faction, level, tex_dir, *, crown=False, royal=False, ghost=False):
    """Swept cap or open holly circlet for helms with projecting points."""
    fur, cloth, trim = {
        "Rohan": (FROST, GREEN, GOLD), "Elves": (FROST, GREEN, MINT),
        "Dwarves": (FROST, RED, GOLD), "Mordor": (MINT, RED, WINE),
        "Isengard": (FROST, RUBY, IRON), "Angmar": (MINT, RED, ICE),
        "Goblins": (FROST, RED, GREEN), "Men": (FROST, RED, MIDNIGHT),
    }.get(faction, (FROST, RED, HOLLY))
    if royal and faction in ("Angmar", "Elves"):
        cloth = ICE if faction == "Angmar" else GREEN
        trim = FROST
    mesh = Ornament()
    sides = (12 if royal else 8, 7, 5)[level]
    if crown:
        rings = [(.91, .02, 0, 0), (1.04, .13, 0, 0), (1.06, .39, 0, 0),
                 (.97, .56, 0, 0), (.79, .49, 0, 0)]
        colours = [GOLD, GREEN, HOLLY, GOLD]
        for k in range(sides):
            a = math.tau*k/sides
            mesh.jewel((1.05*math.cos(a), 1.05*math.sin(a), .34),
                       (.19, .19, .19), RED if k % 2 else LIGHT, 4 if level else 6)
    else:
        rings = [(.78, .02, 0, 0), (1.05, .08, 0, 0), (1.04, .39, 0, 0),
                 (.94, .49, 0, 0), (.90, .61, 0, 0), (.72, 1.23, .03, .10),
                 (.51, 1.64, .30, .58), (.34, 1.83, .74, 1.56),
                 (.19, 1.62, 1.1, 2.36), (.075, 1.26, 1.23, 2.8)]
        colours = [fur, fur, fur, GOLD if royal else trim, cloth, cloth, cloth, cloth, cloth]
        if not royal or level:
            del rings[2], colours[2]
        if level:
            del rings[-2], colours[-2]
        if level == 2:
            del rings[4], colours[4]
        mesh.jewel((1.24, 0, 1.10), (.30, .30, .30), fur, sides)
        if not level:
            # A small holly sprig at the front of the turn-up.
            for side in (-1, 1):
                a = mesh.vertex((0, 1.06, .31), (0, 1, 0), GREEN)
                mesh.vertex((side*.24, 1.015, .20), (0, 1, 0), GREEN)
                mesh.vertex((side*.48, .94, .48), (0, 1, 0), GREEN)
                mesh.vertex((side*.18, 1.035, .47), (0, 1, 0), GREEN)
                mesh.faces.extend(((a, a+1, a+2), (a, a+2, a+3)))
            mesh.jewel((0, 1.08, .29), (.125, .108, .15), RED, 4)
    for a, b, col in zip(rings, rings[1:], colours):
        mesh.band(a, b, sides, col)
    return [mesh.primitive(tex_dir, ghost)]
