"""Shared W3D skin and material operations for locally generated geometry."""
from __future__ import annotations

from copy import deepcopy
import struct

from w3dlib import (
    W3DChunk, W3D_CHUNK_MATERIAL_INFO, W3D_CHUNK_MATERIAL_PASS, W3D_CHUNK_SHADERS,
    W3D_CHUNK_STAGE_TEXCOORDS, W3D_CHUNK_TEXTURE, W3D_CHUNK_TEXTURE_STAGE, W3D_CHUNK_TEXTURES,
    W3D_CHUNK_VERTEX_MATERIALS, W3D_CHUNK_VERTEX_NORMALS, W3D_CHUNK_VERTEX_NORMALS_2,
    W3D_CHUNK_VERTICES, W3D_CHUNK_VERTICES_2, build_w3d_mesh_chunk, mat3_transpose, mat3_vec,
    parse_mesh_info,
)


def skinned_mesh(name, container, points, normals, uvs, faces, material, weights, bind):
    """Build planes/bounds in model space, then each stream in its own joint space."""
    mesh = build_w3d_mesh_chunk(name, container, points, normals, uvs, faces, material, weights)
    for slot, pos, norm in ((0, W3D_CHUNK_VERTICES, W3D_CHUNK_VERTEX_NORMALS),
                            (1, W3D_CHUNK_VERTICES_2, W3D_CHUNK_VERTEX_NORMALS_2)):
        if slot and not any(w[3] for w in weights):
            break
        positions, directions = bytearray(), bytearray()
        for point, normal, influence in zip(points, normals, weights):
            rotation, origin = bind[influence[slot]]
            inv = mat3_transpose(rotation)
            delta = tuple(v-o for v, o in zip(point, origin))
            positions.extend(struct.pack("<3f", *mat3_vec(inv, delta)))
            directions.extend(struct.pack("<3f", *mat3_vec(inv, normal)))
        for cid, data in ((pos, positions), (norm, directions)):
            if slot:
                mesh.children.append(W3DChunk(cid, False, bytes(data)))
            else:
                mesh.find_first(cid).data = bytes(data)
    return mesh


def spectral_material(mesh, source):
    """Match the owner's additive pass, emissive tint and moving vapour layer.

    Keep the custom greyscale base, with its own vertex count and UVs. Never
    copy a retail texcoord array onto a differently tessellated surface.
    """
    info = parse_mesh_info(source)
    material = source.find_first(W3D_CHUNK_MATERIAL_PASS)
    stages = material.find_all(W3D_CHUNK_TEXTURE_STAGE) if material else []
    if len(stages) != 2 or len(info.textures) != 2 or not info.textures[1].lower().startswith("exvapor"):
        raise RuntimeError(f"{info.mesh_name}: expected two-stage Oathbreaker vapour")
    # Equipment inlays later extend the donor's texture table in place.
    # Keep the new mesh's material counts independent.
    for cid in (W3D_CHUNK_MATERIAL_INFO, W3D_CHUNK_SHADERS, W3D_CHUNK_VERTEX_MATERIALS):
        donor = source.find_first(cid)
        if not donor:
            raise RuntimeError(f"{info.mesh_name}: missing Oathbreaker material chunk {cid:#x}")
        mesh.children[mesh.children.index(mesh.find_first(cid))] = deepcopy(donor)
    vapor = source.find_first(W3D_CHUNK_TEXTURES).find_all(W3D_CHUNK_TEXTURE)[1]
    mesh.find_first(W3D_CHUNK_TEXTURES).children.append(deepcopy(vapor))
    surface = mesh.find_first(W3D_CHUNK_MATERIAL_PASS)
    uv = surface.find_first(W3D_CHUNK_TEXTURE_STAGE).find_first(W3D_CHUNK_STAGE_TEXCOORDS)
    surface.children.append(W3DChunk(W3D_CHUNK_TEXTURE_STAGE, True, children=[
        deepcopy(uv if c.chunk_id == W3D_CHUNK_STAGE_TEXCOORDS else c) for c in stages[1].children]))
