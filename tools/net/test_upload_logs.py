"""Tests for services/online/relay/upload_logs.py retention pruning."""

from __future__ import annotations

import importlib.util
import os
from pathlib import Path

_SCRIPT = Path(__file__).resolve().parents[2] / "services" / "online" / "relay" / "upload_logs.py"
_SPEC = importlib.util.spec_from_file_location("upload_logs", _SCRIPT)
assert _SPEC and _SPEC.loader
upload_logs = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(upload_logs)


def test_prune_removes_stale_part_logs_and_keeps_recent(tmp_path: Path) -> None:
    logs = tmp_path / "logs"
    (logs / "uploaded").mkdir(parents=True)
    now = 1_700_000_000.0
    old_mtime = now - 15 * 86400
    fresh_mtime = now - 3600

    stale_part = logs / "0123456789abcdef.obfmerlog.part"
    fresh_part = logs / "fedcba9876543210.obfmerlog.part"
    stale_part.write_bytes(b"partial")
    fresh_part.write_bytes(b"live")
    os.utime(stale_part, (old_mtime, old_mtime))
    os.utime(fresh_part, (fresh_mtime, fresh_mtime))

    stale_side = logs / "aaaaaaaaaaaaaaaa.obfmerlog.input"
    stale_side.write_bytes(b"sidecar")
    os.utime(stale_side, (old_mtime, old_mtime))

    upload_logs.prune(logs, keep_days=14.0, now=now)

    assert not stale_part.exists()
    assert fresh_part.exists()
    assert not stale_side.exists()


def test_prune_boundary_and_keep_days_guard(tmp_path: Path) -> None:
    logs = tmp_path / "logs"
    (logs / "uploaded").mkdir(parents=True)
    now = 1_700_000_000.0
    exact_cutoff = now - 14 * 86400

    boundary = logs / "bbbbbbbbbbbbbbbb.obfmerlog.part"
    boundary.write_bytes(b"boundary")
    os.utime(boundary, (exact_cutoff, exact_cutoff))
    upload_logs.prune(logs, keep_days=14.0, now=now)
    assert boundary.exists()

    # keep_days <= 0 must never delete live .part files
    live = logs / "cccccccccccccccc.obfmerlog.part"
    live.write_bytes(b"live")
    os.utime(live, (now - 10, now - 10))
    upload_logs.prune(logs, keep_days=0.0, now=now)
    assert live.exists()

    # Very small positive keep_days still respects the 24h .part safety floor
    recent_part = logs / "dddddddddddddddd.obfmerlog.part"
    recent_part.write_bytes(b"recent")
    os.utime(recent_part, (now - 3600, now - 3600))
    upload_logs.prune(logs, keep_days=0.001, now=now)
    assert recent_part.exists()

