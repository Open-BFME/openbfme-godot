"""Unit tests for tools/release/run_doctest_parallel.py."""
from __future__ import annotations

import os
from pathlib import Path
import stat
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import run_doctest_parallel as rdp  # noqa: E402


def _make_fake_doctest(tmp_path: Path, body: str) -> Path:
    script = tmp_path / "fake_doctest.py"
    script.write_text(body, encoding="utf-8")
    if os.name == "nt":
        wrapper = tmp_path / "fake_doctest.cmd"
        wrapper.write_text(f'@echo off\n"{sys.executable}" "{script}" %*\n', encoding="utf-8")
        return wrapper
    wrapper = tmp_path / "fake_doctest.sh"
    wrapper.write_text(f'#!/usr/bin/env sh\nexec "{sys.executable}" "{script}" "$@"\n', encoding="utf-8")
    wrapper.chmod(wrapper.stat().st_mode | stat.S_IEXEC)
    return wrapper


def test_make_chunks_partitions_contiguously_without_gaps():
    assert rdp.make_chunks(0, 4) == []
    assert rdp.make_chunks(3, 8) == [(1, 1), (2, 2), (3, 3)]
    chunks = rdp.make_chunks(100, 16)
    assert len(chunks) == 16
    assert chunks[0][0] == 1 and chunks[-1][1] == 100
    for prev, nxt in zip(chunks, chunks[1:]):
        assert prev[1] + 1 == nxt[0]


def test_split_sfe_handles_equals_and_separate_forms():
    rest, sfe = rdp.split_sfe(["-tc=*foo*", "-sfe=*a.cpp,*b.cpp", "--source-file-exclude", "*c.cpp", "--no-colors"])
    assert rest == ["-tc=*foo*", "--no-colors"]
    assert sfe == ["*a.cpp", "*b.cpp", "*c.cpp"]


def test_parallel_and_serial_execution_respects_caller_exclusions_and_isolates_tmpdirs(tmp_path: Path, capsys):
    log_dir = tmp_path / "calls"
    log_dir.mkdir()
    fake = _make_fake_doctest(
        tmp_path,
        f"""
import os, sys, uuid
from pathlib import Path
args = sys.argv[1:]
Path({str(log_dir)!r}, f"call-{{uuid.uuid4().hex}}.txt").write_text(
    " ".join(args) + "\\nTMP=" + os.environ.get("TMPDIR", "") + "\\n", encoding="utf-8"
)
sf = [a.split("=", 1)[1] for a in args if a.startswith("-sf=")]
if "--count" in args:
    if sf:
        print("[doctest] unskipped test cases passing the current filters: 2")
    else:
        print("[doctest] unskipped test cases passing the current filters: 10")
    sys.exit(0)
if sf:
    print("[doctest] test cases: 2 | 2 passed | 0 failed | 0 skipped")
    print("[doctest] assertions: 7 | 7 passed | 0 failed |")
    sys.exit(0)
first = int([a.split("=", 1)[1] for a in args if a.startswith("--first=")][0])
last = int([a.split("=", 1)[1] for a in args if a.startswith("--last=")][0])
asserts = (last - first + 1) * 3
print("[doctest] test cases: 10 | 10 passed | 0 failed | 0 skipped")
print(f"[doctest] assertions: {{asserts}} | {{asserts}} passed | 0 failed |")
""",
    )
    # Caller already excludes *net1.cpp and *wild*; *net2.cpp runs serially with caller -sfe forwarded.
    rc = rdp.main(["--jobs", "2", "--chunks-per-job", "2", "--serial-files", "*net1.cpp,*net2.cpp", str(fake), "--", "-sfe=*net1.cpp,*wild*"])
    assert rc == 0
    out = capsys.readouterr().out
    assert "10 parallel + 2 serial test cases (37 assertions)" in out
    calls = [p.read_text(encoding="utf-8").splitlines() for p in log_dir.glob("*.txt")]
    arg_lines = [c[0] for c in calls]
    assert any("-sfe=*net1.cpp,*wild*,*net2.cpp" in c for c in arg_lines)
    assert any("-sf=*net2.cpp" in c and "-sfe=*net1.cpp,*wild*" in c for c in arg_lines)
    assert not any("-sf=*net1.cpp" in c for c in arg_lines)
    shard_tmps = [c[1] for c in calls if "--first=" in c[0]]
    assert len(shard_tmps) == 4 and len(set(shard_tmps)) == 4


def test_fails_closed_on_shard_failure_mismatch_zero_tests_or_range_flags(tmp_path: Path):
    fake_fail = _make_fake_doctest(
        tmp_path,
        """
import sys
args = sys.argv[1:]
if "--count" in args:
    print("[doctest] unskipped test cases passing the current filters: 6")
    sys.exit(0)
if "--first=4" in args:
    print("ERROR: boom")
    sys.exit(1)
print("[doctest] test cases: 6 | 6 passed | 0 failed | 0 skipped")
print("[doctest] assertions: 3 | 3 passed | 0 failed |")
""",
    )
    assert rdp.main(["--jobs", "2", "--chunks-per-job", "1", str(fake_fail)]) == 1
    for bad_flag in ("--first=1", "-first=1", "--f=1", "--dt-first=1", "-dt-l=3", "--last=2"):
        assert rdp.main(["--jobs", "2", str(fake_fail), "--", bad_flag]) == 2

    fake_mismatch = _make_fake_doctest(
        tmp_path,
        """
import sys
args = sys.argv[1:]
if "--count" in args:
    print("[doctest] unskipped test cases passing the current filters: 6")
    sys.exit(0)
print("[doctest] test cases: 5 | 5 passed | 0 failed | 0 skipped")
print("[doctest] assertions: 3 | 3 passed | 0 failed |")
""",
    )
    assert rdp.main(["--jobs", "2", "--chunks-per-job", "1", str(fake_mismatch)]) == 1

    fake_zero = _make_fake_doctest(
        tmp_path,
        """
print("[doctest] unskipped test cases passing the current filters: 0")
""",
    )
    assert rdp.main(["--jobs", "2", str(fake_zero)]) == 1
