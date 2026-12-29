#!/usr/bin/env python3
# OpenBFME. GPL-3.0.
"""Draws matches that were played with film=N (MatchFilm.h): maps at even moments, and the two armies' and bases' worth over time.

    film.py results.jsonl --id 12.0 --out film.png [--panels 12] [--from MINUTE --to MINUTE]

The player that is measured (--me, default v2) is blue, the other one red. Squares are buildings (the fortress is the big one, farms are hollow), dots are units: filled melee, white
ranged, a cross for siege, a yellow rim for heroes. A dot's area is its worth. A building with a black rim keeps its owner in the game: when the last one falls, he has lost.
"""

import argparse
import json
import math
import pathlib

from PIL import Image, ImageDraw

COLOURS = ((40, 90, 220), (215, 45, 35))
PANEL, GAP, CHART = 460, 8, 200


def standing(film, frame):
    return [b for b in film["buildings"] if b[7] <= frame and (b[8] < 0 or b[8] >= frame)]


def draw_panel(d, left, top, film, shot, me, scale):
    frame, units, *_ = shot
    height = film["map"][1]
    at = lambda x, y: (left + x * scale, top + (height - y) * scale)
    d.rectangle((left, top, left + film["map"][0] * scale, top + height * scale), fill=(244, 243, 236), outline=(120, 120, 120))
    for _, side, kind, _, x, y, *_, counts in standing(film, frame):
        colour, (px, py) = COLOURS[side != me], at(x, y)
        r = {"fortress": 9, "factory": 5, "farm": 4, "tower": 3, "wall": 1, "other": 2}[kind]
        d.rectangle((px - r, py - r, px + r, py + r), fill=None if kind == "farm" else colour, outline=(0, 0, 0) if counts else colour)
    for _, side, kind, x, y, worth, *_ in units:
        colour, (px, py) = COLOURS[side != me], at(x, y)
        r = max(2.0, math.sqrt(worth) / 5.5)
        box = (px - r, py - r, px + r, py + r)
        if kind == "worker":
            d.point((px, py), fill=colour)
        elif kind == "ranged":
            d.ellipse(box, fill=(255, 255, 255), outline=colour, width=2)
        elif kind == "siege":
            d.line((px - r, py - r, px + r, py + r), fill=colour, width=3)
            d.line((px - r, py + r, px + r, py - r), fill=colour, width=3)
        else:
            d.ellipse(box, fill=colour, outline=(255, 200, 0) if kind == "hero" else (255, 255, 255))
    d.text((left + 4, top + 3), f"{frame / 300:.1f} min", fill=(0, 0, 0))


def curves(film, me):
    """per shot: frame, army worth of me and of the foe, number of buildings that keep each in the game"""
    out = []
    for frame, units, *_ in film["shots"]:
        army = [sum(u[5] for u in units if u[1] == s and u[2] != "worker") for s in (me, 1 - me)]
        houses = [sum(1 for b in standing(film, frame) if b[1] == s and b[10]) for s in (me, 1 - me)]
        out.append((frame, *army, *houses))
    return out


def draw_chart(d, left, top, width, rows, columns, title):
    most = max(1, max(max(r[c] for c in columns) for r in rows))
    span = max(1, rows[-1][0] - rows[0][0])
    d.rectangle((left, top, left + width, top + CHART), outline=(120, 120, 120))
    d.text((left + 4, top + 3), f"{title}, up to {most}", fill=(0, 0, 0))
    for c, colour in zip(columns, COLOURS):
        d.line([(left + (r[0] - rows[0][0]) * width / span, top + CHART - r[c] * (CHART - 20) / most) for r in rows], fill=colour, width=2)


def draw(result, me, panels, start, end):
    film = result["film"]
    shots = [s for s in film["shots"] if start * 300 <= s[0] <= end * 300]
    chosen = [shots[round(i * (len(shots) - 1) / max(1, panels - 1))] for i in range(min(panels, len(shots)))]
    columns = 4
    scale = PANEL / max(film["map"])
    high = int(film["map"][1] * scale) + GAP
    rows = math.ceil(len(chosen) / columns)
    image = Image.new("RGB", (columns * (PANEL + GAP) + GAP, 30 + rows * high + 2 * GAP + CHART), (255, 255, 255))
    d = ImageDraw.Draw(image)
    names = [f"{c} {f.removeprefix('Faction')}" for c, f in zip(result["controllers"], result["factions"])]
    end_text = "still open" if result["winner"] < 0 else f"{names[result['winner']]} won"
    d.text((GAP, 8), f"{result['id']}  {result['map'].split('/')[-1]}  blue {names[me]}  red {names[1 - me]}  {end_text} after {result['frames'] / 300:.1f} min", fill=(0, 0, 0))
    for i, shot in enumerate(chosen):
        draw_panel(d, GAP + i % columns * (PANEL + GAP), 30 + i // columns * high, film, shot, me, scale)
    top, width = 30 + rows * high + GAP, (image.width - 3 * GAP) // 2
    table = curves(film, me)
    draw_chart(d, GAP, top, width, table, (1, 2), "army worth")
    draw_chart(d, 2 * GAP + width, top, width, table, (3, 4), "buildings that count")
    return image


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("results", type=pathlib.Path)
    ap.add_argument("--id", required=True)
    ap.add_argument("--out", type=pathlib.Path, required=True)
    ap.add_argument("--me", default="v2")
    ap.add_argument("--panels", type=int, default=12)
    ap.add_argument("--from", dest="start", type=float, default=0)
    ap.add_argument("--to", dest="end", type=float, default=1e9)
    args = ap.parse_args()
    for line in args.results.open():
        result = json.loads(line)
        if result["id"] == args.id:
            draw(result, result["controllers"].index(args.me), args.panels, args.start, args.end).save(args.out)
            return
    ap.error(f"no match {args.id} in {args.results}")


if __name__ == "__main__":
    main()
