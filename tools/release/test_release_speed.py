"""The parts of a release build that run at the same time or are left out (docs/RELEASE.md, "How long the GitHub builds take"): each must
still fail when one of them fails, and what is left out must not be part of what a release ships."""
from __future__ import annotations

import hashlib
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(HERE))
import make_archive  # noqa: E402
import seal_package  # noqa: E402

pytestmark = pytest.mark.skipif(sys.platform == "win32", reason="POSIX shell scripts")


def bash(script: str, **kw) -> subprocess.CompletedProcess:
    return subprocess.run(["bash", "-euo", "pipefail", "-c", script], capture_output=True, text=True, **kw)


# ---- build_windows.sh --no-tests -----------------------------------------------------------------------------------------------------

def windows_commands(tmp_path: Path, *args: str) -> tuple[subprocess.CompletedProcess, list[list[str]]]:
    """build_windows.sh in a copied tree with a stand-in toolchain and cmake; the cmake calls it made"""
    root, bins, win = tmp_path / "repo", tmp_path / "bin", tmp_path / "win"
    shutil.rmtree(tmp_path, ignore_errors=True)
    (root / "tools/release").mkdir(parents=True)
    script = root / "tools/release/build_windows.sh"
    shutil.copy2(HERE / "build_windows.sh", script)
    tag, name = (re.search(rf"^LLVM_MINGW_{k}=(.*)$", script.read_text(), re.M)[1] for k in ("TAG", "NAME"))
    clang = win / name.replace("${LLVM_MINGW_TAG}", tag) / "bin/x86_64-w64-mingw32-clang++"
    clang.parent.mkdir(parents=True)
    bins.mkdir()
    dll = root / "godot/bin/openbfme.windows.template_debug.x86_64"
    dll.parent.mkdir(parents=True)
    log = tmp_path / "cmake.log"
    tools = {clang: "exit 0", bins / "git": "echo 1700000000", bins / "python3": "exit 0",   # the PDB and audit tools have their own tests
             bins / "cmake": f"printf '%s\\n' \"$*\" >> '{log}'\ncase \"$1\" in --build) touch '{dll}.dll' '{dll}.pdb' ;; esac"}
    for path, body in tools.items():
        path.write_text(f"#!/bin/sh\n{body}\n")
        path.chmod(0o755)
    env = {**os.environ, "PATH": f"{bins}:{os.environ['PATH']}", "OPENBFME_WIN_DIR": str(win), "JOBS": "4"}
    r = subprocess.run(["bash", str(script), *args], capture_output=True, text=True, env=env)
    return r, [line.split() for line in log.read_text().splitlines()] if log.exists() else []


def test_no_tests_builds_the_same_extension_and_nothing_else(tmp_path):
    full, (configure, build) = windows_commands(tmp_path / "t", "--no-export")
    assert full.returncode == 0, full.stderr
    assert build[build.index("--target") + 1:] == ["openbfme_tests", "openbfme_peer", "openbfme"]
    assert "openbfme_tests.exe" in full.stdout
    lean, (lean_configure, lean_build) = windows_commands(tmp_path / "t", "--no-tests", "--no-export")
    assert lean.returncode == 0, lean.stderr
    assert lean_configure == configure, "the same configure: the extension's compile and link commands are the same"
    assert lean_build[lean_build.index("--target") + 1:] == ["openbfme"]
    assert "openbfme_tests.exe" not in lean.stdout and "template_debug.x86_64.dll" in lean.stdout
    both, commands = windows_commands(tmp_path / "t", "--tests-only", "--no-tests")
    assert both.returncode == 2 and commands == [] and "nothing to build" in both.stderr


def test_the_release_workflow_builds_and_uploads_the_windows_extension_alone():
    yaml = pytest.importorskip("yaml")
    job = yaml.safe_load((REPO / ".github/workflows/release-package.yml").read_text())["jobs"]["windows"]
    build, = (s["run"] for s in job["steps"] if "build_windows.sh" in s.get("run", ""))
    assert "tools/release/build_windows.sh --no-tests --no-export" in build
    copied = re.findall(r'^\s*cp (\S+) "\$RUNNER_TEMP/out/"$', build, re.M)
    assert copied == ["godot/bin/openbfme.windows.template_debug.x86_64.dll"], "no test program leaves this job, so none is built"


# ---- release.yml's Godot download ------------------------------------------------------------------------------------------------------

def test_a_failed_or_damaged_download_fails_its_step():
    """bash -e ignores a failed background command; the step waits for each one by its process id, and every file is hashed after"""
    yaml = pytest.importorskip("yaml")
    seen = 0
    for name in ("release.yml", "release-package.yml"):
        for job in yaml.safe_load((REPO / ".github/workflows" / name).read_text())["jobs"].values():
            for run in (s.get("run", "") for s in job.get("steps", [])):
                files = re.findall(r"^\s*curl \S+ (\S+) .*?&\s*(\w+)=\$!$", run, re.M)
                assert len(files) == len(re.findall(r"^\s*curl ", run, re.M)), f"{name}: a download the step does not wait for"
                for file, pid in files:
                    assert re.search(rf'^\s*wait "\${pid}"$', run, re.M), f"{name}: {file}'s download is not waited for"
                    assert re.search(rf"[0-9a-f]{{64,128}}  {re.escape(file)}\b", run), f"{name}: {file} has no pinned hash"
                seen += len(files)
    assert seen == 5


# ---- background_jobs.sh ----------------------------------------------------------------------------------------------------------------

JOBS = f". '{HERE}/background_jobs.sh'\n"


def test_a_failed_job_fails_its_wait_and_the_run(tmp_path):
    r = bash(JOBS + f"""
        work() {{ echo "in $1"; [ "$1" != bad ] || return 7; }}
        start_job '{tmp_path}/good.log' work good; good=$JOB
        start_job '{tmp_path}/bad.log' work bad; bad=$JOB
        wait_job "$good"; echo "good 0"
        status=0; wait_job "$bad" || status=$?; echo "bad $status"
        echo "left:$(echo $BACKGROUND_JOBS)"
        start_job '{tmp_path}/bad2.log' work bad; wait_job "$JOB"
        echo "not reached"
    """)
    assert (r.returncode, r.stdout) == (7, "good 0\nbad 7\nleft:\n"), r.stderr
    assert (tmp_path / "good.log").read_text() == "in good\n"


def test_a_failing_command_inside_a_job_stops_the_job(tmp_path):
    """set -e holds inside a job: a check that fails in the middle is not followed by the archive"""
    r = bash(JOBS + f"work() {{ false; echo archived; }}\nstart_job '{tmp_path}/log' work\nwait_job \"$JOB\" || echo failed")
    assert (r.returncode, r.stdout, (tmp_path / "log").read_text()) == (0, "failed\n", ""), r.stderr


def test_a_job_has_no_input(tmp_path):
    r = bash(JOBS + f"start_job '{tmp_path}/log' cat\nwait_job \"$JOB\"\nread -r rest; echo \"kept $rest\"", input="the caller's\n")
    assert (r.returncode, r.stdout, (tmp_path / "log").read_text()) == (0, "kept the caller's\n", ""), r.stderr


def test_stop_jobs_ends_the_programs_a_job_started(tmp_path):
    """a run that fails must not leave a Godot or a rebuild writing into folders its EXIT trap removes"""
    child = tmp_path / "child"
    r = bash(JOBS + f"""
        trap stop_jobs EXIT
        start_job '{tmp_path}/log' bash -c 'sleep 60 & echo $! > "{child}"; wait'
        while [ ! -s '{child}' ]; do sleep 0.05; done
        exit 3
    """, timeout=30)
    assert r.returncode == 3, r.stderr
    pid = int(child.read_text())
    for _ in range(100):
        state = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
        if not state or state.startswith("Z"):
            return
        time.sleep(0.05)
    pytest.fail(f"the job's child {pid} still runs ({state})")


# ---- package.sh's self-verification ------------------------------------------------------------------------------------------------------

def package_folder(folder: Path, content: bytes = b"game") -> Path:
    top = folder.parent / f"{folder.name}-src" / "openbfme-v1.2.3-linux-x64"
    top.mkdir(parents=True)
    (top / "OpenBFME.pck").write_bytes(content)
    folder.mkdir()
    archive = folder / f"{top.name}.tar.gz"
    make_archive.tar_gz(top, archive, 1700000000)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    (folder / "SHA256SUMS-v1.2.3.txt").write_text(f"{digest}  {archive.name}\n")
    return folder


def test_the_self_verification_compares_the_rebuild_made_beside_the_packages(tmp_path):
    def verify(rebuilt: Path) -> subprocess.CompletedProcess:
        return subprocess.run([str(HERE / "package.sh"), "--verify", str(tmp_path / "out"), "--rebuilt", str(rebuilt)], capture_output=True, text=True)
    package_folder(tmp_path / "out")
    same = verify(package_folder(tmp_path / "same"))
    assert same.returncode == 0 and "VERIFY OK" in same.stdout, same.stdout + same.stderr
    other = verify(package_folder(tmp_path / "other", b"gamf"))
    assert other.returncode == 1 and "not byte for byte" in other.stderr and "OpenBFME.pck" in other.stdout
    (tmp_path / "none").mkdir()
    none = verify(tmp_path / "none")
    assert none.returncode == 1 and "the rebuild has no such file" in none.stdout
    itself = verify(tmp_path / "out")
    assert itself.returncode == 1 and "names the folder that is verified" in itself.stderr, "a folder is never compared with itself"


def test_only_package_sh_itself_passes_a_rebuild():
    """a verification that others ask for (the Deck's, a tester's) always rebuilds; the release never skips the self-verification"""
    names = subprocess.run(["git", "-C", str(REPO), "grep", "-lE", "--", r"--rebuilt|--no-self-verify", "tools", ".github"],
                           capture_output=True, text=True).stdout.split()
    assert set(names) <= {"tools/release/package.sh", "tools/release/test_release_speed.py"}
    calls = re.findall(r'^\s*"\$0" .*--rebuilt "\$REBUILD".*$', (HERE / "package.sh").read_text(), re.M)
    assert len(calls) == 1


# ---- seal_package.py -------------------------------------------------------------------------------------------------------------------

def test_archives_are_sealed_together_and_reported_in_order(tmp_path):
    secret = bytes(range(32))
    for suffix, ext, write in (("linux-x64", "tar.gz", make_archive.tar_gz), ("macos-arm64", "zip", make_archive.zip_file),
                               ("windows-x64", "zip", make_archive.zip_file)):
        top = tmp_path / "src" / f"openbfme-v1.2.3-{suffix}"
        top.mkdir(parents=True)
        (top / "VERSION").write_text("OpenBFME v1.2.3\n")
        (tmp_path / "pkg").mkdir(exist_ok=True)
        write(top, tmp_path / "pkg" / f"{top.name}.{ext}", 1700000000)
    pkg = tmp_path / "pkg"
    names = sorted(p.name for p in pkg.iterdir())
    (pkg / "SHA256SUMS-v1.2.3.txt").write_text("".join(f"{'0' * 64}  {n}\n" for n in names))
    before = {n: (pkg / n).read_bytes() for n in names}
    public = seal_package.as_signer(secret).public
    assert [p.split(":")[0] for p in seal_package.check(pkg, public, "o/r")] == names, "every unsealed archive is named, in order"
    assert seal_package.seal(pkg, secret, "o/r") == names
    assert seal_package.check(pkg, public, "o/r") == []
    sums = dict(line.split("  ")[::-1] for line in (pkg / "SHA256SUMS-v1.2.3.txt").read_text().splitlines())
    for n in names:
        assert sums[n] == hashlib.sha256((pkg / n).read_bytes()).hexdigest()
        seal_package.unseal(pkg / n, tmp_path / n)
        assert (tmp_path / n).read_bytes() == before[n]
    with pytest.raises(SystemExit, match="sealed already"):
        seal_package.seal(pkg, secret, "o/r")
