"""Named architectural details whose placement cannot be inferred from slope."""
from __future__ import annotations

from math import cos, dist, sin, tau
import re
import struct

from building_art import BANNER, GARLAND, ORNAMENT, uv
from building_surface import UP, add, cross, dot, facade, mix, mul, sub, unit
from w3dlib import (
    W3D_CHUNK_TRIANGLES, W3D_CHUNK_VERTICES, mat3_vec, parse_mesh_info,
)

# (Y, Z, expected X, outer diameter) on the actual arch, door panel or beam.
# The models face +X. X is only a guard against hitting another facade through
# a hole, e.g. when the portal is gone in a battered skin. Cast for the true
# position and normal, and recheck the supporting bone on either side.
PORTALS = {
    "gbbarracks": [(-9, 45, -4, 7)],
    "gbstable": [(0, 41, -16, 10)],
    "gbbtltwrs": [(0, 28, 24, 7)],
    "gbworkshop": [(0, 33, -21, 6)],
    "dbmine": [(-4, 34, 32, 8)],
    "dbbunker": [(0, 25, 13, 7)],
    "nbelvnbarx": [(7, 39, 30, 9)],
    "nboutpost": [(38, 12, 30, 7)],
    "nbwarglair": [(-12, 26, 32, 6.5)],
    "nbspiderl": [(-8, 27, 5, 7)],
    "wbcave": [(-2, 33, 52, 8)],
    "mbhrdplc": [(0, 31, 27, 9)],
    "mbtavern": [(7, 28, 42, 9)],
    "rgenerica": [(-18, 11, 19, 7), (18, 11, 19, 7)],
    "rgenericb": [(-9, 10, 4, 7), (27, 10, 4, 7)],
}


def portal(trim, faces, family):
    for y, z, x, width in PORTALS.get(family, ()):
        contact = facade(faces, (x+6, y, z), (-1, 0, 0), 12)
        if not contact:
            continue
        p, f = contact
        if f.normal[0] < .57 or abs(f.normal[2]) > .5:
            continue
        u = unit(cross(UP, f.normal))
        v = cross(f.normal, u)
        for direction in (u, v, mul(u, -1), mul(v, -1)):
            anchor = add(p, mul(direction, width*.28))
            test = facade(faces, add(anchor, mul(f.normal, 1.3)), mul(f.normal, -1), 2.6)
            if not test or test[1].bone != f.bone:
                break
        else:
            trim.wreath(f.bone, p, f.normal, width)


def _wrap(trim, faces, center, reach, count, width, *, skip_gate=False):
    """Drape braided cord along a measured ring of teeth or iron spires."""
    contacts = []
    for i in range(count):
        a = (i+.5)*tau/count
        radial = (cos(a), sin(a), 0.)
        start = add(center, mul(radial, reach))
        contact = facade(faces, start, mul(radial, -1), reach-1)
        if skip_gate and radial[0] > .83:
            contact = None
        contacts.append(contact)
    for i, hit in enumerate(contacts):
        prev = contacts[i-1]
        if not hit or not prev or hit[1].bone != prev[1].bone:
            continue
        a, b = prev[0], hit[0]
        bone = hit[1].bone
        span = dist(a, b)
        if span < 3 or span > 24:
            continue
        mid = mix(a, b, .5)
        outward = unit(sub(mid, center))
        # A chord through the masonry would bury the middle lights.
        probe = facade(faces, add(center, mul(outward, reach)), mul(outward, -1), reach-1)
        if not probe or probe[1].bone != bone or dist(probe[0], mid) > 4:
            continue
        chain = (add(a, mul(outward, .55)), add(add(probe[0], mul(outward, 1.)), (0, 0, -.105*span)),
                 add(b, mul(outward, .55)))
        for j in (0, 1):
            corners = ((j, 0), (j+1, 0), (j+1, 1), (j, 1))
            trim.art.poly(bone, [add(chain[k], (0, 0, (v-.64)*width)) for k, v in corners],
                          [uv(GARLAND, (i%2+k*.5)*.5, v) for k, v in corners], outward)
        if not trim.lod:
            for p in chain[:2]:
                trim.light(bone, add(p, mul(outward, .2)), outward, .6)
            if i % 2 == 0:
                pos = add(chain[1], (0, 0, -.83*width))
                trim.card(bone, pos, width*.9, width*1.5, outward, BANNER if skip_gate else ORNAMENT)
        trim.counts["wrap"] += 1


def metalwork(trim, faces, family):
    if trim.lod == 2:
        return
    if family in ("mbfortress", "wbfortress"):
        # Iron crowns and the collars under the crooked caps respectively.
        r, z = (42.5, 124) if family == "mbfortress" else (44, 68)
        if not trim.lod:
            for x in (-r, r):
                for y in (-r, r):
                    _wrap(trim, faces, (x, y, z), 18, 8, 4.3)
        for i in range(4):
            normal = (cos(i*tau/4), sin(i*tau/4), 0.)
            side = cross(UP, normal)
            for j in (-2, -1, 0, 1):
                if i == 0 and j in (-1, 0):
                    continue
                posts = []
                for k in (j, j+1):
                    start = add(mul(normal, 65), add(mul(side, k*14), (0, 0, 49)))
                    posts.append(facade(faces, start, mul(normal, -1), 25))
                if all(posts) and posts[0][1].bone == posts[1][1].bone:
                    a, b = posts[0][0], posts[1][0]
                    if dist(a, b) <= 15.5:
                        trim.garland(posts[0][1].bone, a, b, normal, .92, j in (-1, 1))
    elif family == "ibfortress":
        _wrap(trim, faces, (0, 0, 48), 82, 32, 5., skip_gate=True)
    elif family == "mbsentry":
        _wrap(trim, faces, (0, 0, 107), 15, 8, 4.4)
    elif family == "wbtower":
        _wrap(trim, faces, (0, 0, 91), 24, 10, 5.)
    elif family == "ebmaltree":
        _wrap(trim, faces, (-5, 0, 20), 14, 8, 3.6)
        _wrap(trim, faces, (-6, 0, 32), 14, 8, 3.6)


def details(trim, faces, base):
    family = re.sub(r"_(?:skn|askn|a|d[12])$", "", base)
    portal(trim, faces, family)
    if not base.endswith("_d2"):
        metalwork(trim, faces, family)


def candles(trim, faces, meshes, hlod, transforms):
    """Find real sill edges from the night overlay. Require a permanent wall
    just behind the glass, so the tiny candles belong to the wall while the
    original N_WINDOW pass remains independently switchable.
    """
    if not hlod or trim.lod or not faces:
        return
    parts = {s.name.lower().split(".")[-1]: s.bone_index for s in hlod.lods[-1]}
    found = []
    for mesh in meshes:
        info = parse_mesh_info(mesh)
        part = info.mesh_name.lower()
        if ("window" not in part or part not in parts or info.is_skin or not info.textures
                or "night" not in info.textures[0].lower()):
            continue
        rot, pos = transforms[parts[part]]
        points = [add(mat3_vec(rot, p), pos) for p in struct.iter_unpack("<3f", mesh.find_first(W3D_CHUNK_VERTICES).data)]
        for ids in struct.iter_unpack("<3I20x", mesh.find_first(W3D_CHUNK_TRIANGLES).data):
            pa, pb, pc = (points[i] for i in ids)
            normal = unit(cross(sub(pb, pa), sub(pc, pa)))
            a, b, c = sorted((pa, pb, pc), key=lambda p: p[2])
            if (not 1.25 < dist(a, b) < 9 or b[2]-a[2] > .18 or c[2]-a[2] < 3
                    or abs(normal[2]) > .28 or a[2] < 5):
                continue
            sill = add(mix(a, b, .5), (0, 0, .54))
            if any(dist(sill, p) < 2 for p in found):
                continue
            hit = facade(faces, add(sill, mul(normal, .5)), mul(normal, -1), 2.)
            if not hit or dot(hit[1].normal, normal) < .83:
                continue
            bone = hit[1].bone
            p = add(sill, mul(normal, .16))
            u = mul(unit(cross(normal, UP)), .24)
            trim.solid(bone, (sub(sub(p, u), mul(UP, .55)), add(sub(p, u), mul(UP, .55)),
                              add(add(p, u), mul(UP, .55)), sub(add(p, u), mul(UP, .55))), 3)
            trim.light(bone, add(p, mul(UP, 1.)), normal, .35, 1.7)
            trim.counts["candles"] += 1
            found.append(sill)
            if len(found) == 22:
                return
