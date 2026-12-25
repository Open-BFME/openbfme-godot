"""Parametric W3D models for the single-joint weapon islands.

The modeller works in a normalised local frame, +Z from butt to tip. Map it
to the measured ends of the piece before putting the new triangles back in
the *same* material pass. A stowed item or a hidden pivot stays stowed/hidden.
Flexible pieces and unfamiliar vertex layouts retain their original topology.
"""
from __future__ import annotations

import math
import struct

from unit_art import (FROST, GOLD, GREEN, HOLLY, ICE, IRON, LIGHT, MIDNIGHT, MINT,
                      RED, RUBY, WINE, Ornament, texcoord)
import w3dlib as w


class Weapon(Ornament):
    def shaft(self, r, z0, z1, sides=6, tile=5, end=None):
        offset = len(self.points)
        for i in range(sides+1):
            a = math.tau*i/sides
            x, y = math.cos(a), math.sin(a)
            for j, z in enumerate([z0, z1]):
                radius = end if j and end is not None else r
                uv = texcoord(tile, .46+.08*(i % 2), j) if isinstance(tile, int) else tile
                self.vertex((x*radius, y*radius, z), (x, y, 0), uv)
            if i:
                k = offset + i*2
                self.faces.extend([(k-2, k, k-1), (k-1, k, k+1)])
        for i in range(1, sides-1):
            k = offset + i*2
            self.faces.extend([(offset, k+2, k), (offset+1, k+1, k+3)])

    def plate(self, polygon, depth, color, edge, center=None):
        # Convex XZ cross-section with a raised centre on each side.
        x0, z0 = center or tuple(sum(v)/len(v) for v in zip(*polygon))
        pairs = list(zip(polygon, polygon[1:]+polygon[:1]))
        if sum(a*d-b*c for (a,b),(c,d) in pairs) < 0:
            pairs = [(b, a) for a,b in reversed(pairs)]
        for side in (1, -1):
            mid = self.vertex((x0, side*depth, z0), (0, side, 0), color)
            for (x,z),(nx,nz) in pairs:
                q = math.hypot(nx-x, nz-z)
                n = ((nz-z)/q*.6, side*.8, (x-nx)/q*.6)
                a = self.vertex((x, 0, z), n, edge)
                b = self.vertex((nx, 0, nz), n, edge)
                # Each triangle samples a single swatch. Interpolating UVs
                # between palette entries introduces unrelated colours.
                rim = []
                core = []
                for px, pz in ((x, z), (nx, nz)):
                    point = (px*.78+x0*.22, side*depth*.22, pz*.78+z0*.22)
                    rim.append(self.vertex(point, n, edge))
                    core.append(self.vertex(point, n, color))
                for face in ((mid, core[1], core[0]), (rim[0], b, a), (rim[0], rim[1], b)):
                    self.faces.append(face if side > 0 else face[::-1])

    def star(self, center, r, colour):
        x, _, z = center
        for i in range(6):
            a = i*math.pi/3
            p = [(x+r*d*math.sin(a+t), z+r*d*math.cos(a+t))
                 for d,t in [(0,0),(.38,-.53),(1,0),(.38,.53)]]
            self.plate(p, r*.19, colour, LIGHT)
        self.jewel(center, (r*.36, r*.24, r*.36), RED)

    def blade(self, guard, width, steel, accent, great=False):
        self.shaft(.012, .022, guard, 6, 10)
        self.jewel((0, 0, .023), (.024, .024, .023), GOLD)
        self.plate([(-width, guard), (-width*.88,.82), (0,1),
                    (width*.88,.82), (width,guard)], width*.42, steel, FROST)
        # A lozenge inlay and tapered quillons. These have thickness even from
        # the side, where a painted stripe disappears at RTS camera distance.
        self.plate([(-width*.67,guard+.02), (0,.86), (width*.67,guard+.02),
                    (0,guard-.01)], width*.62, accent, GOLD, (0,guard+.115))
        for s in (-1, 1):
            self.plate([(0, guard-.02), (s*.102, guard-.032),
                        (s*.132, guard+(.075 if great else .024)),
                        (s*.074,guard+.023), (0,guard+.016)], .016, accent, GOLD)
        self.jewel((0,0,guard), (.041,.033,.044), RED, 8)

    def lantern(self, dark):
        self.shaft(.014, 0, .865, 8, 10)
        self.shaft(.026, .754, .784, 8, GOLD)
        self.shaft(.019, .785, .844, 8, HOLLY, .052)
        self.jewel((0, 0, .877), (.054,.054,.071), RED if dark else ICE, 8)
        for i in range(6):
            a = math.tau*i/6
            self.jewel((.052*math.cos(a), .052*math.sin(a), .868), (.018,.018,.071),
                       IRON if dark else FROST, 4)
        self.star((0,0,.945), .055, GOLD if dark else FROST)

    def double_axe(self):
        self.shaft(.022, .024, .977, 6, 5)
        self.jewel((0,0,.036), (.035,.035,.036), GOLD)
        for s in (-1,1):
            self.plate([(0,.74),(s*.17,.581),(s*.195,.76),(s*.178, .94),
                        (0,.91)], .031, RUBY, FROST)
            self.plate([(0,.78),(s*.131,.678),(s*.147,.797),(s*.105,.914),
                        (0,.887)], .042, RED, GOLD)
        self.jewel((0,0,.811), (.073,.058,.087), GREEN, 6)
        self.jewel((0,0,.96), (.035,.035,.04), GOLD)

    def mace(self, scale):
        self.shaft(.027*scale, .02, .862, 8, 10)
        self.jewel((0,0,.044), (.041*scale,.041*scale,.044), GOLD, 8)
        self.shaft(.045*scale, .588, .68, 8, IRON, .072*scale)
        self.shaft(.073*scale, .68, .86, 8, RUBY)
        for z in (.684,.847):
            self.shaft(.078*scale, z-.017,z+.017,8,GOLD)
        for i in range(8):
            a = math.tau*i/8
            x, y = math.cos(a)*scale, math.sin(a)*scale
            self.jewel((.080*x,.080*y,.783), (.026*scale,.026*scale,.148),
                       FROST if i%2 else GOLD,4)
            self.jewel((.106*x,.106*y,.775), (.021*scale,.021*scale,.03), RED,4)
        self.jewel((0,0,.89), (.070*scale,.070*scale,.11), WINE, 8)

    def hammer(self):
        self.shaft(.021, .008, .929, 6, 5)
        self.jewel((0,0,.031), (.031,.031,.031), GOLD)
        # Wide chisel and pointed pick, with a fir-green saddle and gilt straps.
        self.plate([(-.179,.744),(-.139,.699),(.102,.733),(.18,.821),
                    (.102,.90),(-.139,.938),(-.179,.893)], .071, RUBY, FROST)
        self.plate([(-.13,.725),(.083,.754),(.12,.821),(.083,.883),(-.13,.913)], .083, RED, GOLD)
        self.jewel((0,0,.822), (.065,.087,.092), GREEN)
        self.jewel((0,0,.941), (.04,.04,.059), GOLD)

    def polearm(self, halberd):
        self.shaft(.0068, 0, .935, 5, 7)
        self.shaft(.013, .857, .89, 6, GOLD)
        self.plate([(-.022,.916),(0,1),(.022,.916),(0,.875)], .009, MINT, FROST)
        if halberd:
            self.plate([(0,.873),(.041,.823),(.053,.884),(.039,.949),
                        (0,.913)], .009, RED, GOLD)
        self.jewel((0,0,.892),(.017,.014,.018), RED,4)


def forge(stem, kind, name, points):
    """Return the new model and a human-readable description for the report."""
    model = Weapon()
    # Local length axis, blade breadth axis, and lateral shaft centre at the
    # ends (in X/Y/Z order, ignoring the component along the length).
    long, wide, sign = 2, 0, 1
    base = top = (0,0,0)
    if kind == "sword" and stem.startswith(("guaragorn", "guboromir")):
        model.blade(.265, .033, MINT, HOLLY if stem.startswith("guaragorn") else RUBY)
        label = "Winterleaf" if stem.startswith("guaragorn") else "Steward"
    elif kind in ("sword", "staff") and stem.startswith(("gugandalf", "gugdf")):
        if kind == "sword":
            model.blade(.23, .033, ICE, MIDNIGHT)
            label = "Frost edge"
            base, top = (-.05,-.14,0), (-1.36,-.51,0)
            if stem.startswith("gugdf"):
                base, top = (.60,-.08,0), (-.6,-.4,0)
        else:
            model.lantern(False)
            label = "Ice lantern"
            base, top = (3.38,.08,0),(-1.34,.61,0)
    elif kind == "staff" and stem.startswith("iusaruman"):
        long, wide = 0, 1
        base = top = (0, 0, .54)
        model.lantern(True)
        label = "Ember lantern"
    elif kind == "sword" and stem.startswith(("muwchkng", "kukng")):
        long, wide = 0, 1
        model.blade(.244, .042, IRON, RUBY, True)
        label = "Wraith blade"
    elif kind == "sword" and stem.startswith(("mubalrog", "muballig", "mubalig", "muballit")):
        wide = 1
        model.blade(.20, .060, RED, WINE, True)
        label = "Cinder blade"
    elif kind == "axe" and stem.startswith("rugimli") and name == "AXE":
        long, wide = 0, 2
        base = top = (0,-.15,0)
        model.double_axe()
        label = "Hearth cleaver"
    elif kind == "mace" and stem.startswith("musauron"):
        long, wide = 0, 1
        model.mace(1.0)
        label = "Eight-flanged mace"
    elif kind == "mace" and stem.startswith(("muatktroll", "muatktr2")):
        base, top = ((-.79,-.7,0),(.37,2.4,0)) if stem.startswith("muatktr2") else ((.34,-1.39,0),(.16,1.82,0))
        model.mace(1.48)
        label = "Spiked Yule club"
    elif kind == "hammer" and stem.startswith(("kuhtroll", "kuhtrlbnr", "dugloin")):
        if stem.startswith("dugloin"):
            long, wide = 0, 2
            base = top = (0,-.18,0)
        else:
            wide = 1
            base, top = (-.09,.08,0), (-.09,-2,0)
        model.hammer()
        label = "Forge hammer"
    elif kind in ("pike", "halberd") and stem.startswith(("iupikeman","duphalanx","gutwrgrd")):
        if stem.startswith("duphalanx"):
            long, wide, sign = 1, 2, -1
        if stem.startswith("gutwrgrd"):
            long, wide = 0, 1
        model.polearm(kind == "halberd")
        label = "Holly " + kind
    else:
        return None
    lo, hi = min(p[long] for p in points), max(p[long] for p in points)
    length = hi-lo
    if length < 1 or length < .85*max(max(v)-min(v) for v in zip(*points)):
        return None
    # Right-handed basis for any of the native weapon pivots.
    depth = 3-long-wide
    twist = sign if (wide+1)%3 == depth else -sign
    for i, (x,y,z) in enumerate(model.points):
        p = [0.0]*3
        p[long] = (lo+length*z) if sign > 0 else (hi-length*z)
        p[wide] = base[wide]*(1-z) + top[wide]*z + length*x
        p[depth] = base[depth]*(1-z) + top[depth]*z + length*y*twist
        model.points[i] = tuple(p)
        nx, ny, nz = model.normals[i]
        n = [0.0]*3
        n[wide], n[depth], n[long] = nx, ny*twist, nz*sign
        model.normals[i] = tuple(n)
    return model, label


def substitute(mesh, additions, slots, uv):
    """Replace only selected islands of the classic single-pass mesh."""
    if not additions:
        return
    surface = mesh.find_first(w.W3D_CHUNK_MATERIAL_PASS)
    info = w.parse_mesh_info(mesh)
    shaders = surface.find_first(w.W3D_CHUNK_SHADER_IDS)
    materials = surface.find_first(w.W3D_CHUNK_VERTEX_MATERIAL_IDS)
    if (len(surface.find_all(w.W3D_CHUNK_TEXTURE_STAGE)) != 1 or
            len(mesh.find_all(w.W3D_CHUNK_MATERIAL_PASS)) != 1 or
            not shaders or len(shaders.data) != 4 or not materials or len(materials.data) != 4):
        return
    header = mesh.find_first(w.W3D_CHUNK_MESH_HEADER3)
    tris = mesh.find_first(w.W3D_CHUNK_TRIANGLES)
    dcg = surface.find_first(w.W3D_CHUNK_DCG)
    if dcg and len(dcg.data) != info.num_verts*4:
        return
    removed = set().union(*(item[1] for item in additions))
    remaining = [i for i in range(info.num_tris) if i not in removed]
    faces = bytearray().join(tris.data[i*32:i*32+32] for i in remaining)
    texture = slots[next(iter(removed))]
    slots[:] = [slots[i] for i in remaining]
    count = info.num_verts
    for model, selected, bone, entry, label in additions:
        chunk = w.build_w3d_mesh_chunk("smith", "unit", model.points, model.normals, model.uvs,
                                       model.faces, w.SimpleMaterial())
        for dest, src in ((w.W3D_CHUNK_VERTICES,w.W3D_CHUNK_VERTICES),
                          (w.W3D_CHUNK_VERTEX_NORMALS,w.W3D_CHUNK_VERTEX_NORMALS),
                          (w.W3D_CHUNK_VERTICES_2,w.W3D_CHUNK_VERTICES),
                          (w.W3D_CHUNK_VERTEX_NORMALS_2,w.W3D_CHUNK_VERTEX_NORMALS)):
            target = mesh.find_first(dest)
            if target:
                target.data += chunk.find_first(src).data
        influence = mesh.find_first(w.W3D_CHUNK_VERTEX_INFLUENCES)
        if influence:
            influence.data += struct.pack("<4H", bone, 0, 100, 0)*len(model.points)
        if dcg:
            dcg.data += b"\xff"*4*len(model.points)
        shade = mesh.find_first(w.W3D_CHUNK_VERTEX_SHADE_INDICES)
        if shade:
            shade.data += struct.pack(f"<{len(model.points)}I", *range(count, count+len(model.points)))
        uv.extend(b"".join(struct.pack("<2f", *p) for p in model.uvs))
        extra = chunk.find_first(w.W3D_CHUNK_TRIANGLES).data
        for i, face in enumerate(model.faces):
            faces.extend(struct.pack("<3I", *(v+count for v in face)))
            faces.extend(extra[i*32+12:(i+1)*32])
        slots.extend([texture]*len(model.faces))
        count += len(model.points)
        entry.update(model=label, triangles=len(model.faces), replaced=len(selected))
    tris.data = bytes(faces)
    data = bytearray(header.data)
    struct.pack_into("<II", data, 40, len(slots), count)
    # The retail rigid mesh may have an acceleration tree indexed by the old
    # triangle numbers. It is optional, and invalid after changing the faces.
    mesh.children[:] = [c for c in mesh.children if c.chunk_id != 0x90]
    if not info.is_skin:
        vertices = list(struct.iter_unpack("<3f", mesh.find_first(w.W3D_CHUNK_VERTICES).data))
        mn = tuple(min(x) for x in zip(*vertices))
        mx = tuple(max(x) for x in zip(*vertices))
        midpoint = tuple((a+b)/2 for a,b in zip(mn,mx))
        # The 116-byte W3dMeshHeader3Struct ends with the two corners,
        # sphere centre and radius. The preceding uint32 is FaceChannels.
        struct.pack_into("<10f", data, 76, *mn, *mx, *midpoint,
                         max(math.dist(v, midpoint) for v in vertices))
    header.data = bytes(data)
