"""Synthetic BIG files and disposable output directories. No installed games."""
import json
import struct
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_christmas_pack as build
import pack_files
from w3dlib import RetailBigIndex


def archive():
    return b"BIG4" + struct.pack("<I", 27) + struct.pack(">IIII", 1, 26, 26, 1) + b"x\0!"


@pytest.mark.parametrize(("offset", "value"), [
    (0, b"BAD!"), (4, b"\0"), (11, b"\2"), (15, b"\x10"), (15, b"\x1c"),
    (19, b"\x19"), (19, b"\x1c"), (23, b"\2"), (24, b"\0"), (25, b"x"),
])
def test_reject_bad_big(tmp_path, offset, value):
    raw = bytearray(archive())
    raw[offset:offset + len(value)] = value
    (tmp_path / "broken.big").write_bytes(raw)
    with pytest.raises(ValueError, match="broken.big"):
        RetailBigIndex([tmp_path])


def test_unicode_archive(tmp_path):
    (tmp_path / "雪.big").write_bytes(archive())
    assert RetailBigIndex([tmp_path]).read_path("x") == b"!"


def test_missing_environment(monkeypatch, tmp_path, capsys):
    for key in ("ROTWK_INSTALL", "BFME2_INSTALL"):
        monkeypatch.delenv(key, raising=False)
    monkeypatch.setattr(sys, "argv", ["build", "--only", "^$", "--out", str(tmp_path / "new")])
    with pytest.raises(SystemExit):
        build.main()
    assert "BFME2_INSTALL" in capsys.readouterr().err
    assert list(tmp_path.iterdir()) == []


def test_bad_source_before_output(monkeypatch, tmp_path, capsys):
    src = tmp_path / "source"
    src.mkdir()
    for name in ("ini.big", "w3d.big"):
        (src / name).write_bytes(b"BIG4")
    monkeypatch.setattr(sys, "argv", ["build", "--bfme2-only", "--bfme2", str(src), "--out", str(tmp_path / "new")])
    with pytest.raises(SystemExit):
        build.main()
    assert ".big" in capsys.readouterr().err
    assert not (tmp_path / "new").exists()
    for p in src.iterdir():
        p.write_bytes(archive())
    with pytest.raises(SystemExit):
        build.main()
    assert ".big" in capsys.readouterr().err
    assert not (tmp_path / "new").exists()


def test_guard_destination(tmp_path):
    src = tmp_path / "install"
    src.mkdir()
    for target in (src, src / "new", tmp_path, Path.home(), Path.cwd().anchor,
                   pack_files.REPO_ROOT, pack_files.REPO_ROOT / "godot" / "pack"):
        with pytest.raises(ValueError, match="Unsafe"):
            build.check_destination(Path(target), [src])
    out = tmp_path / "old"
    out.mkdir()
    sentinel = out / "other"
    sentinel.write_text("keep")
    with pytest.raises(ValueError, match="unowned"):
        build.check_destination(out, [src])
    marker = out / pack_files.MARKER
    for invalid in ("{", "{}", '{"format":"openbfme.christmas-pack 1","edition":"rotwk","files":{"a":1}}'):
        marker.write_text(invalid)
        with pytest.raises(ValueError, match="Invalid Christmas pack marker"):
            build.check_destination(out, [src])
    assert sentinel.read_text() == "keep"


def test_transaction_and_inventory(tmp_path):
    out = tmp_path / "pack"
    out.mkdir()
    for name in ("one", "two"):
        if name == "two" and sys.platform not in ("linux", "darwin"):
            with pytest.raises(ValueError, match="Atomic directory exchange"):
                pack_files._exchange(tmp_path / "absent", out)
            break
        with build.pack_directory(out, "rotwk", False) as directory:
            (directory / "models").mkdir()
            (directory / "models" / name).write_bytes(b"abc")
            (directory / "textures").mkdir()
            (directory / "textures" / "image.png").write_bytes(b"1234")
        marker = json.loads((out / pack_files.MARKER).read_text())
        assert marker["edition"] == "rotwk"
        assert marker["files"] == {"models/" + name: 3, "textures/image.png": 4}
        assert [p.name for p in (out / "models").iterdir()] == [name]
        build.check_destination(out, [])
    with pytest.raises(RuntimeError, match="interrupted"):
        with build.pack_directory(out, "bfme2", False) as directory:
            (directory / "partial").write_text("new")
            raise RuntimeError("interrupted")
    assert next((out / "models").iterdir()).read_bytes() == b"abc"
    assert json.loads((out / pack_files.MARKER).read_text()) == marker
    assert list(tmp_path.iterdir()) == [out]


def test_partial_inventory_and_failed_exchange(tmp_path, monkeypatch):
    out = tmp_path / "target"
    with build.pack_directory(out, "bfme2", True) as stage:
        (stage / "models").mkdir()
        (stage / "models/unit.w3d").write_bytes(b"abc")
        (stage / "textures").mkdir()
    marker = (out / pack_files.MARKER).read_bytes()
    assert not json.loads(marker)["complete"]

    def reject(source, dest):
        raise OSError("busy")

    monkeypatch.setattr(pack_files, "_exchange", reject)
    with pytest.raises(OSError, match="busy"):
        with build.pack_directory(out, "rotwk", True) as stage:
            (stage / "models").mkdir()
            (stage / "models/new.w3d").write_bytes(b"new")
            (stage / "textures").mkdir()
    assert (out / pack_files.MARKER).read_bytes() == marker
    assert (out / "models/unit.w3d").read_bytes() == b"abc"
    assert list(tmp_path.iterdir()) == [out]
