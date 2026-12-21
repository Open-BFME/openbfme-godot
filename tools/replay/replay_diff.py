#!/usr/bin/env python3
"""Retail .BfME2Replay compatibility auditor and headless match telemetry diff harness.

Compares retail RotWK 2.01 / BFME2 1.06 replays (*.BfME2Replay) and OpenBFME
headless simulation telemetry streams (*.jsonl) to audit command-dispatcher
coverage and pinpoint exact frames where game logic, economy, AI tiers, army
counts, unit positions, or CRC checksums diverge.

Subcommands:
    python3 tools/replay/replay_diff.py audit <file.BfME2Replay> [--repo DIR] [--out-json F] [--out-md F]
    python3 tools/replay/replay_diff.py diff <a.jsonl> [b.jsonl] [--retail <file.BfME2Replay>] [--out-json F] [--out-md F]
    python3 tools/replay/replay_diff.py run <file.BfME2Replay> --peer <openbfme_peer> [--compare-uber | --peer-b <peer2>] [--out-json F] [--out-md F]

Stdlib only. Never stores or commits retail bytes.
"""
from __future__ import annotations

import argparse
import collections
import json
import math
import re
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

# Allow importing sibling rotwk_replay.py regardless of cwd.
_THIS_DIR = Path(__file__).resolve().parent
if str(_THIS_DIR) not in sys.path:
    sys.path.insert(0, str(_THIS_DIR))

import rotwk_replay  # noqa: E402


class ReplayDiffError(RuntimeError):
    """Named error raised on invalid inputs, malformed telemetry, or unparseable replays."""


_COMMENT_OR_LITERAL_RE = re.compile(
    r"//[^\n]*"
    r"|/\*.*?\*/"
    r'|"(?:\\.|[^"\\])*"'
    r"|(?<![A-Za-z0-9_])'(?:\\.|[^'\\])*'",
    re.DOTALL,
)

_MSG_ENUM_RE = re.compile(r"\b(MSG_[A-Z0-9_]+)\s*=\s*(\d+)\b")
_CASE_MSG_RE = re.compile(r"\bcase\s+(MSG_[A-Z0-9_]+)\s*:")
_REGISTER_CALL_RE = re.compile(r"\bregisterHandler\s*\(\s*([^,\n;]+?)\s*,")
_FOR_RANGE_RE = re.compile(
    r"for\s*\(\s*(?:const\s+)?(?:int|unsigned|size_t)\s+([A-Za-z_]\w*)\s*=\s*(\d+)\s*;\s*"
    r"\1\s*<\s*(\d+|[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*)\s*;\s*(?:\+\+\1|\1\+\+)\s*\)"
)
_FOR_INIT_LIST_RE = re.compile(
    r"for\s*\(\s*(?:const\s+)?(?:int|GameMessageType)\s+([A-Za-z_]\w*)\s*:\s*\{([^}]*)\}\s*\)"
)
_FOR_HEADER_DECL_RE = re.compile(
    r"\bfor\s*\(\s*(?:const\s+)?(?:(?:unsigned|signed|long|short)\s+)*"
    r"[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*\s*[&*]?\s*([A-Za-z_]\w*)\s*[=:]"
)
_SCOPE_DECL_RE = re.compile(r"\b(?:class|struct|namespace)\s+([A-Za-z_]\w*)(?:\s*:[^{;]+)?\s*\{")
_CONST_INT_RE = re.compile(
    r"\b(?:(?:static\s+)?constexpr\s+(?:int|unsigned|std::size_t|size_t)\s+([A-Za-z_]\w*)\s*=\s*(\d+)\s*;"
    r"|enum\s*\{\s*([A-Za-z_]\w*)\s*=\s*(\d+)\s*\})"
)

# Messages that control the replay stream itself or presentation camera rather than simulation logic.
STREAM_CONTROL_TYPES = {
    rotwk_replay.MSG_CLEAR_GAME_DATA,
    1095,  # MSG_SET_REPLAY_CAMERA
}


def strip_cpp_comments(source: str) -> str:
    """Strip C/C++ comments while preserving string/character literals and C++14 digit separators."""

    def _repl(match: re.Match[str]) -> str:
        tok = match.group(0)
        if tok.startswith("//"):
            return ""
        if tok.startswith("/*"):
            newlines = tok.count("\n")
            return "\n" * newlines if newlines else " "
        return tok

    return _COMMENT_OR_LITERAL_RE.sub(_repl, source)


def _find_matching_delim(text: str, open_idx: int, open_ch: str, close_ch: str) -> int:
    depth = 0
    i = open_idx
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == '"':
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == '"':
                    i += 1
                    break
                i += 1
            continue
        if ch == "'" and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_")):
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == "'":
                    i += 1
                    break
                i += 1
            continue
        if ch == open_ch:
            depth += 1
        elif ch == close_ch:
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def _find_matching_brace(text: str, open_idx: int) -> int:
    return _find_matching_delim(text, open_idx, "{", "}")


def _collect_scoped_header_constants(repo_dir: Path) -> tuple[dict[tuple[str, str], int], dict[str, int]]:
    """Collect unambiguous scoped (Owner, Name) and global-bare Name integer constants from headers."""
    raw_scoped: dict[tuple[str, str], int | None] = {}
    raw_global: dict[str, int | None] = {}

    for hdr_root in (repo_dir / "engine" / "src" / "Common", repo_dir / "engine" / "src" / "GameLogic"):
        if not hdr_root.is_dir():
            continue
        for hdr in sorted(hdr_root.rglob("*.h")):
            htext = strip_cpp_comments(hdr.read_text(encoding="utf-8", errors="replace"))
            scopes: list[tuple[int, int, str]] = []
            for sm in _SCOPE_DECL_RE.finditer(htext):
                open_idx = sm.end() - 1
                close_idx = _find_matching_brace(htext, open_idx)
                if close_idx != -1:
                    scopes.append((open_idx, close_idx, sm.group(1)))

            for cm in _CONST_INT_RE.finditer(htext):
                cname = cm.group(1) or cm.group(3)
                cval = int(cm.group(2) or cm.group(4))
                pos = cm.start()
                enclosing = [(s, e - s, nm) for s, e, nm in scopes if s <= pos <= e]
                enclosing.sort(key=lambda item: (item[0], -item[1]))
                if enclosing:
                    owner = "::".join(nm for _, _, nm in enclosing)
                    leaf = enclosing[-1][2]
                    for key in {(owner, cname), (leaf, cname)}:
                        if key not in raw_scoped:
                            raw_scoped[key] = cval
                        elif raw_scoped[key] != cval:
                            raw_scoped[key] = None
                else:
                    if cname not in raw_global:
                        raw_global[cname] = cval
                    elif raw_global[cname] != cval:
                        raw_global[cname] = None

    scoped = {k: v for k, v in raw_scoped.items() if v is not None}
    global_bare = {k: v for k, v in raw_global.items() if v is not None}
    return scoped, global_bare


@dataclass
class DispatcherInventory:
    enum_by_name: dict[str, int]
    enum_by_id: dict[int, str]
    handled_ids: set[int]
    handled_sources: dict[int, list[str]]
    unresolved_registrations: list[str] = field(default_factory=list)


def scan_registered_handlers(repo_dir: Path) -> DispatcherInventory:
    """Scan OpenBFME's live GameMessage.h and GameLogic/GameNetwork handler registrations."""
    msg_header = repo_dir / "engine" / "src" / "GameLogic" / "GameMessage.h"
    dispatch_cpp = repo_dir / "engine" / "src" / "GameLogic" / "GameLogicDispatch.cpp"
    if not msg_header.is_file():
        raise ReplayDiffError(f"GameMessage.h not found under repo: {msg_header}")
    if not dispatch_cpp.is_file():
        raise ReplayDiffError(f"GameLogicDispatch.cpp not found under repo: {dispatch_cpp}")

    enum_text = strip_cpp_comments(msg_header.read_text(encoding="utf-8", errors="replace"))
    enum_by_name: dict[str, int] = {}
    enum_by_id: dict[int, str] = {}
    for m in _MSG_ENUM_RE.finditer(enum_text):
        name, val = m.group(1), int(m.group(2))
        enum_by_name[name] = val
        enum_by_id.setdefault(val, name)
    if not enum_by_name:
        raise ReplayDiffError(f"No MSG_* enum entries parsed from {msg_header}")

    handled_ids: set[int] = set()
    handled_sources: dict[int, set[str]] = collections.defaultdict(set)
    unresolved: list[str] = []

    def _record(msg_id: int, rel_path: str) -> None:
        handled_ids.add(msg_id)
        handled_sources[msg_id].add(rel_path)

    # 1. Built-in switch cases inside GameLogicDispatch.cpp
    dispatch_rel = dispatch_cpp.relative_to(repo_dir).as_posix()
    dispatch_clean = strip_cpp_comments(dispatch_cpp.read_text(encoding="utf-8", errors="replace"))
    for m in _CASE_MSG_RE.finditer(dispatch_clean):
        name = m.group(1)
        if name in enum_by_name:
            _record(enum_by_name[name], dispatch_rel)
        else:
            unresolved.append(f"{dispatch_rel}: unknown case {name}")

    # 2. Collect unambiguous scoped and global integer constants from headers (e.g. Player::NUM_HOTKEY_SQUADS)
    scoped_consts, global_consts = _collect_scoped_header_constants(repo_dir)

    # 3. All registerHandler(...) calls under engine/src/GameLogic and engine/src/GameNetwork
    scan_roots = [
        repo_dir / "engine" / "src" / "GameLogic",
        repo_dir / "engine" / "src" / "GameNetwork",
    ]
    for root in scan_roots:
        if not root.is_dir():
            raise ReplayDiffError(f"Required engine source directory missing: {root}")
        for path in sorted(root.rglob("*.cpp")):
            rel = path.relative_to(repo_dir).as_posix()
            text = strip_cpp_comments(path.read_text(encoding="utf-8", errors="replace"))
            if "registerHandler" not in text:
                continue
            if path == dispatch_cpp:
                continue

            # Collect loop scopes: (body_start, body_end, var_name, kind, payload)
            loop_scopes: list[tuple[int, int, str, str, Any]] = []
            recorded_spans: set[tuple[int, int, str]] = set()
            for fm in _FOR_RANGE_RE.finditer(text):
                var, lo = fm.group(1), int(fm.group(2))
                hi_tok = fm.group(3)
                if hi_tok.isdigit():
                    hi: int | None = int(hi_tok)
                elif "::" in hi_tok:
                    owner, cname = hi_tok.rsplit("::", 1)
                    hi = scoped_consts.get((owner, cname))
                else:
                    hi = global_consts.get(hi_tok)
                pos = fm.end()
                while pos < len(text) and text[pos].isspace():
                    pos += 1
                if pos < len(text) and text[pos] == "{":
                    end = _find_matching_brace(text, pos)
                    if end != -1:
                        # Always record the scope (payload=None when hi is unresolved) so an inner
                        # unresolved loop shadows any outer resolved loop using the same variable.
                        loop_scopes.append((pos, end, var, "range", (lo, hi) if hi is not None else None))
                        recorded_spans.add((pos, end, var))
            for fm in _FOR_INIT_LIST_RE.finditer(text):
                var, items_raw = fm.group(1), fm.group(2)
                pos = fm.end()
                while pos < len(text) and text[pos].isspace():
                    pos += 1
                if pos < len(text) and text[pos] == "{":
                    end = _find_matching_brace(text, pos)
                    if end != -1:
                        names = re.findall(r"\b(MSG_[A-Z0-9_]+)\b", items_raw)
                        loop_scopes.append((pos, end, var, "init_list", names))
                        recorded_spans.add((pos, end, var))
            # Any other `for (<type> var ...)` loop (e.g. `<=`, runtime bounds, range-for over a vector)
            # also poisons `var` inside its body so it can never fall back to an outer resolved loop.
            for fm in _FOR_HEADER_DECL_RE.finditer(text):
                var = fm.group(1)
                paren_open = text.find("(", fm.start())
                paren_close = _find_matching_delim(text, paren_open, "(", ")") if paren_open != -1 else -1
                if paren_close == -1:
                    continue
                pos = paren_close + 1
                while pos < len(text) and text[pos].isspace():
                    pos += 1
                if pos < len(text) and text[pos] == "{":
                    end = _find_matching_brace(text, pos)
                    if end != -1 and (pos, end, var) not in recorded_spans:
                        loop_scopes.append((pos, end, var, "unresolved", None))
                        recorded_spans.add((pos, end, var))

            for cm in _REGISTER_CALL_RE.finditer(text):
                expr = cm.group(1).strip()
                pos = cm.start()
                expr_nocast = re.sub(r"^\(\s*(?:int|GameMessageType)\s*\)\s*", "", expr)

                if expr_nocast in enum_by_name:
                    _record(enum_by_name[expr_nocast], rel)
                    continue

                # Prefer innermost enclosing loop scope when variable names shadow each other
                # (including unresolved inner loops, which poison the variable).
                plus_m = re.fullmatch(r"(MSG_[A-Z0-9_]+)\s*\+\s*([A-Za-z_]\w*)", expr_nocast)
                if plus_m:
                    base_name, var = plus_m.group(1), plus_m.group(2)
                    matching_scopes = [
                        (bend - bstart, kind, payload)
                        for bstart, bend, lvar, kind, payload in loop_scopes
                        if lvar == var and bstart <= pos <= bend
                    ]
                    if base_name in enum_by_name and matching_scopes:
                        matching_scopes.sort(key=lambda item: item[0])
                        _, inner_kind, inner_payload = matching_scopes[0]
                        if inner_kind == "range" and inner_payload is not None:
                            lo, hi = inner_payload
                            base_id = enum_by_name[base_name]
                            for offset in range(lo, hi):
                                target_id = base_id + offset
                                if target_id in enum_by_id:
                                    _record(target_id, rel)
                                else:
                                    unresolved.append(f"{rel}: out-of-enum registerHandler({base_name} + {offset} = {target_id})")
                        else:
                            unresolved.append(f"{rel}: registerHandler({expr})")
                    else:
                        unresolved.append(f"{rel}: registerHandler({expr})")
                    continue

                if re.fullmatch(r"[A-Za-z_]\w*", expr_nocast):
                    matching_scopes = [
                        (bend - bstart, kind, payload)
                        for bstart, bend, lvar, kind, payload in loop_scopes
                        if lvar == expr_nocast and bstart <= pos <= bend
                    ]
                    if matching_scopes:
                        matching_scopes.sort(key=lambda item: item[0])
                        _, inner_kind, inner_payload = matching_scopes[0]
                        if inner_kind == "init_list" and inner_payload is not None:
                            for msg_name in inner_payload:
                                if msg_name in enum_by_name:
                                    _record(enum_by_name[msg_name], rel)
                                else:
                                    unresolved.append(f"{rel}: unknown loop msg {msg_name}")
                        else:
                            unresolved.append(f"{rel}: registerHandler({expr})")
                    else:
                        unresolved.append(f"{rel}: registerHandler({expr})")
                    continue

                unresolved.append(f"{rel}: registerHandler({expr})")

    return DispatcherInventory(
        enum_by_name=enum_by_name,
        enum_by_id=enum_by_id,
        handled_ids=handled_ids,
        handled_sources={k: sorted(v) for k, v in handled_sources.items()},
        unresolved_registrations=sorted(unresolved),
    )


def audit_retail_replay(replay_path: Path, repo_dir: Path) -> dict[str, Any]:
    """Audit a retail .BfME2Replay against OpenBFME's live command dispatcher and CRC structure."""
    if not replay_path.is_file():
        raise ReplayDiffError(f"Replay file not found: {replay_path}")
    try:
        summary = rotwk_replay.summarize(replay_path)
    except (rotwk_replay.ReplayError, OSError) as exc:
        raise ReplayDiffError(f"Failed to parse retail replay {replay_path}: {exc}") from exc

    inv = scan_registered_handlers(repo_dir)
    msgs: list[dict[str, Any]] = summary.pop("_messages")

    handled_counts: dict[str, dict[str, Any]] = {}
    unhandled_counts: dict[str, dict[str, Any]] = {}
    control_counts: dict[str, dict[str, Any]] = {}
    per_player: dict[int, collections.Counter[str]] = collections.defaultdict(collections.Counter)

    for m in msgs:
        mtype = int(m["type"])
        frame = int(m["frame"])
        player = int(m["player"])
        name = inv.enum_by_id.get(mtype) or rotwk_replay.MSG_NAMES.get(mtype, f"MSG_UNKNOWN_{mtype}")
        key = f"{mtype} {name}"

        if mtype in STREAM_CONTROL_TYPES:
            bucket = control_counts.setdefault(key, {"type": mtype, "name": name, "count": 0, "first_frame": frame})
            bucket["count"] += 1
            bucket["first_frame"] = min(bucket["first_frame"], frame)
            continue

        if mtype != rotwk_replay.MSG_LOGIC_CRC:
            per_player[player][name] += 1

        if mtype in inv.handled_ids:
            bucket = handled_counts.setdefault(
                key,
                {
                    "type": mtype,
                    "name": name,
                    "count": 0,
                    "first_frame": frame,
                    "sources": inv.handled_sources.get(mtype, []),
                },
            )
            bucket["count"] += 1
            bucket["first_frame"] = min(bucket["first_frame"], frame)
        else:
            bucket = unhandled_counts.setdefault(
                key,
                {"type": mtype, "name": name, "count": 0, "first_frame": frame, "players": set()},
            )
            bucket["count"] += 1
            bucket["first_frame"] = min(bucket["first_frame"], frame)
            bucket["players"].add(player)

    unhandled_list = []
    for key in sorted(unhandled_counts, key=lambda k: (-unhandled_counts[k]["count"], unhandled_counts[k]["type"])):
        entry = dict(unhandled_counts[key])
        entry["players"] = sorted(entry["players"])
        unhandled_list.append(entry)

    handled_list = [
        handled_counts[k]
        for k in sorted(handled_counts, key=lambda k: (-handled_counts[k]["count"], handled_counts[k]["type"]))
    ]
    control_list = [
        control_counts[k]
        for k in sorted(control_counts, key=lambda k: (-control_counts[k]["count"], control_counts[k]["type"]))
    ]

    opts = summary["header"]["options"]
    slots_out = [{"slot": idx, **sl} for idx, sl in enumerate(opts.get("slots", []))]

    total_logic_msgs = sum(e["count"] for e in handled_list) + sum(e["count"] for e in unhandled_list)
    unhandled_total = sum(e["count"] for e in unhandled_list)

    return {
        "file": replay_path.name,
        "complete": bool(summary["complete"]),
        "incomplete_reasons": list(summary["incomplete_reasons"]),
        "header": {
            "map": opts.get("map"),
            "map_crc": opts.get("map_crc"),
            "seed": opts.get("seed"),
            "starting_money": summary["header"]["starting_money"],
            "frame_count": summary["header"]["frame_count"],
            "last_message_frame": summary["last_message_frame"],
            "net_crc_interval": summary["header"]["net_crc_interval"],
            "desync_frame": summary["header"]["desync_frame"],
            "difficulty": summary["header"]["difficulty"],
            "game_rules": opts.get("game_rules"),
            "ini_crc": summary["header"]["ini_crc"],
            "create_a_hero_count": len(summary["header"]["create_a_hero"]),
            "slots": slots_out,
        },
        "commands": {
            "total_messages": summary["message_count"],
            "total_logic_messages": total_logic_msgs,
            "handled_message_count": total_logic_msgs - unhandled_total,
            "unhandled_message_count": unhandled_total,
            "handled_types": handled_list,
            "unhandled_types": unhandled_list,
            "stream_control_types": control_list,
            "per_player_command_counts": {
                str(p): {k: v for k, v in sorted(c.items())}
                for p, c in sorted(per_player.items())
            },
        },
        "crc": summary["crc"],
        "dispatcher_inventory": {
            "registered_handler_count": len(inv.handled_ids),
            "unresolved_registrations": inv.unresolved_registrations,
        },
    }


def render_audit_markdown(report: dict[str, Any]) -> str:
    h = report["header"]
    cmd = report["commands"]
    crc = report["crc"]
    lines = [
        f"# Retail Replay Compatibility Audit — `{report['file']}`",
        "",
        "## Match Setup",
        "",
        f"- **Map:** `{h['map']}` (CRC `{h['map_crc']:#010x}`)",
        f"- **Seed:** `{h['seed']}` | **Starting Money:** `{h['starting_money']}` | **Difficulty:** `{h['difficulty']}`",
        f"- **Frames:** declared `{h['frame_count']}`, last message `{h['last_message_frame']}` | **Complete:** `{'yes' if report['complete'] else 'no'}`",
        f"- **Retail CRC checkpoints:** **{crc['checkpoints']}** (records: {crc['count']}, intervals: `{crc['intervals']}`, retail disagreements: `{crc['disagreements'] or 'none'}`)",
    ]
    if report["incomplete_reasons"]:
        lines.append(f"- `unverified`: replay incomplete — {'; '.join(report['incomplete_reasons'])}")
    if report["dispatcher_inventory"]["unresolved_registrations"]:
        unres = ", ".join(report["dispatcher_inventory"]["unresolved_registrations"])
        lines.append(f"- `unverified`: unresolved C++ dispatcher registrations — `{unres}`")

    lines.extend([
        "",
        "### Slots",
        "",
        "| Slot | Kind | Name / AI Tier | Template | Start | Team | Color |",
        "|---:|---|---|---:|---:|---:|---:|",
    ])
    for sl in h["slots"]:
        kind = sl["kind"]
        if kind in ("open", "closed"):
            continue
        who = sl.get("name", "") if kind == "human" else sl.get("ai_level", "")
        lines.append(
            f"| {sl['slot']} | `{kind}` | `{who}` | {sl.get('player_template', '-')} "
            f"| {sl.get('start_pos', '-')} | {sl.get('team', '-')} | {sl.get('color', '-')} |"
        )

    lines.extend([
        "",
        "## OpenBFME Command Dispatcher Coverage",
        "",
        f"- Logic commands in replay: **{cmd['total_logic_messages']}** "
        f"(handled: **{cmd['handled_message_count']}**, unhandled: **{cmd['unhandled_message_count']}**)",
        "",
    ])
    if cmd["unhandled_types"]:
        lines.extend([
            "### Unhandled Commands in OpenBFME (Will Be Dropped on Playback)",
            "",
            "| Type ID | Message | Count | First Frame | Players |",
            "|---:|---|---:|---:|---|",
        ])
        for u in cmd["unhandled_types"]:
            players_s = ", ".join(str(p) for p in u["players"])
            lines.append(f"| {u['type']} | `{u['name']}` | {u['count']} | {u['first_frame']} | {players_s} |")
    else:
        lines.append("_All logic commands in this replay have registered OpenBFME handlers._")

    if cmd["handled_types"]:
        lines.extend([
            "",
            "### Handled Logic Commands",
            "",
            "| Type ID | Message | Count | First Frame |",
            "|---:|---|---:|---:|",
        ])
        for e in cmd["handled_types"]:
            lines.append(f"| {e['type']} | `{e['name']}` | {e['count']} | {e['first_frame']} |")

    if cmd["stream_control_types"]:
        lines.extend([
            "",
            "### Stream Control Messages (Non-Logic)",
            "",
            "| Type ID | Message | Count | First Frame |",
            "|---:|---|---:|---:|",
        ])
        for e in cmd["stream_control_types"]:
            lines.append(f"| {e['type']} | `{e['name']}` | {e['count']} | {e['first_frame']} |")

    if cmd["per_player_command_counts"]:
        lines.extend([
            "",
            "### Per-Player Logic Command Totals",
            "",
            "| Player | Total Commands | Breakdown |",
            "|---:|---:|---|",
        ])
        for pid, counts in sorted(cmd["per_player_command_counts"].items(), key=lambda kv: int(kv[0])):
            total_p = sum(counts.values())
            breakdown = ", ".join(f"`{k}`: {v}" for k, v in counts.items())
            lines.append(f"| {pid} | {total_p} | {breakdown} |")

    lines.append("")
    return "\n".join(lines)


def _require_nonneg_int(obj: dict[str, Any], key: str, where: str) -> int:
    val = obj.get(key)
    if isinstance(val, bool) or not isinstance(val, int) or val < 0:
        raise ReplayDiffError(f"{where}: field '{key}' must be a non-negative integer, got {val!r}")
    return val


def _optional_nonneg_int(obj: dict[str, Any], key: str, where: str) -> int | None:
    if key not in obj or obj[key] is None:
        return None
    return _require_nonneg_int(obj, key, where)


def _require_str(obj: dict[str, Any], key: str, where: str) -> str:
    val = obj.get(key)
    if not isinstance(val, str):
        raise ReplayDiffError(f"{where}: field '{key}' must be a string, got {val!r}")
    return val


def _parse_hex_u32(val: Any, key: str, where: str) -> int:
    if isinstance(val, int) and not isinstance(val, bool) and 0 <= val <= 0xFFFFFFFF:
        return val
    if isinstance(val, str):
        s = val.strip()
        if s.lower().startswith("0x"):
            s = s[2:]
        if re.fullmatch(r"[0-9A-Fa-f]{1,8}", s):
            return int(s, 16)
    raise ReplayDiffError(f"{where}: field '{key}' must be a u32 int or hex string, got {val!r}")


def _validate_count_map(val: Any, key: str, where: str) -> dict[str, int] | None:
    if val is None:
        return None
    if not isinstance(val, dict):
        raise ReplayDiffError(f"{where}: field '{key}' must be an object mapping template -> int")
    out: dict[str, int] = {}
    for k, v in val.items():
        if not isinstance(k, str) or isinstance(v, bool) or not isinstance(v, int) or v < 0:
            raise ReplayDiffError(f"{where}: invalid count map entry {k!r}: {v!r} in '{key}'")
        out[k] = v
    return out


def load_telemetry_jsonl(path: Path) -> list[dict[str, Any]]:
    """Load and strictly validate an OpenBFME telemetry JSONL file."""
    if not path.is_file():
        raise ReplayDiffError(f"Telemetry JSONL file not found: {path}")
    try:
        raw_lines = path.read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeDecodeError) as exc:
        raise ReplayDiffError(f"Failed to read telemetry file {path}: {exc}") from exc

    records: list[dict[str, Any]] = []
    prev_frame: int | None = None
    for lineno, line in enumerate(raw_lines, start=1):
        stripped = line.strip()
        if not stripped:
            continue
        where = f"{path}:{lineno}"
        try:
            obj = json.loads(stripped)
        except json.JSONDecodeError as exc:
            raise ReplayDiffError(f"{where}: invalid JSON: {exc}") from exc
        if not isinstance(obj, dict):
            raise ReplayDiffError(f"{where}: expected JSON object")

        frame = _require_nonneg_int(obj, "frame", where)
        if prev_frame is not None and frame <= prev_frame:
            raise ReplayDiffError(f"{where}: frames must strictly increase (got {frame} after {prev_frame})")
        prev_frame = frame

        state_hash = _parse_hex_u32(obj.get("state_hash"), "state_hash", where)
        total_objects = _require_nonneg_int(obj, "total_objects", where)
        unhandled_commands = _optional_nonneg_int(obj, "unhandled_commands", where)
        stops_count = _optional_nonneg_int(obj, "stops_count", where)

        raw_players = obj.get("players")
        if not isinstance(raw_players, list):
            raise ReplayDiffError(f"{where}: 'players' must be a list")
        players: dict[int, dict[str, Any]] = {}
        for p_idx, p in enumerate(raw_players):
            pwhere = f"{where} players[{p_idx}]"
            if not isinstance(p, dict):
                raise ReplayDiffError(f"{pwhere}: expected object")
            idx = _require_nonneg_int(p, "index", pwhere)
            if idx in players:
                raise ReplayDiffError(f"{pwhere}: duplicate player index {idx}")
            name = _require_str(p, "name", pwhere)
            side = _require_str(p, "side", pwhere)
            diff_val = p.get("difficulty")
            if isinstance(diff_val, bool) or not isinstance(diff_val, int):
                raise ReplayDiffError(f"{pwhere}: field 'difficulty' must be an int, got {diff_val!r}")

            defeated: bool | None = None
            if "defeated" in p and p["defeated"] is not None:
                if not isinstance(p["defeated"], bool):
                    raise ReplayDiffError(f"{pwhere}: 'defeated' must be a bool")
                defeated = p["defeated"]

            pos_hash: int | None = None
            if "unit_positions_hash" in p and p["unit_positions_hash"] is not None:
                pos_hash = _parse_hex_u32(p["unit_positions_hash"], "unit_positions_hash", pwhere)

            positions: dict[str, tuple[float, ...]] | None = None
            if "positions" in p and p["positions"] is not None:
                raw_pos = p["positions"]
                if not isinstance(raw_pos, dict):
                    raise ReplayDiffError(f"{pwhere}: 'positions' must be an object mapping id -> [x, y] or [x, y, z]")
                positions = {}
                for oid, coords in raw_pos.items():
                    if not isinstance(coords, list) or len(coords) not in (2, 3):
                        raise ReplayDiffError(f"{pwhere}: positions[{oid!r}] must have 2 or 3 numeric coordinates")
                    parsed_coords: list[float] = []
                    for c in coords:
                        if isinstance(c, bool) or not isinstance(c, (int, float)) or not math.isfinite(c):
                            raise ReplayDiffError(f"{pwhere}: positions[{oid!r}] contains non-finite or non-numeric coordinate")
                        parsed_coords.append(float(c))
                    positions[str(oid)] = tuple(parsed_coords)

            players[idx] = {
                "index": idx,
                "name": name,
                "side": side,
                "difficulty": diff_val,
                "money": _require_nonneg_int(p, "money", pwhere),
                "cp_used": _optional_nonneg_int(p, "cp_used", pwhere),
                "cp_max": _optional_nonneg_int(p, "cp_max", pwhere),
                "structures": _require_nonneg_int(p, "structures", pwhere),
                "units": _require_nonneg_int(p, "units", pwhere),
                "hordes": _optional_nonneg_int(p, "hordes", pwhere),
                "heroes": _optional_nonneg_int(p, "heroes", pwhere),
                "defeated": defeated,
                "building_counts": _validate_count_map(p.get("building_counts"), "building_counts", pwhere),
                "unit_counts": _validate_count_map(p.get("unit_counts"), "unit_counts", pwhere),
                "unit_positions_hash": pos_hash,
                "positions": positions,
            }

        new_stops: list[str] | None = None
        if "new_stops" in obj and obj["new_stops"] is not None:
            raw_stops = obj["new_stops"]
            if not isinstance(raw_stops, list) or not all(isinstance(s, str) for s in raw_stops):
                raise ReplayDiffError(f"{where}: 'new_stops' must be a list of strings")
            new_stops = list(raw_stops)

        records.append({
            "frame": frame,
            "state_hash": state_hash,
            "total_objects": total_objects,
            "unhandled_commands": unhandled_commands,
            "stops_count": stops_count,
            "new_stops": new_stops,
            "players": players,
        })

    if not records:
        raise ReplayDiffError(f"Telemetry JSONL file contains no frame records: {path}")
    return records


def _diff_count_maps(a: dict[str, int], b: dict[str, int]) -> dict[str, dict[str, int]]:
    out: dict[str, dict[str, int]] = {}
    for k in sorted(set(a) | set(b)):
        va, vb = a.get(k, 0), b.get(k, 0)
        if va != vb:
            out[k] = {"a": va, "b": vb, "delta": vb - va}
    return out


def _compare_positions(
    pos_a: dict[str, tuple[float, ...]],
    pos_b: dict[str, tuple[float, ...]],
) -> dict[str, Any] | None:
    keys_a = set(pos_a)
    keys_b = set(pos_b)
    only_a = sorted(keys_a - keys_b)
    only_b = sorted(keys_b - keys_a)
    shared = sorted(keys_a & keys_b)

    max_d = 0.0
    max_id: str | None = None
    dim_mismatches: list[str] = []
    for oid in shared:
        ca, cb = pos_a[oid], pos_b[oid]
        if len(ca) != len(cb):
            dim_mismatches.append(oid)
            continue
        sq = sum((b_v - a_v) ** 2 for a_v, b_v in zip(ca, cb))
        d = math.sqrt(sq)
        if d > max_d:
            max_d = d
            max_id = oid

    if max_d == 0.0 and not only_a and not only_b and not dim_mismatches:
        return None
    return {
        "max_distance": max_d,
        "object_id": max_id,
        "objects_compared": len(shared) - len(dim_mismatches),
        "only_in_a_ids": only_a,
        "only_in_b_ids": only_b,
        "dimension_mismatch_ids": dim_mismatches,
    }


def _retail_crc_by_frame(replay_path: Path) -> tuple[dict[int, dict[int, list[int]]], dict[str, Any]]:
    try:
        s = rotwk_replay.summarize(replay_path)
    except (rotwk_replay.ReplayError, OSError) as exc:
        raise ReplayDiffError(f"Failed to parse retail replay {replay_path}: {exc}") from exc
    s.pop("_messages", None)
    by_frame: dict[int, dict[int, list[int]]] = {}
    for rec in s["crc"]["records"]:
        f = int(rec.get("logic_frame", rec["frame"]))
        p = int(rec["player"])
        val = int(rec["crc"]) & 0xFFFFFFFF
        by_frame.setdefault(f, {}).setdefault(p, []).append(val)
    return by_frame, s


def _evaluate_retail_crc_parity(
    by_frame_run: dict[int, dict[str, Any]],
    retail_crcs: dict[int, dict[int, list[int]]],
) -> dict[str, Any]:
    checkpoints: list[dict[str, Any]] = []
    missing_frames: list[int] = []
    matched = 0
    mismatched = 0
    unverified_desync = 0
    first_mismatch: int | None = None

    for f in sorted(retail_crcs):
        rec = by_frame_run.get(f)
        if rec is None:
            missing_frames.append(f)
            continue
        per_player_hex: dict[str, Any] = {}
        all_vals: set[int] = set()
        duplicate_player_conflict = False
        for p, vals in sorted(retail_crcs[f].items()):
            uniq = sorted(set(vals))
            all_vals.update(uniq)
            if len(uniq) > 1:
                duplicate_player_conflict = True
            per_player_hex[str(p)] = f"{vals[0]:08X}" if len(vals) == 1 else [f"{v:08X}" for v in vals]

        retail_disagreement = len(all_vals) > 1 or duplicate_player_conflict
        if retail_disagreement:
            status = "unverified_retail_desync"
            unverified_desync += 1
        elif rec["state_hash"] in all_vals:
            status = "match"
            matched += 1
        else:
            status = "mismatch"
            mismatched += 1
            if first_mismatch is None:
                first_mismatch = f

        checkpoints.append({
            "frame": f,
            "openbfme_hash": f"{rec['state_hash']:08X}",
            "retail_crcs": per_player_hex,
            "retail_disagreement": retail_disagreement,
            "status": status,
        })

    return {
        "total_retail_checkpoints": len(retail_crcs),
        "compared_checkpoints": len(checkpoints),
        "missing_in_telemetry_frames": missing_frames,
        "matched_checkpoints": matched,
        "mismatched_checkpoints": mismatched,
        "unverified_retail_desync_checkpoints": unverified_desync,
        "no_checkpoints_compared": len(checkpoints) == 0,
        "first_mismatch_frame": first_mismatch,
        "checkpoints": checkpoints,
    }


def _fmt_frame_preview(frames: list[int], limit: int = 10) -> str:
    shown = ", ".join(str(x) for x in frames[:limit])
    if len(frames) > limit:
        shown += f" (+{len(frames) - limit} more)"
    return shown


def diff_telemetry_runs(
    records_a: list[dict[str, Any]],
    records_b: list[dict[str, Any]] | None,
    label_a: str = "run_a",
    label_b: str = "run_b",
    retail_path: Path | None = None,
) -> dict[str, Any]:
    """Diff two OpenBFME telemetry runs (and/or compare against a retail .BfME2Replay's CRC timeline)."""
    retail_crcs: dict[int, dict[int, list[int]]] = {}
    retail_meta: dict[str, Any] | None = None
    if retail_path is not None:
        retail_crcs, retail_meta = _retail_crc_by_frame(retail_path)

    if records_b is None:
        if retail_path is None or retail_meta is None:
            raise ReplayDiffError("diff requires either two telemetry files or one telemetry file plus --retail")
        by_frame_a = {r["frame"]: r for r in records_a}
        crc_parity = _evaluate_retail_crc_parity(by_frame_a, retail_crcs)

        last_a = records_a[-1]
        all_stops: list[str] = []
        seen_stops: set[str] = set()
        for r in records_a:
            for st in (r["new_stops"] or ()):
                if st not in seen_stops:
                    seen_stops.add(st)
                    all_stops.append(st)

        return {
            "mode": "telemetry_vs_retail",
            "label_a": label_a,
            "retail_file": retail_path.name,
            "retail_complete": bool(retail_meta["complete"]),
            "retail_incomplete_reasons": list(retail_meta["incomplete_reasons"]),
            "coverage": {
                "telemetry_frames": len(records_a),
                "first_frame": records_a[0]["frame"],
                "last_frame": last_a["frame"],
                "retail_declared_frames": retail_meta["header"]["frame_count"],
                "retail_last_message_frame": retail_meta["last_message_frame"],
                "retail_crc_checkpoints_total": crc_parity["total_retail_checkpoints"],
                "retail_crc_checkpoints_compared": crc_parity["compared_checkpoints"],
                "retail_crc_checkpoints_missing_in_telemetry": crc_parity["missing_in_telemetry_frames"],
            },
            "crc_parity": crc_parity,
            "final_snapshot": {
                "frame": last_a["frame"],
                "state_hash": f"{last_a['state_hash']:08X}",
                "total_objects": last_a["total_objects"],
                "unhandled_commands": last_a["unhandled_commands"],
                "stops_count": last_a["stops_count"],
                "observed_stops": all_stops,
                "players": [
                    {k: v for k, v in p.items() if k != "positions"}
                    for _, p in sorted(last_a["players"].items())
                ],
            },
        }

    # Two telemetry runs: A vs B (+ optional complete retail CRC parity for both)
    map_a = {r["frame"]: r for r in records_a}
    map_b = {r["frame"]: r for r in records_b}
    frames_a = sorted(map_a)
    frames_b = sorted(map_b)
    shared_frames = sorted(set(frames_a) & set(frames_b))
    only_a = sorted(set(frames_a) - set(frames_b))
    only_b = sorted(set(frames_b) - set(frames_a))

    if not shared_frames:
        raise ReplayDiffError(
            f"No overlapping checkpoint frames between {label_a} ({frames_a[0]}..{frames_a[-1]}) "
            f"and {label_b} ({frames_b[0]}..{frames_b[-1]})"
        )

    first_hash_div: dict[str, Any] | None = None
    first_metric_div: dict[str, int] = {}
    frame_diffs: list[dict[str, Any]] = []
    identical_frames = 0

    for f in shared_frames:
        ra, rb = map_a[f], map_b[f]
        hash_eq = ra["state_hash"] == rb["state_hash"]
        if not hash_eq and first_hash_div is None:
            first_hash_div = {
                "frame": f,
                "hash_a": f"{ra['state_hash']:08X}",
                "hash_b": f"{rb['state_hash']:08X}",
            }

        player_diffs: list[dict[str, Any]] = []
        all_pidx = sorted(set(ra["players"]) | set(rb["players"]))
        for pidx in all_pidx:
            pa = ra["players"].get(pidx)
            pb = rb["players"].get(pidx)
            if pa is None or pb is None:
                first_metric_div.setdefault("player_roster", f)
                player_diffs.append({
                    "index": pidx,
                    "present_in_a": pa is not None,
                    "present_in_b": pb is not None,
                })
                continue

            deltas: dict[str, Any] = {}
            for meta_key in ("name", "side", "difficulty"):
                if pa[meta_key] != pb[meta_key]:
                    first_metric_div.setdefault("player_metadata", f)
                    deltas[meta_key] = {"a": pa[meta_key], "b": pb[meta_key]}
            for mkey in ("money", "cp_used", "cp_max", "structures", "units", "hordes", "heroes"):
                va, vb = pa[mkey], pb[mkey]
                if va != vb:
                    first_metric_div.setdefault(mkey, f)
                    if va is None or vb is None:
                        deltas[mkey] = {"a": va, "b": vb, "presence_mismatch": True}
                    else:
                        deltas[mkey] = {"a": va, "b": vb, "delta": vb - va}
            if pa["defeated"] != pb["defeated"]:
                first_metric_div.setdefault("defeated", f)
                deltas["defeated"] = {"a": pa["defeated"], "b": pb["defeated"]}
            if pa["unit_positions_hash"] != pb["unit_positions_hash"]:
                first_metric_div.setdefault("unit_positions_hash", f)
                deltas["unit_positions_hash"] = {
                    "a": None if pa["unit_positions_hash"] is None else f"{pa['unit_positions_hash']:08X}",
                    "b": None if pb["unit_positions_hash"] is None else f"{pb['unit_positions_hash']:08X}",
                }
            for cmap_key in ("building_counts", "unit_counts"):
                ca, cb = pa[cmap_key], pb[cmap_key]
                if ca is None and cb is None:
                    continue
                if ca is None or cb is None:
                    first_metric_div.setdefault(cmap_key, f)
                    deltas[cmap_key] = {"a": ca, "b": cb, "presence_mismatch": True}
                else:
                    cdiff = _diff_count_maps(ca, cb)
                    if cdiff:
                        first_metric_div.setdefault(cmap_key, f)
                        deltas[cmap_key] = cdiff
            pos_a, pos_b = pa["positions"], pb["positions"]
            if pos_a is not None or pos_b is not None:
                if pos_a is None or pos_b is None:
                    first_metric_div.setdefault("positions", f)
                    deltas["position_drift"] = {"a_present": pos_a is not None, "b_present": pos_b is not None, "presence_mismatch": True}
                else:
                    pdiff = _compare_positions(pos_a, pos_b)
                    if pdiff is not None:
                        first_metric_div.setdefault("positions", f)
                        deltas["position_drift"] = pdiff

            if deltas:
                player_diffs.append({
                    "index": pidx,
                    "name": pa["name"],
                    "side": pa["side"],
                    "difficulty": pa["difficulty"],
                    "deltas": deltas,
                })

        global_deltas: dict[str, Any] = {}
        for gkey in ("total_objects", "unhandled_commands", "stops_count"):
            va, vb = ra[gkey], rb[gkey]
            if va != vb:
                first_metric_div.setdefault(gkey, f)
                if va is None or vb is None:
                    global_deltas[gkey] = {"a": va, "b": vb, "presence_mismatch": True}
                else:
                    global_deltas[gkey] = {"a": va, "b": vb, "delta": vb - va}

        stops_a, stops_b = ra["new_stops"], rb["new_stops"]
        if stops_a != stops_b:
            first_metric_div.setdefault("new_stops", f)
            if stops_a is None or stops_b is None:
                global_deltas["new_stops"] = {"a": stops_a, "b": stops_b, "presence_mismatch": True}
            else:
                global_deltas["new_stops"] = {
                    "a": stops_a,
                    "b": stops_b,
                    "only_in_a": sorted(set(stops_a) - set(stops_b)),
                    "only_in_b": sorted(set(stops_b) - set(stops_a)),
                }

        if hash_eq and not player_diffs and not global_deltas:
            identical_frames += 1
        else:
            frame_diffs.append({
                "frame": f,
                "hash_a": f"{ra['state_hash']:08X}",
                "hash_b": f"{rb['state_hash']:08X}",
                "hash_equal": hash_eq,
                "global_deltas": global_deltas,
                "player_diffs": player_diffs,
            })

    result: dict[str, Any] = {
        "mode": "telemetry_vs_telemetry",
        "label_a": label_a,
        "label_b": label_b,
        "retail_file": retail_path.name if retail_path is not None else None,
        "coverage": {
            "shared_frames": len(shared_frames),
            "identical_frames": identical_frames,
            "divergent_frames": len(frame_diffs),
            "only_in_a_frames": only_a,
            "only_in_b_frames": only_b,
            "truncated_comparison": bool(only_a or only_b),
        },
        "first_hash_divergence": first_hash_div,
        "first_metric_divergence": {k: first_metric_div[k] for k in sorted(first_metric_div)},
        "frame_diffs": frame_diffs,
    }
    if retail_path is not None and retail_meta is not None:
        result["retail_complete"] = bool(retail_meta["complete"])
        result["retail_incomplete_reasons"] = list(retail_meta["incomplete_reasons"])
        result["retail_crc_parity"] = {
            "a": _evaluate_retail_crc_parity(map_a, retail_crcs),
            "b": _evaluate_retail_crc_parity(map_b, retail_crcs),
        }
    return result


def render_diff_markdown(report: dict[str, Any]) -> str:
    mode = report["mode"]
    cov = report["coverage"]
    if mode == "telemetry_vs_retail":
        crc = report["crc_parity"]
        fin = report["final_snapshot"]
        lines = [
            f"# Replay Telemetry vs. Retail — `{report['label_a']}` vs `{report['retail_file']}`",
            "",
            "## Summary",
            "",
            f"- Telemetry frames: **{cov['telemetry_frames']}** (`{cov['first_frame']}..{cov['last_frame']}`)",
            f"- Retail replay frames: declared **{cov['retail_declared_frames']}**, last message **{cov['retail_last_message_frame']}**",
            f"- Retail CRC checkpoints compared: **{cov['retail_crc_checkpoints_compared']} / {cov['retail_crc_checkpoints_total']}** "
            f"(matched: **{crc['matched_checkpoints']}**, mismatched: **{crc['mismatched_checkpoints']}**, "
            f"retail desync: **{crc['unverified_retail_desync_checkpoints']}**)",
            f"- First CRC mismatch frame: `{'n/a (no checkpoints compared)' if crc['no_checkpoints_compared'] else (crc['first_mismatch_frame'] if crc['first_mismatch_frame'] is not None else 'none')}`",
            f"- Final state (`frame {fin['frame']}`): hash `{fin['state_hash']}`, objects **{fin['total_objects']}**, "
            f"unhandled commands **{fin['unhandled_commands'] if fin['unhandled_commands'] is not None else 'n/a'}**, "
            f"stops **{fin['stops_count'] if fin['stops_count'] is not None else 'n/a'}**",
        ]
        if not report["retail_complete"]:
            lines.append(f"- `unverified`: retail replay incomplete — {'; '.join(report['retail_incomplete_reasons'])}")
        if crc["no_checkpoints_compared"]:
            lines.append("- `unverified`: no retail `MSG_LOGIC_CRC` checkpoints were compared (no CRC parity evidence)")
        if crc["unverified_retail_desync_checkpoints"]:
            lines.append(
                f"- `unverified`: **{crc['unverified_retail_desync_checkpoints']}** retail CRC checkpoint(s) "
                f"had cross-player or duplicate disagreement inside the retail replay itself"
            )
        if cov["retail_crc_checkpoints_missing_in_telemetry"]:
            miss = _fmt_frame_preview(cov["retail_crc_checkpoints_missing_in_telemetry"])
            lines.append(
                f"- `unverified`: {len(cov['retail_crc_checkpoints_missing_in_telemetry'])} retail CRC checkpoint(s) "
                f"absent from telemetry (`{miss}`)"
            )

        bad_cps = [c for c in crc["checkpoints"] if c["status"] != "match"]
        if bad_cps:
            lines.extend([
                "",
                "## Mismatched / Unverified CRC Checkpoints",
                "",
                "| Frame | Status | OpenBFME Hash | Retail CRCs |",
                "|---:|---|---|---|",
            ])
            for c in bad_cps[:20]:
                rc_str = ", ".join(f"p{p}={v}" for p, v in sorted(c["retail_crcs"].items(), key=lambda kv: int(kv[0])))
                lines.append(f"| {c['frame']} | `{c['status']}` | `{c['openbfme_hash']}` | `{rc_str}` |")
            if len(bad_cps) > 20:
                lines.append(f"\n_Showing first 20 of {len(bad_cps)} non-matching CRC checkpoints._")

        lines.extend([
            "",
            f"## Final Player Snapshot (Frame {fin['frame']})",
            "",
            "| Player | Side | Diff | Money | CP | Structures | Units | Hordes | Heroes | Defeated |",
            "|---|---|---:|---:|---|---:|---:|---:|---:|---|",
        ])
        for p in fin["players"]:
            cp_s = f"{p['cp_used']}/{p['cp_max']}" if p["cp_used"] is not None or p["cp_max"] is not None else "-"
            hordes_s = str(p["hordes"]) if p["hordes"] is not None else "-"
            heroes_s = str(p["heroes"]) if p["heroes"] is not None else "-"
            def_s = "-" if p["defeated"] is None else ("yes" if p["defeated"] else "no")
            lines.append(
                f"| `{p['name']}` (#{p['index']}) | `{p['side']}` | {p['difficulty']} | {p['money']} "
                f"| {cp_s} | {p['structures']} | {p['units']} | {hordes_s} | {heroes_s} | {def_s} |"
            )

        if fin["observed_stops"]:
            lines.extend(["", "## Observed Simulation Stops", ""])
            for st in fin["observed_stops"]:
                lines.append(f"- `{st}`")

        lines.append("")
        return "\n".join(lines)

    # telemetry_vs_telemetry
    la, lb = report["label_a"], report["label_b"]
    fhd = report["first_hash_divergence"]
    lines = [
        f"# Match Telemetry Diff — `{la}` vs `{lb}`",
        "",
        "## Summary",
        "",
        f"- Shared checkpoints: **{cov['shared_frames']}** (identical: **{cov['identical_frames']}**, divergent: **{cov['divergent_frames']}**)",
        f"- First state-hash divergence: "
        + (f"**frame {fhd['frame']}** (`{fhd['hash_a']}` vs `{fhd['hash_b']}`)" if fhd else "**none** (bit-identical hashes across all shared checkpoints)"),
    ]
    if cov["truncated_comparison"]:
        only_a_s = _fmt_frame_preview(cov["only_in_a_frames"]) if cov["only_in_a_frames"] else "none"
        only_b_s = _fmt_frame_preview(cov["only_in_b_frames"]) if cov["only_in_b_frames"] else "none"
        lines.append(
            f"- `unverified`: mismatched checkpoint coverage — only in `{la}`: **{len(cov['only_in_a_frames'])}** (`{only_a_s}`), "
            f"only in `{lb}`: **{len(cov['only_in_b_frames'])}** (`{only_b_s}`)"
        )

    if report.get("retail_crc_parity"):
        rcp = report["retail_crc_parity"]
        ra_c, rb_c = rcp["a"], rcp["b"]
        ra_first = "n/a" if ra_c["no_checkpoints_compared"] else (ra_c["first_mismatch_frame"] if ra_c["first_mismatch_frame"] is not None else "none")
        rb_first = "n/a" if rb_c["no_checkpoints_compared"] else (rb_c["first_mismatch_frame"] if rb_c["first_mismatch_frame"] is not None else "none")
        lines.append(
            f"- Retail replay overlay (`{report['retail_file']}`): "
            f"`{la}` matched **{ra_c['matched_checkpoints']}/{ra_c['compared_checkpoints']}** "
            f"(first mismatch: `{ra_first}`), "
            f"`{lb}` matched **{rb_c['matched_checkpoints']}/{rb_c['compared_checkpoints']}** "
            f"(first mismatch: `{rb_first}`)"
        )
        if not report.get("retail_complete", True):
            lines.append(f"- `unverified`: retail replay incomplete — {'; '.join(report.get('retail_incomplete_reasons', []))}")
        if ra_c["no_checkpoints_compared"] or rb_c["no_checkpoints_compared"]:
            lines.append("- `unverified`: no retail `MSG_LOGIC_CRC` checkpoints were compared for one or both runs")
        if ra_c["unverified_retail_desync_checkpoints"] or rb_c["unverified_retail_desync_checkpoints"]:
            lines.append("- `unverified`: retail replay contained cross-player or duplicate CRC disagreements")
        if ra_c["missing_in_telemetry_frames"] or rb_c["missing_in_telemetry_frames"]:
            lines.append(
                f"- `unverified`: missing retail CRC checkpoints — `{la}` missing {len(ra_c['missing_in_telemetry_frames'])}, "
                f"`{lb}` missing {len(rb_c['missing_in_telemetry_frames'])}"
            )

    if report["first_metric_divergence"]:
        lines.extend([
            "",
            "## First Divergence Frame by Metric",
            "",
            "| Metric | First Divergent Frame |",
            "|---|---:|",
        ])
        for k, f in sorted(report["first_metric_divergence"].items(), key=lambda kv: (kv[1], kv[0])):
            lines.append(f"| `{k}` | {f} |")

    if report["frame_diffs"]:
        lines.extend([
            "",
            "## Divergent Checkpoints",
            "",
            f"| Frame | `{la}` Hash | `{lb}` Hash | Global Deltas | Player Deltas |",
            "|---:|---|---|---|---|",
        ])
        for fd in report["frame_diffs"][:20]:
            gparts = []
            for k, v in sorted(fd["global_deltas"].items()):
                if k == "new_stops":
                    gparts.append("new_stops:presence" if v.get("presence_mismatch") else "new_stops:diff")
                else:
                    gparts.append(f"{k}:{v['a']}->{v['b']}")
            pparts = []
            for pd in fd["player_diffs"]:
                if "deltas" not in pd:
                    pparts.append(f"p{pd['index']}:roster")
                    continue
                dkeys = ",".join(sorted(pd["deltas"]))
                pparts.append(f"p{pd['index']}({dkeys})")
            lines.append(
                f"| {fd['frame']} | `{fd['hash_a']}` | `{fd['hash_b']}` "
                f"| {', '.join(gparts) or '-'} | {', '.join(pparts) or '-'} |"
            )
        if len(report["frame_diffs"]) > 20:
            lines.append(f"\n_Showing first 20 of {len(report['frame_diffs'])} divergent checkpoints._")
    lines.append("")
    return "\n".join(lines)


def _invoke_peer_retail_replay(
    peer: Path,
    replay_path: Path,
    telemetry_out: Path,
    *,
    rotwk: Path | None = None,
    bfme2: Path | None = None,
    edition: str = "rotwk",
    uber: bool = False,
    rng: str = "zh",
    telemetry_interval: int = 50,
    telemetry_positions: bool = False,
    max_frames: int | None = None,
    report_out: Path | None = None,
) -> subprocess.CompletedProcess[str]:
    if not peer.is_file():
        raise ReplayDiffError(f"openbfme_peer binary not found: {peer}")
    if not replay_path.is_file():
        raise ReplayDiffError(f"Retail replay file not found: {replay_path}")
    if telemetry_interval < 1:
        raise ReplayDiffError(f"--telemetry-interval must be >= 1, got {telemetry_interval}")
    if max_frames is not None and max_frames < 1:
        raise ReplayDiffError(f"--max-frames must be >= 1, got {max_frames}")
    if edition not in ("rotwk", "bfme2"):
        raise ReplayDiffError(f"--edition must be 'rotwk' or 'bfme2', got {edition!r}")
    if edition == "bfme2" and rotwk is not None:
        raise ReplayDiffError("--rotwk cannot be combined with --edition bfme2")
    if rng not in ("zh", "rotwk"):
        raise ReplayDiffError(f"--rng must be 'zh' or 'rotwk', got {rng!r}")

    telemetry_out.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(peer)]
    if edition == "bfme2":
        cmd.append("--edition=bfme2")
    elif rotwk is not None:
        cmd.extend(["--rotwk", str(rotwk)])
    if bfme2 is not None:
        cmd.extend(["--bfme2", str(bfme2)])
    if uber:
        cmd.append("--uber")
    cmd.extend([
        "--rng", rng,
        "--retail-replay", str(replay_path),
        "--telemetry", str(telemetry_out),
        "--telemetry-interval", str(telemetry_interval),
    ])
    if telemetry_positions:
        cmd.append("--telemetry-positions")
    if max_frames is not None:
        cmd.extend(["--max-frames", str(max_frames)])
    if report_out is not None:
        report_out.parent.mkdir(parents=True, exist_ok=True)
        cmd.extend(["--report", str(report_out)])

    try:
        proc = subprocess.run(cmd, check=False, capture_output=True, text=True, encoding="utf-8", errors="replace")
    except OSError as exc:
        raise ReplayDiffError(f"Failed to execute {peer}: {exc}") from exc
    if proc.returncode != 0:
        detail = (proc.stderr or proc.stdout or "").strip()
        raise ReplayDiffError(
            f"openbfme_peer ({peer.name}) failed with exit code {proc.returncode}"
            + (f": {detail}" if detail else "")
        )
    return proc


def run_retail_replay_diff(
    replay_path: Path,
    peer: Path,
    *,
    peer_b: Path | None = None,
    compare_uber: bool = False,
    rotwk: Path | None = None,
    bfme2: Path | None = None,
    edition: str = "rotwk",
    uber: bool = False,
    rng: str = "zh",
    telemetry_interval: int = 50,
    telemetry_positions: bool = False,
    max_frames: int | None = None,
    out_telemetry: Path | None = None,
    out_telemetry_b: Path | None = None,
    out_report: Path | None = None,
    out_report_b: Path | None = None,
    label_a: str | None = None,
    label_b: str | None = None,
) -> dict[str, Any]:
    """Run openbfme_peer headlessly on a retail .BfME2Replay and diff telemetry against retail (or A vs B)."""
    if compare_uber and peer_b is not None:
        raise ReplayDiffError("--compare-uber and --peer-b are mutually exclusive")
    if compare_uber and uber:
        raise ReplayDiffError("--compare-uber cannot be combined with --uber")
    two_run = compare_uber or peer_b is not None
    if not two_run and (out_telemetry_b is not None or out_report_b is not None):
        raise ReplayDiffError("--out-telemetry-b / --out-report-b require --compare-uber or --peer-b")

    with tempfile.TemporaryDirectory(prefix="openbfme_replay_diff_") as tmpdir:
        tmp = Path(tmpdir)
        tel_a = out_telemetry.resolve() if out_telemetry is not None else tmp / "run_a.jsonl"
        rep_a = out_report.resolve() if out_report is not None else tmp / "report_a.txt"
        tel_b = out_telemetry_b.resolve() if out_telemetry_b is not None else tmp / "run_b.jsonl"
        rep_b = out_report_b.resolve() if out_report_b is not None else tmp / "report_b.txt"
        if two_run:
            if tel_a == tel_b:
                raise ReplayDiffError(f"--out-telemetry and --out-telemetry-b resolve to the same path: {tel_a}")
            if rep_a == rep_b:
                raise ReplayDiffError(f"--out-report and --out-report-b resolve to the same path: {rep_a}")

        _invoke_peer_retail_replay(
            peer,
            replay_path,
            tel_a,
            rotwk=rotwk,
            bfme2=bfme2,
            edition=edition,
            uber=uber,
            rng=rng,
            telemetry_interval=telemetry_interval,
            telemetry_positions=telemetry_positions,
            max_frames=max_frames,
            report_out=rep_a,
        )
        rec_a = load_telemetry_jsonl(tel_a)
        second_peer = peer if compare_uber else peer_b
        if compare_uber:
            default_a, default_b = "original", "enhanced"
        elif second_peer is not None and peer.stem == second_peer.stem:
            pa = f"{peer.parent.name}/{peer.stem}"
            pb = f"{second_peer.parent.name}/{second_peer.stem}"
            default_a, default_b = (pa, pb) if pa != pb else ("peer_a", "peer_b")
        else:
            default_a = peer.stem
            default_b = second_peer.stem if second_peer is not None else "run_b"
        eff_label_a = label_a or default_a

        if not two_run:
            return diff_telemetry_runs(rec_a, None, label_a=eff_label_a, retail_path=replay_path)

        assert second_peer is not None
        _invoke_peer_retail_replay(
            second_peer,
            replay_path,
            tel_b,
            rotwk=rotwk,
            bfme2=bfme2,
            edition=edition,
            uber=True if compare_uber else uber,
            rng=rng,
            telemetry_interval=telemetry_interval,
            telemetry_positions=telemetry_positions,
            max_frames=max_frames,
            report_out=rep_b,
        )
        rec_b = load_telemetry_jsonl(tel_b)
        eff_label_b = label_b or default_b
        return diff_telemetry_runs(rec_a, rec_b, label_a=eff_label_a, label_b=eff_label_b, retail_path=replay_path)


def build_parser() -> argparse.ArgumentParser:
    default_repo = Path(__file__).resolve().parents[2]
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="command", required=True)

    p_audit = sub.add_parser("audit", help="Audit a retail .BfME2Replay against OpenBFME's live command dispatcher.")
    p_audit.add_argument("replay", type=Path, help="Path to retail .BfME2Replay file.")
    p_audit.add_argument("--repo", type=Path, default=default_repo, help="OpenBFME repository root.")
    p_audit.add_argument("--out-json", type=Path, default=None)
    p_audit.add_argument("--out-md", type=Path, default=None)

    p_diff = sub.add_parser("diff", help="Diff two telemetry JSONL runs or compare one run against a retail .BfME2Replay.")
    p_diff.add_argument("telemetry_a", type=Path, help="Primary telemetry JSONL file.")
    p_diff.add_argument("telemetry_b", type=Path, nargs="?", default=None, help="Optional second telemetry JSONL file.")
    p_diff.add_argument("--retail", type=Path, default=None, help="Optional retail .BfME2Replay for CRC overlay/comparison.")
    p_diff.add_argument("--label-a", type=str, default=None)
    p_diff.add_argument("--label-b", type=str, default=None)
    p_diff.add_argument("--out-json", type=Path, default=None)
    p_diff.add_argument("--out-md", type=Path, default=None)

    p_run = sub.add_parser("run", help="Run openbfme_peer headlessly on a retail .BfME2Replay and diff telemetry.")
    p_run.add_argument("replay", type=Path, help="Path to retail .BfME2Replay file.")
    p_run.add_argument("--peer", type=Path, required=True, help="Path to openbfme_peer executable.")
    p_run.add_argument("--peer-b", type=Path, default=None, help="Optional second openbfme_peer executable for A/B diff.")
    p_run.add_argument("--compare-uber", action="store_true", help="Run Original vs. Enhanced (--uber) on --peer and diff.")
    p_run.add_argument("--rotwk", type=Path, default=None, help="Path to RotWK install (optional if ROTWK_INSTALL set).")
    p_run.add_argument("--bfme2", type=Path, default=None, help="Path to BFME2 install (optional if BFME2_INSTALL set).")
    p_run.add_argument("--edition", choices=("rotwk", "bfme2"), default="rotwk")
    p_run.add_argument("--uber", action="store_true", help="Run under Enhanced (--uber) simulation profile.")
    p_run.add_argument("--rng", choices=("zh", "rotwk"), default="zh")
    p_run.add_argument("--telemetry-interval", type=int, default=50)
    p_run.add_argument("--telemetry-positions", action="store_true")
    p_run.add_argument("--max-frames", type=int, default=None)
    p_run.add_argument("--out-telemetry", type=Path, default=None, help="Save run A telemetry JSONL here.")
    p_run.add_argument("--out-telemetry-b", type=Path, default=None, help="Save run B telemetry JSONL here.")
    p_run.add_argument("--out-report", type=Path, default=None, help="Save run A peer report here.")
    p_run.add_argument("--out-report-b", type=Path, default=None, help="Save run B peer report here.")
    p_run.add_argument("--label-a", type=str, default=None)
    p_run.add_argument("--label-b", type=str, default=None)
    p_run.add_argument("--out-json", type=Path, default=None)
    p_run.add_argument("--out-md", type=Path, default=None)
    return ap


def _emit(report: dict[str, Any], md: str, out_json: Path | None, out_md: Path | None) -> None:
    if out_json is not None:
        out_json.parent.mkdir(parents=True, exist_ok=True)
        out_json.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    if out_md is not None:
        out_md.parent.mkdir(parents=True, exist_ok=True)
        out_md.write_text(md, encoding="utf-8")
    if out_json is None and out_md is None:
        sys.stdout.write(md)


def main(argv: list[str] | None = None) -> int:
    ap = build_parser()
    args = ap.parse_args(argv)
    try:
        if args.command == "audit":
            report = audit_retail_replay(args.replay.resolve(), args.repo.resolve())
            _emit(report, render_audit_markdown(report), args.out_json, args.out_md)
            return 0
        if args.command == "diff":
            rec_a = load_telemetry_jsonl(args.telemetry_a.resolve())
            rec_b = load_telemetry_jsonl(args.telemetry_b.resolve()) if args.telemetry_b is not None else None
            label_a = args.label_a or args.telemetry_a.stem
            label_b = args.label_b or (args.telemetry_b.stem if args.telemetry_b is not None else "run_b")
            retail = args.retail.resolve() if args.retail is not None else None
            report = diff_telemetry_runs(rec_a, rec_b, label_a=label_a, label_b=label_b, retail_path=retail)
            _emit(report, render_diff_markdown(report), args.out_json, args.out_md)
            return 0
        if args.command == "run":
            report = run_retail_replay_diff(
                args.replay.resolve(),
                args.peer.resolve(),
                peer_b=args.peer_b.resolve() if args.peer_b is not None else None,
                compare_uber=args.compare_uber,
                rotwk=args.rotwk.resolve() if args.rotwk is not None else None,
                bfme2=args.bfme2.resolve() if args.bfme2 is not None else None,
                edition=args.edition,
                uber=args.uber,
                rng=args.rng,
                telemetry_interval=args.telemetry_interval,
                telemetry_positions=args.telemetry_positions,
                max_frames=args.max_frames,
                out_telemetry=args.out_telemetry,
                out_telemetry_b=args.out_telemetry_b,
                out_report=args.out_report,
                out_report_b=args.out_report_b,
                label_a=args.label_a,
                label_b=args.label_b,
            )
            _emit(report, render_diff_markdown(report), args.out_json, args.out_md)
            return 0
    except ReplayDiffError as exc:
        print(f"replay_diff: ERROR: {exc}", file=sys.stderr)
        return 1
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
