"""Check the game's sources and publish complete cosmetic packs only."""
from contextlib import contextmanager
import ctypes
import hashlib
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

REPO_ROOT = Path(__file__).resolve().parents[2]
MARKER = "openbfme-christmas.txt"
FORMAT = "openbfme.christmas-pack 1"


def check_sources(directory: Path, edition: str):
    # Use the same W3D, INI and patch pins as RetailArchivePolicy, including
    # the official 2.01 patch which updates INI.big in place.
    policy_dir = REPO_ROOT / "engine/data/retail-archives"
    version = {"rotwk": "rotwk-201", "bfme2": "bfme2-106"}[edition]
    policy = json.loads((policy_dir / f"{version}-english-archives.json").read_text())
    archives = {p.name.lower(): p for p in directory.iterdir() if p.is_file()}
    required = {"ini.big", "w3d.big"}
    if edition == "rotwk":
        required.add("_patch201.big")
        if "_patch201ini.big" in archives:
            required.add("_patch201ini.big")
        else:
            official = next(layout for layout in policy["layouts"]["others"] if layout["id"] == "ea-official-patch")
            policy["archives"].extend(official["replace"])
    else:
        required.add("_patch103.big")
    pins = {a["path"].lower(): a for a in policy["archives"]}
    for name in sorted(required):
        if name not in archives:
            raise ValueError(f"Missing {edition} archive {name} in {directory}")
        path = archives[name]
        pin = pins[name]
        with path.open("rb") as f:
            if path.stat().st_size != pin["size"] or hashlib.file_digest(f, "md5").hexdigest() != pin["md5"]:
                raise ValueError(f"{path}: does not match the {version} retail archive")


def check_destination(path: Path, installs: list[Path], *, report=False):
    dest = path.resolve()
    if (path.is_symlink() or dest == Path(dest.anchor) or Path.home().resolve().is_relative_to(dest)
            or REPO_ROOT.is_relative_to(dest)
            or (dest.is_relative_to(REPO_ROOT) and not dest.is_relative_to(REPO_ROOT / "workspace"))
            or any(dest.is_relative_to(p.resolve()) or p.resolve().is_relative_to(dest) for p in installs)):
        raise ValueError(f"Unsafe output path: {path}")
    if report and dest.exists() and (not dest.is_file() or dest.stat().st_nlink != 1):
        raise ValueError(f"Unsafe report path: {path}")
    if not report and dest.exists():
        if not dest.is_dir():
            raise ValueError(f"Output is not a directory: {path}")
        if any(dest.iterdir()):
            marker = dest / MARKER
            if marker.is_symlink() or not marker.is_file():
                raise ValueError(f"Refusing to replace unowned directory: {path}")
            try:
                info = json.loads(marker.read_text(encoding="utf-8"))
            except ValueError as error:
                raise ValueError(f"Invalid Christmas pack marker: {marker}") from error
            if (not isinstance(info, dict) or info.get("format") != FORMAT or info.get("edition") not in ("rotwk", "bfme2")
                    or not isinstance(info.get("complete"), bool)
                    or not isinstance(info.get("files"), dict) or not info["files"]):
                raise ValueError(f"Invalid Christmas pack marker: {marker}")
    return dest


def _exchange(source: Path, dest: Path):
    if not dest.exists():
        source.rename(dest)
        return
    # Non-empty directories cannot be replaced with os.replace(). Use a
    # single filesystem operation wherever directory exchange is available.
    libc = ctypes.CDLL(None, use_errno=True) if os.name == "posix" else None
    if sys.platform.startswith("linux") and hasattr(libc, "renameat2"):
        rc = libc.renameat2(-100, os.fsencode(source), -100, os.fsencode(dest), 2)  # RENAME_EXCHANGE
    elif sys.platform == "darwin":
        rc = libc.renamex_np(os.fsencode(source), os.fsencode(dest), 2)  # RENAME_SWAP
    else:
        # Never leave a live pack missing between two renames.
        if any(dest.iterdir()):
            raise ValueError(f"Atomic directory exchange unavailable. Move {dest} aside and rerun.")
        dest.rmdir()
        source.rename(dest)
        return
    if rc:
        err = ctypes.get_errno()
        raise OSError(err, os.strerror(err), dest)


@contextmanager
def pack_directory(out: Path, edition: str, partial: bool):
    out.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=out.parent, prefix=".christmas-") as temp:
        folder = Path(temp)
        yield folder
        files = {f.relative_to(folder).as_posix(): f.stat().st_size
                 for sub in ("models", "textures") for f in sorted((folder / sub).iterdir())}
        if not any(f.startswith("models/") for f in files) or not all(files.values()):
            raise ValueError("Christmas pack has no models or contains empty files.")
        if not partial and not any(f.startswith("textures/") for f in files):
            raise ValueError("Christmas pack has no textures.")
        marker = {"format": FORMAT, "edition": edition, "complete": not partial, "files": files}
        (folder / MARKER).write_text(json.dumps(marker), encoding="utf-8")
        if check_destination(out, []) != out:
            raise ValueError(f"Output location changed during build: {out}")
        _exchange(folder, out)
