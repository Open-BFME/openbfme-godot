"""Flexible holiday tack for unridden wargs and arachnids.

Preserve the spider/scorpion feet, mouth, tail and attack poses. Wrap the
abdomen as a parcel and bind the ribbon to the two bending back segments.
"""
from mount_art import blend


def _bell(skin, centre, r, bone):
    x, y, z = centre
    skin.rod([((x, y, z+r), .34*r, bone), ((x, y, z-.3*r), r, bone),
              ((x, y, z-r), .72*r, bone)], "trim", 5)


def _circlet(skin, head, x, z, width):
    skin.loft([((x-1.65, .12, z), width, 2.88, head),
               ((x, .12, z), width+.26, 2.78, head),
               ((x+.22, .12, z), width+.19, 2.72, head)],
              ["tack", "trim"], (8, 6, 5)[skin.lod], axis=(1, 0, 0), cap=False)
    if skin.lod < 2:
        for side in (-1, 1):
            _bell(skin, (x-.61, side*width, z-.54), .82, head)


def warg(skin, b):
    back, neck = b["BAT_SPINE1W"], b["BAT_SPINE2W"]
    skin.loft([((5.1, 0, 12.94), 4.22, 6.28, back),
               ((5.46, 0, 13.01), 4.28, 6.29, blend(back, neck, 78)),
               ((7.73, 0, 13.65), 4.02, 5.64, blend(back, neck, 25)),
               ((8.17, 0, 13.76), 3.98, 5.51, neck)], ["trim", "tack", "trim"], 10, cap=False)
    for sign in (-1, 1):
        _bell(skin, (6.85, sign*3.93, 12.26), 1.09, blend(back, neck))
        skin.rod([((6.53, sign*2.92, 16.96), .8, blend(back, neck)),
                  ((6.14, sign*4.24, 19.14), 0, blend(back, neck))], "trim")
    _bell(skin, (7.4, 0, 8.22), 1.34, neck)


def spider(skin, b):
    front, back = b["B_BACK01"], b["B_BACK02"]
    hip = blend(back, front, 55)
    skin.loft([((-11.4, .18, 8.54), 1.66, 2.87, back),
               ((-9.22, .18, 8.63), 4.56, 5.76, back),
               ((-7.07, .18, 8.76), 5.64, 6.37, hip),
               ((-5.20, .18, 8.71), 6.13, 6.74, blend(front, back, 78)),
               ((-2.48, .18, 8.58), 6.31, 6.51, front),
               ((-.32, .18, 8.49), 5.77, 5.92, front)],
              ["red", "cloth", "trim", "cloth", "tack"], (10, 8, 6)[skin.lod],
              axis=(1, 0, 0), cap=False)
    # A deep-red bow on the wrapped back, well behind the weapon pivot.
    if skin.lod < 2:
        for sign in (-1, 1):
            skin.loft([((-6.7, 0, 15.32), .48, .70, hip),
                       ((-7.14, sign*2.42, 16.14), 1.29, 1.26, hip),
                       ((-7.46, sign*3.61, 15.90), 1.11, .61, hip)],
                      ["red", "tack"], 4, side=(1, 0, 0))
        _bell(skin, (-6.72, 0, 15.8), 1.18, hip)
    _circlet(skin, b["B_HEAD"], 9.14, 5.86, 2.81)


def scorpion(skin, b):
    # A segmented candy-cane tail. Avoid the stinger tip, which snaps
    # forwards and doubles back over the rider during attacks.
    for i in range(2, 7):
        a, c = (b["B_S_TAIL%02d" % j] for j in (i, i+1))
        start, end = skin.bind[a][1], skin.bind[c][1]
        r = 2.24 if i < 4 else 1.78
        mid = tuple((x+y)/2 for x,y in zip(start, end))
        skin.rod([(start, r, a), (mid, r+.14, a), (end, r-.07, c)],
                 ["snow", "red"], (7, 5, 4)[skin.lod])
    _circlet(skin, b["B_S_HEAD"], 10.06, 6.21, 3.54)
