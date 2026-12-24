#!/usr/bin/env python3
"""W3D binary reader/inspector/patcher + BIG archive reader for OpenBFME Christmas Asset Pack.

Pure Python (stdlib + optional Pillow/numpy) implementation matching
engine/src/Libraries/WWVegas/WW3D2/w3d_file.h and AssetPacks::compareSkeletons.
"""

from __future__ import annotations

import math
import os
import struct
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Sequence, Tuple

# ---------------------------------------------------------------------------
# W3D Chunk IDs (from engine/src/Libraries/WWVegas/WW3D2/w3d_file.h)
# ---------------------------------------------------------------------------
W3D_CHUNK_SUBCHUNK_FLAG = 0x80000000

W3D_CHUNK_MESH = 0x00000000
W3D_CHUNK_VERTICES = 0x00000002
W3D_CHUNK_VERTEX_NORMALS = 0x00000003
W3D_CHUNK_MESH_USER_TEXT = 0x0000000C
W3D_CHUNK_VERTEX_INFLUENCES = 0x0000000E
W3D_CHUNK_MESH_HEADER3 = 0x0000001F
W3D_CHUNK_TRIANGLES = 0x00000020
W3D_CHUNK_VERTEX_SHADE_INDICES = 0x00000022
W3D_CHUNK_MATERIAL_INFO = 0x00000028
W3D_CHUNK_SHADERS = 0x00000029
W3D_CHUNK_VERTEX_MATERIALS = 0x0000002A
W3D_CHUNK_VERTEX_MATERIAL = 0x0000002B
W3D_CHUNK_VERTEX_MATERIAL_NAME = 0x0000002C
W3D_CHUNK_VERTEX_MATERIAL_INFO = 0x0000002D
W3D_CHUNK_TEXTURES = 0x00000030
W3D_CHUNK_TEXTURE = 0x00000031
W3D_CHUNK_TEXTURE_NAME = 0x00000032
W3D_CHUNK_TEXTURE_INFO = 0x00000033
W3D_CHUNK_MATERIAL_PASS = 0x00000038
W3D_CHUNK_VERTEX_MATERIAL_IDS = 0x00000039
W3D_CHUNK_SHADER_IDS = 0x0000003A
W3D_CHUNK_DCG = 0x0000003B
W3D_CHUNK_TEXTURE_STAGE = 0x00000048
W3D_CHUNK_TEXTURE_IDS = 0x00000049
W3D_CHUNK_STAGE_TEXCOORDS = 0x0000004A
W3D_CHUNK_SHADER_MATERIALS = 0x00000050
W3D_CHUNK_SHADER_MATERIAL = 0x00000051
W3D_CHUNK_SHADER_MATERIAL_HEADER = 0x00000052
W3D_CHUNK_SHADER_MATERIAL_PROPERTY = 0x00000053
W3D_CHUNK_TANGENTS = 0x00000060
W3D_CHUNK_BITANGENTS = 0x00000061

W3D_CHUNK_HIERARCHY = 0x00000100
W3D_CHUNK_HIERARCHY_HEADER = 0x00000101
W3D_CHUNK_PIVOTS = 0x00000102
W3D_CHUNK_PIVOT_FIXUPS = 0x00000103

W3D_CHUNK_ANIMATION = 0x00000200
W3D_CHUNK_COMPRESSED_ANIMATION = 0x00000280

W3D_CHUNK_HLOD = 0x00000700
W3D_CHUNK_HLOD_HEADER = 0x00000701
W3D_CHUNK_HLOD_LOD_ARRAY = 0x00000702
W3D_CHUNK_HLOD_SUB_OBJECT_ARRAY_HEADER = 0x00000703
W3D_CHUNK_HLOD_SUB_OBJECT = 0x00000704
W3D_CHUNK_HLOD_AGGREGATE_ARRAY = 0x00000705
W3D_CHUNK_HLOD_PROXY_ARRAY = 0x00000706

W3D_CHUNK_BOX = 0x00000740
W3D_CHUNK_VERTICES_2 = 0x00000C00
W3D_CHUNK_VERTEX_NORMALS_2 = 0x00000C01

W3D_MESH_FLAG_HIDDEN = 0x00001000
W3D_MESH_FLAG_TWO_SIDED = 0x00002000
W3D_MESH_FLAG_CAST_SHADOW = 0x00008000
W3D_MESH_FLAG_GEOMETRY_TYPE_NORMAL = 0x00000000
W3D_MESH_FLAG_GEOMETRY_TYPE_SKIN = 0x00020000

W3D_VERTEX_CHANNEL_LOCATION = 0x00000001
W3D_VERTEX_CHANNEL_NORMAL = 0x00000002
W3D_VERTEX_CHANNEL_TEXCOORD = 0x00000004
W3D_VERTEX_CHANNEL_COLOR = 0x00000008
W3D_VERTEX_CHANNEL_BONEID = 0x00000010


def _decode_cstr(raw: bytes) -> str:
    nul = raw.find(b"\x00")
    if nul != -1:
        raw = raw[:nul]
    return raw.decode("latin1", errors="replace")


def _encode_fixed(s: str, length: int) -> bytes:
    b = s.encode("latin1", errors="replace")[: length - 1]
    return b + b"\x00" * (length - len(b))


# ---------------------------------------------------------------------------
# BIG4 / BIGF Archive Reader (BFME load order: descending strcmp, RotWK first)
# ---------------------------------------------------------------------------
@dataclass
class BigEntry:
    archive: Path
    offset: int
    size: int
    path: str


class RetailBigIndex:
    """Indexes all .big archives across RotWK and BFME2 in BFME load order."""

    def __init__(self, install_dirs: Sequence[Path]):
        self.entries: Dict[str, BigEntry] = {}
        self.by_basename: Dict[str, List[str]] = {}
        for d in install_dirs:
            if not d.is_dir():
                raise ValueError(f"Missing retail installation at {d}")
            bigs = sorted(
                [p for p in d.rglob("*") if p.is_file() and p.suffix.lower() == ".big"],
                key=lambda p: p.name,
                reverse=True,
            )
            for big in bigs:
                self._index_big(big)

    def _index_big(self, path: Path) -> None:
        size = path.stat().st_size
        with path.open("rb") as f:
            hdr = f.read(16)
            if len(hdr) != 16 or hdr[:4] not in (b"BIGF", b"BIG4"):
                raise ValueError(f"{path}: invalid BIG header")
            # Only the archive length is little-endian.
            count, start = struct.unpack_from(">II", hdr, 8)
            if int.from_bytes(hdr[4:8], "little") != size or not 16 + 10 * count <= start <= size:
                raise ValueError(f"{path}: invalid BIG length or table size")
            toc = f.read(start - 16)
            if len(toc) != start - 16:
                raise ValueError(f"{path}: truncated BIG table")
        pos = 0
        ranges = []
        for i in range(count):
            if pos + 8 > len(toc):
                raise ValueError(f"{path}: truncated BIG entry {i}")
            off, sz = struct.unpack_from(">II", toc, pos)
            pos += 8
            end = toc.find(b"\0", pos)
            if end <= pos:
                raise ValueError(f"{path}: missing name or terminator for BIG entry {i}")
            vpath = toc[pos:end].decode("latin1").replace("/", "\\")
            pos = end + 1
            if off < start or off + sz > size:
                raise ValueError(f"{path}: BIG entry {vpath} outside data section")
            if sz:
                ranges.append((off, off + sz))
            key = vpath.lower()
            if key not in self.entries:
                self.entries[key] = BigEntry(path, off, sz, vpath)
                base = key.rsplit("\\", 1)[-1]
                self.by_basename.setdefault(base, []).append(key)
        # Retail BIG4 tables carry a version tag. BIGF patch tables end at the last name.
        if toc[pos:] not in (b"", b"L219\0\0\0\0", b"L253"):
            raise ValueError(f"{path}: unexpected data after BIG table")
        last = start
        for begin, end in sorted(ranges):
            if begin < last:
                raise ValueError(f"{path}: overlapping BIG entries at {begin}")
            last = end

    def read_path(self, vpath: str) -> Optional[bytes]:
        e = self.entries.get(vpath.lower().replace("/", "\\"))
        if e is None:
            return None
        with e.archive.open("rb") as f:
            f.seek(e.offset)
            data = f.read(e.size)
            if len(data) != e.size:
                raise ValueError(f"{e.archive}: truncated BIG entry {e.path}")
            return data

    def find_w3d(self, model_or_filename: str) -> Optional[Tuple[str, bytes]]:
        name = model_or_filename.lower()
        if not name.endswith(".w3d"):
            name += ".w3d"
        keys = self.by_basename.get(name)
        if not keys:
            return None
        # Prefer art\w3d\ paths
        for k in keys:
            if k.startswith("art\\w3d\\"):
                data = self.read_path(k)
                if data is not None:
                    return k, data
        k = keys[0]
        data = self.read_path(k)
        return (k, data) if data is not None else None

    def all_w3d_paths(self) -> List[str]:
        return sorted(k for k in self.entries if k.startswith("art\\w3d\\") and k.endswith(".w3d"))


# ---------------------------------------------------------------------------
# Generic W3D Chunk Tree
# ---------------------------------------------------------------------------
@dataclass
class W3DChunk:
    chunk_id: int
    is_container: bool
    data: bytes = b""
    children: List["W3DChunk"] = field(default_factory=list)

    def to_bytes(self) -> bytes:
        if self.is_container:
            body = b"".join(c.to_bytes() for c in self.children)
            size_field = len(body) | W3D_CHUNK_SUBCHUNK_FLAG
        else:
            body = self.data
            size_field = len(body)
        return struct.pack("<II", self.chunk_id, size_field) + body

    def find_all(self, chunk_id: int) -> List["W3DChunk"]:
        return [c for c in self.children if c.chunk_id == chunk_id]

    def find_first(self, chunk_id: int) -> Optional["W3DChunk"]:
        for c in self.children:
            if c.chunk_id == chunk_id:
                return c
        return None


def parse_chunks(buf: bytes, start: int = 0, end: Optional[int] = None) -> List[W3DChunk]:
    if end is None:
        end = len(buf)
    out: List[W3DChunk] = []
    pos = start
    while pos + 8 <= end:
        cid, raw_sz = struct.unpack_from("<II", buf, pos)
        pos += 8
        is_cont = bool(raw_sz & W3D_CHUNK_SUBCHUNK_FLAG)
        sz = raw_sz & 0x7FFFFFFF
        if pos + sz > end:
            raise ValueError(f"Chunk 0x{cid:X} size {sz} overruns buffer ({pos + sz} > {end})")
        if is_cont:
            children = parse_chunks(buf, pos, pos + sz)
            out.append(W3DChunk(cid, True, b"", children))
        else:
            out.append(W3DChunk(cid, False, buf[pos : pos + sz], []))
        pos += sz
    return out


def write_chunks(chunks: Sequence[W3DChunk]) -> bytes:
    return b"".join(c.to_bytes() for c in chunks)


# ---------------------------------------------------------------------------
# Math helpers for bind-pose bone transforms (W3D right-handed Z-up)
# ---------------------------------------------------------------------------
def quat_to_mat3(qx: float, qy: float, qz: float, qw: float) -> Tuple[Tuple[float, float, float], ...]:
    xx, yy, zz = qx * qx, qy * qy, qz * qz
    xy, xz, yz = qx * qy, qx * qz, qy * qz
    wx, wy, wz = qw * qx, qw * qy, qw * qz
    return (
        (1.0 - 2.0 * (yy + zz), 2.0 * (xy - wz), 2.0 * (xz + wy)),
        (2.0 * (xy + wz), 1.0 - 2.0 * (xx + zz), 2.0 * (yz - wx)),
        (2.0 * (xz - wy), 2.0 * (yz + wx), 1.0 - 2.0 * (xx + yy)),
    )


def mat3_mul(a, b):
    return tuple(
        tuple(a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] for c in range(3))
        for r in range(3)
    )


def mat3_vec(m, v):
    return (
        m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2],
        m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2],
        m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2],
    )


def mat3_transpose(m):
    return (
        (m[0][0], m[1][0], m[2][0]),
        (m[0][1], m[1][1], m[2][1]),
        (m[0][2], m[1][2], m[2][2]),
    )


# ---------------------------------------------------------------------------
# Parsed Hierarchy, HLOD, and Mesh Metadata
# ---------------------------------------------------------------------------
@dataclass
class W3DPivot:
    index: int
    name: str
    parent_idx: int
    translation: Tuple[float, float, float]
    rotation: Tuple[float, float, float, float]  # x, y, z, w


@dataclass
class W3DHierarchy:
    name: str
    pivots: List[W3DPivot]

    def bind_world_transforms(self) -> List[Tuple[Tuple[Tuple[float, float, float], ...], Tuple[float, float, float]]]:
        """Returns (rot3x3, pos3) in model space for each pivot."""
        res = []
        for p in self.pivots:
            lr = quat_to_mat3(*p.rotation)
            lt = p.translation
            if p.parent_idx == 0xFFFFFFFF or p.parent_idx >= len(res) or p.parent_idx < 0:
                res.append((lr, lt))
            else:
                pr, pt = res[p.parent_idx]
                wr = mat3_mul(pr, lr)
                rt = mat3_vec(pr, lt)
                wt = (pt[0] + rt[0], pt[1] + rt[1], pt[2] + rt[2])
                res.append((wr, wt))
        return res

    def find_bone(self, name: str) -> int:
        low = name.lower()
        for p in self.pivots:
            if p.name.lower() == low:
                return p.index
        return -1


@dataclass
class W3DHLodSubObj:
    bone_index: int
    name: str  # "Container.MeshName"


@dataclass
class W3DHLod:
    name: str
    hierarchy_name: str
    lods: List[List[W3DHLodSubObj]]


@dataclass
class W3DMeshInfo:
    mesh_name: str
    container_name: str
    attributes: int
    num_tris: int
    num_verts: int
    bbox_min: Tuple[float, float, float]
    bbox_max: Tuple[float, float, float]
    is_skin: bool
    is_hidden: bool
    textures: List[str]
    bone_influences_used: List[int]


def parse_hierarchy(chunk: W3DChunk) -> W3DHierarchy:
    hdr = chunk.find_first(W3D_CHUNK_HIERARCHY_HEADER)
    piv = chunk.find_first(W3D_CHUNK_PIVOTS)
    if hdr is None or piv is None:
        raise ValueError("Malformed W3D_CHUNK_HIERARCHY")
    _ver, raw_name, num_pivots = struct.unpack_from("<I16sI", hdr.data, 0)
    hname = _decode_cstr(raw_name)
    pivots: List[W3DPivot] = []
    stride = 60  # 16s + I + 3f + 3f + 4f
    for i in range(num_pivots):
        off = i * stride
        pname_b, parent, tx, ty, tz, _ex, _ey, _ez, qx, qy, qz, qw = struct.unpack_from(
            "<16sI3f3f4f", piv.data, off
        )
        pivots.append(W3DPivot(i, _decode_cstr(pname_b), parent, (tx, ty, tz), (qx, qy, qz, qw)))
    return W3DHierarchy(hname, pivots)


def parse_hlod(chunk: W3DChunk) -> W3DHLod:
    hdr = chunk.find_first(W3D_CHUNK_HLOD_HEADER)
    if hdr is None:
        raise ValueError("Malformed W3D_CHUNK_HLOD")
    _ver, lod_count, raw_name, raw_hname = struct.unpack_from("<II16s16s", hdr.data, 0)
    lods: List[List[W3DHLodSubObj]] = []
    for arr in chunk.find_all(W3D_CHUNK_HLOD_LOD_ARRAY)[:lod_count]:
        subs: List[W3DHLodSubObj] = []
        for so in arr.find_all(W3D_CHUNK_HLOD_SUB_OBJECT):
            bidx, raw_sn = struct.unpack_from("<I32s", so.data, 0)
            subs.append(W3DHLodSubObj(bidx, _decode_cstr(raw_sn)))
        lods.append(subs)
    return W3DHLod(_decode_cstr(raw_name), _decode_cstr(raw_hname), lods)


def parse_mesh_info(chunk: W3DChunk) -> Optional[W3DMeshInfo]:
    hdr = chunk.find_first(W3D_CHUNK_MESH_HEADER3)
    if hdr is None or len(hdr.data) < 116:
        return None
    ver, attrs, mname_b, cname_b, ntris, nverts = struct.unpack_from("<II16s16sII", hdr.data, 0)
    # W3dMeshHeader3Struct: 40 bytes of names, nine uint32 counters (40..75), then Min, Max.
    bmin = struct.unpack_from("<3f", hdr.data, 76)
    bmax = struct.unpack_from("<3f", hdr.data, 88)
    textures: List[str] = []
    tex_container = chunk.find_first(W3D_CHUNK_TEXTURES)
    if tex_container is not None:
        for tc in tex_container.find_all(W3D_CHUNK_TEXTURE):
            tn = tc.find_first(W3D_CHUNK_TEXTURE_NAME)
            if tn is not None:
                textures.append(_decode_cstr(tn.data))
    sm_container = chunk.find_first(W3D_CHUNK_SHADER_MATERIALS)
    if sm_container is not None:
        for sm in sm_container.find_all(W3D_CHUNK_SHADER_MATERIAL):
            for prop in sm.find_all(W3D_CHUNK_SHADER_MATERIAL_PROPERTY):
                if len(prop.data) >= 8:
                    ptype, name_len = struct.unpack_from("<II", prop.data, 0)
                    if ptype == 1 and 8 + name_len + 4 <= len(prop.data):
                        val_len = struct.unpack_from("<I", prop.data, 8 + name_len)[0]
                        tval = _decode_cstr(prop.data[12 + name_len : 12 + name_len + val_len])
                        if tval:
                            textures.append(tval)
    bones_used: List[int] = []
    inf_chunk = chunk.find_first(W3D_CHUNK_VERTEX_INFLUENCES)
    if inf_chunk is not None:
        seen = set()
        for off in range(0, len(inf_chunk.data) - 7, 8):
            b0, b1, w0, w1 = struct.unpack_from("<HHHH", inf_chunk.data, off)
            seen.add(b0)
            if w1 > 0:
                seen.add(b1)
        bones_used = sorted(seen)
    return W3DMeshInfo(
        mesh_name=_decode_cstr(mname_b),
        container_name=_decode_cstr(cname_b),
        attributes=attrs,
        num_tris=ntris,
        num_verts=nverts,
        bbox_min=bmin,
        bbox_max=bmax,
        is_skin=bool((attrs & 0x00FF0000) == W3D_MESH_FLAG_GEOMETRY_TYPE_SKIN),
        is_hidden=bool(attrs & W3D_MESH_FLAG_HIDDEN),
        textures=textures,
        bone_influences_used=bones_used,
    )


def compute_bone_vertex_bounds(
    mesh_chunk: W3DChunk,
    bone_idx: int,
) -> Optional[Tuple[Tuple[float, float, float], Tuple[float, float, float]]]:
    """For a skinned mesh, compute min/max of vertices weighted to bone_idx in bone_idx-local space."""
    vchunk = mesh_chunk.find_first(W3D_CHUNK_VERTICES)
    ichunk = mesh_chunk.find_first(W3D_CHUNK_VERTEX_INFLUENCES)
    if vchunk is None or ichunk is None:
        return None
    n = min(len(vchunk.data) // 12, len(ichunk.data) // 8)
    mn = [1e9, 1e9, 1e9]
    mx = [-1e9, -1e9, -1e9]
    found = False
    for i in range(n):
        b0, _b1, w0, _w1 = struct.unpack_from("<HHHH", ichunk.data, i * 8)
        if b0 == bone_idx and (w0 >= 50 or w0 == 0):
            x, y, z = struct.unpack_from("<3f", vchunk.data, i * 12)
            if x < mn[0]: mn[0] = x
            if y < mn[1]: mn[1] = y
            if z < mn[2]: mn[2] = z
            if x > mx[0]: mx[0] = x
            if y > mx[1]: mx[1] = y
            if z > mx[2]: mx[2] = z
            found = True
    return (tuple(mn), tuple(mx)) if found else None


# ---------------------------------------------------------------------------
# W3D Mesh Builder (creates a valid W3D_CHUNK_MESH accepted by Load_W3D_File)
# ---------------------------------------------------------------------------
@dataclass
class SimpleMaterial:
    name: str = "XmasMat"
    texture_name: str = ""  # e.g. "xmas_hat_troop.png" (must contain a dot!)
    diffuse: Tuple[int, int, int] = (255, 255, 255)
    ambient: Tuple[int, int, int] = (200, 200, 200)
    specular: Tuple[int, int, int] = (40, 40, 40)
    emissive: Tuple[int, int, int] = (0, 0, 0)
    shininess: float = 8.0
    opacity: float = 1.0
    two_sided: bool = False
    alpha_test: bool = False
    alpha_blend: bool = False
    cast_shadow: bool = True


def build_w3d_mesh_chunk(
    mesh_name: str,
    container_name: str,
    vertices: Sequence[Tuple[float, float, float]],
    normals: Sequence[Tuple[float, float, float]],
    uvs: Sequence[Tuple[float, float]],
    triangles: Sequence[Tuple[int, int, int]],
    material: SimpleMaterial,
    bone_influences: Optional[Sequence[Tuple[int, int, int, int]]] = None,
    vertex_colors: Optional[Sequence[Tuple[int, int, int, int]]] = None,
) -> W3DChunk:
    """Build a standard W3D_CHUNK_MESH (version 4.2) compatible with OpenBFME's meshmdlio.cpp."""
    nverts = len(vertices)
    ntris = len(triangles)
    if nverts == 0 or ntris == 0:
        raise ValueError(f"Empty mesh {container_name}.{mesh_name}")

    xs = [v[0] for v in vertices]
    ys = [v[1] for v in vertices]
    zs = [v[2] for v in vertices]
    bmin = (min(xs), min(ys), min(zs))
    bmax = (max(xs), max(ys), max(zs))
    cx = 0.5 * (bmin[0] + bmax[0])
    cy = 0.5 * (bmin[1] + bmax[1])
    cz = 0.5 * (bmin[2] + bmax[2])
    rad = max(math.sqrt((v[0] - cx) ** 2 + (v[1] - cy) ** 2 + (v[2] - cz) ** 2) for v in vertices)

    attrs = W3D_MESH_FLAG_GEOMETRY_TYPE_SKIN if bone_influences is not None else W3D_MESH_FLAG_GEOMETRY_TYPE_NORMAL
    if material.cast_shadow:
        attrs |= W3D_MESH_FLAG_CAST_SHADOW
    if material.two_sided:
        attrs |= W3D_MESH_FLAG_TWO_SIDED

    vchannels = W3D_VERTEX_CHANNEL_LOCATION | W3D_VERTEX_CHANNEL_NORMAL
    if bone_influences is not None:
        vchannels |= W3D_VERTEX_CHANNEL_BONEID
    if vertex_colors is not None:
        vchannels |= W3D_VERTEX_CHANNEL_COLOR

    # W3dMeshHeader3Struct (116 bytes)
    hdr_bytes = struct.pack(
        "<II16s16sIIIIiIIII3f3f3ff",
        0x00040002,  # Version 4.2
        attrs,
        _encode_fixed(mesh_name, 16),
        _encode_fixed(container_name, 16),
        ntris,
        nverts,
        1,  # NumMaterials
        0,  # NumDamageStages
        0,  # SortLevel
        0,  # PrelitVersion
        0,  # FutureCounts[0]
        vchannels,
        1,  # FaceChannels (W3D_FACE_CHANNEL_FACE)
        bmin[0], bmin[1], bmin[2],
        bmax[0], bmax[1], bmax[2],
        cx, cy, cz,
        rad,
    )

    verts_bytes = b"".join(struct.pack("<3f", *v) for v in vertices)
    norms_bytes = b"".join(struct.pack("<3f", *n) for n in normals)

    # Triangles: W3dTriStruct (32 bytes each: 3*u32 + u32 attr + 3*f normal + f dist)
    tri_parts = []
    for i0, i1, i2 in triangles:
        p0, p1, p2 = vertices[i0], vertices[i1], vertices[i2]
        ux, uy, uz = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
        vx, vy, vz = p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]
        nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
        nl = math.sqrt(nx * nx + ny * ny + nz * nz)
        if nl > 1e-8:
            nx, ny, nz = nx / nl, ny / nl, nz / nl
        else:
            nx, ny, nz = 0.0, 0.0, 1.0
        dist = nx * p0[0] + ny * p0[1] + nz * p0[2]
        tri_parts.append(struct.pack("<IIII3ff", i0, i1, i2, 0, nx, ny, nz, dist))
    tris_bytes = b"".join(tri_parts)

    shade_bytes = struct.pack(f"<{nverts}I", *range(nverts))

    has_tex = bool(material.texture_name)
    mat_info_bytes = struct.pack("<IIII", 1, 1, 1, 1 if has_tex else 0)

    # W3dVertexMaterialStruct (32 bytes)
    vmat_info = struct.pack(
        "<I4B4B4B4Bfff",
        0,  # Attributes
        material.ambient[0], material.ambient[1], material.ambient[2], 0,
        material.diffuse[0], material.diffuse[1], material.diffuse[2], 0,
        material.specular[0], material.specular[1], material.specular[2], 0,
        material.emissive[0], material.emissive[1], material.emissive[2], 0,
        material.shininess,
        material.opacity,
        0.0,
    )
    vmat_chunk = W3DChunk(
        W3D_CHUNK_VERTEX_MATERIALS,
        True,
        children=[
            W3DChunk(
                W3D_CHUNK_VERTEX_MATERIAL,
                True,
                children=[
                    W3DChunk(W3D_CHUNK_VERTEX_MATERIAL_NAME, False, material.name.encode("latin1") + b"\x00"),
                    W3DChunk(W3D_CHUNK_VERTEX_MATERIAL_INFO, False, vmat_info),
                ],
            )
        ],
    )

    # W3dShaderStruct (16 bytes)
    # DepthCompare=3(LEQUAL), DepthMask=1, ColorMask=0, DestBlend, FogFunc=0, PriGradient=1(MODULATE),
    # SecGradient=0, SrcBlend, Texturing, DetailColor=0, DetailAlpha=0, ShaderPreset=0, AlphaTest, ...
    src_blend = 2 if material.alpha_blend else 1  # SRC_ALPHA vs ONE
    dst_blend = 5 if material.alpha_blend else 0  # ONE_MINUS_SRC_ALPHA vs ZERO
    depth_mask = 0 if material.alpha_blend else 1
    shader_bytes = struct.pack(
        "<16B",
        3,  # DepthCompare (LEQUAL)
        depth_mask,
        0,  # ColorMask
        dst_blend,
        0,  # FogFunc
        1,  # PriGradient (MODULATE)
        0,  # SecGradient
        src_blend,
        1 if has_tex else 0,  # Texturing
        0, 0, 0,
        1 if material.alpha_test else 0,  # AlphaTest
        0, 0, 0,
    )

    children: List[W3DChunk] = [
        W3DChunk(W3D_CHUNK_MESH_HEADER3, False, hdr_bytes),
        W3DChunk(W3D_CHUNK_VERTICES, False, verts_bytes),
        W3DChunk(W3D_CHUNK_VERTEX_NORMALS, False, norms_bytes),
        W3DChunk(W3D_CHUNK_TRIANGLES, False, tris_bytes),
        W3DChunk(W3D_CHUNK_VERTEX_SHADE_INDICES, False, shade_bytes),
    ]
    if bone_influences is not None:
        inf_bytes = b"".join(struct.pack("<HHHH", b0, b1, w0, w1) for b0, b1, w0, w1 in bone_influences)
        children.append(W3DChunk(W3D_CHUNK_VERTEX_INFLUENCES, False, inf_bytes))

    children.extend([
        W3DChunk(W3D_CHUNK_MATERIAL_INFO, False, mat_info_bytes),
        vmat_chunk,
        W3DChunk(W3D_CHUNK_SHADERS, False, shader_bytes),
    ])

    if has_tex:
        tex_info = struct.pack("<HHIf", 0, 0, 1, 0.0)
        children.append(
            W3DChunk(
                W3D_CHUNK_TEXTURES,
                True,
                children=[
                    W3DChunk(
                        W3D_CHUNK_TEXTURE,
                        True,
                        children=[
                            W3DChunk(W3D_CHUNK_TEXTURE_NAME, False, material.texture_name.encode("latin1") + b"\x00"),
                            W3DChunk(W3D_CHUNK_TEXTURE_INFO, False, tex_info),
                        ],
                    )
                ],
            )
        )

    pass_children: List[W3DChunk] = [
        W3DChunk(W3D_CHUNK_VERTEX_MATERIAL_IDS, False, struct.pack("<I", 0)),
        W3DChunk(W3D_CHUNK_SHADER_IDS, False, struct.pack("<I", 0)),
    ]
    if vertex_colors is not None:
        dcg_bytes = b"".join(struct.pack("<4B", r, g, b, a) for r, g, b, a in vertex_colors)
        pass_children.append(W3DChunk(W3D_CHUNK_DCG, False, dcg_bytes))
    if has_tex:
        uv_bytes = b"".join(struct.pack("<2f", u, v) for u, v in uvs)
        pass_children.append(
            W3DChunk(
                W3D_CHUNK_TEXTURE_STAGE,
                True,
                children=[
                    W3DChunk(W3D_CHUNK_TEXTURE_IDS, False, struct.pack("<I", 0)),
                    W3DChunk(W3D_CHUNK_STAGE_TEXCOORDS, False, uv_bytes),
                ],
            )
        )
    children.append(W3DChunk(W3D_CHUNK_MATERIAL_PASS, True, children=pass_children))

    return W3DChunk(W3D_CHUNK_MESH, True, children=children)


# ---------------------------------------------------------------------------
# W3D Patcher: add/replace sub-objects in a retail W3D while preserving
# skeleton, HLOD header, animations, boxes, and emitters byte-for-byte.
# ---------------------------------------------------------------------------
def patch_w3d_file(
    orig_bytes: bytes,
    add_subobjects: Sequence[Tuple[W3DChunk, int]] = (),
    replace_subobjects: Optional[Dict[str, Sequence[Tuple[W3DChunk, Optional[int]]]]] = None,
    hide_subobjects: Optional[Iterable[str]] = None,
) -> bytes:
    """Patch a W3D file while strictly preserving AssetPacks::compareSkeletons invariants.

    - add_subobjects: list of (W3D_CHUNK_MESH, bone_index) added to every LOD of the primary HLOD.
    - replace_subobjects: map of lower(mesh_name) -> replacement [(W3D_CHUNK_MESH, optional_bone_idx)].
      The original W3D_CHUNK_MESH is removed and replaced in the HLOD at the same bone_index (or override).
    - hide_subobjects: iterable of lower(mesh_name) whose W3D_MESH_FLAG_HIDDEN bit is set.
    """
    chunks = parse_chunks(orig_bytes)
    rep_map = {k.lower(): list(v) for k, v in (replace_subobjects or {}).items()}
    hide_set = {k.lower() for k in (hide_subobjects or ())}

    new_top: List[W3DChunk] = []
    hlod_found = False

    # Collect replacement mesh chunks to insert before HLOD
    extra_meshes: List[W3DChunk] = [m for m, _b in add_subobjects]
    for repls in rep_map.values():
        for m, _b in repls:
            extra_meshes.append(m)

    for c in chunks:
        if c.chunk_id == W3D_CHUNK_MESH:
            info = parse_mesh_info(c)
            if info is not None:
                ml = info.mesh_name.lower()
                if ml in rep_map:
                    # Drop original mesh; replacement meshes will be emitted
                    continue
                if ml in hide_set:
                    hdr = c.find_first(W3D_CHUNK_MESH_HEADER3)
                    if hdr is not None and len(hdr.data) >= 8:
                        ver, attrs = struct.unpack_from("<II", hdr.data, 0)
                        attrs |= W3D_MESH_FLAG_HIDDEN
                        hdr.data = struct.pack("<II", ver, attrs) + hdr.data[8:]
            new_top.append(c)
        elif c.chunk_id == W3D_CHUNK_HLOD:
            if not hlod_found:
                # Emit all added/replacement meshes right before the HLOD
                new_top.extend(extra_meshes)
                hlod_found = True
            _patch_hlod_chunk(c, add_subobjects, rep_map)
            new_top.append(c)
        else:
            new_top.append(c)

    if not hlod_found and extra_meshes:
        # Standalone mesh file without HLOD (e.g. map tree): wrap replacement sub-meshes in a
        # 1-bone ROOTTRANSFORM hierarchy + HLOD named after the original mesh so WW3DAssetManager
        # resolves the original model name to all multi-material sub-meshes!
        if rep_map:
            orig_name = ""
            for c in chunks:
                if c.chunk_id == W3D_CHUNK_MESH:
                    info = parse_mesh_info(c)
                    if info is not None:
                        orig_name = info.mesh_name
                        break
            if orig_name:
                h_name = (orig_name[:12] + "_SKL")[:15]
                hier_chunk = _build_root_hierarchy_chunk(h_name)
                hlod_chunk = _build_simple_hlod_chunk(orig_name, h_name, extra_meshes)
                non_mesh = [c for c in new_top if c.chunk_id != W3D_CHUNK_MESH]
                new_top = [hier_chunk] + extra_meshes + [hlod_chunk] + non_mesh
            else:
                new_top = extra_meshes + [c for c in new_top if c.chunk_id != W3D_CHUNK_MESH]
        else:
            new_top.extend(extra_meshes)

    return write_chunks(new_top)


def _build_root_hierarchy_chunk(hname: str) -> W3DChunk:
    hdr = struct.pack("<I16sI3f", 0x00040001, _encode_fixed(hname, 16), 1, 0.0, 0.0, 0.0)
    piv = struct.pack("<16sI3f3f4f", _encode_fixed("ROOTTRANSFORM", 16), 0xFFFFFFFF, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
    return W3DChunk(
        W3D_CHUNK_HIERARCHY,
        True,
        children=[
            W3DChunk(W3D_CHUNK_HIERARCHY_HEADER, False, hdr),
            W3DChunk(W3D_CHUNK_PIVOTS, False, piv),
        ],
    )


def _build_simple_hlod_chunk(name: str, hname: str, meshes: Sequence[W3DChunk]) -> W3DChunk:
    hdr = struct.pack("<II16s16s", 0x00010000, 1, _encode_fixed(name, 16), _encode_fixed(hname, 16))
    arr_hdr = W3DChunk(W3D_CHUNK_HLOD_SUB_OBJECT_ARRAY_HEADER, False, struct.pack("<If", len(meshes), 0.0))
    subs = [
        W3DChunk(W3D_CHUNK_HLOD_SUB_OBJECT, False, struct.pack("<I32s", 0, _encode_fixed(_mesh_full_name(m), 32)))
        for m in meshes
    ]
    return W3DChunk(
        W3D_CHUNK_HLOD,
        True,
        children=[
            W3DChunk(W3D_CHUNK_HLOD_HEADER, False, hdr),
            W3DChunk(W3D_CHUNK_HLOD_LOD_ARRAY, True, children=[arr_hdr] + subs),
        ],
    )


def _mesh_full_name(mesh_chunk: W3DChunk) -> str:
    info = parse_mesh_info(mesh_chunk)
    assert info is not None
    if info.container_name:
        return f"{info.container_name}.{info.mesh_name}"
    return info.mesh_name


def _patch_hlod_chunk(
    hlod_chunk: W3DChunk,
    add_subobjects: Sequence[Tuple[W3DChunk, int]],
    rep_map: Dict[str, List[Tuple[W3DChunk, Optional[int]]]],
) -> None:
    for arr in hlod_chunk.find_all(W3D_CHUNK_HLOD_LOD_ARRAY):
        arr_hdr = arr.find_first(W3D_CHUNK_HLOD_SUB_OBJECT_ARRAY_HEADER)
        if arr_hdr is None or len(arr_hdr.data) < 8:
            continue
        _count, max_screen = struct.unpack_from("<If", arr_hdr.data, 0)
        new_subs: List[W3DChunk] = []
        for so in arr.find_all(W3D_CHUNK_HLOD_SUB_OBJECT):
            bidx, raw_sn = struct.unpack_from("<I32s", so.data, 0)
            full_name = _decode_cstr(raw_sn)
            short_name = full_name.split(".", 1)[-1].lower()
            if short_name in rep_map:
                for rm, override_bone in rep_map[short_name]:
                    rb = bidx if override_bone is None else override_bone
                    new_subs.append(
                        W3DChunk(
                            W3D_CHUNK_HLOD_SUB_OBJECT,
                            False,
                            struct.pack("<I32s", rb, _encode_fixed(_mesh_full_name(rm), 32)),
                        )
                    )
            else:
                new_subs.append(so)

        for am, ab in add_subobjects:
            new_subs.append(
                W3DChunk(
                    W3D_CHUNK_HLOD_SUB_OBJECT,
                    False,
                    struct.pack("<I32s", ab, _encode_fixed(_mesh_full_name(am), 32)),
                )
            )

        arr_hdr.data = struct.pack("<If", len(new_subs), max_screen)
        arr.children = [arr_hdr] + new_subs
