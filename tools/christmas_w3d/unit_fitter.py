#!/usr/bin/env python3
"""Per-unit geometric custom fitting for W3D hats, mount gear, weapons, and shields.

Instead of generic bounding-box scaling, this module inspects each retail unit's
actual 3D vertex distribution in bind pose:
  * Hats: cranial-slice cross-section analysis (70th-88th percentile Z band)
    so tall helmet spikes/crests (Sauron, Witch-king, Tower Guard) and hanging
    beards/snouts (Dwarves, Trolls) do not distort hat size or seating height,
    with anisotropic X/Y cuff fit and exact inverse bone rotation R_bone^T.
  * Principal directions for equipment inlays are computed here and used in
    unit_gear.py on the selected faces, including skinned and flexing pieces.
"""

from __future__ import annotations

import math
import struct
from dataclasses import dataclass
from typing import List, Optional, Sequence, Tuple

from w3dlib import (
    W3D_CHUNK_MESH,
    W3D_CHUNK_VERTICES,
    W3D_CHUNK_VERTICES_2,
    W3D_CHUNK_VERTEX_INFLUENCES,
    W3DChunk,
    mat3_transpose,
    mat3_vec,
    parse_mesh_info,
)

Vec3 = Tuple[float, float, float]
Mat3 = Tuple[Tuple[float, float, float], Tuple[float, float, float], Tuple[float, float, float]]


# ---------------------------------------------------------------------------
# Lightweight 3x3 symmetric eigensolver (Jacobi) for exact PCA axes
# ---------------------------------------------------------------------------
def _jacobi_eigen_sym3(a: List[List[float]]) -> Tuple[List[float], List[Vec3]]:
    """Return eigenvalues and orthonormal eigenvectors (sorted descending by eigenvalue)."""
    m = [[float(a[r][c]) for c in range(3)] for r in range(3)]
    v = [[1.0 if r == c else 0.0 for c in range(3)] for r in range(3)]
    for _ in range(24):
        # Find largest off-diagonal
        p, q, mx = 0, 1, abs(m[0][1])
        if abs(m[0][2]) > mx:
            p, q, mx = 0, 2, abs(m[0][2])
        if abs(m[1][2]) > mx:
            p, q, mx = 1, 2, abs(m[1][2])
        if mx < 1e-10:
            break
        diff = m[q][q] - m[p][p]
        if abs(m[p][q]) < abs(diff) * 1e-15:
            t = m[p][q] / diff
        else:
            phi = diff / (2.0 * m[p][q])
            t = 1.0 / (abs(phi) + math.sqrt(phi * phi + 1.0))
            if phi < 0.0:
                t = -t
        c = 1.0 / math.sqrt(1.0 + t * t)
        s = t * c
        tau = s / (1.0 + c)
        h = t * m[p][q]
        m[p][p] -= h
        m[q][q] += h
        m[p][q] = m[q][p] = 0.0
        for r in range(3):
            if r != p and r != q:
                g = m[r][p]
                k = m[r][q]
                m[r][p] = m[p][r] = g - s * (k + g * tau)
                m[r][q] = m[q][r] = k + s * (g - k * tau)
        for r in range(3):
            g = v[r][p]
            k = v[r][q]
            v[r][p] = g - s * (k + g * tau)
            v[r][q] = k + s * (g - k * tau)
    pairs = [
        (m[i][i], (v[0][i], v[1][i], v[2][i]))
        for i in range(3)
    ]
    pairs.sort(key=lambda x: x[0], reverse=True)
    return [p[0] for p in pairs], [p[1] for p in pairs]


def _vdot(a: Vec3, b: Vec3) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _vsub(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _percentile(vals: Sequence[float], q: float) -> float:
    if not vals:
        return 0.0
    s = sorted(vals)
    idx = max(0, min(len(s) - 1, int(round(q * (len(s) - 1)))))
    return s[idx]


# ---------------------------------------------------------------------------
# Extract actual bone vertices in bone-local space
# ---------------------------------------------------------------------------
def dominant_vertices(mesh, rigid_bone=0):
    """Yield (bone, position in that bone's space) for each vertex.

    Both influences have their own local coordinates. In particular a (0, 100)
    vertex is entirely on joint 1, even if joint 0 also has a valid index.
    """
    first = mesh.find_first(W3D_CHUNK_VERTICES)
    second = mesh.find_first(W3D_CHUNK_VERTICES_2)
    influence = mesh.find_first(W3D_CHUNK_VERTEX_INFLUENCES)
    if not first:
        return
    for i, point in enumerate(struct.iter_unpack("<3f", first.data)):
        bone = rigid_bone
        if influence:
            bone, other, w0, w1 = struct.unpack_from("<4H", influence.data, i*8)
            if w1 > w0:
                bone = other
                if second:
                    point = struct.unpack_from("<3f", second.data, i*12)
        yield bone, point


def extract_bone_local_vertices(
    chunks: Sequence[W3DChunk],
    hlod_subs: Sequence[Tuple[int, str]],
    bone_idx: int,
    exclude_tokens: Sequence[str] = (),
    include_only_tokens: Sequence[str] = (),
    include_hidden: bool = False,
) -> Tuple[List[Vec3], List[str]]:
    """Return (vertices_in_bone_local, matching_rigid_mesh_names_lower) for bone_idx."""
    rigid_names = {sn.split(".", 1)[-1].lower() for b, sn in hlod_subs if b == bone_idx}
    verts: List[Vec3] = []
    matched_meshes: List[str] = []

    for c in chunks:
        if c.chunk_id != W3D_CHUNK_MESH:
            continue
        info = parse_mesh_info(c)
        if info is None or (info.is_hidden and not include_hidden):
            continue
        ml = info.mesh_name.lower()
        if exclude_tokens and any(t in ml for t in exclude_tokens):
            continue
        if include_only_tokens and not any(t in ml for t in include_only_tokens):
            continue
        vchunk = c.find_first(W3D_CHUNK_VERTICES)
        if vchunk is None:
            continue

        if info.is_skin:
            verts.extend(point for bone, point in dominant_vertices(c) if bone == bone_idx)
        elif ml in rigid_names:
            n = len(vchunk.data) // 12
            for i in range(n):
                verts.append(struct.unpack_from("<3f", vchunk.data, i * 12))
            matched_meshes.append(ml)

    return verts, matched_meshes


# ---------------------------------------------------------------------------
# 1. Per-Unit Cranial-Slice Hat Fit
# ---------------------------------------------------------------------------
@dataclass
class HatFit:
    scale_xyz: Vec3          # anisotropic scale applied to hat (inner cuff radius = 0.78)
    world_seat: Vec3         # world bind-pose seat position
    local_seat: Vec3         # bone-local seat position
    inv_bone_rot: Mat3       # R_bone^T
    yaw_deg: float = -90.0   # droop behind character (+X fwd -> -X back)
    pitch_deg: float = 0.0   # slight forward/back tilt
    cranial_rx: float = 0.0
    cranial_ry: float = 0.0
    cranial_z: float = 0.0
    has_spikes: bool = False
    vertex_count: int = 0


def compute_custom_hat_fit(
    chunks: Sequence[W3DChunk],
    hlod_subs: Sequence[Tuple[int, str]],
    head_bone: int,
    bone_rot: Mat3,
    bone_pos: Vec3,
    is_hero: bool,
    override: Optional[dict] = None,
) -> HatFit:
    """Measure the exact cranial brow slice of this unit's head in world bind pose."""
    # Body meshes like DWARFAXE and IUCRSBOWMN also contain the head.
    exclude = ("light", "glow", "fx", "firearrow", "flame", "forged_blade")
    include = (override["mesh"].lower(),) if override and "mesh" in override else ()
    local_verts, _ = extract_bone_local_vertices(chunks, hlod_subs, head_bone,
                                                exclude_tokens=exclude, include_only_tokens=include)
    inv_rot = mat3_transpose(bone_rot)

    # Rigid props and the crow have a whole body pivot but no head joint.
    # Use a measured local seat only if that pivot really owns the named mesh.
    if override and "local_seat" in override:
        local = tuple(override["local_seat"])
        origin = tuple(a+b for a, b in zip(mat3_vec(bone_rot, local), bone_pos))
        return HatFit(tuple(override["scale"]), origin, local, inv_rot, vertex_count=len(local_verts))

    if len(local_verts) >= 8:
        wverts = []
        for v in local_verts:
            rv = mat3_vec(bone_rot, v)
            wverts.append((rv[0] + bone_pos[0], rv[1] + bone_pos[1], rv[2] + bone_pos[2]))

        zs = [p[2] for p in wverts]
        z_min = _percentile(zs, 0.04)
        z_max = _percentile(zs, 0.98)
        z_span = max(0.4, z_max - z_min)

        # Detect narrow helmet spikes / plumes at the very top:
        # Compare horizontal spread of the upper-middle band (58%..82%) vs top cap (86%..99%).
        mid_pts = [p for p in wverts if z_min + 0.52 * z_span <= p[2] <= z_min + 0.84 * z_span]
        top_pts = [p for p in wverts if p[2] >= z_min + 0.86 * z_span]
        if len(mid_pts) < 4:
            mid_pts = wverts

        mid_rx = max(0.35, 0.5 * (_percentile([p[0] for p in mid_pts], 0.94) - _percentile([p[0] for p in mid_pts], 0.06)))
        mid_ry = max(0.35, 0.5 * (_percentile([p[1] for p in mid_pts], 0.94) - _percentile([p[1] for p in mid_pts], 0.06)))
        top_r = 0.0
        if len(top_pts) >= 3:
            top_rx = 0.5 * (max(p[0] for p in top_pts) - min(p[0] for p in top_pts))
            top_ry = 0.5 * (max(p[1] for p in top_pts) - min(p[1] for p in top_pts))
            top_r = max(top_rx, top_ry)
        mid_r = max(mid_rx, mid_ry)
        has_spikes = (top_r > 0.0 and top_r < mid_r * 0.52 and z_span > mid_r * 2.3)

        # Brow slice: if tall spikes/plumes detected, seat lower on the real cranium (70%..78%),
        # otherwise seat snugly at 74%..84% of head height.
        brow_lo = z_min + (0.58 if has_spikes else 0.66) * z_span
        brow_hi = z_min + (0.78 if has_spikes else 0.88) * z_span
        brow_pts = [p for p in wverts if brow_lo <= p[2] <= brow_hi]
        if len(brow_pts) < 4:
            brow_pts = mid_pts

        bx_vals = [p[0] for p in brow_pts]
        by_vals = [p[1] for p in brow_pts]
        cx_w = 0.5 * (_percentile(bx_vals, 0.10) + _percentile(bx_vals, 0.90))
        cy_w = 0.5 * (_percentile(by_vals, 0.10) + _percentile(by_vals, 0.90))
        rx = max(0.45, 0.5 * (_percentile(bx_vals, 0.92) - _percentile(bx_vals, 0.08)))
        ry = max(0.45, 0.5 * (_percentile(by_vals, 0.92) - _percentile(by_vals, 0.08)))

        # Clamp extreme aspect ratio (e.g. long snout/helm) so hat stays natural
        mean_r = 0.5 * (rx + ry)
        rx_clamped = max(mean_r * 0.82, min(rx, mean_r * 1.22))
        ry_clamped = max(mean_r * 0.82, min(ry, mean_r * 1.22))

        # Inner cuff radius of all sculpted hats is 0.78; add 4% snug clearance so fur hugs without clipping
        sx = (rx_clamped * 1.04) / 0.78
        sy = (ry_clamped * 1.04) / 0.78
        sz = 0.5 * (sx + sy)
        if is_hero:
            sx *= 1.04
            sy *= 1.04
            sz *= 1.07

        # Clamp to sensible game-scale bounds
        sx = max(0.65, min(sx, 11.0))
        sy = max(0.65, min(sy, 11.0))
        sz = max(0.65, min(sz, 11.0))

        # Seat height: right at the cranial brow line
        seat_frac = 0.66 if has_spikes else 0.72
        seat_z_w = z_min + seat_frac * z_span
        world_seat = (cx_w, cy_w, seat_z_w)
    else:
        s = 1.15 if is_hero else 1.05
        sx = sy = sz = s
        world_seat = (bone_pos[0], bone_pos[1], bone_pos[2] + 0.8)
        rx_clamped = ry_clamped = s * 0.78
        has_spikes = False

    yaw_deg = -90.0
    pitch_deg = 0.0

    # Apply explicit per-unit override if supplied
    if override:
        sm = float(override.get("scale_mul", 1.0))
        sx *= sm * float(override.get("scale_x_mul", 1.0))
        sy *= sm * float(override.get("scale_y_mul", 1.0))
        sz *= sm * float(override.get("scale_z_mul", 1.0))
        world_seat = (
            world_seat[0] + float(override.get("offset_x", 0.0)),
            world_seat[1] + float(override.get("offset_y", 0.0)),
            world_seat[2] + float(override.get("offset_z", 0.0)),
        )
        yaw_deg += float(override.get("yaw_delta", 0.0))
        pitch_deg += float(override.get("pitch_deg", 0.0))

    diff = _vsub(world_seat, bone_pos)
    local_seat = mat3_vec(inv_rot, diff)
    return HatFit(
        scale_xyz=(sx, sy, sz),
        world_seat=world_seat,
        local_seat=local_seat,
        inv_bone_rot=inv_rot,
        yaw_deg=yaw_deg,
        pitch_deg=pitch_deg,
        cranial_rx=rx_clamped,
        cranial_ry=ry_clamped,
        cranial_z=world_seat[2],
        has_spikes=has_spikes,
        vertex_count=len(local_verts),
    )
