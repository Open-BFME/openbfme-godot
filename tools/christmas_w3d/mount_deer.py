"""Reindeer anatomy, rigged to the named rest-pose joints of retail mounts."""
from __future__ import annotations

from mount_art import add, blend, mul


class Deer:
    def __init__(self, skin, hierarchy, hero=False):
        self.skin = skin
        self.bones = {p.name: p.index for p in hierarchy.pivots}
        self.hero = hero
        self.rig = hierarchy.name
        self.high = skin.lod == 0
        self.low = skin.lod == 2
        self.s = 1.

    def pos(self, bone):
        return self.skin.bind[bone][1]

    def head(self, centre, bone, *, low_neck=False, red=False):
        """Short rounded muzzle, white blaze, pricked ears and a swept rack.
        Keep the rear tines out in front of the rider on a forward lean."""
        skin = self.skin
        s = self.s * (1.10 if low_neck else 1.)
        def at(x, y, z):
            return add(centre, mul((x, y, z), s))

        stations = [(-2.1, -.25, 1.05, 1.22), (-.7, 0, 1.70, 2.05),
                    (1.0, -.22, 1.61, 1.79), (2.55, -1.17, 1.08, 1.09),
                    (3.68, -1.75, 1.19, 1.12), (4.53, -1.98, .71, .71)]
        tiles = ["coat", "face", "face", "face", "red" if red else "nose"]
        if not self.high or not self.hero:
            del stations[3], tiles[3]
        skin.loft([(at(x, 0, z), w*s, h*s, bone) for x, z, w, h in stations],
                  tiles, (6 if self.hero else 5, 5, 4)[skin.lod], axis=(1, 0, -.33), cap="end")
        # Rake, height, brow offset and span. Bowstrings, forward shields,
        # hammer swings and the rearing Witch-king all need different space.
        rake, rise, offset, span = {
            "GUCAVALRY_SKL": (.46, .78, 0., 1.),
            "RUROHRM_SKL": (.56, .82, .55, 1.),
            "RUEWNHRHRS_SKL": (.40, 1., 0., 1.),
            "RURHRMARCH_SKL": (.59, .60, .28, 1.14),
            "RUHHS_THEO_SKL": (.20, 1., 0., 1.),
            "RURRMBNR_SKL": (.50, .86, 0., 1.12),
            "GUGDFHRS_SKL": (.12, 1., 0., 1.12),
            "CHHW_MW_M_SKL": (.40, 1., 0., 1.),
            "CHHW_SM_M_SKL": (.40, 1., 0., 1.),
            "MUBLKRIDER_SKL": (.72, .86, 0., 1.),
            "KUKNGMOUNT_SKL": (.41, .64, 0., 1.),
            "KUTHRLMNT_SKL": (.38, .83, .90, 1.12),
            "KUORCRIDER_SKL": (.60, 1., 0., 1.),
            "IUWARGRIDR_SKL": (.25, .94, 0., 1.),
            "IUWARGBNR_SKL": (.25, .94, 0., 1.),
            "IUSHRKMNT_SKL": (.20, .86, 0., 1.),
            "MUGOTHWARG_SKL": (.40, .86, 0., 1.),
            "EUDWARFRAM_SKL": (.45, 1., 0., 1.),
            "EUDWARFRAM_DTHA": (.45, 1., 0., 1.),
        }.get(self.rig, (0., 1., 0., 1.))
        base = (-.28, .57, .62, .46)
        if self.rig == "RUROHRM_SKL" and skin.livery == "spirit":
            # Spectral lances sweep directly along the animal's centreline.
            rake, rise, offset, span = .72, .48, .90, 1.20
            if self.high:
                base = (-.28, .89, 1.02, .28)
        if self.rig == "RUEWNHRHRS_SKL" and skin.livery == "rohan":
            rake, rise = .74, .77
        if self.rig == "RUHHS_THEO_SKL" and skin.livery == "gondor":
            rake, rise = .34, .72
        if self.rig == "RUHHS_THEO_SKL" and skin.livery == "rivendell":
            rake, rise = .60, .86
        for sign in (-1, 1):
            def pt(x, y, z):
                return at(x, y * sign, z)

            # The eye is slightly proud of the cheek and angled forwards.
            eye = [pt(.12, 1.32 if self.hero else 1.56, .76), pt(1.48, 1.40, .56),
                   pt(1.19, 1.45, -.30), pt(.28, 1.51, -.23)]
            skin.panel(eye if sign > 0 else eye[::-1], bone, "eye")
            ear = [(pt(-.95, .67, .52), .46*s, .32*s, bone),
                   (pt(-1.32, 1.92, 1.44), .63*s, .40*s, bone),
                   (pt(-2.37, 3.09, 2.53), 0, 0, bone)]
            skin.loft(ear if self.high else ear[::2], ["coat", "bib"] if self.high else "bib",
                      3, side=(1, 0, 0), cap=False)
            def rack(x, y, z):
                dz = max(0., z - 1.3)
                return pt(x + offset + dz*rake, y*span, z + dz*(rise-1))

            def branch(nodes):
                skin.rod([(rack(x, y, z), r*s, bone) for x, y, z, r in nodes],
                         "horn", 3, side=(1, 0, 0), cap=False)

            tip = 8.55 if self.hero else 7.50
            brow = (.08, 1.6, 2.84, .38)
            palm = (-1.36, 3.21, 4.77, .37)
            crown = (-1.83, 3.73, 6.26, .26)
            end = (.11, 3.71, tip+.36, 0)
            branch([base, brow, palm, crown, end] if self.high else [base, palm, end])
            if self.high:
                branch([brow, (2.61, 1.60, 4.61, 0)])
            branch([palm, (-3.23, 3.41, 6.16, 0)])
            if self.high:
                branch([crown, (-2.72, 4.69, tip+.64, 0)])
                branch([palm, (.41, 3.34, 6.46, 0)])
                if self.hero:
                    branch([brow, (1.12, 2.67, 4.52, 0)])
                    skin.rod([(rack(.02, 1.49, 2.49), .47*s, bone),
                              (rack(.08, 1.57, 2.81), .46*s, bone)], "trim")

    def leg(self, top, upper, knee, hock, foot, *, rear=False, heavy=False, ground=0.):
        """Long metapodials, flexed hocks and low, splayed hooves. Blend each
        joint, keeping the sole entirely in the foot's frame."""
        s = self.s
        a, b, c, d = map(self.pos, (upper, knee, hock, foot))
        thick = s * (1.18 if heavy else 1.)
        x, y, z = d
        if self.rig == "KUTHRLMNT_SKL":
            ground -= .22
        if self.rig == "KUKNGMOUNT_SKL":
            ground += .32
        drop = z - ground
        socket = (a[0], a[1]*.56, a[2]+2.23*s) if heavy and abs(a[1]) < 5 else add(a, (0, 0, 1.72*s))
        if self.rig == "KUKNGMOUNT_SKL" and rear:
            socket = (a[0]-1.54, a[1]*.78, a[2]-.59)
        joints = [
            (socket, 1.67, 2.43 if rear else 1.87, blend(top, upper, 84)),
            (add(a, (0, 0, -.72*s)), 1.46, 2.27 if rear else 1.64, upper),
            (b, .89, 1.41 if rear else 1.07, blend(upper, knee, 32)),
            (c, .74, 1.02, blend(knee, hock, 71)),
            ((x, y, ground + max(drop, 1.42*s)), .51, .59, blend(hock, foot, 70)),
            ((x+.27*s, y, ground + 1.04*s), .77, .93, foot),
            ((x+.55*s, y, ground), .89, 1.20, foot),
        ]
        tiles = ["coat", "coat", "leg", "leg", "snow", "hoof"]
        if hock == knee:
            del joints[3], tiles[3]
        if not self.high or not rear or hock == knee:
            del joints[1], tiles[1]
        if self.low:
            del joints[-3], tiles[-2]
        sides = 4 if self.high and (self.hero or (heavy and hock != knee)) else 3
        self.skin.loft([(p, w*thick, h*thick, wt) for p, w, h, wt in joints],
                       tiles, sides,
                       phase=.26, flat_sole=True, cap="end")

    def body(self, at, rear, spine, chest, *, heavy=False, saddle=True):
        """Taper through the stirrups, with a fuller brisket and haunches.
        The blanket is part of the skin so it follows the back exactly."""
        s = self.s
        stations = [
            (-9.38, 13.63, 1.15, 1.65, rear),
            (-7.00, 13.78, 2.83, 3.31, rear),
            (-4.58, 13.54, 2.68, 3.29, blend(rear, spine)),
            (-1.22, 13.31, 2.19, 3.04, spine),
            (2.39, 13.33, 2.28, 3.48, blend(spine, chest, 40)),
            (5.9, 13.34, 3.09, 4.16, chest),
            (9.14, 13.62, .86, 1.83, chest),
        ]
        if self.low:
            del stations[3]
        rings = []
        for x, z, w, d, wt in stations:
            if saddle and x == -4.58:
                w *= .92  # Back edge of the cloak, behind the rider's knee.
            if saddle and -2 < x < 3:
                # Space for the knees on the stirrup side of the blanket.
                w *= .76 if heavy else .79
                if self.rig in ("KUKNGMOUNT_SKL", "KUTHRLMNT_SKL", "MUBLKRIDER_SKL", "RUROHRM_SKL"):
                    w *= .83
            rings.append((at(x, 0, z), w*s*(1.21 if heavy else 1), d*s*(1.13 if heavy else 1), wt))
        tiles = ["coat"]*(len(rings)-1)
        if saddle:
            tiles[2:4] = ["cloth", "girth"]
        sides = (6 if self.hero or heavy else 5, 5, 4)[self.skin.lod]
        self.skin.loft(rings, tiles, sides, axis=(1, 0, 0))
        tail = [(at(-8.76, 0, 14.58), .82*s, .84*s, rear),
                (at(-10.14, 0, 14.53), .89*s, .95*s, rear),
                (at(-11.18, 0, 13.54), 0, 0, rear)]
        self.skin.loft(tail if self.high else tail[::2], "snow", 3, cap=False)
        if saddle and self.high and (self.hero or heavy):
            self.skin.loft([(at(-3.1, 0, 16.42), 1.88*s, .88*s, spine),
                            (at(-.2, 0, 16.12), 1.86*s, .74*s, spine),
                            (at(2.1, 0, 16.31), 1.63*s, .98*s, blend(spine, chest))],
                           "saddle", 4, axis=(1, 0, 0), cap=False)

    def horse(self):
        b = self.bones
        s = self.s = self.pos(b["BAT_HHEAD"])[0] / 13.33
        def at(x, y, z):
            return x*s, y*s, z*s
        pelvis, rear, chest = (b[k] for k in ("BAT_HSPINE1", "BAT_HTAIL1", "BAT_HSPINE2"))
        neck, poll, head = (b[k] for k in ("B_HNECK1", "BAT_HNECK2", "BAT_HHEAD"))
        self.body(at, rear, pelvis, chest, saddle="BAT_HEAD" in b or "BIP01 HEAD" in b)
        for side in "RL":
            front = "HF" + side
            back = "HB" + side
            self.leg(b["B_HCLAV"+side], b["BAT_"+front+"ULEG"], b["B_"+front+"LLEG"],
                     b["B_"+front+"LLEG"], b["B_"+front+"FOOT"])
            self.leg(b["B_HHIP"+side], b["BAT_"+back+"HAUNCH"], b["B_"+back+"ULEG"],
                     b["B_"+back+"LLEG"], b["B_"+back+"FOOT"], rear=True)
        self.skin.loft([
            (at(5.40, 0, 13.52), 2.56*s, 3.14*s, chest),
            (at(7.93, 0, 16.87), 2.63*s, 3.71*s, blend(chest, neck, 30)),
            (at(9.03, 0, 18.30), 2.56*s, 3.13*s, blend(neck, poll, 75)),
            (at(9.83, 0, 19.27), 2.29*s, 2.77*s, blend(neck, poll, 30)),
            (at(11.70, 0, 20.63), 1.52*s, 1.71*s, blend(poll, head, 75)),
            (at(13.06, 0, 21.25), 1.12*s, 1.31*s, head)],
            ["bib", "bib", "tack", "bib", "coat"], (5, 4, 4)[self.skin.lod], cap=False)
        if self.high:
            for y in (-1.12, 0, 1.12):
                tuft = [(at(9.12, y, 15.78), .91*s, 1.26*s, blend(chest, neck)),
                        (at(9.02, y, 13.81), .91*s, 1.04*s, blend(chest, neck, 65)),
                        (at(9.42, y, 10.47+abs(y)), 0, 0, chest)]
                self.skin.loft(tuft if self.hero else tuft[::2], "bib", 3, cap=False)
            self.skin.rod([(at(10.43, 0, 17.01), .37*s, blend(neck, poll, 65)),
                           (at(11.41, 0, 15.52), .83*s, blend(neck, poll, 65)),
                           (at(11.36, 0, 15.14), .53*s, blend(neck, poll, 65))], "trim", 3)
        self.head(self.pos(head), head, red=self.skin.livery == "forest")

    def warg(self):
        """The Uruk leans over a wide, low shoulder. Leave room for both
        forearms and shape the dewlap to travel with the attacking jaw."""
        b = self.bones
        rear, spine, shoulder, neck, head = (b[k] for k in (
            "BAT_REAR1W", "BAT_PELVISW", "BAT_SPINE1W", "BAT_SPINE2W", "BAT_HEADW"))
        s = self.s = self.pos(head)[0] / 11.
        def at(x, y, z):
            return x*s, y*s, z*s

        self.body(lambda x,y,z: at(x*1.13-1.26, y, z-.45+.17*min(x, 0)),
                  rear, spine, shoulder, heavy=True)
        for side in "RL":
            self.leg(b["B_CLAV"+side+"W"], b["BAT_UARM"+side+"W"], b["BAT_FARM"+side+"W"],
                     b["BAT_FARM"+side+"W"], b["B_FFOOT"+side+"W"], heavy=True)
            self.leg(b["B_HIP"+side+"W"], b["BAT_THIGH"+side+"W"], b["BAT_CALF"+side+"W"],
                     b["BAT_HAUNCH"+side+"W"], b["B_RFOOT"+side+"W"], rear=True, heavy=True)
        self._ruff(at(5, 0, 13.28), at(12.84, 0, 14.19), shoulder, neck, head, b["B_JAWW"])

    def _ruff(self, start, end, spine, neck, head, jaw=None):
        s = self.s
        def along(t, z=0, y=0):
            return add(add(mul(start, 1-t), mul(end, t)), (0, y*s, z*s))
        self.skin.loft([
            (start, 3.62*s, 4.32*s, spine),
            (along(.23, .43), 3.35*s, 4.51*s, blend(spine, neck)),
            (along(.48, .57), 2.99*s, 3.66*s, neck),
            (along(.63, .63), 2.68*s, 3.28*s, blend(neck, head, 74)),
            (along(.88, .22), 1.81*s, 2.06*s, head),
            (end, 1.4*s, 1.66*s, head)],
            ["coat", "bib", "tack", "bib", "coat"], (7, 5, 4)[self.skin.lod], cap=False)
        if not self.low:
            for sign in (-1, 1):
                for t in ((.18, .41) if self.high else (.38,)):
                    self.skin.loft([(along(t, 1, 2.45*sign), .88*s, 1.43*s, blend(spine, neck)),
                                    (along(t, -.92, 3.07*sign), .87*s, 1.38*s, neck),
                                    (along(t-.23, -4.81, 2.61*sign), 0, 0, blend(spine, neck))],
                                   "bib", 3, cap=False)
            self.skin.rod([(along(.63, -1.0), 1.1*s, head),
                           (along(.72, -2.43), 1.41*s, blend(head, jaw or neck)),
                           (along(.62, -4.87), 0, jaw or neck)], "bib", 5)
        self.head(end, head, low_neck=True)

    def angmar(self, wolf):
        """The two Angmar rigs use biped hands as their front feet."""
        prefix = "BIP01 " if wolf else "HORSE "
        def joint(name):
            return self.bones[prefix + name]
        head = joint("HEAD")
        rear = joint("PELVIS")
        spine = joint("SPINE1" if wolf else "SPINE")
        chest = joint("SPINE2" if wolf else "SPINE")
        s = self.s = .93 if wolf else 1.1
        def at(x, y, z):
            return (x*s - 1.55, y*s, z*s-.57) if wolf else (x*s+1.54, y*s, z*s+.42)
        self.body(at, rear, spine, chest, heavy=True)
        for side in ("R ", "L "):
            self.leg(joint(side+"CLAVICL"), joint(side+"UPPERAR"), joint(side+"FOREARM"),
                     joint(side+"FOREARM"), joint(side+"HAND"), heavy=True)
            self.leg(rear, joint(side+"THIGH"), joint(side+"CALF"), joint(side+"HORSELI"),
                     joint(side+"FOOT"), rear=True, heavy=True, ground=-.45 if wolf else 0.)
        if wolf:
            self._ruff(at(5.12, 0, 13.34), add(self.pos(head), (2.78, 0, 1.84)),
                       chest, joint("NECK"), head)
        else:
            neck, poll = joint("NECK1"), joint("NECK2")
            self.skin.loft([(at(4.6, 0, 13.5), 3.58, 4.88, chest),
                            (at(7.1, 0, 16.3), 3.34, 4.24, blend(chest, neck, 40)),
                            (at(9.4, 0, 18.2), 2.93, 3.69, neck),
                            (at(10.6, 0, 19.1), 2.69, 3.16, blend(neck, poll)),
                            (at(12.8, 0, 20.5), 1.98, 2.07, poll),
                            (self.pos(head), 1.46, 1.7, head)],
                           ["coat", "bib", "tack", "bib", "coat"], 7, cap=False)
            self.head(self.pos(head), head)
