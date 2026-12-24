"""Original, mip-padded W3D textures for the seasonal buildings.

Paint fir needles, laid cord, metalwork and snow locally. Only the glass
cores use a luminous material. Coordinates below are pixels from top left.
"""
from __future__ import annotations

from functools import lru_cache
from math import cos, floor, pi, sin, tau
from random import Random
import struct
import zlib

# Fir shadows, ribbon, braid, distinctive ornament
STYLES = {
    "Men": ((20, 59, 42), (143, 25, 34), (189, 203, 208), "star"),
    "Rohan": ((46, 66, 35), (117, 30, 19), (221, 173, 78), "straw"),
    "Dwarves": ((21, 58, 51), (124, 33, 17), (224, 155, 60), "diamond"),
    "Elves": ((19, 64, 62), (45, 108, 115), (208, 224, 229), "leaf"),
    "Isengard": ((30, 47, 44), (114, 30, 23), (161, 153, 139), "spike"),
    "Mordor": ((43, 45, 31), (149, 36, 17), (205, 151, 93), "skull"),
    "Goblins": ((42, 60, 26), (145, 62, 26), (178, 165, 91), "bone"),
    "Angmar": ((23, 46, 59), (86, 31, 52), (136, 196, 220), "ice"),
    "Neutral": ((38, 68, 41), (143, 42, 21), (210, 168, 101), "straw"),
}
EVIL = {"Isengard", "Mordor", "Goblins", "Angmar"}
GARLAND = (12, 10, 488, 139)
WREATH = (10, 157, 218, 221)
PINE = (240, 165, 256, 202)
BANNER = (10, 393, 75, 108)
ORNAMENT = (99, 395, 90, 102)
PALETTE = ((78, 48, 32), (107, 21, 27), (157, 117, 57), (159, 176, 187),
           (33, 40, 43), (32, 78, 56), (189, 88, 32), (42, 61, 82))


def uv(rect, u, v):
    x, y, w, h = rect
    return ((x+u*w)/512, 1-(y+(1-v)*h)/512)


def swatch(i):
    return ((245+(i%4)*69)/512, 1-(418+(i//4)*53)/512)


def tint(colour, k):
    return tuple(min(255, max(0, round(c*k))) for c in colour)


def _png(size, data):
    def chunk(name, buf):
        return struct.pack(">I", len(buf))+name+buf+struct.pack(">I", zlib.crc32(name+buf))
    rows = b"".join(b"\0"+data[k:k+size*4] for k in range(0, len(data), size*4))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def snow_uv(edges, steep, variant):
    """One triangle per mask. Order vertices by their opposite open edge."""
    order = sorted(range(3), key=lambda i: not edges[i])
    # Four columns for 0..3 exposed edges, four variations down the sheet.
    # The mirrored half of each square holds the thinner steep-slope drift.
    result = [None]*3
    for i, (u, v) in zip(order, ((1, 0), (0, 1), (0, 0))):
        x, y = .06+.81*u, .06+.81*v
        if steep:
            x, y = 1-x, 1-y
        result[i] = ((sum(edges)+x)/4, 1-(variant%4+y)/4)
    return result


@lru_cache(maxsize=1)
def snow():
    rng = Random(126)
    grids = {n: [rng.uniform(-1, 1) for _ in range(n*n)] for n in (4, 12, 31, 74)}

    def noise(n, u, v):
        x, y = floor(n*u), floor(n*v)
        s, t = n*u-x, n*v-y
        g = grids[n]
        i, j = y*n, ((y+1) % n)*n
        xx = (x+1) % n
        return ((g[i+x]*(1-s)+g[i+xx]*s)*(1-t)+(g[j+x]*(1-s)+g[j+xx]*s)*t)

    pixels = bytearray()
    size = 384
    for y in range(size):
        for x in range(size):
            u, v = (x+.5)/size, (y+.5)/size
            drift = sum(noise(n, u, v)*a for n, a in zip(grids, (1., .7, .36, .19)))
            grain = rng.uniform(-1, 1)
            a, b = (u*4)%1, (v*4)%1
            steep = a+b > 1
            if steep:
                a, b = 1-a, 1-b
            a, b = (a-.06)/.81, (b-.06)/.81
            rim = min((a, b, 1-a-b)[:int(u*4)], default=1.)
            edge = max(0., 1-max(0., rim)*8)
            # Mottled wind-scour at the lip, softer shaded ice approaching
            # it. Leave joined roof diagonals intact even in the lower mips.
            # Keep adjacent triangle interiors nearly continuous. Accent
            # the fine-scale breakup at the roofline and on steeper rock.
            shade = (.38+.26*steep)*drift+.16*grain-.96*edge-.31*steep
            alpha = max(0, min(255, round(224+218*shade)))
            delta = round(max(-61, min(37, 32*shade+10*grain)))
            pixels.extend((162+delta, 181+delta, 201+delta, alpha))
    return _png(size, pixels)


@lru_cache(maxsize=len(STYLES))
def atlas(style):
    rng = Random(579)
    fir, silk, trim, badge = STYLES[style]
    pixels = bytearray(512*512*4)

    def dot(x, y, r, tone):
        x, y = round(x), round(y)
        ink = bytes((*tone, 255))
        for j in range(-r, r+1):
            if 0 <= y+j < 512:
                d = int((r*r-j*j)**.5)
                lo, hi = max(x-d, 0), min(512, x+d+1)
                if lo < hi:
                    p = (512*(y+j)+lo)*4
                    pixels[p:p+4*(hi-lo)] = ink*(hi-lo)

    def line(start, end, r, ink):
        x, y = start
        dx, dy = end[0]-x, end[1]-y
        length = int(max(abs(dx), abs(dy)))+1
        for i in range(length+1):
            dot(x+dx*i/length, y+dy*i/length, r, ink)

    def sprig(x, y, a, length, k):
        direction = cos(a), sin(a)
        for j in range(10):
            d = j*length/10
            p = x+d*direction[0], y+d*direction[1]
            for sign in (-1, 1):
                b = a+sign*rng.uniform(.38, 1.2)
                l = rng.uniform(.15, .4)*length*(1-j*.055)
                colour = tint(fir, k*rng.uniform(.7, 1.8))
                line(p, (p[0]+l*cos(b), p[1]+l*sin(b)), 1, colour)
        line((x, y), (x+length*cos(a), y+length*sin(a)), 0, tint(fir, k*1.6))

    def jewel(x, y, r, colour):
        dot(x+1, y+2, r+1, tint(colour, .31))
        dot(x, y, r, colour)
        dot(x-1, y-1, r//2, tint(colour, 1.38))
        dot(x-r*.38, y-r*.43, max(1, r//5), (250, 229, 181))

    def symbol(x, y, size):
        def pt(u, v):
            return x+u*size, y+v*size
        w = max(1, round(size/11))
        for u in range(-3, 4):
            line(pt(u*.026, -.95), pt(u*.026, .75), w, tint(trim, .6))
        if badge in ("skull", "bone"):
            ivory = (208, 194, 157)
            if badge == "bone":
                for s in (-1, 1):
                    line(pt(-.7, s*.74), pt(.7, -s*.74), w, ivory)
                    for k in (-1, 1):
                        dot(*pt(k*.7, s*.74), 2*w, ivory)
            dot(x, y-size*.18, round(size*.62), ivory)
            line(pt(-.3, .47), pt(.3, .47), w*2, ivory)
            for s in (-1, 1):
                dot(*pt(.28*s, -.18), round(size*.19), (43, 29, 24))
                line(pt(s*.16, .53), pt(s*.16, .67), w//2, (74, 45, 30))
            dot(*pt(0, .16), w, (54, 37, 25))
        elif badge in ("leaf", "spike", "diamond"):
            for s in (-1, 1):
                for k in range(4):
                    b = (.48-k*.08)*s
                    line(pt(0, -.95), pt(b, -.12), w, trim)
                    line(pt(b, -.12), pt(0, .8), w, tint(trim, .78))
                if badge == "leaf":
                    line(pt(0, .62), pt(.84*s, -.28), w, trim)
            jewel(x, y, w*2, silk)
        else:
            count = 6 if badge == "ice" else 8
            for i in range(count):
                a = tau*i/count
                r = .68 if i % 2 and badge != "straw" else .93
                line((x, y), pt(sin(a)*r, cos(a)*r), w, trim)
                if badge == "ice":
                    for s in (-1, 1):
                        line(pt(.52*sin(a), .52*cos(a)), pt(.76*sin(a+s*.25), .76*cos(a+s*.25)), w//2, trim)
            jewel(x, y, w*2, (236, 172, 53))

    # Flat lay of a braided evergreen swag. The mesh bends it between anchors.
    line((17, 56), (495, 56), 16, tint(fir, .7))
    for i in range(175):
        x = rng.randrange(41, 473)
        sprig(x, rng.uniform(44, 65), (pi if x < 256 else 0)+rng.uniform(-1.3, 1.3),
              rng.uniform(19, 36), rng.uniform(.65, 1.35))
    for x in range(13, 501):
        dot(x, 54+20*sin(x*.082), 2, trim)
    for x in range(30, 500, 43):
        jewel(x, 47+15*cos(x*.08), 7, silk)
        jewel(x+10, 56+16*cos(x*.08), 4, (178, 36, 25))
    for x in range(77, 501, 120):
        line((x, 64), (x, 96), 1, trim)
        symbol(x, 104, 19)
    for x in range(20, 500, 15):
        line((x, 27+rng.random()*12), (x+10, 25+rng.random()*10), 2, (174, 192, 202))

    # One continuous ring of fir with a wrapped braid and ribbon tails.
    for i in range(112):
        a = tau*i/112
        x, y = 119+71*cos(a), 258+71*sin(a)
        dot(x, y, 17, fir)
        sprig(x, y, a+pi/2+rng.uniform(-1.1, 1.1), rng.uniform(20, 32), 1.2)
    for j in range(500):
        a = tau*j/500
        r = 70+12*cos(12*a)
        dot(119+r*cos(a), 258+r*sin(a), 2, trim)
    for j in range(10):
        a = tau*j/10
        jewel(119+68*cos(a), 258+68*sin(a), 8, silk)
        jewel(123+79*cos(a), 258+79*sin(a), 4, (235, 167, 70))
    symbol(119, 258, 33)
    for s in (-1, 1):
        line((119, 323), (119+19*s, 360), 8, silk)
        for k in range(-12, 13):
            line((119, 324), (119+s*27, 322+k), 3, tint(silk, 1+k*.026))
    jewel(119, 324, 10, trim)

    # Snow-tipped individual boughs for the tiered firs.
    for i in range(86):
        x = rng.uniform(282, 454)
        y = 179+(i/86)*118
        sprig(x, y, pi/2+(368-x)*.007, rng.uniform(31, 54), .72+i*.006)
        if i % 3 == 0:
            for j in range(8):
                dot(x+j-4, y+4+rng.uniform(-3, 2), rng.randrange(1, 5), (159, 177, 186))
    for j in range(230):
        dot(253+j, 243+20*sin(j*.026), 2, trim)
    for j in range(7):
        jewel(275+31*j, 257+20*sin((22+31*j)*.026), 7, silk if j%2 else (191, 137, 54))

    for x in range(15, 81):
        end = 493-abs(x-48)*.8
        line((x, 397), (x, end), 0, trim if x in (17, 18, 77, 78) else tint(silk, 1+.22*cos(x*.31)))
        dot(x, end-7, 1, trim)
    symbol(48, 435, 25)
    symbol(144, 445, 43)
    for i, color in enumerate(PALETTE):
        u, v = swatch(i)
        # A strip of painted cloth, aged wood or brass for solid props.
        # The UV islands use the central 36 pixels, leaving a mip gutter.
        x, y = round(512*u), round(512*(1-v))
        for dx in range(-23, 24):
            fold = .91+.075*sin(dx*.42)+.04*sin(dx*1.6)
            for dy in range(-23, 24):
                shade = fold+rng.uniform(-.09, .09)-.12*(dy/23)**2
                p = ((y+dy)*512+x+dx)*4
                pixels[p:p+4] = bytes((*tint(color, shade), 255))
    return _png(512, pixels)


def texture(directory, kind, style):
    name = "xm_drift.png" if kind == "snow" else f"xm_yule_{style.lower()}.png"
    path = directory / name
    data = snow() if kind == "snow" else atlas(style)
    if not path.is_file() or path.read_bytes() != data:
        path.write_bytes(data)
    return name
