"""Measure the end of build and collapse clips. Never edit an animation."""
from __future__ import annotations

import re
import struct

from building_surface import add
from w3dlib import (
    W3D_CHUNK_ANIMATION, W3D_CHUNK_COMPRESSED_ANIMATION, mat3_mul, mat3_vec, parse_chunks, quat_to_mat3,
)


def final_pose(hierarchy, animation):
    """Last raw or time-coded frame, following WW3D2/htree.cpp and motchan.cpp.

    Data outside FirstFrame..LastFrame is identity. Some exporters leave
    extra bytes after the channel, so do not read backwards from the end.
    """
    compressed = animation.chunk_id == W3D_CHUNK_COMPRESSED_ANIMATION
    header = animation.find_first(animation.chunk_id+1).data
    if compressed and struct.unpack_from("<H", header, 42)[0] != 0:
        return None  # adaptive delta, not classic time-coded keys
    end_frame = struct.unpack_from("<I", header, 36)[0]-1
    moves = {}
    turns = {}
    for channel in animation.find_all(animation.chunk_id+2):
        if compressed:
            count, pivot, length, kind = struct.unpack_from("<IHBB", channel.data)
            if not count:
                continue
            # Classic time-coded clips hold the last value. The high bit
            # signals a step, and is not part of the key's frame number.
            key = 8 + 4*(length+1)*(count-1)
            if struct.unpack_from("<I", channel.data, key)[0] & 0x7fffffff > end_frame:
                return None
            start = key+4
        else:
            first, last, length, kind, pivot = struct.unpack_from("<5H", channel.data)
            if not first <= end_frame <= last:
                continue
            start = 12 + 4*length*(end_frame-first)
        if kind in (0, 1, 2) and length == 1:
            moves.setdefault(pivot, [0., 0., 0.])[kind] = struct.unpack_from("<f", channel.data, start)[0]
        elif kind == 6 and length == 4:
            turns[pivot] = quat_to_mat3(*struct.unpack_from("<4f", channel.data, start))
    result = []
    for p in hierarchy.pivots:
        r, t = quat_to_mat3(*p.rotation), p.translation
        if 0 <= p.parent_idx < len(result):
            parent_rot, parent_pos = result[p.parent_idx]
            r, t = mat3_mul(parent_rot, r), add(parent_pos, mat3_vec(parent_rot, t))
        if p.index in moves:
            t = add(t, mat3_vec(r, moves[p.index]))
        if p.index in turns:
            r = mat3_mul(r, turns[p.index])
        result.append((r, t))
    return result


def construction_pose(index, hierarchy, uses, base, chunks=()):
    # Older camp walls and trebuchets are below the ground in bind pose.
    # Their build animation lives within the model, often without a separate
    # AnimationName. Do not apply this rule to clips for firing or dying.
    if any("BASE_BUILD" in u.state for u in uses) or base in ("gbcasttreb", "gbcastelev"):
        for anim in chunks:
            if anim.chunk_id in (W3D_CHUNK_ANIMATION, W3D_CHUNK_COMPRESSED_ANIMATION):
                return final_pose(hierarchy, anim)
    if not (re.search(r"_(?:a|askn|ua|dra)$", base) or
            all("CONSTRUCT" in u.state or "BUILD" in u.state for u in uses)):
        return None
    skeleton = hierarchy.name.lower()
    # Several upgrades share a draw. Require the installed skeleton name
    # on the clip itself, including when skins have separate LOD files.
    names = {clip.rsplit(".", 1)[-1] for u in uses for clip in u.clips
             if clip.startswith(skeleton + ".") or "." not in clip}
    # Two Angmar draws spell their animation skin differently from the
    # hierarchy. Keep the same header check as for explicitly named clips.
    if skeleton.endswith("_askl"):
        names.add(skeleton[:-5]+"_abld")
    return _matching_pose(index, hierarchy, sorted(names, key=lambda s: ("abl" not in s, "build" not in s, s)))


def collapse_pose(index, hierarchy, uses):
    """Require an unambiguous death clip shared by all uses of the skin."""
    skeleton = hierarchy.name.lower()
    candidates = [{s.rsplit(".", 1)[-1] for s in u.clips
                   if (s.startswith(skeleton+".") or "." not in s) and "_d3" in s} for u in uses]
    names = set.intersection(*candidates)
    return _matching_pose(index, hierarchy, names) if len(names) == 1 else None


def _matching_pose(index, hierarchy, names):
    skeleton = hierarchy.name.lower()
    for name in names:
        file = index.find_w3d(name)
        if not file:
            continue
        for anim in parse_chunks(file[1]):
            if anim.chunk_id in (W3D_CHUNK_ANIMATION, W3D_CHUNK_COMPRESSED_ANIMATION):
                raw = anim.find_first(anim.chunk_id+1).data
                if raw[20:36].split(b"\0")[0].decode("latin1").lower() == skeleton:
                    return final_pose(hierarchy, anim)
    return None
