"""The Christmas download: make_patch.py writes it, launcher/scripts/core/christmas_patch.gd builds the models from it. Invented game files only."""
import json
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys

import pytest

REPO = Path(__file__).resolve().parents[2]
LAUNCHER = REPO / "launcher"
sys.path.insert(0, str(REPO / "tools/christmas_w3d"))
import make_patch  # noqa: E402
from w3dlib import RetailBigIndex  # noqa: E402

GODOT = os.environ.get("GODOT") or shutil.which("godot")
needs_godot = pytest.mark.skipif(not GODOT, reason="SKIP Christmas patch launcher tests: Godot not found (set GODOT)")
MARKER = make_patch.MARKER


def big(path: Path, files: dict[str, bytes]):
    start = 16 + sum(9 + len(n) for n in files)
    table, data = b"", b""
    for name, body in files.items():
        table += struct.pack(">II", start + len(data), len(body)) + name.encode() + b"\0"
        data += body
    path.write_bytes(b"BIGF" + struct.pack("<I", start + len(data)) + struct.pack(">II", len(files), start) + table + data)


def noise(seed: int, size: int) -> bytes:
    return random.Random(seed).randbytes(size)


@pytest.fixture
def world(tmp_path):
    """Two game folders, a finished pack and its patch"""
    rotwk, bfme2 = tmp_path / "RotWK", tmp_path / "BFME2"
    rotwk.mkdir(), bfme2.mkdir()
    stale, soldier, tree = noise(1, 4000), noise(2, 6000), noise(3, 3000)
    big(bfme2 / "W3D.big", {"Art\\W3D\\gu\\GUSoldier.w3d": stale, "art\\w3d\\pt\\pttree.w3d": tree, "data\\other.ini": b"x" * 50})
    big(rotwk / "_patch201.big", {"art\\w3d\\gu\\gusoldier.w3d": soldier})
    pack = tmp_path / "pack"
    (pack / "models").mkdir(parents=True), (pack / "textures").mkdir()
    (pack / "models/gusoldier.w3d").write_bytes(soldier[:2000] + noise(4, 700) + soldier[2000:] + b"hat")
    (pack / "models/pttree.w3d").write_bytes(noise(5, 900))  # nothing of the original is left
    (pack / "textures/xm_hat.png").write_bytes(noise(6, 500))
    (pack / "README.txt").write_text("Middle-earth Christmas\n")
    files = {p.relative_to(pack).as_posix(): p.stat().st_size for p in sorted(pack.glob("*/*"))}
    (pack / MARKER).write_text(json.dumps({"format": "openbfme.christmas-pack 1", "edition": "rotwk", "complete": True, "files": files}))
    patch = tmp_path / "christmas.obpatch"
    make_patch.write_patch(pack, RetailBigIndex([rotwk, bfme2]), patch, "deflate")
    user = tmp_path / "user"
    user.mkdir()
    return tmp_path


def run(world, *extra):
    env = dict(os.environ, HOME=str(world), XDG_DATA_HOME=str(world / "data"), XDG_CONFIG_HOME=str(world / "config"),
               XDG_CACHE_HOME=str(world / "cache"))
    r = subprocess.run([GODOT, "--headless", "--path", str(LAUNCHER), "--script", "res://tests/christmas_patch_test.gd", "--",
                        str(world / "christmas.obpatch"), str(world / "user"), str(world / "RotWK"), str(world / "BFME2"), *extra],
                       capture_output=True, text=True, timeout=60, env=env)
    assert "SCRIPT ERROR" not in r.stderr, r.stderr
    line, = [x for x in r.stdout.splitlines() if x.startswith("CHRISTMAS PATCH ")]
    return json.loads(line.removeprefix("CHRISTMAS PATCH "))


def tree(folder: Path) -> dict[str, bytes]:
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob("*") if p.is_file()}


def installed(world) -> Path:
    return world / "user/openbfme-mod-packs/christmas"


def test_the_patch_holds_no_game_data(world):
    raw = make_patch.zlib.decompress
    data = (world / "christmas.obpatch").read_bytes()
    sizes = struct.unpack_from("<6I", data, len(make_patch.MAGIC))
    at = len(make_patch.MAGIC) + 24 + sizes[0] + sizes[2]
    new = raw(data[at:])
    assert len(new) == sizes[5]
    for source in (noise(1, 4000), noise(2, 6000), noise(3, 3000)):
        assert not any(source[i:i + 32] in new for i in range(len(source) - 32))


def new_bytes(ops, new):
    at = 0
    for insert, _, _ in ops:
        yield new[at:at + insert]
        at += insert


@pytest.mark.parametrize("name", (0, 1, 2, 3))
@pytest.mark.parametrize("size", (8, 12, 32))
def test_reordered_points_are_not_new(name, size):
    """The mod's builder drops and reorders points: each of them still has to come from the player's file"""
    points = [noise(100 + i, size) for i in range(100)]
    source = b"n" * name + b"".join(points)
    target = b"head" + b"".join(reversed(points)) + noise(7, 50) + b"".join(points[::3])
    ops, new = make_patch.diff(source, target)
    assert make_patch.apply(source, ops, new) == target
    assert not any(p in part for p in points for part in new_bytes(ops, new))
    assert 54 <= len(new) < 80, "what is ours, and at most a few bytes around it"


def test_an_incomplete_pack_makes_no_patch(world):
    (world / "pack/textures/xm_hat.png").unlink()
    with pytest.raises(ValueError, match="do not match its list"):
        make_patch.write_patch(world / "pack", RetailBigIndex([world / "RotWK", world / "BFME2"]), world / "x", "deflate")


@needs_godot
@pytest.mark.parametrize("how", ("deflate", "zstd"))
def test_the_launcher_builds_the_same_pack(world, how):
    if how == "zstd":
        pytest.importorskip("compression.zstd", reason="needs Python 3.14")
        make_patch.write_patch(world / "pack", RetailBigIndex([world / "RotWK", world / "BFME2"]), world / "christmas.obpatch", how)
    r = run(world)
    assert r["ok"], r
    assert r["steps"] >= 5
    size = sum(len(x) for x in tree(world / "pack").values())
    assert r["progress"] == [size, size], "the window shows megabytes"
    assert tree(installed(world)) == tree(world / "pack")
    assert [p.name for p in installed(world).parent.iterdir()] == ["christmas"]
    assert run(world)["ok"], "a second download replaces the first"
    assert tree(installed(world)) == tree(world / "pack")


@needs_godot
@pytest.mark.parametrize("case", ("changed game file", "damaged patch", "cut patch", "cancel", "late cancel", "foreign folder", "link", "own files",
                                  "own hidden file", "playing", "no switch"))
def test_a_failure_leaves_everything_as_it_was(world, case):
    dest = installed(world)
    patch = world / "christmas.obpatch"
    extra = []
    if case == "foreign folder":
        dest.mkdir(parents=True)
        (dest / "mine.txt").write_text("keep")
    elif case == "link":
        dest.parent.mkdir()
        (world / "elsewhere").mkdir()
        dest.symlink_to(world / "elsewhere")
    else:
        assert run(world)["ok"]
    if case == "own files":
        (dest / "models/mine.w3d").write_text("keep")
    elif case == "own hidden file":
        (dest / ".notes").write_text("keep")
    before = tree(world / "user")
    if case == "changed game file":
        big(world / "RotWK/_patch201.big", {"art\\w3d\\gu\\gusoldier.w3d": noise(9, 6000)})
    elif case == "damaged patch":
        data = bytearray(patch.read_bytes())
        data[-40] ^= 0xFF
        patch.write_bytes(data)
    elif case == "cut patch":
        patch.write_bytes(patch.read_bytes()[:-10])
    elif case == "cancel":
        extra = ["--cancel"]
    elif case == "late cancel":
        extra = ["--cancel-late"]
    elif case == "playing":
        extra = ["--playing"]
    elif case == "no switch":
        extra = ["--no-switch"]
    r = run(world, *extra)
    assert not r["ok"] and r["error"], r
    assert r["kind"] == ("stopped" if "cancel" in case else "failed")
    if case == "changed game file":
        assert "gusoldier.w3d" in r["error"]
    assert tree(world / "user") == before
    assert not list((world / "user/openbfme-mod-packs").glob(".christmas-*"))


@needs_godot
def test_an_interrupted_swap_is_taken_back(world):
    assert run(world)["ok"]
    old = installed(world).with_name(".christmas-old")
    installed(world).rename(old)
    (world / "christmas.obpatch").write_bytes(b"broken")
    assert not run(world)["ok"]
    assert tree(installed(world)) == tree(world / "pack"), "also when the new download is no good"
    shutil.copytree(world / "pack", world / "copy")
    make_patch.write_patch(world / "copy", RetailBigIndex([world / "RotWK", world / "BFME2"]), world / "christmas.obpatch", "deflate")
    assert run(world)["ok"]
    assert tree(installed(world)) == tree(world / "pack") and not old.exists()


@needs_godot
def test_leftovers_keep_what_is_not_ours(world):
    """Folders with our staging names, but with files and links of the player in them"""
    packs = world / "user/openbfme-mod-packs"
    outside = world / "outside"
    outside.mkdir()
    (outside / "gusoldier.w3d").write_text("keep")
    for name in (".christmas-new", ".christmas-old"):
        (packs / name).mkdir(parents=True)
        (packs / name / "diary.txt").write_text("keep")
        (packs / name / "models").symlink_to(outside)
        (packs / name / "textures").mkdir()
        (packs / name / "textures/left.png").write_text("ours")
    assert run(world)["ok"]
    assert tree(installed(world)) == tree(world / "pack")
    assert (outside / "gusoldier.w3d").read_text() == "keep"
    for name in (".christmas-new", ".christmas-old"):
        assert (packs / name / "diary.txt").read_text() == "keep" and (packs / name / "models").is_symlink()
        assert not (packs / name / "textures").exists()


@needs_godot
def test_a_file_manager_leftover_is_no_obstacle(world):
    assert run(world)["ok"]
    (installed(world) / ".DS_Store").write_bytes(b"x")
    (installed(world) / "models/Thumbs.db").write_bytes(b"x")
    (installed(world) / "models/gusoldier.w3d").write_bytes(b"damaged")
    assert run(world)["ok"]
    assert tree(installed(world)) == tree(world / "pack")


@needs_godot
@pytest.mark.skipif(os.name == "nt" or (hasattr(os, "geteuid") and os.geteuid() == 0), reason="SKIP needs folder permissions")
@pytest.mark.parametrize("which", ("packs", "pack"))
def test_a_folder_without_permission_is_an_error(world, which):
    assert run(world)["ok"]
    folder = installed(world) if which == "pack" else installed(world).parent
    folder.chmod(0)
    try:
        r = run(world)
    finally:
        folder.chmod(0o755)
    assert not r["ok"] and r["error"]
    assert tree(installed(world)) == tree(world / "pack")
