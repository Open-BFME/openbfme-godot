"""Paint the original 1024 x 512 evergreen cutout sheet for the Blender generator.

Run by gen_w3d_trees_suite.py with the system Python (Pillow). No image inputs.
The two bottom swags include their own threads, pendants and lamp highlights.
"""
from math import cos, pi, sin
import random
import sys

from PIL import Image, ImageDraw, ImageFilter


def shade(rgb, gain):
    return tuple(max(0, min(255, int(c * gain))) for c in rgb)


def spray(draw, tile, snow, rng):
    # Three silhouettes. Work out from the central stem, paint a dark mass first,
    # then separate twiglets and finally the snow caught on their upper surfaces.
    origin = 128 + 256 * tile
    lean = (-9, 13, -4)[tile]
    shoots = []
    for i in range(15):
        t = i / 15
        x, y = origin + lean * t + 5 * sin(t * 7), 378 - t * 324
        draw.line((origin, 380, x, y), (42, 33, 21), width=6 - int(4*t))
        for side in (-1, 1):
            span = rng.uniform(.60, 1) * (1 - t**1.6)**.79
            dx = side * (88 - abs(lean)*.5) * span
            dy = -min(y-39, (36+53*span)*rng.uniform(.72, 1.23))
            shoots.append((x, y, dx, dy, t))
    shoots.append((origin+lean, 76, rng.uniform(-8, 8), -50, 1.0))
    for x, y, dx, dy, _ in shoots:
        draw.line((x, y, x+dx, y+dy), (16, 29, 21), width=13)
    for x, y, dx, dy, t in shoots:
        pale = rng.random() < snow * (.65 + t)
        light = rng.uniform(.76, 1.15)*(.71 + .4*t)
        needles = ((27, 43, 26), (22, 39, 31), (37, 49, 27))[tile]
        for j in range(12):
            u = j/12
            cx, cy = x+dx*u, y+dy*u+sin(u*pi)*6
            for side in (-1, 1):
                bx = dx*.18 + side*rng.uniform(7, 21)
                by = dy*.19 - rng.uniform(1, 10) + side*dx*.12
                col = shade(needles, light * (.7 + u*.52)*rng.uniform(.79, 1.16))
                draw.line((cx, cy, cx+bx, cy+by), col, width=6)
                for _ in range(20):
                    f = rng.uniform(.05, 1)
                    a, b = cx+f*bx, cy+f*by
                    da, db = rng.uniform(-6, 6)+bx*.22, rng.uniform(-7, 3)+by*.21
                    draw.line((a, b, a+da, b+db), shade(col, rng.uniform(.7, 1.68)), rng.choice((1, 1, 2)))
                if pale and (j in (3, 4, 6, 7, 8, 9) or rng.random() < .42):
                    for _ in range(rng.randint(3, 7)):
                        f = rng.random() * .84
                        a, b = cx+f*bx, cy+f*by
                        w = rng.uniform(2, 6)
                        draw.ellipse((a-w, b-w, a+w, b+w*.55), shade((75, 88, 89), light))
                        draw.ellipse((a-w, b-w-1, a+w, b+1), shade((134, 150, 154), light*rng.uniform(.78, 1.2)))
                        draw.line((a-w+1, b-w, a+2, b-w-1), shade((179, 189, 188), light), 2)


def lamp(draw, x, y, r, color):
    # Baked concentric glints survive light and dark maps without a blend pass.
    for i in range(r, 0, -1):
        c = shade(color, .42 + (1 - (i/r)**2) * .73)
        draw.ellipse((x-i, y-i, x+i, y+i), c)
    draw.ellipse((x-r*.57, y-r*.68, x-r*.03, y-r*.17), (255, 235, 180))


def swag(draw, x0, gold):
    def depth(x):
        return 403 + 43 * (1 - (x/184 - 1)**2)
    for x in range(369):
        y = depth(x)
        draw.line((x0+x, y, x0+x, y+4), (77, 47, 19))
        draw.line((x0+x, y, x0+x, y+1), (177, 123, 46))
    for i in range(7):
        x = x0 + i*54 + 23
        y = depth(x - x0)
        if i in (1, 4):
            c = (198, 26, 23) if (i == 1) == gold else (22, 102, 131)
            draw.line((x, y, x, y+21), (146, 100, 39), 3)
            draw.rectangle((x-5, y+13, x+5, y+22), (231, 154, 57))
            lamp(draw, x, y+37, 17, c)
            draw.arc((x-14, y+23, x+14, y+49), 22, 135, fill=(219, 155, 69), width=2)
        else:
            lamp(draw, x, y, 10, (255, 166 if i % 2 else 192, 48))
            draw.ellipse((x-5, y-6, x+5, y+5), (255, 233, 143))


def paint(path, snow, kind):
    sheet = Image.new("RGBA", (1024, 512), (0, 0, 0, 0))
    d = ImageDraw.Draw(sheet)
    rng = random.Random(kind)
    for tile in range(3):
        # Clip the extremities to the island so the adjacent card never samples them.
        card = Image.new("RGBA", sheet.size)
        spray(ImageDraw.Draw(card), tile, snow, rng)
        rect = (tile*256+4, 4, tile*256+252, 380)
        sheet.paste(card.crop(rect), rect)
    d.rectangle((779, 5, 1015, 376), (48, 36, 25))
    for _ in range(2200):
        x, y = rng.uniform(788, 1006), rng.uniform(-8, 384)
        points = [(x+sin(y*.047+j*.38)*4, min(375, y+j*7)) for j in range(1, rng.randint(3, 12))]
        d.line(points, shade((57, 43, 29), rng.uniform(.44, 1.42)), rng.randint(1, 4))
    if kind in ("spruce_tall", "winter_frost"):
        swag(d, 8, True)
        swag(d, 392, False)
    points = []
    for i in range(10):
        r = 56 if i%2 == 0 else 25
        a = i*pi/5 - pi/2
        points.append((847+cos(a)*r, 449+sin(a)*r))
    for i, p in enumerate(points if kind == "spruce_tall" else ()):
        d.polygon(((847, 449), p, points[i-1]), ((255, 217, 95), (190, 105, 22))[i%2])
    if kind == "spruce_tall":
        lamp(d, 847, 449, 12, (255, 226, 136))
    # Extend colour through the transparent fringe for filtering at distance.
    mask = sheet.getchannel("A")
    back = sheet.convert("RGB").filter(ImageFilter.MaxFilter(5))
    back.paste(sheet, mask=mask)
    back.putalpha(mask)
    back.save(path)


if __name__ == "__main__":
    paint(sys.argv[1], float(sys.argv[2]), sys.argv[3])
