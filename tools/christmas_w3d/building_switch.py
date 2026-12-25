"""Integrate snow in independently switched FX meshes (e.g. farm V2HIDE).

The game sends the original, fully qualified subobject name to the renderer.
A new sibling on the same pivot would stay visible after an upgrade. Keep the
original vertices, indices, UVs and effects as prefixes and give just the new
faces their own per-triangle FX material on the same mesh (meshrender.cpp).
"""
from __future__ import annotations

from math import dist
import struct

from building_art import texture
from building_surface import Roof
from building_trim import Trim
from w3dlib import (
    W3D_CHUNK_BITANGENTS, W3D_CHUNK_DCG, W3D_CHUNK_MATERIAL_PASS, W3D_CHUNK_MESH_HEADER3,
    W3D_CHUNK_SHADER_MATERIAL, W3D_CHUNK_SHADER_MATERIAL_HEADER, W3D_CHUNK_SHADER_MATERIAL_PROPERTY,
    W3D_CHUNK_SHADER_MATERIALS, W3D_CHUNK_STAGE_TEXCOORDS, W3D_CHUNK_TANGENTS, W3D_CHUNK_TEXTURE_STAGE,
    W3D_CHUNK_TRIANGLES, W3D_CHUNK_VERTEX_INFLUENCES, W3D_CHUNK_VERTEX_NORMALS,
    W3D_CHUNK_VERTEX_SHADE_INDICES, W3D_CHUNK_VERTICES, W3D_CHUNK_VERTICES_2,
    W3DChunk, parse_mesh_info,
)
FX_ID = 0x3F


def _snow_fx(filename):
    def prop(kind, key, value):
        name = key.encode("ascii")+b"\0"
        return W3DChunk(W3D_CHUNK_SHADER_MATERIAL_PROPERTY, False, struct.pack("<II", kind, len(name))+name+value)

    tex = filename.encode("ascii")+b"\0"
    return W3DChunk(W3D_CHUNK_SHADER_MATERIAL, True, children=[
        W3DChunk(W3D_CHUNK_SHADER_MATERIAL_HEADER, False, struct.pack("<B32sI", 1, b"NormalMapped.fx", 2)),
        prop(1, "DiffuseTexture", struct.pack("<I", len(tex))+tex),
        prop(5, "DiffuseColor", struct.pack("<4f", .74, .78, .83, 1.)),
        prop(5, "AmbientColor", struct.pack("<4f", .51, .53, .55, 1.)),
        prop(5, "SpecularColor", struct.pack("<4f", 0., 0., 0., 0.)),
        prop(7, "AlphaTestEnable", b"\x01"),
    ])


def add_switch_snow(mesh, faces, transforms, lod, directory):
    fx = mesh.find_first(W3D_CHUNK_SHADER_MATERIALS)
    passes = mesh.find_all(W3D_CHUNK_MATERIAL_PASS)
    if not fx or len(passes) != 1 or mesh.find_first(W3D_CHUNK_VERTICES_2):
        return 0
    info = parse_mesh_info(mesh)
    n, t = info.num_verts, info.num_tris
    stage = passes[0]
    uv = stage.find_first(W3D_CHUNK_STAGE_TEXCOORDS)
    ids = stage.find_first(FX_ID)
    colors = stage.find_first(W3D_CHUNK_DCG)
    if (not uv or len(uv.data) != 8*n or not ids or len(ids.data) not in (4, 4*t)
            or (colors and len(colors.data) != 4*n)):
        return 0

    trim = Trim("Neutral", lod)
    by_area = sorted(Roof(faces).exposed(), key=lambda f: -f.area*f.normal[2])
    for f in by_area[:(85, 45, 22)[lod]]:
        if f.area*f.normal[2] >= (1., 2., 4.)[lod]:
            trim.drift(f)
    if not trim.snow.faces:
        return 0
    extra = next(trim.export(info.container_name, transforms, directory))[0]
    count = len(trim.snow.points)
    added = len(trim.snow.faces)
    for key in (W3D_CHUNK_VERTICES, W3D_CHUNK_VERTEX_NORMALS):
        mesh.find_first(key).data += extra.find_first(key).data
    for key, axis in ((W3D_CHUNK_TANGENTS, (1., 0., 0.)), (W3D_CHUNK_BITANGENTS, (0., 1., 0.))):
        channel = mesh.find_first(key)
        if channel:
            channel.data += struct.pack("<3f", *axis)*count
    shade = mesh.find_first(W3D_CHUNK_VERTEX_SHADE_INDICES)
    if shade:
        shade.data += struct.pack(f"<{count}I", *range(n, n+count))
    if info.is_skin:
        weights = mesh.find_first(W3D_CHUNK_VERTEX_INFLUENCES)
        weights.data += b"".join(struct.pack("<4H", b, 0, 100, 0) for b in trim.snow.bones)
    if colors:
        colors.data += b"\xff"*4*count
    coordinates = extra.find_first(W3D_CHUNK_MATERIAL_PASS).find_first(W3D_CHUNK_TEXTURE_STAGE)
    uv.data += coordinates.find_first(W3D_CHUNK_STAGE_TEXCOORDS).data
    triangles = bytearray(extra.find_first(W3D_CHUNK_TRIANGLES).data)
    for i, (a, b, c) in enumerate(trim.snow.faces):
        struct.pack_into("<3I", triangles, i*32, a+n, b+n, c+n)
    mesh.find_first(W3D_CHUNK_TRIANGLES).data += triangles
    material = len(fx.find_all(W3D_CHUNK_SHADER_MATERIAL))
    fx.children.append(_snow_fx(texture(directory, "snow", "")))
    ids.data = (ids.data*t if len(ids.data) == 4 else ids.data) + struct.pack("<I", material)*added
    hdr = mesh.find_first(W3D_CHUNK_MESH_HEADER3)
    data = bytearray(hdr.data)
    struct.pack_into("<3I", data, 40, t+added, n+count, material+1)
    lo, hi, center = (struct.unpack_from("<3f", data, off) for off in (76, 88, 100))
    radius = struct.unpack_from("<f", data, 112)[0]
    for p in struct.iter_unpack("<3f", extra.find_first(W3D_CHUNK_VERTICES).data):
        lo = tuple(map(min, lo, p))
        hi = tuple(map(max, hi, p))
        radius = max(radius, dist(center, p))
    struct.pack_into("<6f", data, 76, *lo, *hi)
    struct.pack_into("<f", data, 112, radius)
    hdr.data = bytes(data)
    return added
