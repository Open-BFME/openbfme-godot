"""Synthetic-fixture unit tests for tools/replay/replay_diff.py (CI-safe, no retail files)."""
from __future__ import annotations

import json
import os
import shlex
import struct
import sys
from pathlib import Path

TOOLS_REPLAY = Path(__file__).resolve().parent
REPO_ROOT = TOOLS_REPLAY.parents[1]
if str(TOOLS_REPLAY) not in sys.path:
    sys.path.insert(0, str(TOOLS_REPLAY))

import replay_diff as rd  # noqa: E402
import rotwk_replay as rr  # noqa: E402


def _wstr(s: str) -> bytes:
    return (s + "\x00").encode("utf-16-le")


def _astr(s: str) -> bytes:
    return s.encode("latin-1") + b"\x00"


def _pack_msg(frame: int, mtype: int, player: int, args: list[tuple[int, bytes]]) -> bytes:
    groups: list[tuple[int, list[bytes]]] = []
    for kind, raw in args:
        if groups and groups[-1][0] == kind:
            groups[-1][1].append(raw)
        else:
            groups.append((kind, [raw]))
    out = bytearray(struct.pack("<IIiB", frame, mtype, player, len(groups)))
    for kind, vals in groups:
        out.extend(struct.pack("<BB", kind, len(vals)))
    for _, vals in groups:
        for raw in vals:
            out.extend(raw)
    return bytes(out)


def _build_synthetic_retail_replay(
    path: Path,
    messages: list[bytes],
    frame_count: int = 100,
    seed: int = 42,
    starting_money: int = 1000,
) -> Path:
    slots = "HAlice,7F000001,8088,TT,0,3,0,0,0,0,0:CH,1,5,1,1,0,0:X:X:X:X:X:X:"
    options = (
        f"M=000maps/map wor evendim/map wor evendim.map;"
        f"MC=12345678;MS=1024;SD={seed};GSID=ABCD;GT=0;SI=0;"
        f"GR=1 0 0 0 0 0 0 0 0 0;S={slots};"
    )
    buf = bytearray(b"BFME2RPL")
    buf.extend(struct.pack("<IIIIiB", 1000, 1200, frame_count, 50, -1, 0))
    buf.extend(bytes(8))
    buf.extend(_wstr("SyntheticMatch"))
    buf.extend(struct.pack("<8H", 2026, 12, 1, 21, 10, 0, 0, 0))
    buf.extend(_wstr("Version 2.01"))
    buf.extend(_wstr("Dec 2006"))
    buf.extend(struct.pack("<IBi", 0xCAFEBABE, 0, starting_money))
    buf.extend(_astr(options))
    buf.extend(_astr("0"))
    buf.extend(bytes(8))
    buf.extend(struct.pack("<iiii", 2, 0, 0, 30))
    for m in messages:
        buf.extend(m)
    path.write_bytes(bytes(buf))
    return path


def _crc_msg(frame: int, player: int, crc_val: int) -> bytes:
    signed = crc_val if crc_val < 0x80000000 else crc_val - 0x100000000
    return _pack_msg(
        frame,
        rr.MSG_LOGIC_CRC,
        player,
        [
            (0, struct.pack("<i", signed)),
            (9, struct.pack("<I", frame)),
            (9, struct.pack("<I", frame)),
            (2, b"\x00"),
        ],
    )


def _write(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


def _write_jsonl(path: Path, rows: list[dict]) -> Path:
    path.write_text("\n".join(json.dumps(r) for r in rows) + "\n", encoding="utf-8")
    return path


def _player(
    idx: int = 0,
    name: str = "Alice",
    side: str = "Men",
    difficulty: int = -1,
    money: int = 1000,
    structures: int = 1,
    units: int = 2,
    **extra,
) -> dict:
    row = {
        "index": idx,
        "name": name,
        "side": side,
        "difficulty": difficulty,
        "money": money,
        "structures": structures,
        "units": units,
    }
    row.update(extra)
    return row


def test_real_repo_handler_inventory_and_retail_audit(tmp_path: Path):
    inv = rd.scan_registered_handlers(REPO_ROOT)
    assert inv.unresolved_registrations == []
    assert inv.enum_by_name["MSG_DO_MOVETO"] in inv.handled_ids
    assert inv.enum_by_name["MSG_QUEUE_UNIT_CREATE"] in inv.handled_ids
    assert inv.enum_by_name["MSG_CREATE_TEAM0"] in inv.handled_ids
    assert inv.enum_by_name["MSG_CREATE_TEAM9"] in inv.handled_ids
    assert inv.enum_by_name["MSG_OPEN_GATE"] in inv.handled_ids
    assert inv.enum_by_name["MSG_CLOSE_GATE"] in inv.handled_ids
    assert inv.enum_by_name["MSG_LOGIC_CRC"] in inv.handled_ids
    assert inv.enum_by_name["MSG_DO_GUARD_POSITION"] in inv.handled_ids
    assert inv.enum_by_name["MSG_DO_GUARD_OBJECT"] in inv.handled_ids
    assert inv.enum_by_name["MSG_DO_SCATTER"] in inv.handled_ids
    assert inv.enum_by_name["MSG_DO_CHEER"] not in inv.handled_ids

    replay_path = _build_synthetic_retail_replay(
        tmp_path / "sample.BfME2Replay",
        messages=[
            _pack_msg(10, 1071, 0, [(6, struct.pack("<3f", 100.0, 200.0, 0.0))]),  # MSG_DO_MOVETO
            _pack_msg(20, 1095, 0, [(6, struct.pack("<3f", 10.0, 20.0, 30.0))]),   # MSG_SET_REPLAY_CAMERA (control)
            _pack_msg(25, 1078, 0, []),                                             # MSG_DO_SCATTER
            _pack_msg(30, 1080, 0, []),                                             # MSG_DO_CHEER (unhandled)
            _crc_msg(50, 0, 0x11223344),
            _crc_msg(100, 0, 0xAABBCCDD),
            _pack_msg(100, rr.MSG_CLEAR_GAME_DATA, 0, []),
        ],
        frame_count=100,
    )

    out_json = tmp_path / "audit.json"
    out_md = tmp_path / "audit.md"
    assert rd.main([
        "audit", str(replay_path),
        "--repo", str(REPO_ROOT),
        "--out-json", str(out_json),
        "--out-md", str(out_md),
    ]) == 0

    data = json.loads(out_json.read_text(encoding="utf-8"))
    assert data["complete"] is True
    assert data["header"]["seed"] == 42
    assert data["header"]["starting_money"] == 1000
    assert data["commands"]["total_logic_messages"] == 5
    assert data["commands"]["handled_message_count"] == 4
    assert data["commands"]["unhandled_message_count"] == 1
    assert [u["name"] for u in data["commands"]["unhandled_types"]] == ["MSG_DO_CHEER"]
    assert data["commands"]["unhandled_types"][0]["first_frame"] == 30
    # MSG_SET_REPLAY_CAMERA must be excluded from per_player_command_counts and listed in stream_control_types
    assert data["commands"]["per_player_command_counts"] == {
        "0": {"MSG_DO_CHEER": 1, "MSG_DO_MOVETO": 1, "MSG_DO_SCATTER": 1}
    }
    assert [c["name"] for c in data["commands"]["stream_control_types"]] == [
        "MSG_CLEAR_GAME_DATA",
        "MSG_SET_REPLAY_CAMERA",
    ]

    md = out_md.read_text(encoding="utf-8")
    assert "| 1 | `ai` | `hard` | 5 | 1 | 1 | 1 |" in md
    assert "| 1080 | `MSG_DO_CHEER` | 1 | 30 | 0 |" in md
    assert "### Stream Control Messages (Non-Logic)" in md
    assert "| 1095 | `MSG_SET_REPLAY_CAMERA` | 1 | 20 |" in md
    assert "### Per-Player Logic Command Totals" in md
    assert "| 0 | 3 | `MSG_DO_CHEER`: 1, `MSG_DO_MOVETO`: 1, `MSG_DO_SCATTER`: 1 |" in md


def test_scanner_shadowed_loops_scoped_consts_digit_seps_and_unresolved(tmp_path: Path):
    repo = tmp_path / "synth_repo"
    _write(
        repo / "engine/src/Common/Consts.h",
        """
class Other { enum { COUNT = 2 }; };
class Target { enum { COUNT = 2 }; };
""",
    )
    _write(
        repo / "engine/src/GameLogic/GameMessage.h",
        """
enum GameMessageType {
    MSG_A = 1001,
    MSG_B = 1002,
    MSG_C = 1003,
    MSG_D = 1004,
    MSG_R0 = 1010,
    MSG_R1 = 1011,
};
""",
    )
    _write(
        repo / "engine/src/GameLogic/GameLogicDispatch.cpp",
        "void dispatch(int t) { switch (t) { case MSG_A: break; } }\n",
    )
    _write(
        repo / "engine/src/GameLogic/Reg.cpp",
        """
void reg(GameLogicDispatch &d) {
    for (int t : { MSG_A, MSG_B }) {
        int x = 1'000;
        for (int t : { MSG_C, MSG_D }) {
            d.registerHandler(t, "L", h);
        }
        int y = 2'000;
    }
    for (int i = 0; i < Target::COUNT; ++i) {
        for (int i = 0; i < Unrelated::COUNT; ++i) {
            d.registerHandler(MSG_R0 + i, "L", h);
        }
        for (int i = 0; i <= 1; ++i) {
            d.registerHandler(MSG_R0 + i, "L", h);
        }
    }
    for (int m = 0; m < Target::COUNT; ++m) {
        d.registerHandler(MSG_R0 + m, "L", h);
    }
    for (int k = 0; k < 3; ++k) {
        d.registerHandler(MSG_R0 + k, "L", h);
    }
    d.registerHandler(dynamicType(), "L", h);
}
""",
    )
    (repo / "engine/src/GameNetwork").mkdir(parents=True, exist_ok=True)

    inv = rd.scan_registered_handlers(repo)
    # Shadowed inner loop registers MSG_C/MSG_D (NOT MSG_B); inner unresolved `i` must shadow outer `i`!
    assert inv.handled_ids == {1001, 1003, 1004, 1010, 1011}
    assert inv.unresolved_registrations == [
        "engine/src/GameLogic/Reg.cpp: out-of-enum registerHandler(MSG_R0 + 2 = 1012)",
        "engine/src/GameLogic/Reg.cpp: registerHandler(MSG_R0 + i)",
        "engine/src/GameLogic/Reg.cpp: registerHandler(MSG_R0 + i)",
        "engine/src/GameLogic/Reg.cpp: registerHandler(dynamicType())",
    ]


def test_diff_telemetry_vs_telemetry_and_retail_crc_parity(tmp_path: Path):
    replay_path = _build_synthetic_retail_replay(
        tmp_path / "match.BfME2Replay",
        messages=[
            _crc_msg(0, 0, 0x00000001),
            _crc_msg(50, 0, 0x11223344),
            _crc_msg(100, 0, 0xAABBCCDD),
            _pack_msg(100, rr.MSG_CLEAR_GAME_DATA, 0, []),
        ],
        frame_count=100,
    )

    run_a = _write_jsonl(
        tmp_path / "orig.jsonl",
        [
            {
                "frame": 0, "state_hash": "00000001", "total_objects": 10,
                "players": [_player(money=1000, cp_used=0, cp_max=300, hordes=0, heroes=0,
                                    building_counts={"MenFortress": 1}, unit_counts={"MenPorter": 2},
                                    unit_positions_hash=None, positions={"10": [100.0, 200.0, 5.0]})],
            },
            {
                "frame": 50, "state_hash": "99999999", "total_objects": 12,
                "players": [_player(money=700, cp_used=0, cp_max=350, structures=2, hordes=0, heroes=0,
                                    building_counts={"MenFortress": 1, "MenFarm": 1}, unit_counts={"MenPorter": 2},
                                    positions={"10": [110.0, 200.0, 5.0]})],
            },
            {
                "frame": 100, "state_hash": "AABBCCDD", "total_objects": 14,
                "players": [_player(money=500, cp_used=50, cp_max=350, structures=2, units=3, hordes=1, heroes=0,
                                    building_counts={"MenFortress": 1, "MenFarm": 1},
                                    unit_counts={"MenPorter": 2, "GondorFighterHorde": 1},
                                    positions={"10": [120.0, 200.0, 5.0], "11": [10.0, 10.0, 0.0]})],
            },
        ],
    )
    run_b = _write_jsonl(
        tmp_path / "enh.jsonl",
        [
            {
                "frame": 0, "state_hash": "00000001", "total_objects": 10,
                "players": [_player(money=1000, cp_used=0, cp_max=300, hordes=0, heroes=0,
                                    building_counts={"MenFortress": 1}, unit_counts={"MenPorter": 2},
                                    unit_positions_hash=None, positions={"10": [100.0, 200.0, 5.0]})],
            },
            {
                # Identical to run_a on frame 50, yet BOTH mismatch retail CRC 0x11223344
                "frame": 50, "state_hash": "99999999", "total_objects": 12,
                "players": [_player(money=700, cp_used=0, cp_max=350, structures=2, hordes=0, heroes=0,
                                    building_counts={"MenFortress": 1, "MenFarm": 1}, unit_counts={"MenPorter": 2},
                                    positions={"10": [110.0, 200.0, 5.0]})],
            },
            {
                "frame": 100, "state_hash": "DEADBEEF", "total_objects": 15,
                "players": [_player(money=450, cp_used=50, cp_max=350, structures=3, units=3, hordes=1, heroes=0,
                                    building_counts={"MenFortress": 1, "MenFarm": 2},
                                    unit_counts={"MenPorter": 2, "GondorFighterHorde": 1},
                                    positions={"10": [120.0, 200.0, 5.00001]})],
            },
        ],
    )

    out_json = tmp_path / "diff.json"
    out_md = tmp_path / "diff.md"
    assert rd.main([
        "diff", str(run_a), str(run_b),
        "--retail", str(replay_path),
        "--out-json", str(out_json),
        "--out-md", str(out_md),
    ]) == 0
    diff = json.loads(out_json.read_text(encoding="utf-8"))
    assert diff["coverage"]["shared_frames"] == 3
    assert diff["coverage"]["identical_frames"] == 2
    assert diff["coverage"]["divergent_frames"] == 1
    assert diff["first_hash_divergence"] == {"frame": 100, "hash_a": "AABBCCDD", "hash_b": "DEADBEEF"}
    assert diff["first_metric_divergence"] == {
        "building_counts": 100,
        "money": 100,
        "positions": 100,
        "structures": 100,
        "total_objects": 100,
    }
    # Frame 50 retail CRC mismatch must be tracked for BOTH runs even though run_a == run_b on frame 50!
    assert diff["retail_crc_parity"]["a"]["first_mismatch_frame"] == 50
    assert diff["retail_crc_parity"]["a"]["matched_checkpoints"] == 2
    assert diff["retail_crc_parity"]["b"]["first_mismatch_frame"] == 50
    assert diff["retail_crc_parity"]["b"]["matched_checkpoints"] == 1
    # Small 1e-5 Z-axis drift AND asymmetric object ID "11" must both be caught!
    pdrift = diff["frame_diffs"][0]["player_diffs"][0]["deltas"]["position_drift"]
    assert pdrift["object_id"] == "10"
    assert pdrift["only_in_a_ids"] == ["11"]
    assert pdrift["only_in_b_ids"] == []
    assert pdrift["max_distance"] == abs(5.00001 - 5.0)

    md = out_md.read_text(encoding="utf-8")
    assert "Retail replay overlay (`match.BfME2Replay`)" in md
    assert "`orig` matched **2/3** (first mismatch: `50`)" in md
    assert "`enh` matched **1/3** (first mismatch: `50`)" in md
    assert "| 100 | `AABBCCDD` | `DEADBEEF` |" in md


def test_retail_desync_player_metadata_roster_and_stops_markdown(tmp_path: Path):
    # Incomplete retail replay with cross-player CRC disagreement at frame 50
    replay_path = _build_synthetic_retail_replay(
        tmp_path / "desync.BfME2Replay",
        messages=[
            _crc_msg(50, 0, 0x00000001),
            _crc_msg(50, 1, 0x00000002),
            _crc_msg(100, 0, 0x00000003),
        ],
        frame_count=100,
    )
    tel = _write_jsonl(
        tmp_path / "tel.jsonl",
        [
            {"frame": 50, "state_hash": "00000001", "total_objects": 5, "new_stops": ["S-6006"],
             "players": [_player(idx=0, name="Alice", side="Men", difficulty=-1, money=900)]},
        ],
    )
    out_single_md = tmp_path / "single.md"
    out_single_json = tmp_path / "single.json"
    assert rd.main([
        "diff", str(tel),
        "--retail", str(replay_path),
        "--out-json", str(out_single_json),
        "--out-md", str(out_single_md),
    ]) == 0
    sdata = json.loads(out_single_json.read_text(encoding="utf-8"))
    assert sdata["retail_complete"] is False
    assert sdata["crc_parity"]["unverified_retail_desync_checkpoints"] == 1
    assert sdata["crc_parity"]["mismatched_checkpoints"] == 0
    assert sdata["crc_parity"]["missing_in_telemetry_frames"] == [100]
    smd = out_single_md.read_text(encoding="utf-8")
    assert "`unverified_retail_desync`" in smd
    assert "`S-6006`" in smd
    assert "absent from telemetry (`100`)" in smd

    # Metadata, roster, and new_stops diffs between two runs with identical numeric metrics & hashes
    ra = _write_jsonl(
        tmp_path / "meta_a.jsonl",
        [{"frame": 0, "state_hash": "00000001", "total_objects": 2, "stops_count": 1, "new_stops": ["S-191"],
          "players": [_player(0, "Alice", "Men", -1), _player(1, "AI", "Mordor", 2)]}],
    )
    rb = _write_jsonl(
        tmp_path / "meta_b.jsonl",
        [{"frame": 0, "state_hash": "00000001", "total_objects": 2, "stops_count": 1, "new_stops": ["S-6006"],
          "players": [_player(0, "Bob", "Mordor", 3)]}],
    )
    rep = rd.diff_telemetry_runs(rd.load_telemetry_jsonl(ra), rd.load_telemetry_jsonl(rb))
    assert rep["coverage"]["divergent_frames"] == 1
    assert rep["first_metric_divergence"] == {"new_stops": 0, "player_metadata": 0, "player_roster": 0}
    assert rep["frame_diffs"][0]["global_deltas"]["new_stops"] == {
        "a": ["S-191"],
        "b": ["S-6006"],
        "only_in_a": ["S-191"],
        "only_in_b": ["S-6006"],
    }
    assert "new_stops:diff" in rd.render_diff_markdown(rep)

    # Omitted new_stops vs explicit empty list [] must report a presence mismatch, not identical frames
    rs_none = _write_jsonl(
        tmp_path / "stops_none.jsonl",
        [{"frame": 0, "state_hash": "00000001", "total_objects": 2, "players": []}],
    )
    rs_empty = _write_jsonl(
        tmp_path / "stops_empty.jsonl",
        [{"frame": 0, "state_hash": "00000001", "total_objects": 2, "new_stops": [], "players": []}],
    )
    rep_pres = rd.diff_telemetry_runs(rd.load_telemetry_jsonl(rs_none), rd.load_telemetry_jsonl(rs_empty))
    assert rep_pres["coverage"]["divergent_frames"] == 1
    assert rep_pres["first_metric_divergence"] == {"new_stops": 0}
    assert rep_pres["frame_diffs"][0]["global_deltas"]["new_stops"] == {
        "a": None,
        "b": [],
        "presence_mismatch": True,
    }
    assert "new_stops:presence" in rd.render_diff_markdown(rep_pres)

    # Complete retail replay with ZERO MSG_LOGIC_CRC checkpoints must emit explicit `unverified`
    no_crc_replay = _build_synthetic_retail_replay(
        tmp_path / "no_crc.BfME2Replay",
        messages=[_pack_msg(10, rr.MSG_CLEAR_GAME_DATA, 0, [])],
        frame_count=10,
    )
    no_crc_tel = _write_jsonl(
        tmp_path / "no_crc.jsonl",
        [{"frame": 10, "state_hash": "00000001", "total_objects": 2, "players": []}],
    )
    no_crc_rep = rd.diff_telemetry_runs(rd.load_telemetry_jsonl(no_crc_tel), None, retail_path=no_crc_replay)
    assert no_crc_rep["retail_complete"] is True
    assert no_crc_rep["crc_parity"]["no_checkpoints_compared"] is True
    assert "`unverified`: no retail `MSG_LOGIC_CRC` checkpoints were compared" in rd.render_diff_markdown(no_crc_rep)


def test_truncated_coverage_and_loud_validation_errors(tmp_path: Path, capsys):
    run_short = _write_jsonl(
        tmp_path / "short.jsonl",
        [{"frame": 0, "state_hash": "00000001", "total_objects": 1, "players": []}],
    )
    run_long = _write_jsonl(
        tmp_path / "long.jsonl",
        [
            {"frame": 0, "state_hash": "00000001", "total_objects": 1, "players": []},
            {"frame": 50, "state_hash": "00000002", "total_objects": 1, "players": []},
        ],
    )
    rep = rd.diff_telemetry_runs(rd.load_telemetry_jsonl(run_short), rd.load_telemetry_jsonl(run_long))
    assert rep["coverage"]["truncated_comparison"] is True
    assert rep["coverage"]["only_in_b_frames"] == [50]
    md = rd.render_diff_markdown(rep)
    assert "`unverified`" in md
    assert "`50`" in md

    # Non-overlapping frames
    run_other = _write_jsonl(
        tmp_path / "other.jsonl",
        [{"frame": 99, "state_hash": "00000001", "total_objects": 1, "players": []}],
    )
    assert rd.main(["diff", str(run_short), str(run_other)]) == 1
    assert "No overlapping checkpoint frames" in capsys.readouterr().err

    # Non-monotonic frames
    bad_order = _write_jsonl(
        tmp_path / "bad_order.jsonl",
        [
            {"frame": 50, "state_hash": "00000001", "total_objects": 1, "players": []},
            {"frame": 50, "state_hash": "00000002", "total_objects": 1, "players": []},
        ],
    )
    assert rd.main(["diff", str(bad_order), str(run_short)]) == 1
    assert "strictly increase" in capsys.readouterr().err

    # Bad hex hash, bool-as-int, duplicate player index, non-finite coords, bad count map, bad new_stops
    bad_cases = [
        ([{"frame": 0, "state_hash": "ZZZZ", "total_objects": 1, "players": []}], "u32 int or hex"),
        ([{"frame": True, "state_hash": "1", "total_objects": 1, "players": []}], "non-negative integer"),
        ([{"frame": 0, "state_hash": "1", "total_objects": 1, "players": [_player(0), _player(0)]}], "duplicate player index"),
        ([{"frame": 0, "state_hash": "1", "total_objects": 1, "players": [_player(0, positions={"1": [1.0, 2.0, 3.0, 4.0]})]}], "2 or 3 numeric"),
        ([{"frame": 0, "state_hash": "1", "total_objects": 1, "players": [_player(0, building_counts={"Farm": -1})]}], "invalid count map"),
        ([{"frame": 0, "state_hash": "1", "total_objects": 1, "new_stops": [123], "players": []}], "list of strings"),
    ]
    for i, (rows, expected_err) in enumerate(bad_cases):
        p = _write_jsonl(tmp_path / f"bad_{i}.jsonl", rows)
        assert rd.main(["diff", str(p), str(run_short)]) == 1
        assert expected_err in capsys.readouterr().err

    # Empty JSONL, missing --retail, missing replay, malformed replay
    empty_file = _write(tmp_path / "empty.jsonl", "\n")
    assert rd.main(["diff", str(empty_file), str(run_short)]) == 1
    assert "no frame records" in capsys.readouterr().err

    assert rd.main(["diff", str(run_short)]) == 1
    assert "--retail" in capsys.readouterr().err

    assert rd.main(["audit", str(tmp_path / "missing.BfME2Replay")]) == 1
    assert "not found" in capsys.readouterr().err

    bad_replay = tmp_path / "corrupt.BfME2Replay"
    bad_replay.write_bytes(b"NOTABIGFILE")
    assert rd.main(["audit", str(bad_replay), "--repo", str(REPO_ROOT)]) == 1
    assert "Failed to parse retail replay" in capsys.readouterr().err


def _make_fake_peer(directory: Path, name: str, script_body: str) -> Path:
    directory.mkdir(parents=True, exist_ok=True)
    impl = directory / f"{name}_impl.py"
    impl.write_text(script_body, encoding="utf-8")
    if os.name == "nt":
        wrapper = directory / f"{name}.cmd"
        wrapper.write_text(f'@echo off\r\n"{sys.executable}" "{impl}" %*\r\n', encoding="utf-8")
        return wrapper
    wrapper = directory / f"{name}.sh"
    wrapper.write_text(
        f"#!/bin/sh\nexec {shlex.quote(sys.executable)} {shlex.quote(str(impl))} \"$@\"\n",
        encoding="utf-8",
    )
    wrapper.chmod(0o755)
    return wrapper


def test_run_subcommand_single_and_compare_uber_and_errors(tmp_path: Path, capsys):
    replay = _build_synthetic_retail_replay(
        tmp_path / "run_match.BfME2Replay",
        messages=[
            _crc_msg(100, 3, 0xAAAA0001),
            _pack_msg(105, rr.MSG_CLEAR_GAME_DATA, 3, []),
        ],
        frame_count=105,
    )
    fake_peer = _make_fake_peer(
        tmp_path / "build_a",
        "openbfme_peer",
        """
import json, sys
from pathlib import Path
args = sys.argv[1:]
tel = Path(args[args.index("--telemetry") + 1])
rep = Path(args[args.index("--report") + 1])
uber = "--uber" in args
if "--max-frames" in args and args[args.index("--max-frames") + 1] == "999":
    sys.stderr.write("simulated peer failure\\n")
    raise SystemExit(2)
rows = [
    {"frame": 1, "state_hash": "00000001", "total_objects": 5, "unhandled_commands": 0, "stops_count": 0, "new_stops": [], "players": []},
    {"frame": 100, "state_hash": "AAAA0002" if uber else "AAAA0001", "total_objects": 6 if uber else 5,
     "unhandled_commands": 0, "stops_count": 0, "new_stops": [], "players": []},
]
tel.write_text("\\n".join(json.dumps(r) for r in rows) + "\\n", encoding="utf-8")
rep.write_text("retail_replay ok\\n", encoding="utf-8")
""",
    )

    out_json = tmp_path / "single.json"
    out_md = tmp_path / "single.md"
    out_tel = tmp_path / "single.jsonl"
    out_rep = tmp_path / "single_report.txt"
    rc = rd.main([
        "run", str(replay),
        "--peer", str(fake_peer),
        "--telemetry-interval", "25",
        "--max-frames", "100",
        "--out-telemetry", str(out_tel),
        "--out-report", str(out_rep),
        "--out-json", str(out_json),
        "--out-md", str(out_md),
    ])
    assert rc == 0
    assert out_tel.is_file()
    assert out_rep.read_text(encoding="utf-8") == "retail_replay ok\n"
    single = json.loads(out_json.read_text(encoding="utf-8"))
    assert single["mode"] == "telemetry_vs_retail"
    assert single["crc_parity"]["matched_checkpoints"] == 1
    assert single["crc_parity"]["mismatched_checkpoints"] == 0

    # --compare-uber runs Original vs Enhanced on the same peer and reports frame 100 divergence + retail overlay
    cmp_json = tmp_path / "cmp.json"
    cmp_tel_a = tmp_path / "orig.jsonl"
    cmp_tel_b = tmp_path / "enh.jsonl"
    rc2 = rd.main([
        "run", str(replay),
        "--peer", str(fake_peer),
        "--compare-uber",
        "--out-telemetry", str(cmp_tel_a),
        "--out-telemetry-b", str(cmp_tel_b),
        "--out-json", str(cmp_json),
    ])
    assert rc2 == 0
    assert cmp_tel_a.is_file() and cmp_tel_b.is_file()
    cmp_doc = json.loads(cmp_json.read_text(encoding="utf-8"))
    assert cmp_doc["mode"] == "telemetry_vs_telemetry"
    assert cmp_doc["label_a"] == "original"
    assert cmp_doc["label_b"] == "enhanced"
    assert cmp_doc["first_hash_divergence"] == {"frame": 100, "hash_a": "AAAA0001", "hash_b": "AAAA0002"}
    assert cmp_doc["retail_crc_parity"]["a"]["matched_checkpoints"] == 1
    assert cmp_doc["retail_crc_parity"]["b"]["mismatched_checkpoints"] == 1

    # --peer-b with matching filename disambiguates labels automatically
    fake_peer_b = _make_fake_peer(
        tmp_path / "build_b",
        "openbfme_peer",
        """
import json, sys
from pathlib import Path
args = sys.argv[1:]
tel = Path(args[args.index("--telemetry") + 1])
rep = Path(args[args.index("--report") + 1])
rows = [
    {"frame": 1, "state_hash": "00000001", "total_objects": 5, "unhandled_commands": 0, "stops_count": 0, "new_stops": [], "players": []},
    {"frame": 100, "state_hash": "AAAA0001", "total_objects": 5, "unhandled_commands": 0, "stops_count": 0, "new_stops": [], "players": []},
]
tel.write_text("\\n".join(json.dumps(r) for r in rows) + "\\n", encoding="utf-8")
rep.write_text("peer_b ok\\n", encoding="utf-8")
""",
    )
    pb_json = tmp_path / "pb.json"
    assert rd.main(["run", str(replay), "--peer", str(fake_peer), "--peer-b", str(fake_peer_b), "--out-json", str(pb_json)]) == 0
    pb_doc = json.loads(pb_json.read_text(encoding="utf-8"))
    assert pb_doc["label_a"] == "build_a/openbfme_peer"
    assert pb_doc["label_b"] == "build_b/openbfme_peer"
    assert pb_doc["coverage"]["identical_frames"] == 2

    # Non-zero peer exit surfaces as ReplayDiffError (exit 1)
    assert rd.main(["run", str(replay), "--peer", str(fake_peer), "--max-frames", "999"]) == 1
    assert "simulated peer failure" in capsys.readouterr().err

    # Invalid flag combinations fail loudly
    assert rd.main(["run", str(replay), "--peer", str(fake_peer), "--compare-uber", "--uber"]) == 1
    assert "cannot be combined" in capsys.readouterr().err
    assert rd.main(["run", str(replay), "--peer", str(fake_peer), "--edition", "bfme2", "--rotwk", str(tmp_path)]) == 1
    assert "--rotwk cannot be combined" in capsys.readouterr().err
    assert rd.main(["run", str(replay), "--peer", str(fake_peer), "--compare-uber", "--out-telemetry", str(cmp_tel_a), "--out-telemetry-b", str(cmp_tel_a)]) == 1
    assert "same path" in capsys.readouterr().err
    assert rd.main(["run", str(replay), "--peer", str(fake_peer), "--out-telemetry-b", str(tmp_path / "x.jsonl")]) == 1
    assert "require --compare-uber or --peer-b" in capsys.readouterr().err
    assert rd.main(["run", str(replay), "--peer", str(fake_peer), "--telemetry-interval", "0"]) == 1
    assert "--telemetry-interval must be >= 1" in capsys.readouterr().err
    assert rd.main(["run", str(replay), "--peer", str(tmp_path / "missing_peer")]) == 1
    assert "binary not found" in capsys.readouterr().err
