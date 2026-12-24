#!/usr/bin/env python3
"""Pure-Python GLB reader -> W3D Z-up mesh primitives + texture extractor."""

from __future__ import annotations

import hashlib
import json
import math
import struct
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

from w3dlib import SimpleMaterial, W3DChunk, build_w3d_mesh_chunk

COMPONENT_FMT = {
    5120: ("b", 1),  # BYTE
    5121: ("B", 1),  # UNSIGNED_BYTE
    5122: ("h", 2),  # SHORT
    5123: ("H", 2),  # UNSIGNED_SHORT
    5125: ("I", 4),  # UNSIGNED_INT
    5126: ("f", 4),  # FLOAT
}

TYPE_COUNT = {
    "SCALAR": 1,
    "VEC2": 2,
    "VEC3": 3,
    "VEC4": 4,
    "MAT4": 16,
}


@dataclass
class W3DPrimitive:
    name: str
    vertices: List[Tuple[float, float, float]]  # W3D Z-up
    normals: List[Tuple[float, float, float]]   # W3D Z-up
    uvs: List[Tuple[float, float]]              # W3D V-flipped (1 - v_gltf)
    triangles: List[Tuple[int, int, int]]
    material: SimpleMaterial
    vertex_colors: Optional[List[Tuple[int, int, int, int]]] = None


def _read_accessor(gltf: dict, bin_blob: bytes, acc_idx: int) -> List[Tuple]:
    acc = gltf["accessors"][acc_idx]
    bv = gltf["bufferViews"][acc["bufferView"]]
    comp_fmt, comp_sz = COMPONENT_FMT[acc["componentType"]]
    num_comp = TYPE_COUNT[acc["type"]]
    count = acc["count"]
    byte_off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    stride = bv.get("byteStride") or (comp_sz * num_comp)
    fmt = f"<{num_comp}{comp_fmt}"
    out = []
    for i in range(count):
        out.append(struct.unpack_from(fmt, bin_blob, byte_off + i * stride))
    return out


def _mat4_mul(a: List[float], b: List[float]) -> List[float]:
    # Column-major 4x4 matrices (glTF convention)
    out = [0.0] * 16
    for c in range(4):
        for r in range(4):
            out[c * 4 + r] = sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4))
    return out


def _mat4_identity() -> List[float]:
    return [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


def _trs_to_mat4(t, r, s) -> List[float]:
    qx, qy, qz, qw = r
    xx, yy, zz = qx * qx, qy * qy, qz * qz
    xy, xz, yz = qx * qy, qx * qz, qy * qz
    wx, wy, wz = qw * qx, qw * qy, qw * qz
    sx, sy, sz = s
    return [
        (1.0 - 2.0 * (yy + zz)) * sx, (2.0 * (xy + wz)) * sx, (2.0 * (xz - wy)) * sx, 0.0,
        (2.0 * (xy - wz)) * sy, (1.0 - 2.0 * (xx + zz)) * sy, (2.0 * (yz + wx)) * sy, 0.0,
        (2.0 * (xz + wy)) * sz, (2.0 * (yz - wx)) * sz, (1.0 - 2.0 * (xx + yy)) * sz, 0.0,
        t[0], t[1], t[2], 1.0,
    ]


def _apply_mat4_pt(m: List[float], p: Tuple[float, float, float]) -> Tuple[float, float, float]:
    x, y, z = p
    return (
        m[0] * x + m[4] * y + m[8] * z + m[12],
        m[1] * x + m[5] * y + m[9] * z + m[13],
        m[2] * x + m[6] * y + m[10] * z + m[14],
    )


def _apply_mat4_dir(m: List[float], v: Tuple[float, float, float]) -> Tuple[float, float, float]:
    x, y, z = v
    nx = m[0] * x + m[4] * y + m[8] * z
    ny = m[1] * x + m[5] * y + m[9] * z
    nz = m[2] * x + m[6] * y + m[10] * z
    l = math.sqrt(nx * nx + ny * ny + nz * nz)
    return (nx / l, ny / l, nz / l) if l > 1e-8 else (0.0, 1.0, 0.0)


def _gltf_to_w3d_vec(v: Tuple[float, float, float]) -> Tuple[float, float, float]:
    # OpenBFME GodotW3DModelBuilder: godot = (w3d_x, w3d_z, -w3d_y)
    # Inverse: w3d = (gx, -gz, gy)
    return (v[0], -v[2], v[1])


def _clamp_u8(x: float) -> int:
    return max(0, min(255, int(round(x * 255.0))))


def load_glb_as_w3d_primitives(
    glb_path: Path,
    texture_out_dir: Optional[Path] = None,
    tex_prefix: str = "xmas",
) -> List[W3DPrimitive]:
    """Load a GLB and convert all mesh primitives to W3D Z-up space.

    Embedded baseColor textures are written to texture_out_dir as PNGs with
    deterministic short names (e.g. xmas_a1b2c3d4.png) so AssetPacks finds them.
    """
    raw = glb_path.read_bytes()
    if len(raw) < 20 or raw[:4] != b"glTF":
        raise ValueError(f"Not a GLB file: {glb_path}")
    json_len, json_type = struct.unpack_from("<II", raw, 12)
    if json_type != 0x4E4F534A:
        raise ValueError(f"Missing JSON chunk in {glb_path}")
    gltf = json.loads(raw[20 : 20 + json_len].decode("utf-8"))
    bin_off = 20 + json_len
    bin_blob = b""
    if bin_off + 8 <= len(raw):
        bin_len, bin_type = struct.unpack_from("<II", raw, bin_off)
        if bin_type == 0x004E4942:
            bin_blob = raw[bin_off + 8 : bin_off + 8 + bin_len]

    # Extract embedded images if texture_out_dir is given
    image_names: Dict[int, str] = {}
    if texture_out_dir is not None and "images" in gltf:
        texture_out_dir.mkdir(parents=True, exist_ok=True)
        for idx, img in enumerate(gltf["images"]):
            if "bufferView" not in img:
                continue
            bv = gltf["bufferViews"][img["bufferView"]]
            off = bv.get("byteOffset", 0)
            sz = bv["byteLength"]
            data = bin_blob[off : off + sz]
            mime = img.get("mimeType", "image/png")
            ext = "jpg" if "jpeg" in mime else "png"
            h = hashlib.sha256(data).hexdigest()[:10]
            fname = f"{tex_prefix}_{h}.{ext}"
            out_path = texture_out_dir / fname
            if not out_path.exists():
                out_path.write_bytes(data)
            image_names[idx] = fname

    # Compute world transforms for all nodes
    nodes = gltf.get("nodes", [])
    world_mats: Dict[int, List[float]] = {}

    def walk(node_idx: int, parent_mat: List[float]) -> None:
        node = nodes[node_idx]
        if "matrix" in node:
            local = list(node["matrix"])
        else:
            t = node.get("translation", [0.0, 0.0, 0.0])
            r = node.get("rotation", [0.0, 0.0, 0.0, 1.0])
            s = node.get("scale", [1.0, 1.0, 1.0])
            local = _trs_to_mat4(t, r, s)
        wm = _mat4_mul(parent_mat, local)
        world_mats[node_idx] = wm
        for ch in node.get("children", []):
            walk(ch, wm)

    scenes = gltf.get("scenes", [])
    root_nodes = scenes[gltf.get("scene", 0)].get("nodes", []) if scenes else list(range(len(nodes)))
    for rn in root_nodes:
        walk(rn, _mat4_identity())

    materials_gltf = gltf.get("materials", [])
    textures_gltf = gltf.get("textures", [])
    meshes_gltf = gltf.get("meshes", [])

    # Merge primitives with identical material index into clean W3D primitives
    grouped: Dict[int, W3DPrimitive] = {}

    for node_idx, wm in world_mats.items():
        node = nodes[node_idx]
        if "mesh" not in node:
            continue
        mesh = meshes_gltf[node["mesh"]]
        for prim in mesh.get("primitives", []):
            attrs = prim.get("attributes", {})
            if "POSITION" not in attrs:
                continue
            mat_idx = prim.get("material", -1)
            pos_raw = _read_accessor(gltf, bin_blob, attrs["POSITION"])
            nrm_raw = _read_accessor(gltf, bin_blob, attrs["NORMAL"]) if "NORMAL" in attrs else [(0.0, 1.0, 0.0)] * len(pos_raw)
            uv_raw = _read_accessor(gltf, bin_blob, attrs["TEXCOORD_0"]) if "TEXCOORD_0" in attrs else [(0.0, 0.0)] * len(pos_raw)
            if "indices" in prim:
                idx_raw = [x[0] for x in _read_accessor(gltf, bin_blob, prim["indices"])]
            else:
                idx_raw = list(range(len(pos_raw)))

            if mat_idx not in grouped:
                sm = SimpleMaterial(name=f"M{mat_idx if mat_idx >= 0 else 0}")
                if 0 <= mat_idx < len(materials_gltf):
                    gm = materials_gltf[mat_idx]
                    sm.name = (gm.get("name") or sm.name)[:15]
                    pbr = gm.get("pbrMetallicRoughness", {})
                    bcf = pbr.get("baseColorFactor", [1.0, 1.0, 1.0, 1.0])
                    # Convert linear baseColorFactor to sRGB-ish diffuse for W3D vertex material
                    def lin_to_srgb(c: float) -> float:
                        c = max(0.0, min(1.0, c))
                        return 12.92 * c if c <= 0.0031308 else 1.055 * (c ** (1.0 / 2.4)) - 0.055

                    sm.diffuse = (_clamp_u8(lin_to_srgb(bcf[0])), _clamp_u8(lin_to_srgb(bcf[1])), _clamp_u8(lin_to_srgb(bcf[2])))
                    sm.ambient = (int(sm.diffuse[0] * 0.85), int(sm.diffuse[1] * 0.85), int(sm.diffuse[2] * 0.85))
                    sm.opacity = float(bcf[3])
                    em = gm.get("emissiveFactor", [0.0, 0.0, 0.0])
                    em_str = gm.get("extensions", {}).get("KHR_materials_emissive_strength", {}).get("emissiveStrength", 1.0)
                    if any(c > 0.001 for c in em):
                        sm.emissive = (
                            _clamp_u8(min(1.0, lin_to_srgb(em[0]) * min(em_str, 1.5))),
                            _clamp_u8(min(1.0, lin_to_srgb(em[1]) * min(em_str, 1.5))),
                            _clamp_u8(min(1.0, lin_to_srgb(em[2]) * min(em_str, 1.5))),
                        )
                    sm.two_sided = bool(gm.get("doubleSided", False))
                    amode = gm.get("alphaMode", "OPAQUE")
                    sm.alpha_test = amode == "MASK"
                    sm.alpha_blend = amode == "BLEND"
                    bct = pbr.get("baseColorTexture")
                    if bct is not None and 0 <= bct["index"] < len(textures_gltf):
                        src_img = textures_gltf[bct["index"]].get("source")
                        if src_img in image_names:
                            sm.texture_name = image_names[src_img]
                            # When textured, keep diffuse white so texture isn't double-darkened
                            sm.diffuse = (255, 255, 255)
                            sm.ambient = (230, 230, 230)
                grouped[mat_idx] = W3DPrimitive(
                    name=f"{glb_path.stem[:8]}_{len(grouped)}",
                    vertices=[],
                    normals=[],
                    uvs=[],
                    triangles=[],
                    material=sm,
                )

            gp = grouped[mat_idx]
            base_v = len(gp.vertices)
            for p, n, uv in zip(pos_raw, nrm_raw, uv_raw):
                wp = _gltf_to_w3d_vec(_apply_mat4_pt(wm, p))
                wn = _gltf_to_w3d_vec(_apply_mat4_dir(wm, n))
                gp.vertices.append(wp)
                gp.normals.append(wn)
                gp.uvs.append((uv[0], 1.0 - uv[1]))
            for i in range(0, len(idx_raw) - 2, 3):
                gp.triangles.append((base_v + idx_raw[i], base_v + idx_raw[i + 1], base_v + idx_raw[i + 2]))

    return [p for p in grouped.values() if p.vertices and p.triangles]


def transform_primitive(
    prim: W3DPrimitive,
    scale: Tuple[float, float, float] = (1.0, 1.0, 1.0),
    offset: Tuple[float, float, float] = (0.0, 0.0, 0.0),
    rot_z_deg: float = 0.0,
    rot_x_deg: float = 0.0,
    rot_y_deg: float = 0.0,
) -> W3DPrimitive:
    """Return a copy of prim transformed in W3D Z-up space: scale -> Rx -> Ry -> Rz -> translate."""
    cx, sx = math.cos(math.radians(rot_x_deg)), math.sin(math.radians(rot_x_deg))
    cy, sy = math.cos(math.radians(rot_y_deg)), math.sin(math.radians(rot_y_deg))
    cz, sz = math.cos(math.radians(rot_z_deg)), math.sin(math.radians(rot_z_deg))

    def rot(x: float, y: float, z: float) -> Tuple[float, float, float]:
        # Rx
        y1, z1 = y * cx - z * sx, y * sx + z * cx
        # Ry
        x2, z2 = x * cy + z1 * sy, -x * sy + z1 * cy
        # Rz
        x3, y3 = x2 * cz - y1 * sz, x2 * sz + y1 * cz
        return (x3, y3, z2)

    vs = []
    ns = []
    for (vx, vy, vz), (nx, ny, nz) in zip(prim.vertices, prim.normals):
        rx, ry, rz = rot(vx * scale[0], vy * scale[1], vz * scale[2])
        vs.append((rx + offset[0], ry + offset[1], rz + offset[2]))
        rnx, rny, rnz = rot(nx, ny, nz)
        l = math.sqrt(rnx * rnx + rny * rny + rnz * rnz)
        ns.append((rnx / l, rny / l, rnz / l) if l > 1e-8 else (0.0, 0.0, 1.0))

    return W3DPrimitive(
        name=prim.name,
        vertices=vs,
        normals=ns,
        uvs=list(prim.uvs),
        triangles=list(prim.triangles),
        material=prim.material,
        vertex_colors=list(prim.vertex_colors) if prim.vertex_colors is not None else None,
    )


def transform_primitive_mat3(
    prim: W3DPrimitive,
    rot_mat3: Tuple[Tuple[float, float, float], ...],
    offset: Tuple[float, float, float],
) -> W3DPrimitive:
    """Apply a 3x3 rotation matrix and translation offset to prim in W3D space."""
    vs = []
    ns = []
    for (vx, vy, vz), (nx, ny, nz) in zip(prim.vertices, prim.normals):
        rx = rot_mat3[0][0] * vx + rot_mat3[0][1] * vy + rot_mat3[0][2] * vz + offset[0]
        ry = rot_mat3[1][0] * vx + rot_mat3[1][1] * vy + rot_mat3[1][2] * vz + offset[1]
        rz = rot_mat3[2][0] * vx + rot_mat3[2][1] * vy + rot_mat3[2][2] * vz + offset[2]
        vs.append((rx, ry, rz))
        rnx = rot_mat3[0][0] * nx + rot_mat3[0][1] * ny + rot_mat3[0][2] * nz
        rny = rot_mat3[1][0] * nx + rot_mat3[1][1] * ny + rot_mat3[1][2] * nz
        rnz = rot_mat3[2][0] * nx + rot_mat3[2][1] * ny + rot_mat3[2][2] * nz
        l = math.sqrt(rnx * rnx + rny * rny + rnz * rnz)
        ns.append((rnx / l, rny / l, rnz / l) if l > 1e-8 else (0.0, 0.0, 1.0))
    return W3DPrimitive(
        name=prim.name,
        vertices=vs,
        normals=ns,
        uvs=list(prim.uvs),
        triangles=list(prim.triangles),
        material=prim.material,
        vertex_colors=list(prim.vertex_colors) if prim.vertex_colors is not None else None,
    )


def bake_texture_to_vertex_colors(prim: W3DPrimitive, tex_dir: Path) -> W3DPrimitive:
    """Sample a primitive's texture into W3D DCG vertex colors and clear texture_name.

    Used for W3DTreeDraw map trees because BFME's W3DTreeBuffer overrides stage-0 textures
    with the INI's TextureName; untextured vertex-colored sub-meshes keep their exact
    snow, needle, bark, tinsel, bauble, and fairy-light colors across all maps.
    """
    from dataclasses import replace
    mat = replace(prim.material, texture_name="", alpha_test=False)
    vcols: Optional[List[Tuple[int, int, int, int]]] = None
    if prim.material.texture_name:
        tex_path = tex_dir / prim.material.texture_name
        if tex_path.exists():
            try:
                from PIL import Image
                im = Image.open(tex_path).convert("RGBA")
                w, h = im.size
                px = im.load()
                vcols = []
                for u, v_w3d in prim.uvs:
                    v_img = 1.0 - v_w3d
                    ix = int(round((u % 1.0) * (w - 1)))
                    iy = int(round((v_img % 1.0) * (h - 1)))
                    r, g, b, _a = px[ix, iy]
                    vcols.append((r, g, b, 255))
                mat.diffuse = (255, 255, 255)
                mat.ambient = (230, 230, 230)
            except Exception:
                vcols = None
    return W3DPrimitive(
        name=prim.name,
        vertices=list(prim.vertices),
        normals=list(prim.normals),
        uvs=list(prim.uvs),
        triangles=list(prim.triangles),
        material=mat,
        vertex_colors=vcols,
    )


def primitives_to_w3d_chunks(
    prims: Sequence[W3DPrimitive],
    container_name: str,
    sub_prefix: str,
    bone_influences_bone: Optional[int] = None,
) -> List[W3DChunk]:
    """Convert W3DPrimitives into W3D_CHUNK_MESH chunks ready to patch into an HLOD."""
    chunks: List[W3DChunk] = []
    for i, p in enumerate(prims):
        mname = f"{sub_prefix[:12]}{i:02d}"[:15]
        infs = [(bone_influences_bone, 0, 100, 0)] * len(p.vertices) if bone_influences_bone is not None else None
        chunks.append(
            build_w3d_mesh_chunk(
                mesh_name=mname,
                container_name=container_name,
                vertices=p.vertices,
                normals=p.normals,
                uvs=p.uvs,
                triangles=p.triangles,
                material=p.material,
                bone_influences=infs,
                vertex_colors=p.vertex_colors,
            )
        )
    return chunks
