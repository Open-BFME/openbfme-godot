"""Lane LAUNCHRESTART-1 on a Mac: an open launcher closes and opens again by itself for a newer signed package (launcher/scripts/core/
self_restart.gd, macos_update.gd), with the exported launchers and the Darwin swap helper of tools/release/test_macos_update.py. The open
launcher runs headless with --screenshot (it quits once it has settled) and --ui-restart (the restart comes first); the launcher the
helper starts runs with --headless --version (OPENBFME_TEST_MACOS_CONFIRM_EXIT), or --headless alone where it has to run on, so no window
opens on the Mac's screen."""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import seal_package  # noqa: E402
import test_macos_update as mu  # noqa: E402
from launcher_test_server import ReleaseServer  # noqa: E402

exported_macos_launchers = mu.exported_macos_launchers
APP = "OpenBFME Launcher.app"
CLOSES = "LAUNCHER this window closes; the launcher "


@pytest.fixture
def server():
    s = ReleaseServer()
    yield s
    s.stop()


@pytest.fixture
def home(tmp_path: Path) -> Path:
    h = tmp_path / "home"
    h.mkdir()
    return h


def publish(tmp_path: Path, server: ReleaseServer, launcher: Path, version: str = mu.VERSION) -> None:
    package = mu._test_package(tmp_path / f"openbfme-{version}-macos-arm64", launcher, version)
    server.publish(version, mu._test_signed_sidecars(package, mu.TEST_SECRET, version))


def log_text(home: Path) -> str:
    log = mu._app_data(home) / "launcher.log"
    return log.read_text(encoding="utf-8", errors="replace") if log.is_file() else ""


def wait_for(predicate, home: Path, timeout: float = 60) -> None:
    deadline = time.monotonic() + timeout
    while not predicate():
        assert time.monotonic() < deadline, log_text(home)[-5000:]
        time.sleep(0.05)


def open_launcher(root: Path, home: Path, server: ReleaseServer, tmp_path: Path) -> subprocess.CompletedProcess:
    """the open launcher, until it has settled or closed itself"""
    chosen = mu._run_exported(root / APP, home, server, "--channel=preview")
    assert chosen.returncode == 0, chosen.stdout + chosen.stderr
    return mu._run_exported(root / APP, home, server, "--ui-restart", "--screenshot=" + str(tmp_path / "shot.png"))


def test_the_open_launcher_restarts_itself_with_the_new_package(exported_macos_launchers, server, tmp_path: Path, home: Path):
    root = mu._installed_root(tmp_path / "install", exported_macos_launchers["a"])
    publish(tmp_path, server, exported_macos_launchers["b"])
    r = open_launcher(root, home, server, tmp_path)
    assert r.returncode == 0 and log_text(home).count(CLOSES + mu.VERSION) == 1, log_text(home)
    assert mu._wait_for_version(root, mu.VERSION) and mu._wait_for_receipt(home, mu.VERSION) is not None, log_text(home)
    wait_for(lambda: "confirmed update cleanup" in log_text(home) or f"confirmed signed macOS update {mu.VERSION}" in log_text(home), home)
    text = log_text(home)
    assert f"LAUNCHER The launcher is updating to {mu.VERSION}" in text and f"LAUNCHER OpenBFME Launcher {mu.VERSION}" in text, text
    assert "timed out waiting" not in text and "did not start as the update helper" not in text, text


def test_a_new_launcher_that_cannot_start_leaves_the_old_one_open(exported_macos_launchers, server, tmp_path: Path, home: Path):
    """the helper is the new launcher: one that ends at once used to leave the player without a window, at every start"""
    broken = tmp_path / "broken" / APP
    shutil.copytree(exported_macos_launchers["b"], broken)
    exe = broken / "Contents/MacOS/OpenBFME Launcher"
    shutil.copyfile("/usr/bin/false", exe)
    subprocess.run(["codesign", "--force", "--deep", "--sign", "-", str(broken)], check=True, capture_output=True)
    root = mu._installed_root(tmp_path / "install", exported_macos_launchers["a"])
    before = mu._file_inventory(root)
    publish(tmp_path, server, broken)
    r = open_launcher(root, home, server, tmp_path)
    text = log_text(home)
    assert r.returncode == 0 and CLOSES not in text, text
    assert f"the launcher {mu.VERSION} did not start as the update helper (ended)" in text, text
    assert "ui status: The launcher " + mu.VERSION + " could not be started" in text, text
    # a refused attempt: the staged package is gone, so a later version is not held up
    assert mu._file_inventory(root) == before and not (mu._app_data(home) / "macos-update.json").exists(), text
    assert list((tmp_path / "install").glob(".openbfme-update-*")) == [], text
    rejected = mu._wait_for_rejected_version(home, mu.VERSION)
    assert rejected is not None and json.loads(rejected.read_text(encoding="utf-8"))["attempts"] == 1
    # an ordinary start with it staged again opens too, and three attempts are the end
    for attempt in (2, 3):
        staged = mu._run_exported(root / APP, home, server, "--update")
        assert staged.returncode == 0 and "staged signed macOS package" in staged.stdout + staged.stderr, staged.stdout + staged.stderr
        started = mu._run_exported(root / APP, home, server, "--version")
        assert started.returncode == 0 and "OpenBFME Launcher v1.2.2" in started.stdout, started.stdout + started.stderr
        assert json.loads(rejected.read_text(encoding="utf-8"))["attempts"] == attempt, log_text(home)
    assert "staged signed macOS package" not in mu._run_exported(root / APP, home, server, "--update").stdout
    assert mu._file_inventory(root) == before


def test_a_helper_that_could_open_no_launcher_leaves_the_old_one_open(exported_macos_launchers, server, tmp_path: Path, home: Path):
    """the helper verifies neither folder as the previous package (here a file changes while it checks; a key the new launcher no longer
    lists does the same), so it would start nothing: it says nothing, and the open launcher stays"""
    root = mu._installed_root(tmp_path / "install", exported_macos_launchers["a"])
    publish(tmp_path, server, exported_macos_launchers["b"])
    assert mu._run_exported(root / APP, home, server, "--channel=preview").returncode == 0
    pause = tmp_path / "pause"
    with ThreadPoolExecutor(max_workers=1) as pool:
        run = pool.submit(mu._run_exported, root / APP, home, server, "--ui-restart", "--screenshot=" + str(tmp_path / "shot.png"),
                          env_extra={"OPENBFME_TEST_MACOS_PAUSE_AT": "before-pair-check", "OPENBFME_TEST_MACOS_PAUSE_FILE": str(pause)})
        wait_for(Path(str(pause) + ".waiting").exists, home)
        (root / "NOTICE").write_bytes((root / "NOTICE").read_bytes() + b"changed\n")
        Path(str(pause) + ".go").touch()
        r = run.result(timeout=90)
    text = log_text(home)
    assert r.returncode == 0 and CLOSES not in text and "did not start as the update helper (ended)" in text, text
    started = mu._run_exported(root / APP, home, server, "--version")
    assert started.returncode == 0 and "OpenBFME Launcher v1.2.2" in started.stdout, started.stdout + started.stderr
    assert (root / "VERSION").read_text(encoding="utf-8").startswith("OpenBFME v1.2.2")


def test_the_launcher_waits_for_a_running_game(exported_macos_launchers, server, tmp_path: Path, home: Path):
    """a Mac's package holds the game too: it is not replaced under a running one, and the launcher does not close for nothing"""
    root = mu._installed_root(tmp_path / "install", exported_macos_launchers["a"])
    game_exe = root / "OpenBFME.app/Contents/MacOS/OpenBFME"
    mu.stand_in_game(game_exe)
    subprocess.run(["codesign", "--force", "--deep", "--sign", "-", str(root / "OpenBFME.app")], check=True, capture_output=True)
    seal_package.seal_folder(root, mu.TEST_SECRET, "Test/repo", "v1.2.2", "macos-arm64")
    publish(tmp_path, server, exported_macos_launchers["b"])
    assert mu._run_exported(root / APP, home, server, "--channel=preview").returncode == 0
    env = dict(os.environ, HOME=str(home), OPENBFME_TEST_MACOS_CONFIRM_EXIT="1",
               OPENBFME_TEST_LAUNCHER_OPTIONS=f"--api-base={server.origin} --repo=Test/repo")
    game = mu.start_game(game_exe, 120)
    launcher = subprocess.Popen([str(root / APP / "Contents/MacOS/OpenBFME Launcher"), "--headless", "--", f"--api-base={server.origin}",
                                 "--repo=Test/repo"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        wait_for(lambda: f"the update of the launcher to {mu.VERSION} waits: game" in log_text(home), home)
        time.sleep(5)
        assert launcher.poll() is None and CLOSES not in log_text(home), log_text(home)
        game.terminate()
        game.wait(timeout=10)
        assert launcher.wait(timeout=90) == 0 and CLOSES + mu.VERSION in log_text(home), log_text(home)
        assert mu._wait_for_version(root, mu.VERSION) and mu._wait_for_receipt(home, mu.VERSION) is not None, log_text(home)
    finally:
        for p in (game, launcher):
            if p.poll() is None:
                p.kill()
                p.wait(timeout=10)


def test_the_window_an_update_opened_takes_the_next_update_too(exported_macos_launchers, server, tmp_path: Path, home: Path):
    """the first update's helper cannot remove itself: the launcher it opened finishes that update before it installs the next one"""
    root = mu._installed_root(tmp_path / "install", exported_macos_launchers["a"])
    publish(tmp_path, server, exported_macos_launchers["b"])
    assert mu._run_exported(root / APP, home, server, "--channel=preview").returncode == 0
    env = dict(os.environ, HOME=str(home), OPENBFME_TEST_MACOS_CONFIRM_EXIT="stay",
               OPENBFME_TEST_LAUNCHER_OPTIONS=f"--api-base={server.origin} --repo=Test/repo")
    go = threading.Event()
    launcher = subprocess.Popen([str(root / APP / "Contents/MacOS/OpenBFME Launcher"), "--headless"], env=env,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        wait_for(lambda: f"The launcher is updating to {mu.VERSION}" in log_text(home), home)
        held = server.hold_api_once(go)
        assert launcher.wait(timeout=60) == 0
        wait_for(lambda: f"The launcher was updated to {mu.VERSION}" in log_text(home), home)
        assert held.wait(60)
        publish(tmp_path, server, exported_macos_launchers["wrong_version"], mu.NEXT_VERSION)
        go.set()
        wait_for(lambda: f"The launcher was updated to {mu.NEXT_VERSION}" in log_text(home), home, 90)
        assert "needs recovery" not in log_text(home) and mu._wait_for_version(root, mu.NEXT_VERSION), log_text(home)
        assert mu._wait_for_receipt(home, mu.NEXT_VERSION) is not None, log_text(home)
    finally:
        go.set()
        launcher.kill()
        launcher.wait(timeout=10)
        subprocess.run(["pkill", "-f", str(root)])  # the launchers the helpers opened
