"""Erebor's sleds. All dimensions are W3D model units. The single stag on
the BattleWagon and both of the Demolisher's stags have separate leg chains.
The two named death models have their own hierarchies and breakup clips.
"""
from __future__ import annotations

import math

from mount_art import blend
from mount_deer import Deer


def team(skin, hier, suffix):
    deer = Deer(skin, hier)
    bones = deer.bones
    def joint(part):
        return bones[part + "_R_" + suffix]
    # The second spine suffix is truncated to fit W3D's 15-character names.
    rear, chest = (bones[("BAT_MSPINE" + i + "_R_" + suffix)[:15]] for i in "12")
    neck, head = joint("B_MNECK"), joint("BAT_MHEAD")
    cx, cy, _ = deer.pos(chest)
    def at(x, y, z):
        return cx+x, cy+y, z

    deer.s = 1.18
    deer.body(lambda x, y, z: at(1.08*x-2.6, y, z+.41), rear, rear, chest,
              heavy=True, saddle=False)
    for leg in ("FL", "FR", "BL", "BR"):
        upper, lower, foot = (joint("B_M"+leg+part) for part in ("ULEG", "LLEG", "FOOT"))
        back = leg.startswith("B")
        deer.leg(rear if back else chest, upper, lower, lower, foot, rear=back, heavy=True)
    # A draught neck rises out of the withers. The nose pivots with the
    # head, including the lowered charge and the somersault in DIEA.
    skin.loft([(at(2.8, 0, 13.33), 3.95, 4.39, chest),
               (at(5.5, 0, 14.00), 3.89, 4.55, blend(chest, neck)),
               (at(7.0, 0, 14.86), 3.47, 4.10, neck),
               (at(8.8, 0, 15.73), 2.91, 3.46, blend(neck, head, 70)),
               (at(11.4, 0, 16.76), 2.01, 2.50, blend(neck, head, 32)),
               (at(12.7, 0, 16.93), 1.71, 1.92, head)],
              ["coat", "bib", "tack", "bib", "bib"], (6, 5, 4)[skin.lod], cap=False)
    deer.head(at(12.6, 0, 17.21), head, red=hier.name.startswith("DUBTL"))
    if not deer.low:
        skin.rod([(at(9.35, 0, 12.96), .48, neck), (at(9.35, 0, 11.41), 1.14, neck),
                  (at(9.35, 0, 10.92), .96, neck)], "trim", 3)


def _beam(skin, b, start, end, width, height, tile):
    """Rectangular section, with four edges and square ends."""
    side = (1, 0, 0) if start[0] == end[0] and start[1] != end[1] else (0, 1, 0)
    skin.loft([(p, width/math.sqrt(2), height/math.sqrt(2), b) for p in (start, end)],
              tile, 4, side=side, phase=math.pi/4)


def _runners(skin, bone, x0, x1, gauge, sill, *, hull_detail):
    for sign in (-1, 1):
        y = sign*gauge
        # Rolled tips and a chamfered heel. The steel skid follows the
        # carved wood, with a much shorter top return on the remote LOD.
        path = [(x0-2., 2.), (x0, .88), (x1-4., .88), (x1, 1.85),
                (x1+2.14, 4.14), (x1+2.55, 6.2), (x1+1.3, 7.54)]
        if skin.lod == 2:
            path = [path[i] for i in (0, 1, 2, 3, 5)]
        skin.loft([((x, y, z), 1.53, 1.17, bone) for x, z in path],
                  ["trim"] + ["wood"]*(len(path)-3) + ["trim"], 4, phase=math.pi/4)
        if not skin.lod and hull_detail:
            skin.rod([((x, y, z-.71), .31, bone) for x, z in path[:-1]], "steel")
            skin.rod([((x, y+sign*1.02, z), .23, bone) for x, z in path], "trim", 3)
        for x, dx in ((x0+3.8, 2.25), (x1-5., -2.25)):
            _beam(skin, bone, (x, y, 1.03), (x+dx, y, sill+.5), 1.86, 2.43, "trim")


def _side(skin, bone, y, x0, x1, z0, z1, sign, tile):
    pts = [(x0, y, z1), (x1, y, z1), (x1, y, z0), (x0, y, z0)]
    skin.panel(pts if sign > 0 else pts[::-1], bone, tile)


def wagon(skin, hier):
    bone = {p.name: p.index for p in hier.pivots}
    dying = hier.name == "DUBTLWAGON_DIEA"
    hull = bone["DW_P0" if dying else "WAGONBODY"]
    _runners(skin, hull, -19., 2.8, 7.52, 8.64, hull_detail=True)
    # PASS01/PASS02 are at z=11.9. The driver's feet are at z=19.6 in
    # IDLA, far above his rest pose. Leave the rear clear for the hearth.
    _beam(skin, hull, (-20., 0, 9.90), (1.62, 0, 9.90), 17.9, 3.92, "wood")
    _beam(skin, hull, (-20., 0, 11.43), (2., 0, 11.43), 18.7, .88, "wood")
    _beam(skin, hull, (-6.48, 0, 15.46), (1.76, 0, 15.46), 16.8, 7.44, "wood")
    _beam(skin, hull, (-6.8, 0, 19.17), (1.98, 0, 19.17), 17.54, .88, "wood")
    _beam(skin, hull, (-20., 0, 13.86), (-18.74, 0, 13.86), 18.5, 4.82, "wood")
    _beam(skin, hull, (-20.28, 0, 16.21), (-18.62, 0, 16.21), 19., .8, "trim")
    for sign in (-1, 1):
        # The two bolsters frame a pierced diamond truss. Both are bound
        # to the same chassis as the runner, never to a turning wheel.
        if skin.lod < 2:
            gy = 7.51*sign
            _beam(skin, hull, (-13.38, gy, 8.64), (-8.94, gy, 2.05), 1.26, 1.25, "wood")
            _beam(skin, hull, (-8.94, gy, 2.05), (-4.8, gy, 8.64), 1.26, 1.25, "wood")
            skin.rod([((-8.94, gy, 7.89), 2.15, hull),
                      ((-8.94, 8.78*sign, 7.89), 1.04, hull)], "trim", 4, side=(1, 0, 0))
        y = 8.8 * sign
        _beam(skin, hull, (-19.8, y, 13.26), (-5.4, y, 13.26), 1.14, 3.4, "wood")
        _beam(skin, hull, (-20., y, 14.95), (-5.6, y, 14.95), 1.38, .65, "trim")
        _beam(skin, hull, (-5.94, y, 14.38), (1.72, y, 19.38), 1.22, 2.12, "trim")
        _side(skin, hull, sign*9.39, -19.47, -6.29, 11.68, 14.68, sign, "tack")
        _side(skin, hull, sign*8.42, -6.32, 1.53, 11.85, 18.98, sign, "cloth")
        if not skin.lod:
            # Short horn-shaped prows frame the driver's bench.
            skin.rod([((-6.03, y, 18.6), .9, hull), ((.3, y, 20.73), .86, hull),
                      ((2.78, y, 22.96), .68, hull), ((2.43, y, 24.52), 0, hull)],
                     ["wood", "trim", "trim"], 4)
            for x in (-18., -12.85, -7.7):
                skin.rod([((x, sign*9.28, 13.19), .95, hull),
                          ((x, sign*9.98, 13.19), .62, hull)], "trim", 4, side=(1, 0, 0))
        # The draught poles pivot between the body and the breast collar.
        chest = bone["BAT_MSPINE2_R_1"]
        skin.rod([((.3, y*.80, 10.61), .78, hull),
                  ((8.4, sign*5.54, 12.21), .56, blend(hull, chest)),
                  ((20., sign*4.03, 13.02), .5, chest)], ["wood", "trim"])
        skin.rod([((20., sign*4.03, 13.02), .62, chest),
                  ((21.2, sign*2.64, 14.02), .61, chest)], "trim")
        # Use the animated rein splines. The death skin already has BOX02
        # (its named, flying reins), with different pivots.
        if not dying:
            chain = ("08", "07", "06", "05") if sign < 0 else ("09", "10", "11", "12")
            nodes = [bone["DUMMY"+k] for k in chain]
            skin.rod([(skin.bind[j][1], .19, j) for j in nodes] +
                     [((22.58, sign*3.28, 15.29), .22, bone["B_MNECK_R_1"])], "saddle", 3)


def ram(skin, hier):
    bones = {p.name: p.index for p in hier.pivots}
    hull = bones["EUDWARFRAM_NEW"]
    _runners(skin, hull, -16.2, 16.3, 7.5, 4.1, hull_detail=False)
    _beam(skin, hull, (-15.7, 0, 4.75), (15.7, 0, 4.75), 18.12, 3.71, "wood")
    _beam(skin, hull, (-16., 0, 6.53), (16., 0, 6.53), 18.70, .89, "trim")
    _beam(skin, hull, (-15.54, 0, 6.86), (15.54, 0, 6.86), 17.8, .69, "wood")
    for sign in (-1, 1):
        _side(skin, hull, sign*9.09, -15.64, 15.64, 3.04, 6.03, sign, "tack")
        chest = bones["BAT_MSPINE2_R_" + ("1" if sign < 0 else "0")]
        skin.rod([((0, sign*7.62, 6.78), .67, hull),
                  ((2.79, sign*10.41, 11.87), .61, blend(hull, chest)),
                  ((5.32, sign*14.23, 14.03), .42, chest)], "trim")
