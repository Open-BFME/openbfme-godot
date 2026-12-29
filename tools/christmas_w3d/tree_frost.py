"""Seasonal details on the player's real bark, canopy, web and leaf meshes.

No texture aliases: even when the material shares an atlas with a building or
a stump, its colour, UVs, alpha cutouts and normals stay intact. Only the small
patches of rime, lamp strings and glass drops use vertex colour.
"""
from __future__ import annotations

from collections import defaultdict
from itertools import combinations
from math import cos, dist, hypot, sin, tau
from random import Random
import struct

from w3dlib import (
    SimpleMaterial, W3D_CHUNK_MATERIAL_PASS, W3D_CHUNK_STAGE_TEXCOORDS,
    W3D_CHUNK_TEXTURE_STAGE, W3D_CHUNK_TRIANGLES, W3D_CHUNK_VERTICES,
    W3D_CHUNK_SHADERS, W3D_CHUNK_TEXTURE_IDS, W3DChunk, build_w3d_mesh_chunk, parse_mesh_info,
)


def _opacity(index, texture):
    """Read just the cutout at a sample, without decoding or exporting pictures."""
    files = index.by_basename.get(texture + ".dds", [])
    if not files:
        raise RuntimeError(f"Missing tree cutout {texture}.dds")
    data = index.read_path(files[0])
    height, width = struct.unpack_from("<II", data, 12)
    if data[:4] != b"DDS " or data[84:88] not in (b"DXT1", b"DXT5"):
        raise RuntimeError(f"Unsupported tree cutout format for {texture}")
    stride = 16 if data[84:88] == b"DXT5" else 8

    def opaque(u, v):
        x, y = int((u % 1) * width), int((-v % 1) * height)
        block = 128 + (y//4 * ((width+3)//4) + x//4)*stride
        pixel = (y%4)*4 + x%4
        if stride == 8:
            lo, hi, codes = struct.unpack_from("<HHI", data, block)
            return lo > hi or ((codes >> (pixel*2)) & 3) != 3
        a, b = data[block:block+2]
        code = (int.from_bytes(data[block+2:block+8], "little") >> (pixel*3)) & 7
        if code < 2:
            return (a, b)[code] >= 128
        if a <= b and code >= 6:
            return code == 7
        steps = 7 if a > b else 5
        return (steps+1-code)*a + (code-1)*b >= 128*steps
    opaque.resolution = max(width, height)
    return opaque


def _crown(mesh, index, rng, height, vertices, aliases):
    """Sample from above, retaining the highest opaque contact in each column."""
    stage = mesh.find_first(W3D_CHUNK_MATERIAL_PASS).find_first(W3D_CHUNK_TEXTURE_STAGE)
    masks = []
    uv = None
    if stage:  # Some solid FX trunks have no fixed-function UV stage.
        uv = list(struct.iter_unpack("<2f", stage.find_first(W3D_CHUNK_STAGE_TEXCOORDS).data))
        default = parse_mesh_info(mesh).textures[0].lower().split(".")[0]
        masks = [_opacity(index, t) for t in sorted({t or default for t in aliases})]
    faces = []
    weights = []
    for indices in struct.iter_unpack("<3I20x", mesh.find_first(W3D_CHUNK_TRIANGLES).data):
        a, b, c = (vertices[i] for i in indices)
        if max(a[2], b[2], c[2]) < height*.24:
            continue
        projected = abs((b[0]-a[0])*(c[1]-a[1]) - (c[0]-a[0])*(b[1]-a[1]))
        if projected > .0001:
            faces.append(indices)
            weights.append(projected)
    if not faces:
        raise RuntimeError("Tree has no upward surface")
    columns = {}
    cutouts = set()
    step = height*.036
    white = None
    for face in rng.choices(faces, weights, k=2100):
        a, b = rng.random(), rng.random()
        if a+b > 1:
            a, b = 1-a, 1-b
        bary = (a, b, 1-a-b)
        if masks:
            u, v = _uv(uv, face, bary)
            if not any(mask(u, v) for mask in masks):
                cutouts.add(face)
                continue
            # Keep the thread visible on every seasonal reskin of this mesh.
            if not white and all(mask(u+du, v+dv) for mask in masks
                                 for du in (-.004, 0, .004) for dv in (-.004, 0, .004)):
                white = (u, v)
        x, y, z = (sum(vertices[i][j]*w for i, w in zip(face, bary)) for j in range(3))
        cell = (round(x/step), round(y/step))
        if cell not in columns or z > columns[cell][0][2]:
            columns[cell] = (x, y, z), face, bary
    if not columns:
        raise RuntimeError("Tree has no visible crown contacts")
    # A thin crown may be shared by several seasonal alpha cutouts. Keep a
    # hook only where every reskin actually has wood or leaves to carry it.
    hooks = defaultdict(list)
    for p, face, bary in columns.values():
        texel = _uv(uv, face, bary) if uv else None
        # Require a small patch of wood or leaf, not a lone opaque pixel
        # that vanishes as soon as the renderer switches to the next mip.
        if all(mask(texel[0]+du/mask.resolution, texel[1]+dv/mask.resolution)
               for mask in masks for du, dv in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1))):
            hooks[face].append((p, texel))
    snowy = [contact for contact in columns.values() if contact[1] in cutouts]
    return hooks, snowy or list(columns.values()), uv, white, masks


def _uv(uv, face, bary):
    return tuple(sum(uv[i][j]*w for i, w in zip(face, bary)) for j in (0, 1))


def _mix(a, b, t):
    return tuple(x+(y-x)*t for x, y in zip(a, b))


def _supported(a, b, masks):
    # Both ends lie on the same triangle. Its UV map is affine, so sampling
    # along this line also tests the material beneath the whole strand.
    for mask in masks:
        steps = int(dist(a, b)*mask.resolution*2) + 1
        if not all(mask(*_mix(a, b, i/steps)) for i in range(steps+1)):
            return False
    return True


class Details:
    def __init__(self, white):
        self.white = white
        self.uv = []
        self.points = []
        self.colors = []
        self.faces = []

    def frost(self, contact, vertices, uv, rng, size):
        # Keep every sample within the supporting card, including UV seams.
        # Six irregular spokes cost the same as two old triangular patches.
        point, face, bary = contact
        base = len(self.points)
        bright = rng.uniform(.65, 1.)
        self.points.append((*point[:2], point[2]+size*.32))
        self.colors.append((int(112*bright), int(133*bright), int(151*bright), 255))
        self.uv.append(_uv(uv, face, bary) if uv else None)
        for k in range(6):
            i, j = face[k//2], face[(k//2+1)%3]
            t = .5 if k%2 else 0.
            end = _mix(vertices[i], vertices[j], t)
            # Pull back from the three corners so small leaves don't turn
            # into sharp white copies of their underlying triangles.
            limit = .94 if k%2 else .52
            f = min(limit, size*rng.uniform(4., 8.) / max(.001, dist(point, end)))
            x, y, z = _mix(point, end, f)
            self.points.append((x, y, z+size*.085))
            # INVSCALE with zero input returns the original leaf colour. Fade
            # to it before the alpha test clips, rather than drawing a rim.
            self.colors.append((0, 1, 3, 106))
            self.uv.append(_mix(self.uv[base], _mix(uv[i], uv[j], t), f) if uv else None)
            self.faces.append((base, base+k+1, base+(k+1)%6+1))

    def pendant(self, point, radius, color, sides):
        x, y, z = point
        # A warm cap, a saturated equator and a shaded glass base.
        base = len(self.points)
        self.points.extend(((x, y, z+radius*1.25), (x, y, z-radius*1.08)))
        self.colors.extend(((255, 238, 146, 255), (*[c//3 for c in color], 255)))
        self.uv.extend([self.white]*(sides+2))
        for i in range(sides):
            a = i*tau/sides
            self.points.append((x+cos(a)*radius, y+sin(a)*radius, z))
            self.colors.append((*color, 255))
            left, right = base+2+i, base+2+(i+1)%sides
            self.faces.extend(((base, left, right), (base+1, right, left)))

    def ornaments(self, hooks, masks, size):
        # Prefer short runs along a single continuous branch. No chord may
        # cross a gap in the canopy. Spend unused runs on individual baubles.
        available = [p for group in hooks.values() for p, _ in group]
        if not available:
            raise RuntimeError("No ornament hook shared by all tree reskins")
        runs = []
        for group in hooks.values():
            for (a, u), (b, v) in combinations(group, 2):
                span = dist(a, b)
                if 4*size < span < 12*size and abs(a[2]-b[2]) < .55*span:
                    runs.append((span, a, b, u, v))
        used = []
        for _, a, b, u, v in sorted(runs, reverse=True):
            if any(min(dist(p, a), dist(p, b)) < 5*size for p in used) or not _supported(u, v, masks):
                continue
            i = len(self.points)
            for x, y, z in (a, b):
                self.points.extend(((x, y, z), (x, y, z+size*.38)))
            self.colors.extend([(99, 55, 11, 255)]*4)
            self.uv.extend([self.white]*4)
            self.faces.extend(((i, i+1, i+2), (i+1, i+3, i+2)))
            for t in (0., .5, 1.):
                self.pendant(_mix(a, b, t), size*.68, (255, 147, 30), 3)
            used.extend((a, b))
            if len(used) == 6:
                break
        # Up to 120 extra triangles, 20 per strand and 8 per drop.
        for i in range((120-10*len(used))//8):
            # Farthest first spreads the glass around the whole crown.
            point = max(available, key=lambda q: min((dist(p, q) for p in used), default=hypot(*q[:2])))
            if any(dist(point, p) < 3*size for p in used):
                break
            used.append(point)
            x, y, z = point
            colour = ((171, 6, 4), (6, 55, 119), (247, 144, 20))[i%3]
            self.pendant((x, y, z-size*.96), size, colour, 4)

    def mesh(self, container, texture):
        out = build_w3d_mesh_chunk(
            "XM_FROST", container, self.points, [(0., 0., 1.)]*len(self.points), self.uv,
            self.faces, SimpleMaterial(name="FrostGlass", two_sided=True, specular=(0, 0, 0),
                                      texture_name=texture, alpha_test=True),
            vertex_colors=self.colors)
        if texture:
            # No colour sample in stage zero. W3dShaderStruct bytes 9 and 10
            # use WW3D2/shader.h INVSCALE (3) and SCALE (2). Stage one brightens
            # the original leaf colour and multiplies its alpha by the frost fade.
            mat = out.find_first(W3D_CHUNK_MATERIAL_PASS)
            mat.children.insert(-1, W3DChunk(W3D_CHUNK_TEXTURE_STAGE, True, children=[
                W3DChunk(W3D_CHUNK_TEXTURE_IDS, False, struct.pack("<I", 0xffffffff))]))
            shader = out.find_first(W3D_CHUNK_SHADERS)
            shader.data = shader.data[:9]+bytes([3, 2])+shader.data[11:]
        return out


def dress(mesh, container, stem, index, festive, aliases):
    """One extra rigid draw batch per model/texture pair, never per tree."""
    rng = Random(stem)
    vertices = list(struct.iter_unpack("<3f", mesh.find_first(W3D_CHUNK_VERTICES).data))
    bounds = [(min(axis), max(axis)) for axis in zip(*vertices)]
    height = bounds[2][1]
    hooks, snowy, uv, white, masks = _crown(mesh, index, rng, height, vertices, aliases)
    details = Details(white)
    size = min(1.9, height*.015)
    count = min(26, len(snowy), max(8, parse_mesh_info(mesh).num_tris//11))
    for contact in rng.sample(snowy, max(1, count//2)):
        details.frost(contact, vertices, uv, rng, size)
    if festive:
        details.ornaments(hooks, masks, size)
    # Narrow dead trees can be only a few twigs wide. Keep their silhouette
    # inside the existing mesh extents, including at the tips and the root.
    details.points = [tuple(max(lo, min(hi, val)) for val, (lo, hi) in zip(p, bounds))
                      for p in details.points]
    return details.mesh(container, parse_mesh_info(mesh).textures[0] if white else "")
