"""The release audit reads a tree's .gitmodules (autorelease.link_problems). It wrote the file to a temporary file for git to read while Python still
held it open; Windows refuses git that, so every audit there failed with ".gitmodules cannot be read". These tests run on every system (the rest of
the audit's tests, test_autorelease.py, need a POSIX host)."""
from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import autorelease  # noqa: E402

COMMIT = "1" * 40
GOOD = '[submodule "engine/dep"]\n\tpath = engine/dep\n\turl = https://example.org/dep\n'


@pytest.fixture
def problems(tmp_path, monkeypatch):
    """link_problems of a tree with the approved submodule engine/dep and the .gitmodules given"""
    approved = tmp_path / "subs.txt"
    approved.write_text(f"{COMMIT}  engine/dep  https://example.org/dep\n", encoding="utf-8")
    monkeypatch.setattr(autorelease, "SUBMODULES", approved)
    repo = tmp_path / "repo"
    subprocess.run(["git", "init", "-q", str(repo)], check=True)

    def read(text: str) -> list[str]:
        blob = subprocess.run(["git", "-C", str(repo), "hash-object", "-w", "--stdin"], input=text.encode(), capture_output=True, check=True)
        return autorelease.link_problems(str(repo), [("100644", "blob", blob.stdout.decode().strip(), ".gitmodules"),
                                                     ("160000", "commit", COMMIT, "engine/dep")])
    return read


def test_the_approved_submodule_passes(problems):
    assert problems(GOOD) == []


def test_no_file_that_python_holds_open_is_handed_to_git(problems, monkeypatch):
    """Windows' rule on every system: git cannot read a temporary file while Python has it open"""
    real = tempfile.NamedTemporaryFile

    class Locked:
        def __init__(self, *args, **kwargs):
            self.file = real(*args, **kwargs)
            self.name = self.file.name + os.sep + "locked"  # git cannot open it

        def __enter__(self):
            self.file.__enter__()
            return self

        def __exit__(self, *exc):
            return self.file.__exit__(*exc)

        def __getattr__(self, name):
            return getattr(self.file, name)
    monkeypatch.setattr(tempfile, "NamedTemporaryFile", Locked)
    assert problems(GOOD) == []


def test_a_gitmodules_git_cannot_parse_is_a_problem(problems):
    assert problems("[submodule\n") == [".gitmodules cannot be read", "a submodule without its .gitmodules entry: engine/dep"]


def test_another_url_is_a_problem(problems):
    assert problems(GOOD.replace("org/dep", "org/other")) == [
        ".gitmodules declares a submodule that subs.txt does not approve (path and url): engine/dep"]
