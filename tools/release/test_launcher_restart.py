"""Lane LAUNCHRESTART-1: an open launcher window closes and opens again by itself for a newer launcher (launcher/scripts/core/self_restart.gd),
with exported launchers against the local release server. The window runs headless with --screenshot (it quits once it has settled) and
--ui-restart (the restart comes first)."""
from __future__ import annotations

import hashlib
import json
import os
import signal
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import audit_package  # noqa: E402
import make_archive  # noqa: E402
import test_launcher as base  # noqa: E402

pytestmark = base.pytestmark
server = base.server
keys = base.keys
imported = base.imported
_remove_tmp_path = base._remove_tmp_path
launcher_builds = base.launcher_builds

CLOSES = "LAUNCHER this window closes; the launcher "


@pytest.fixture(scope="module")
def third_launcher(tmp_path_factory, keys):
    if not base._templates_ok():
        pytest.skip(f"SKIP self-update tests: the Godot 4.7.2 {base.PLATFORM} export template is not installed")
    return base.build_launcher(tmp_path_factory.mktemp("third") / "v0.4.0", "v0.4.0", keys["release"])


def installed_launcher(tmp_path: Path, launcher_builds, version: str = "v0.2.0") -> tuple[Path, Path]:
    inst = base.unpack_launcher(tmp_path / "inst", launcher_builds[version])
    return inst, inst / base.LAUNCHER_EXE


def publish(server, tmp_path: Path, keys, version: str, launcher: bytes) -> None:
    server.publish(version, base.release_files(tmp_path, version, keys["release"], launcher=launcher))


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def log_text(tmp_path: Path) -> str:
    log = base.data(tmp_path) / "launcher.log"
    return log.read_text(encoding="utf-8", errors="replace") if log.is_file() else ""


def wait_for_log(tmp_path: Path, text: str, timeout: float = 120) -> None:
    deadline = time.monotonic() + timeout
    while text not in log_text(tmp_path):
        assert time.monotonic() < deadline, f"no {text!r} in:\n{log_text(tmp_path)[-4000:]}"
        time.sleep(0.02)


def set_state(tmp_path: Path, line: str) -> None:
    state = base.data(tmp_path) / "state.cfg"
    state.parent.mkdir(parents=True, exist_ok=True)
    state.write_text(f"[launcher]\n\n{line}\n", encoding="utf-8")


def test_the_window_closes_and_opens_again_with_the_new_launcher(tmp_path, server, keys, launcher_builds):
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    set_state(tmp_path, 'reopen={"screen": "settings"}')   # as if the first window had been left on the Settings screen
    r = base.window(tmp_path, server, keys["release"], "--ui-restart", exe=exe)
    assert r.has("installed v0.3.0") and r.has("the launcher v0.3.0 is ready: this window closes and opens again"), r
    assert r.has("The launcher is updating to v0.3.0. It closes and opens again in a moment."), r
    assert r.has("replaced v0.2.0 by v0.3.0") and r.has("the new launcher v0.3.0 confirmed its start"), r
    assert r.out.count(CLOSES) == 1 and sha(exe) == base.exe_sha(launcher_builds["v0.3.0"]), r
    # the new window: open (it saved the screenshot), up to date, on the old window's screen
    assert r.has("LAUNCHER The launcher was updated to v0.3.0.") and r.has("ui status: Up to date."), r
    assert r.has("ui screen: settings"), r
    # an ordinary start later: the leftovers go, the screen is Play again and nothing restarts
    r = base.window(tmp_path, server, keys["release"], "--ui-restart", exe=exe)
    assert r.has("ui screen: play") and CLOSES not in r.out and base.leftovers(inst, tmp_path) == [], r


def test_a_second_update_reaches_the_same_open_window(tmp_path, server, keys, launcher_builds, third_launcher):
    """the window an update opened finds a still newer launcher before anything was started again: the leftovers of the first update
    (update/ and the journal) must not take the second one with them"""
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    with ThreadPoolExecutor(max_workers=1) as pool:
        run = pool.submit(base.window, tmp_path, server, keys["release"], "--ui-restart", exe=exe)
        wait_for_log(tmp_path, "the launcher v0.3.0 is ready")
        go = threading.Event()
        # the new window's first look at the releases waits until v0.4.0 is out
        api = server.hold_api_once(go)
        try:
            assert api.wait(120), log_text(tmp_path)[-3000:]
            publish(server, tmp_path, keys, "v0.4.0", third_launcher)
        finally:
            go.set()
        r = run.result(timeout=300)
    assert r.has("replaced v0.2.0 by v0.3.0") and r.has("replaced v0.3.0 by v0.4.0"), r
    assert r.out.count(CLOSES) == 2 and sha(exe) == base.exe_sha(third_launcher) and r.has("ui status: Up to date."), r


def test_a_launcher_that_cannot_start_leaves_the_window_open(tmp_path, server, keys, launcher_builds):
    top = base.unpack_launcher(tmp_path / "broken", launcher_builds["v0.3.0"])
    b = bytearray((top / base.LAUNCHER_EXE).read_bytes())
    pack = audit_package.embedded_pck_base(bytes(b))
    b[pack + 4:pack + 8] = b"\xff\xff\xff\xff"  # an unknown pack format
    (top / base.LAUNCHER_EXE).write_bytes(bytes(b))
    broken = tmp_path / f"broken{base.ARCHIVE_SUFFIX}"
    (make_archive.zip_file if base.WINDOWS else make_archive.tar_gz)(top, broken, 1700000000)
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    old = sha(exe)
    publish(server, tmp_path, keys, "v0.3.0", broken.read_bytes())
    r = base.window(tmp_path, server, keys["release"], "--ui-restart", exe=exe)
    assert r.has("the launcher v0.3.0 did not start as the update helper") and CLOSES not in r.out, r
    assert r.has("ui status: The launcher v0.3.0 could not be started. This one keeps running"), r
    assert sha(exe) == old


@pytest.mark.skipif(base.WINDOWS or (hasattr(os, "geteuid") and os.geteuid() == 0), reason="SKIP POSIX directory-permission fixture")
def test_a_folder_that_cannot_be_written_gives_the_old_window_back_once(tmp_path, server, keys, launcher_builds):
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    old = sha(exe)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    try:
        with ThreadPoolExecutor(max_workers=1) as pool:
            run = pool.submit(base.window, tmp_path, server, keys["release"], "--ui-restart", exe=exe)
            wait_for_log(tmp_path, "the launcher v0.3.0 is ready")
            inst.chmod(0o555)
            r = run.result(timeout=300)
    finally:
        inst.chmod(0o755)
    assert r.has("could not be backed up") and r.has("started the previous launcher (v0.2.0) again"), r
    assert r.has("The launcher could not be updated to v0.3.0. Is its folder read-only"), r
    # it opened again, found the same staged launcher, and did not close a second time
    assert r.out.count(CLOSES) == 1 and r.has("ui status: ") and sha(exe) == old, r
    # the folder can be written again: the next ordinary start updates
    r = base.launch(tmp_path, server, keys["release"], "--version", exe=exe)
    assert "OpenBFME Launcher v0.3.0" in r.out and sha(exe) == base.exe_sha(launcher_builds["v0.3.0"]), r


def test_the_helper_waits_until_the_old_window_has_ended(tmp_path, server, keys, launcher_builds):
    """a window that takes long to close (here: stopped for a moment) is not replaced while it runs, and the new one finds the lock free"""
    if not sys.platform.startswith("linux"):
        pytest.skip("SKIP the wait for another process: stops a process and reads /proc")
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    old = sha(exe)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    with ThreadPoolExecutor(max_workers=1) as pool:
        run = pool.submit(base.window, tmp_path, server, keys["release"], "--ui-restart", exe=exe)
        wait_for_log(tmp_path, "started the update to v0.3.0 (pid ")
        helper = int(log_text(tmp_path).split("started the update to v0.3.0 (pid ")[1].split(")")[0])
        window = int(Path(f"/proc/{helper}/stat").read_text().rsplit(")", 1)[1].split()[1])
        os.kill(window, signal.SIGSTOP)
        try:
            time.sleep(4)
            text, now = log_text(tmp_path), sha(exe)
        finally:
            os.kill(window, signal.SIGCONT)
        r = run.result(timeout=300)
    assert now == old and "replaced v0.2.0" not in text, text[-3000:]
    assert r.has("replaced v0.2.0 by v0.3.0") and r.has("ui status: Up to date.") and "already open" not in r.out, r


def test_a_start_after_a_swap_waits_for_the_launcher_lock(tmp_path, server, keys, launcher_builds):
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    publish(server, tmp_path, keys, "v0.2.0", launcher_builds["v0.2.0"])
    args = [str(exe), "--headless", "--", f"--api-base={server.origin}", f"--trust-key={base.ed25519.public_key(keys['release']).hex()}", f"--repo={base.TEST_REPO}"]
    first = subprocess.Popen(args, env=base.isolated_environment(tmp_path, DISPLAY="", WAYLAND_DISPLAY=""), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        wait_for_log(tmp_path, "LAUNCHER Installed v0.2.0.")
        refused = base.window(tmp_path, server, keys["release"], exe=exe)
        assert refused.has("already open") and refused.code == 1, refused
        threading.Timer(3, first.kill).start()
        r = base.window(tmp_path, server, keys["release"], "--after-update=v0.1.0", exe=exe)
    finally:
        first.kill()
        first.wait()
    assert r.code == 0 and r.has("ui screen: play"), r


def test_a_start_that_updated_itself_says_nothing_false(tmp_path, server, keys, launcher_builds):
    """the launcher staged by an earlier run is applied by an ordinary start; update/ then still names the version that runs"""
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    assert base.launch(tmp_path, server, keys["release"], "--update", "--self-update", exe=exe).code == 0
    assert (inst / "update" / "VERSION.launcher").read_text().strip() == "v0.3.0"
    r = base.window(tmp_path, server, keys["release"], "--ui-restart", exe=exe)
    assert r.has("replaced v0.2.0 by v0.3.0") and r.has("ui status: Up to date."), r
    assert CLOSES not in r.out and not r.has("could not be started") and not r.has("closes and opens again"), r


@pytest.mark.skipif(base.WINDOWS or (hasattr(os, "geteuid") and os.geteuid() == 0), reason="SKIP POSIX directory-permission fixture")
def test_an_older_launcher_is_given_back_without_the_staged_update(tmp_path, server, keys, launcher_builds):
    """a launcher from before --update-waits= would begin the failing swap again at once"""
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    assert base.launch(tmp_path, server, keys["release"], "--update", "--self-update", exe=exe).code == 0
    helper = inst / "update" / base.LAUNCHER_EXE
    journal = base.data(tmp_path) / "launcher-update.json"
    journal.write_text(json.dumps({"state": "begin", "tag": "v0.3.0", "from": "v0.2.0", "old_sha256": sha(exe), "new_sha256": sha(helper), "attempts": 1}))
    inst.chmod(0o555)
    try:
        base.launch(tmp_path, server, keys["release"], f"--apply-update={inst}", "--version", exe=helper)
        wait_for_log(tmp_path, "started the previous launcher (v0.2.0) again")
    finally:
        inst.chmod(0o755)
    assert not journal.exists() and not (inst / "update" / "VERSION.launcher").exists()


def test_an_open_dialog_keeps_the_window(tmp_path, server, keys, launcher_builds):
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    old = sha(exe)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    set_state(tmp_path, 'unseen_error="a message the player has not read"')
    r = base.window(tmp_path, server, keys["release"], "--ui-restart", exe=exe)
    assert r.has("the update of the launcher to v0.3.0 waits: dialog") and CLOSES not in r.out and sha(exe) == old, r
    assert (inst / "update" / "VERSION.launcher").read_text().strip() == "v0.3.0", "still staged for the next start"


def test_a_second_start_beside_the_waiting_window_begins_no_swap(tmp_path, server, keys, launcher_builds):
    """the player starts the launcher again while its window waits with a staged update: "already open" at once, nothing is replaced under
    the open window, and the next start after it was closed updates"""
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    old = sha(exe)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    set_state(tmp_path, 'unseen_error="a message the player has not read"')
    args = [str(exe), "--headless", "--", f"--api-base={server.origin}", f"--trust-key={base.ed25519.public_key(keys['release']).hex()}", f"--repo={base.TEST_REPO}"]
    first = subprocess.Popen(args, env=base.isolated_environment(tmp_path, DISPLAY="", WAYLAND_DISPLAY=""), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        wait_for_log(tmp_path, "the update of the launcher to v0.3.0 waits: dialog")
        before = time.monotonic()
        second = base.window(tmp_path, server, keys["release"], exe=exe)
        took = time.monotonic() - before
        assert second.has("already open") and second.code == 1, second
        assert "started the update to" not in log_text(tmp_path) and sha(exe) == old, log_text(tmp_path)[-3000:]
        assert took < 12, f"the second start answered after {took:.1f} s"  # a swap's new launcher waits 15 s for the lock
    finally:
        first.kill()
        first.wait()
    r = base.window(tmp_path, server, keys["release"], "--ui-restart", exe=exe)
    assert r.has("replaced v0.2.0 by v0.3.0") and sha(exe) == base.exe_sha(launcher_builds["v0.3.0"]), r


def test_with_updating_by_itself_off_nothing_restarts(tmp_path, server, keys, launcher_builds):
    inst, exe = installed_launcher(tmp_path, launcher_builds)
    publish(server, tmp_path, keys, "v0.3.0", launcher_builds["v0.3.0"])
    assert base.launch(tmp_path, server, keys["release"], "--auto-update=off", exe=exe).code == 0
    r = base.window(tmp_path, server, keys["release"], "--ui-restart", exe=exe)
    assert r.has("is available") and CLOSES not in r.out and not (inst / "update").exists(), r


def test_restart_rules(tmp_path):
    set_state(tmp_path, "show_online_count=false")   # no question to the lobby
    r = subprocess.run([base.GODOT, "--headless", "--path", str(base.LAUNCHER), "--script", "res://tests/self_restart_test.gd"],
                       env=base.isolated_environment(tmp_path), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=90)
    out = r.stdout + r.stderr
    assert r.returncode == 0 and "SELF RESTART OK" in out and "SCRIPT ERROR" not in out, out
