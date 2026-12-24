#!/usr/bin/env python3
"""Turn a finished Christmas pack into the patch the launcher downloads.

    python3 tools/christmas_w3d/make_patch.py --pack PACK --rotwk DIR --bfme2 DIR --out christmas-rotwk.obpatch

The pack holds whole game models and must stay private. The patch replaces what the
player's own file already has, in runs of MATCH bytes or more, by offsets into that file. A point of a W3D shape is
12 bytes and a texture coordinate 8, so no whole one of the original's can be left in the new bytes, also when the mod
has put them in another order. What is left is the geometry, textures and names the mod adds. launcher/scripts/core/christmas_patch.gd applies it and checks each source and
each result by SHA-256.

Layout: MAGIC, six little-endian uint32 (packed and unpacked size of three blocks), then the blocks:
  index     JSON: format, edition, compression, files [{path, size, sha256, ops, and for models source, source_size, source_sha256}]
  ops       int32 triples per file, in order: new bytes to take, offset in the source, bytes to copy from there
  new data  the new bytes of all files, in order
"""
from __future__ import annotations

import argparse
import hashlib
import json
from multiprocessing import Pool
import os
from pathlib import Path
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pack_files import MARKER, check_sources  # noqa: E402
from w3dlib import RetailBigIndex  # noqa: E402

MAGIC = b"openbfme.christmas-patch 1\n"
MATCH = 8


def diff(source: bytes, target: bytes) -> tuple[list[tuple[int, int, int]], bytes]:
    """Greedy copy/insert list. Every offset counts: names of any length come before the points, so nothing is aligned."""
    seen: dict[bytes, int] = {}
    for i in range(len(source) - MATCH + 1):
        seen.setdefault(source[i:i + MATCH], i)
    ops, new = [], bytearray()
    i = begin = last = 0
    while i + MATCH <= len(target):
        window = target[i:i + MATCH]
        # Prefer to go on where the last copy ended: identical runs are common in W3D tables.
        at = last if source[last:last + MATCH] == window else seen.get(window)
        if at is None:
            i += 1
            continue
        size, limit = MATCH, min(len(source) - at, len(target) - i)
        while size < limit and source[at + size] == target[i + size]:
            size += 1
        new += target[begin:i]
        ops.append((i - begin, at, size))
        i += size
        begin, last = i, at + size
    if begin < len(target) or not ops:
        new += target[begin:]
        ops.append((len(target) - begin, 0, 0))
    return ops, bytes(new)


def apply(source: bytes, ops, new: bytes) -> bytes:
    out, at = bytearray(), 0
    for insert, offset, copy in ops:
        out += new[at:at + insert]
        at += insert
        out += source[offset:offset + copy]
    return bytes(out)


def _one(job):
    path, target, source = job
    if source is None:
        return path, target, None, [(len(target), 0, 0)], target
    ops, new = diff(source, target)
    if apply(source, ops, new) != target:
        raise RuntimeError(f"{path}: the patch does not rebuild the file")
    return path, target, source, ops, new


def compress(data: bytes, how: str) -> bytes:
    if how == "deflate":
        return zlib.compress(data, 9)
    from compression import zstd  # Python 3.14
    options = {zstd.CompressionParameter.compression_level: 19, zstd.CompressionParameter.window_log: 27,
               zstd.CompressionParameter.enable_long_distance_matching: 1}
    return zstd.compress(data, options=options)


def write_patch(pack: Path, index: RetailBigIndex, out: Path, how="zstd") -> dict:
    marker = json.loads((pack / MARKER).read_text())
    if marker.get("complete") is not True:
        raise ValueError(f"{pack}: not a complete pack")
    listed = {p: s for p, s in marker["files"].items()}
    present = {p.relative_to(pack).as_posix(): p.stat().st_size for p in pack.rglob("*") if p.is_file()}
    extra = {k: v for k, v in present.items() if k not in (MARKER, "README.txt")}
    if extra != listed:
        raise ValueError(f"{pack}: the files do not match its list")
    models = {k.rsplit("\\", 1)[-1]: k for k in index.all_w3d_paths()}

    def jobs():
        for path in sorted(present):
            source = None
            if path.endswith(".w3d"):
                source = index.read_path(models[path.rsplit("/", 1)[-1]])
            yield path, (pack / path).read_bytes(), source

    files, ops_block, new_block = [], bytearray(), bytearray()
    with Pool() as pool:
        for path, target, source, ops, new in pool.imap(_one, jobs(), chunksize=8):
            row = {"path": path, "size": len(target), "sha256": hashlib.sha256(target).hexdigest(), "ops": len(ops)}
            if source is not None:
                row |= {"source": models[path.rsplit("/", 1)[-1]], "source_size": len(source),
                        "source_sha256": hashlib.sha256(source).hexdigest()}
            files.append(row)
            for op in ops:
                ops_block += struct.pack("<3i", *op)
            new_block += new
    head = json.dumps({"format": "openbfme.christmas-patch 1", "edition": marker["edition"], "compression": how, "files": files},
                      separators=(",", ":")).encode()
    # The index itself is always deflate, so a reader can learn how the rest is packed.
    blocks = [(head, "deflate"), (bytes(ops_block), how), (bytes(new_block), how)]
    packed = [compress(data, kind) for data, kind in blocks]
    sizes = [n for (data, _), z in zip(blocks, packed) for n in (len(z), len(data))]
    temp = out.with_name(out.name + ".tmp")
    temp.write_bytes(MAGIC + struct.pack("<6I", *sizes) + b"".join(packed))
    os.replace(temp, out)
    data = out.read_bytes()
    return {"name": out.name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "files": len(files),
            "pack_bytes": sum(present.values()), "new_bytes": len(new_block)}


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--pack", type=Path, required=True, help="A complete pack from build_christmas_pack.py")
    ap.add_argument("--rotwk", type=Path, default=os.environ.get("ROTWK_INSTALL") or None)
    ap.add_argument("--bfme2", type=Path, default=os.environ.get("BFME2_INSTALL") or None)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()
    if not args.rotwk or not args.bfme2:
        ap.error("Set ROTWK_INSTALL and BFME2_INSTALL, or pass --rotwk and --bfme2.")
    try:
        if json.loads((args.pack / MARKER).read_text()).get("edition") != "rotwk":
            raise ValueError(f"{args.pack}: only a Rise of the Witch-king pack can be published")
        check_sources(args.bfme2, "bfme2")
        check_sources(args.rotwk, "rotwk")
        print(json.dumps(write_patch(args.pack, RetailBigIndex([args.rotwk, args.bfme2]), args.out), indent=1))
    except (OSError, ValueError, RuntimeError) as exc:
        ap.error(str(exc))


if __name__ == "__main__":
    main()
