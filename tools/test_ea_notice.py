# OpenBFME. GPL-3.0.
"""A file of engine/src that says it is a port of Zero Hour carries Electronic Arts' notice in its first lines (NOTICE; the GPL and EA's additional terms ask to keep it)."""

import pathlib
import re

ENGINE = pathlib.Path(__file__).resolve().parents[1] / "engine/src"
NOTICE = re.compile(r"Derived from Command & Conquer Generals Zero Hour, \(c\) (2001-2003 )?Electronic Arts Inc\.")
# "Port of ZH GameEngine/...", "ported from ZH ...", "Derived from ... Zero Hour"; not "Ported from the RotWK binary. ZH has no such class", "(no ZH donor ..."
PORT = re.compile(r"\b(?:port|ported|derived|translated)\b(?:(?!\bno\b)[^\n]){0,80}?\b(?:ZH|Zero Hour)\b(?! has no\b)", re.I)


def lacks_notice(text):
    lines = text.split("\n")
    return bool(PORT.search("\n".join(lines[:40]))) and not NOTICE.search("\n".join(lines[:3]))


def test_a_port_is_told_from_a_comparison():
    line = "// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0."
    port = "// Port of ZH GameEngine/Include/Common/INI.h with the BFME changes"
    assert lacks_notice(f"// OpenBFME. GPL-3.0.\n//\n{port}\n")
    assert lacks_notice(f"// OpenBFME. GPL-3.0.\n//\n{port}\n//\n{line}\n")  # too far down
    assert not lacks_notice(f"// OpenBFME. GPL-3.0.\n{line}\n//\n{port}\n")
    assert lacks_notice("// OpenBFME. Derived from Command & Conquer Generals Zero Hour (c) EA, GPL-3.0.\n")
    for other in ("Ported from the RotWK 2.01 binary (caveat S-001). ZH has no such class.", "A 1:1 port (no BFME2 / ZH donor: new in RotWK)", "RotWK adds a bone to what ZH draws"):
        assert not lacks_notice(f"// OpenBFME. GPL-3.0.\n// {other}\n")


def test_every_port_of_zero_hour_carries_the_notice():
    files = [p for p in sorted(ENGINE.rglob("*")) if p.suffix in (".cpp", ".h", ".inl", ".inc")]
    assert files
    assert [str(p.relative_to(ENGINE)) for p in files if lacks_notice(p.read_text(encoding="utf-8", errors="replace"))] == []
