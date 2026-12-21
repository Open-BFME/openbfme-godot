#!/usr/bin/env python3
"""Automated decompilation parity tracker (BFME2-Rebuild / Open-BFME-2 vs. engine/src).

Scans a local C++ decompilation clone and OpenBFME's engine/src/ (GameLogic, Common,
GameClient, GameEngineDevice), extracts INI FieldParse tables (with p.add and
Parent::buildFieldParse / buildBaseFieldParse inheritance resolution), class/method
inventories, and RW/BFME2 source citations, joins them against
engine/tests/data/module_status.tsv (and optionally rw_map.csv from
tools/re/match_rotwk.py), and emits deterministic JSON and/or Markdown parity reports.

Uses Python standard library only.

    python3 tools/re/decomp_parity.py --decomp /path/to/BFME2-Rebuild
    python3 tools/re/decomp_parity.py --decomp /path/to/BFME2-Rebuild \\
        --out-json parity.json --out-md parity.md
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import re
import sys
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path
from typing import Iterable

CPP_EXTENSIONS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl"}
ENGINE_SUBDIRS = (
    "engine/src/GameLogic",
    "engine/src/Common",
    "engine/src/GameClient",
    "engine/src/GameEngineDevice",
)
FIELD_PARSE_METHODS = ("buildFieldParse", "buildBaseFieldParse", "getFieldParse")
VALID_STATUSES = ("ported", "parsed-only", "base-ai", "missing")
EXPECTED_HEADER_3 = ("class", "type", "status")
EXPECTED_HEADER_6 = ("class", "type", "status", "typed", "ai", "drawkind")

CPP_KEYWORDS = {
    "alignas",
    "alignof",
    "auto",
    "bool",
    "break",
    "case",
    "catch",
    "char",
    "class",
    "const",
    "constexpr",
    "const_cast",
    "continue",
    "default",
    "delete",
    "do",
    "double",
    "dynamic_cast",
    "else",
    "enum",
    "explicit",
    "extern",
    "false",
    "final",
    "float",
    "for",
    "friend",
    "goto",
    "if",
    "inline",
    "int",
    "long",
    "mutable",
    "namespace",
    "new",
    "noexcept",
    "nullptr",
    "operator",
    "override",
    "private",
    "protected",
    "public",
    "register",
    "reinterpret_cast",
    "return",
    "short",
    "signed",
    "sizeof",
    "static",
    "static_assert",
    "static_cast",
    "struct",
    "switch",
    "template",
    "this",
    "throw",
    "true",
    "try",
    "typedef",
    "typename",
    "union",
    "unsigned",
    "using",
    "virtual",
    "void",
    "volatile",
    "while",
}

NON_CLASS_QUALIFIERS = CPP_KEYWORDS | {"std", "INI", "NULL"}

_COMMENT_OR_LITERAL_RE = re.compile(
    r"//[^\n]*"
    r"|/\*.*?\*/"
    r'|"(?:\\.|[^"\\])*"'
    r"|'(?:\\.|[^'\\])*'",
    re.DOTALL,
)

_FIELD_PARSE_HEADER_RE = re.compile(
    r"\bFieldParse\s+(?:([A-Za-z_]\w*)::)?([A-Za-z_]\w*)\s*\[\s*\]\s*=\s*\{",
)

_STRING_LITERAL_RE = re.compile(r'"((?:\\.|[^"\\])*)"')

_OUT_OF_LINE_DEF_RE = re.compile(
    r"(?:^|[;{}\n])[ \t]*(?:template\s*<[^>]*>\s*)?"
    r"(?:(?:static|inline|virtual|extern|constexpr|explicit)\s+)*"
    r"(?:[A-Za-z_:][\w:*&<>,\s]*?[\s*&])?"
    r"(?<![A-Za-z0-9_])([A-Za-z_]\w*)::(~?[A-Za-z_]\w*)\s*\([^;{]*?\)"
    r"(?:\s+(?:const|noexcept(?:[ \t]*\([^)]*\))?|override|final)\b)*\s*"
    r"(?::\s*[^{;]+?)?\{"
)

_FREE_FIELDPARSE_FN_RE = re.compile(
    r"(?:^|[;{}\n])[ \t]*((?:(?:static|inline|extern)\s+)*)"
    r"const\s+FieldParse\s*\*\s*([A-Za-z_]\w*)\s*\([^;{]*?\)\s*\{"
)

_FREE_FIELDPARSE_DECL_RE = re.compile(
    r"(?:^|[;{}\n])[ \t]*((?:(?:static|inline|extern)\s+)*)"
    r"const\s+FieldParse\s*\*\s*([A-Za-z_]\w*)\s*\([^;{]*?\)\s*;"
)

_INCLUDE_RE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+)"', re.MULTILINE)

_TYPE_ALIAS_RE = re.compile(
    r"(?:^|[;{}\n])[ \t]*"
    r"(?:using\s+([A-Za-z_]\w*)\s*=\s*(?:[A-Za-z_]\w*::)*([A-Za-z_]\w*)\s*;"
    r"|typedef\s+(?:[A-Za-z_]\w*::)*([A-Za-z_]\w*)\s+([A-Za-z_]\w*)\s*;)"
)

SAGE_BOILERPLATE_METHOD_RE = re.compile(
    r"^(?:GetSnapshotName|friend_newModuleData|friend_newModuleInstance|"
    r"getModuleNameKey|getInterfaceMask|DoXfer|IsCRC|SkipBadBlock|"
    r"(?:contain|garrison|dock)?[Ss]lot\d+|vfunc_0x[0-9A-Fa-f]+|"
    r"rva[0-9A-Fa-f]+|(?:get|set|clear|is)Unk0x[0-9A-Fa-f]+\w*|getM[0-9A-Fa-f]+|"
    r"bfmeGoCS\w*|bfmePrivateCommand\w*)$"
)

_CLASS_DECL_RE = re.compile(
    r"\b(?:class|struct)\s+(?:[A-Z_][A-Z0-9_]*\s+)*([A-Za-z_]\w*)\s*(?:final\s*)?(?::([^{;]+))?\{"
)

_IN_CLASS_METHOD_RE = re.compile(
    r"^[ \t]*(?:template\s*<[^>]*>\s*)?"
    r"(?:(?:static|inline|virtual|explicit|constexpr|friend)\s+)*"
    r"(?:[A-Za-z_:][\w:*&<>,\s]*?[\s*&])"
    r"(?<![A-Za-z0-9_])(~?[A-Za-z_]\w*)\s*\([^;{]*?\)"
    r"(?:\s+(?:const|noexcept(?:[ \t]*\([^)]*\))?|override|final)\b)*\s*"
    r"(?:=\s*(?:0|default|delete)\s*)?(?:;|\{)",
    re.MULTILINE,
)

_P_ADD_CALL_RE = re.compile(r"\b[A-Za-z_]\w*\s*\.add\s*\(")
_SIMPLE_REF_RE = re.compile(
    r"^&?\s*(?:((?:[A-Za-z_]\w*::)+))?([A-Za-z_]\w*)(?:\s*\(([^()]*)\))?$"
)
_PARENT_BUILD_RE = re.compile(r"\b([A-Za-z_]\w*)::(buildFieldParse|buildBaseFieldParse)\s*\(")
_UNQUALIFIED_BUILD_BASE_RE = re.compile(r"(?<!::)\bbuildBaseFieldParse\s*\(")
_RETURN_IDENT_RE = re.compile(r"\breturn\s+(?:&?\s*)?([A-Za-z_]\w*)\s*;")
_RETURN_TERNARY_RE = re.compile(
    r"\breturn\s+[^;?]+\?\s*(?:&?\s*)?([A-Za-z_]\w*)\s*:\s*(?:&?\s*)?([A-Za-z_]\w*)\s*;"
)
_NAMESPACE_RE = re.compile(r"\bnamespace(?:\s+([A-Za-z_]\w*))?\s*\{")
_PP_DIRECTIVE_RE = re.compile(
    r"^[ \t]*#[ \t]*(define|undef)[ \t]+([A-Za-z_]\w*)(?:\(([^)\n]*)\))?[ \t]*((?:[^\n\\]|\\\r?\n|\\[^\r\n])*)",
    re.MULTILINE,
)
_RW_CITE_RE = re.compile(r"\bRW\s+0x[0-9A-Fa-f]{4,8}\b")
_BFME2_CITE_RE = re.compile(r"\bBFME2\s+0x[0-9A-Fa-f]{4,8}\b")


class ParityError(RuntimeError):
    """Named error raised on invalid inputs or malformed data."""


def strip_comments(source: str) -> str:
    """Remove // and /* */ comments while preserving string and character literals."""

    def _repl(match: re.Match[str]) -> str:
        tok = match.group(0)
        if tok.startswith("//"):
            return ""
        if tok.startswith("/*"):
            newlines = tok.count("\n")
            return "\n" * newlines if newlines else " "
        return tok

    return _COMMENT_OR_LITERAL_RE.sub(_repl, source)


def _find_matching_brace(text: str, open_idx: int) -> int:
    """Return index of '}' matching text[open_idx] == '{', or -1 if unmatched."""
    depth = 0
    i = open_idx
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == '"' or ch == "'":
            quote = ch
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def canonical_name(name: str) -> str:
    """Normalize a module/class name by stripping namespace and *ModuleData/*BehaviorData/*Data."""
    base = name.split("::")[-1].strip()
    for suffix in ("ModuleData", "BehaviorData"):
        if base.endswith(suffix) and len(base) > len(suffix):
            return base[: -len(suffix)]
    if base.endswith("Data") and len(base) > 4:
        return base[:-4]
    return base


def _find_matching_delim(text: str, open_idx: int, open_ch: str, close_ch: str) -> int:
    """Return index of close_ch matching text[open_idx] == open_ch, or -1 if unmatched."""
    depth = 0
    i = open_idx
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == '"' or ch == "'":
            quote = ch
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == quote:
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


def _split_top_level_args(text: str) -> list[str]:
    """Split comma-separated macro/call arguments respecting quotes, parens, and braces."""
    args: list[str] = []
    depth_paren = 0
    depth_brace = 0
    start = 0
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == '"' or ch == "'":
            quote = ch
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if ch == "(":
            depth_paren += 1
        elif ch == ")" and depth_paren > 0:
            depth_paren -= 1
        elif ch == "{":
            depth_brace += 1
        elif ch == "}" and depth_brace > 0:
            depth_brace -= 1
        elif ch == "," and depth_paren == 0 and depth_brace == 0:
            args.append(text[start:i].strip())
            start = i + 1
        i += 1
    tail = text[start:].strip()
    if tail or args:
        args.append(tail)
    return args


def _collect_macro_events(text: str) -> list[tuple[int, str, str, list[str] | None, str]]:
    """Collect (#define / #undef) events in source order for FieldParse row-macro expansion."""
    events: list[tuple[int, str, str, list[str] | None, str]] = []
    for m in _PP_DIRECTIVE_RE.finditer(text):
        kind = m.group(1)
        name = m.group(2)
        raw_params = m.group(3)
        raw_body = m.group(4) or ""
        if kind == "undef":
            events.append((m.start(), "undef", name, None, ""))
            continue
        body = re.sub(r"\\\r?\n", " ", raw_body).strip()
        params = [p.strip() for p in raw_params.split(",") if p.strip()] if raw_params is not None else None
        events.append((m.start(), "define", name, params, body))
    return events


def _active_macros_at(
    events: list[tuple[int, str, str, list[str] | None, str]],
    pos: int,
) -> dict[str, tuple[list[str] | None, str]]:
    active: dict[str, tuple[list[str] | None, str]] = {}
    for ev_pos, kind, name, params, body in events:
        if ev_pos > pos:
            break
        if kind == "undef":
            active.pop(name, None)
        else:
            active[name] = (params, body)
    return active


def _expand_macro_body(params: list[str], body: str, args: list[str]) -> str:
    """Substitute macro parameters into body (only outside string literals when non-matching)."""
    if not params:
        return body
    mapping = {p: args[idx] for idx, p in enumerate(params) if idx < len(args)}
    if not mapping:
        return body
    token_re = re.compile(
        r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|\b('
        + "|".join(re.escape(p) for p in mapping)
        + r")\b"
    )
    return token_re.sub(lambda mm: mapping[mm.group(1)] if mm.group(1) else mm.group(0), body)


def _extract_ref_leaves(expr: str) -> list[tuple[str, str, str, str]]:
    """Parse a p.add(...) first argument into (qual, name, bool_arg, raw_unresolved) tuples.

    Conditional/ternary expressions and non-bool call arguments are returned as raw_unresolved
    rather than silently unioning mutually exclusive branches or guessing defaults.
    """
    s = expr.strip()
    while s.startswith("(") and s.endswith(")") and _find_matching_delim(s, 0, "(", ")") == len(s) - 1:
        s = s[1:-1].strip()
    m = _SIMPLE_REF_RE.fullmatch(s)
    if m:
        raw_qual = m.group(1) or ""
        qual = raw_qual[:-2] if raw_qual.endswith("::") else raw_qual
        name = m.group(2)
        raw_args = (m.group(3) or "").strip()
        if raw_args and raw_args not in ("true", "false"):
            return [("", "", "", s)]
        return [(qual, name, raw_args, "")]
    return [("", "", "", s)]


def _extract_p_add_refs(body: str) -> list[tuple[str, str, str, str]]:
    """Extract all table/helper references from p.add(...) calls in a function body."""
    refs: list[tuple[str, str, str, str]] = []
    for m in _P_ADD_CALL_RE.finditer(body):
        open_idx = m.end() - 1
        close_idx = _find_matching_delim(body, open_idx, "(", ")")
        if close_idx == -1:
            snippet = body[m.start() : m.end() + 40].splitlines()[0].strip()
            refs.append(("", "", "", snippet))
            continue
        inner = body[open_idx + 1 : close_idx].strip()
        if not inner:
            continue
        first_arg = _split_top_level_args(inner)[0]
        if first_arg:
            refs.extend(_extract_ref_leaves(first_arg))
    return refs


_SENTINEL_FIRST_ARGS = {"0", "nullptr", "NULL"}


def _extract_table_fields(
    body: str,
    macros: dict[str, tuple[list[str] | None, str]] | None = None,
    depth: int = 0,
    local_table_fields: dict[str, list[str] | None] | None = None,
    unresolved: set[str] | None = None,
) -> list[str]:
    """Extract string field names from a FieldParse initializer body (brace rows, defined macros, table[i] refs).

    Any unparseable row (non-literal first arg, unknown macro, out-of-range table[i], depth limit exceeded)
    is recorded in `unresolved` rather than guessed or silently dropped.
    """
    fields: list[str] = []
    i = 0
    n = len(body)
    while i < n:
        ch = body[i]
        if ch == '"' or ch == "'":
            quote = ch
            i += 1
            while i < n:
                if body[i] == "\\":
                    i += 2
                    continue
                if body[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if ch == "{":
            end = _find_matching_brace(body, i)
            if end == -1:
                if unresolved is not None:
                    unresolved.add("row:unterminated_brace")
                break
            entry = body[i + 1 : end].strip()
            if entry:
                first_arg = _split_top_level_args(entry)[0]
                m = _STRING_LITERAL_RE.fullmatch(first_arg)
                if m:
                    fields.append(m.group(1))
                elif first_arg not in _SENTINEL_FIRST_ARGS:
                    if unresolved is not None:
                        unresolved.add(f"row:{first_arg}")
            i = end + 1
            continue
        if ch.isalpha() or ch == "_":
            j = i + 1
            while j < n and (body[j].isalnum() or body[j] == "_"):
                j += 1
            ident = body[i:j]
            k = j
            while k < n and body[k].isspace():
                k += 1
            if k < n and body[k] == "(":
                end = _find_matching_delim(body, k, "(", ")")
                if end == -1:
                    if unresolved is not None:
                        unresolved.add(f"macro:{ident}")
                    break
                entry = body[k + 1 : end].strip()
                args = _split_top_level_args(entry) if entry else []
                macro_def = macros.get(ident) if macros else None
                if macro_def is not None and macro_def[0] is not None and depth < 4:
                    expanded = _expand_macro_body(macro_def[0], macro_def[1], args)
                    sub_macros = {mk: mv for mk, mv in macros.items() if mk != ident} if macros else None
                    fields.extend(_extract_table_fields(expanded, sub_macros, depth + 1, local_table_fields, unresolved))
                else:
                    if unresolved is not None:
                        unresolved.add(f"macro:{ident}")
                i = end + 1
                continue
            if k < n and body[k] == "[":
                end = _find_matching_delim(body, k, "[", "]")
                if end == -1:
                    if unresolved is not None:
                        unresolved.add(f"index:{ident}")
                    break
                idx_str = body[k + 1 : end].strip()
                resolved_idx = False
                if local_table_fields is not None and ident in local_table_fields and idx_str.isdigit():
                    src_fields = local_table_fields[ident]
                    idx_val = int(idx_str)
                    if src_fields is not None and 0 <= idx_val < len(src_fields):
                        fields.append(src_fields[idx_val])
                        resolved_idx = True
                if not resolved_idx and unresolved is not None:
                    unresolved.add(f"index:{ident}[{idx_str}]")
                i = end + 1
                continue
            macro_def = macros.get(ident) if macros else None
            if macro_def is not None and macro_def[0] is None and depth < 4:
                sub_macros = {mk: mv for mk, mv in macros.items() if mk != ident} if macros else None
                fields.extend(_extract_table_fields(macro_def[1], sub_macros, depth + 1, local_table_fields, unresolved))
            elif ident not in _SENTINEL_FIRST_ARGS:
                if unresolved is not None:
                    unresolved.add(f"ident:{ident}")
            i = j
            continue
        i += 1
    return fields


def _unescape_c_string_list(values: Iterable[str]) -> list[str]:
    """Deduplicate field names case-sensitively (matching INI findFieldParse std::strcmp) preserving order."""
    seen: set[str] = set()
    out: list[str] = []
    for val in values:
        if val not in seen:
            seen.add(val)
            out.append(val)
    return out


@dataclass
class FunctionSpan:
    cls: str
    method: str
    start: int
    body_start: int
    body_end: int
    is_static: bool = False


@dataclass
class FieldTable:
    name: str
    qualifier: str
    fields: list[str]
    rel_path: str
    enclosing_cls: str = ""
    enclosing_method: str = ""
    unresolved: set[str] = field(default_factory=set)


@dataclass
class ClassInfo:
    canonical: str
    raw_names: set[str] = field(default_factory=set)
    fields: list[str] = field(default_factory=list)
    own_fields: list[str] = field(default_factory=list)
    parent_classes: set[str] = field(default_factory=set)
    unresolved_field_refs: set[str] = field(default_factory=set)
    methods: set[str] = field(default_factory=set)
    files: set[str] = field(default_factory=set)
    rw_cites: int = 0
    bfme2_cites: int = 0


@dataclass
class ModuleStatusRow:
    cls: str
    mod_type: str
    status: str
    typed: str = ""
    ai: str = ""
    drawkind: str = ""


@dataclass
class XmapData:
    by_class: dict[str, dict[str, object]]
    unattributed_rows: int = 0
    unattributed_tiers: dict[str, int] = field(default_factory=dict)


def _is_valid_method_name(cls: str, method: str) -> bool:
    if not cls or not method:
        return False
    if cls in NON_CLASS_QUALIFIERS or method in CPP_KEYWORDS:
        return False
    if method.startswith("~") or method == cls:
        return False
    if method.startswith("operator"):
        return False
    return True


def _extract_functions(text: str) -> list[FunctionSpan]:
    spans: list[FunctionSpan] = []
    for m in _OUT_OF_LINE_DEF_RE.finditer(text):
        cls = m.group(1)
        method = m.group(2)
        if cls in NON_CLASS_QUALIFIERS:
            continue
        open_idx = m.end() - 1
        close_idx = _find_matching_brace(text, open_idx)
        if close_idx == -1:
            continue
        spans.append(FunctionSpan(cls=cls, method=method, start=m.start(), body_start=open_idx, body_end=close_idx))
    return spans


def _extract_namespaces(text: str) -> list[tuple[str, int, int]]:
    """Return (namespace_name, body_start, body_end) spans for named and anonymous (name=='') namespaces."""
    spans: list[tuple[str, int, int]] = []
    for m in _NAMESPACE_RE.finditer(text):
        open_idx = m.end() - 1
        close_idx = _find_matching_brace(text, open_idx)
        if close_idx != -1:
            spans.append((m.group(1) or "", open_idx, close_idx))
    return spans


def _enclosing_namespace(ns_spans: list[tuple[str, int, int]], pos: int) -> str:
    """Return full outer-to-inner named namespace path at pos (empty string for global/anonymous-only scope)."""
    enclosing = [(start, end - start, name) for name, start, end in ns_spans if name and start <= pos <= end]
    enclosing.sort(key=lambda item: (item[0], -item[1]))
    return "::".join(name for _, _, name in enclosing)


def _in_anonymous_namespace(ns_spans: list[tuple[str, int, int]], pos: int) -> bool:
    return any((not name) and start <= pos <= end for name, start, end in ns_spans)


def _extract_free_fieldparse_fns(text: str) -> list[FunctionSpan]:
    spans: list[FunctionSpan] = []
    for m in _FREE_FIELDPARSE_FN_RE.finditer(text):
        specifiers = m.group(1) or ""
        fn_name = m.group(2)
        if fn_name in CPP_KEYWORDS:
            continue
        open_idx = m.end() - 1
        close_idx = _find_matching_brace(text, open_idx)
        if close_idx == -1:
            continue
        is_static = bool(re.search(r"\bstatic\b", specifiers))
        spans.append(
            FunctionSpan(cls="", method=fn_name, start=m.start(), body_start=open_idx, body_end=close_idx, is_static=is_static)
        )
    return spans


def _enclosing_function(spans: list[FunctionSpan], pos: int) -> FunctionSpan | None:
    best: FunctionSpan | None = None
    for sp in spans:
        if sp.body_start <= pos <= sp.body_end:
            if best is None or (sp.body_end - sp.body_start) < (best.body_end - best.body_start):
                best = sp
    return best


def _split_base_list(base_spec: str) -> list[str]:
    """Parse C++ base-class list (outside template angle brackets) into raw base class names."""
    parts: list[str] = []
    depth = 0
    start = 0
    for idx, ch in enumerate(base_spec):
        if ch == "<":
            depth += 1
        elif ch == ">" and depth > 0:
            depth -= 1
        elif ch == "," and depth == 0:
            parts.append(base_spec[start:idx])
            start = idx + 1
    parts.append(base_spec[start:])
    bases: list[str] = []
    for part in parts:
        # Strip template args and access/virtual specifiers.
        cleaned = re.sub(r"<[^>]*>", "", part)
        tokens = [
            t for t in cleaned.split()
            if t not in ("public", "protected", "private", "virtual")
        ]
        if not tokens:
            continue
        ident = tokens[-1].split("::")[-1].strip()
        if re.fullmatch(r"[A-Za-z_]\w*", ident) and ident not in NON_CLASS_QUALIFIERS:
            bases.append(ident)
    return bases


def _extract_in_class_info(text: str) -> tuple[list[tuple[str, str]], list[FunctionSpan], list[tuple[str, str]]]:
    """Extract in-class methods, inline FieldParse method bodies, and (derived, base) pairs."""
    methods: list[tuple[str, str]] = []
    inline_fp_spans: list[FunctionSpan] = []
    base_pairs: list[tuple[str, str]] = []
    for m in _CLASS_DECL_RE.finditer(text):
        prefix = text[max(0, m.start() - 16) : m.start()].rstrip()
        if re.search(r"\benum$", prefix):
            continue
        cls = m.group(1)
        if cls in NON_CLASS_QUALIFIERS:
            continue
        base_spec = m.group(2)
        if base_spec:
            for base_cls in _split_base_list(base_spec):
                base_pairs.append((cls, base_cls))
        open_idx = m.end() - 1
        close_idx = _find_matching_brace(text, open_idx)
        if close_idx == -1:
            continue
        body = text[open_idx + 1 : close_idx]
        # Walk top-level statements inside the class body so inline method bodies are skipped.
        depth = 0
        stmt_start = 0
        i = 0
        n = len(body)
        while i < n:
            ch = body[i]
            if ch == '"' or ch == "'":
                quote = ch
                i += 1
                while i < n:
                    if body[i] == "\\":
                        i += 2
                        continue
                    if body[i] == quote:
                        i += 1
                        break
                    i += 1
                continue
            if ch == "{":
                if depth == 0:
                    header = body[stmt_start : i + 1]
                    header = re.sub(r"^\s*(?:public|protected|private)\s*:", "", header)
                    mm = _IN_CLASS_METHOD_RE.search(header)
                    if mm and _is_valid_method_name(cls, mm.group(1)):
                        meth = mm.group(1)
                        methods.append((cls, meth))
                        if meth in FIELD_PARSE_METHODS:
                            abs_open = open_idx + 1 + i
                            abs_close = _find_matching_brace(text, abs_open)
                            if abs_close != -1:
                                inline_fp_spans.append(
                                    FunctionSpan(
                                        cls=cls,
                                        method=meth,
                                        start=open_idx + 1 + stmt_start,
                                        body_start=abs_open,
                                        body_end=abs_close,
                                    )
                                )
                depth += 1
            elif ch == "}":
                if depth > 0:
                    depth -= 1
                if depth == 0:
                    stmt_start = i + 1
            elif ch == ";" and depth == 0:
                stmt = body[stmt_start : i + 1]
                stmt = re.sub(r"^\s*(?:public|protected|private)\s*:", "", stmt)
                mm = _IN_CLASS_METHOD_RE.search(stmt)
                if mm and _is_valid_method_name(cls, mm.group(1)):
                    methods.append((cls, mm.group(1)))
                stmt_start = i + 1
            i += 1
    return methods, inline_fp_spans, base_pairs


def _collect_file_type_aliases(text: str) -> dict[str, str]:
    """Collect unambiguous file-local `using Alias = Target;` / `typedef Target Alias;` mappings."""
    raw_aliases: dict[str, str | None] = {}
    for m in _TYPE_ALIAS_RE.finditer(text):
        if m.group(1):
            alias, target = m.group(1), m.group(2)
        else:
            target, alias = m.group(3), m.group(4)
        if alias == target or alias in NON_CLASS_QUALIFIERS or target in NON_CLASS_QUALIFIERS:
            continue
        if alias not in raw_aliases:
            raw_aliases[alias] = target
        elif raw_aliases[alias] != target:
            raw_aliases[alias] = None
    return {k: v for k, v in raw_aliases.items() if v is not None}


def _resolve_decomp_roots(decomp_dir: Path, include_reference: bool = False) -> list[Path]:
    """Select the BFME2 decomp source roots, skipping bundled reference/vendor trees by default."""
    if not include_reference:
        src_code = decomp_dir / "src" / "Code"
        inc_dir = decomp_dir / "include"
        if src_code.is_dir():
            return [src_code, inc_dir] if inc_dir.is_dir() else [src_code]
        src_dir = decomp_dir / "src"
        if src_dir.is_dir() and ((decomp_dir / "reference").is_dir() or (decomp_dir / "vendor").is_dir()):
            return [src_dir, inc_dir] if inc_dir.is_dir() else [src_dir]
    return [decomp_dir]


def _collect_cpp_files(roots: Iterable[Path]) -> list[Path]:
    files: list[Path] = []
    for root in roots:
        if not root.exists():
            raise ParityError(f"Source directory not found: {root}")
        if not root.is_dir():
            raise ParityError(f"Source path is not a directory: {root}")
        for path in sorted(root.rglob("*")):
            if path.is_file() and path.suffix.lower() in CPP_EXTENSIONS:
                files.append(path)
    return sorted(files, key=lambda p: p.as_posix())


def scan_source_tree(roots: Iterable[Path], base_dir: Path) -> dict[str, ClassInfo]:
    """Scan C/C++ source roots and return canonical-name -> ClassInfo."""
    files = _collect_cpp_files(roots)
    if not files:
        joined = ", ".join(str(r) for r in roots)
        raise ParityError(f"No C/C++ source files found under: {joined}")

    classes: dict[str, ClassInfo] = {}
    all_tables: list[FieldTable] = []
    local_tables: dict[tuple[str, str, str, str], FieldTable] = {}
    file_scope_tables: dict[tuple[str, str, str], FieldTable] = {}
    free_fn_tables_by_file: dict[tuple[str, str, str], list[str]] = defaultdict(list)
    free_fn_unres_by_file: dict[tuple[str, str, str], set[str]] = defaultdict(set)
    public_free_fn_tables: dict[tuple[str, str], list[tuple[list[str], set[str]]]] = defaultdict(list)
    tables_by_qual_name: dict[tuple[str, str], list[str]] = {}
    unres_by_qual_name: dict[tuple[str, str], set[str]] = {}
    qual_name_owner: dict[tuple[str, str], tuple[str, int]] = {}
    same_file_qual_tables: dict[tuple[str, str, str], tuple[list[str], set[str]]] = {}
    tables_by_qual_arg: dict[tuple[str, str, str], tuple[list[str], set[str]]] = {}

    # Track #include graph and free FieldParse declarations per file for cross-TU visibility.
    file_includes: dict[str, list[str]] = {}
    file_free_fp_decls: dict[str, set[tuple[str, str]]] = defaultdict(set)
    all_rel_paths: list[str] = []

    # Track per-canonical-class buildFieldParse/buildBaseFieldParse table refs, parent calls, and C++ inheritance.
    # (rel_path, sp_ns, sp_cls, sp_meth, qualifier, table_name, bool_arg, raw_unresolved)
    build_refs: dict[str, list[tuple[str, str, str, str, str, str, str, str]]] = defaultdict(list)
    # Keyed by (canon, scope) where scope is "all" (buildFieldParse / class tables) or "base" (buildBaseFieldParse only).
    parent_calls: dict[tuple[str, str], set[tuple[str, str]]] = defaultdict(set)
    raw_parent_calls: dict[tuple[str, str], list[tuple[str, str, str]]] = defaultdict(list)
    cpp_bases: dict[str, set[str]] = defaultdict(set)
    has_build_field_parse: set[str] = set()
    has_build_base_fn: set[str] = set()
    needs_base_build_parse: set[tuple[str, str]] = set()
    qual_fn_returns: list[tuple[str, str, str, str, str, int]] = []  # (rel_path, sp_ns, cls_or_ns, method, ident, owner_start)
    qual_bool_returns: list[tuple[str, str, str, str, str, str]] = []  # (rel_path, sp_ns, cls_name, method, true_ident, false_ident)
    bool_returning_fns: set[tuple[str, str, str]] = set()
    conditional_free_fns: set[tuple[str, str, int]] = set()

    def _register_qual_name(
        qual: str,
        name: str,
        fields: list[str],
        unres: set[str],
        owner_id: tuple[str, int],
    ) -> None:
        key = (qual, name)
        prev_owner = qual_name_owner.get(key)
        if prev_owner is None:
            qual_name_owner[key] = owner_id
            tables_by_qual_name[key] = list(fields)
            unres_by_qual_name[key] = set(unres)
        elif prev_owner == owner_id:
            tables_by_qual_name[key].extend(fields)
            unres_by_qual_name[key].update(unres)
        else:
            tables_by_qual_name[key] = []
            unres_by_qual_name[key] = {f"ambiguous:{qual}::{name}"}

    def _ns_search_chain(ns: str) -> list[str]:
        if not ns:
            return [""]
        parts = ns.split("::")
        return ["::".join(parts[:i]) for i in range(len(parts), 0, -1)] + [""]

    def _lookup_file_scope_table(rel_path: str, call_ns: str, ident: str) -> FieldTable | None:
        for cand_ns in _ns_search_chain(call_ns):
            hit = file_scope_tables.get((rel_path, cand_ns, ident))
            if hit is not None:
                return hit
        return None

    def _get_class(raw_name: str, rel_path: str | None = None) -> ClassInfo:
        canon = canonical_name(raw_name)
        info = classes.get(canon)
        if info is None:
            info = ClassInfo(canonical=canon)
            classes[canon] = info
        info.raw_names.add(raw_name.split("::")[-1])
        if rel_path:
            info.files.add(rel_path)
        return info

    for path in files:
        rel_path = path.relative_to(base_dir).as_posix()
        all_rel_paths.append(rel_path)
        try:
            raw = path.read_text(encoding="utf-8", errors="replace")
        except OSError as exc:
            raise ParityError(f"Failed to read source file {rel_path}: {exc}") from exc

        rw_count = len(_RW_CITE_RE.findall(raw))
        bfme2_count = len(_BFME2_CITE_RE.findall(raw))
        cleaned = strip_comments(raw)

        file_canon_classes: set[str] = set()
        macro_events = _collect_macro_events(cleaned)
        ns_spans = _extract_namespaces(cleaned)
        type_aliases = _collect_file_type_aliases(cleaned)
        file_includes[rel_path] = [m.group(1).replace("\\", "/") for m in _INCLUDE_RE.finditer(cleaned)]
        for decl_m in _FREE_FIELDPARSE_DECL_RE.finditer(cleaned):
            quals = decl_m.group(1) or ""
            if "static" in quals.split() or _in_anonymous_namespace(ns_spans, decl_m.start()):
                continue
            decl_ns = _enclosing_namespace(ns_spans, decl_m.start())
            file_free_fp_decls[rel_path].add((decl_ns, decl_m.group(2)))
        in_class_methods, inline_fp_spans, base_pairs = _extract_in_class_info(cleaned)
        fn_spans = _extract_functions(cleaned) + inline_fp_spans
        if type_aliases:
            for sp in fn_spans:
                if sp.cls in type_aliases:
                    sp.cls = type_aliases[sp.cls]
        free_fp_spans = _extract_free_fieldparse_fns(cleaned)
        all_fn_spans = fn_spans + free_fp_spans

        for derived_cls, base_cls in base_pairs:
            d_info = _get_class(derived_cls, rel_path)
            file_canon_classes.add(d_info.canonical)
            d_canon = d_info.canonical
            b_canon = canonical_name(base_cls)
            if d_canon != b_canon:
                cpp_bases[d_canon].add(b_canon)

        for sp in fn_spans:
            canon = canonical_name(sp.cls)
            file_canon_classes.add(canon)
            info = _get_class(sp.cls, rel_path)
            sp_ns = _enclosing_namespace(ns_spans, sp.start)
            if _is_valid_method_name(sp.cls, sp.method):
                info.methods.add(sp.method)
            if sp.method == "buildFieldParse":
                has_build_field_parse.add(canon)
            if sp.method == "buildBaseFieldParse":
                has_build_base_fn.add(canon)
            if sp.method in FIELD_PARSE_METHODS:
                body = cleaned[sp.body_start + 1 : sp.body_end]
                for qual, tbl_name, bool_arg, raw_unres in _extract_p_add_refs(body):
                    build_refs[canon].append((rel_path, sp_ns, sp.cls, sp.method, qual, tbl_name, bool_arg, raw_unres))
                if sp.method in ("buildFieldParse", "buildBaseFieldParse"):
                    caller_scope = "base" if sp.method == "buildBaseFieldParse" else "all"
                    for par_m in _PARENT_BUILD_RE.finditer(body):
                        raw_parent = type_aliases.get(par_m.group(1), par_m.group(1))
                        parent_meth = par_m.group(2)
                        parent_canon = canonical_name(raw_parent)
                        if parent_canon != canon or (caller_scope == "all" and parent_meth == "buildBaseFieldParse"):
                            raw_parent_calls[(canon, caller_scope)].append((raw_parent, parent_canon, parent_meth))
                    if _UNQUALIFIED_BUILD_BASE_RE.search(body):
                        needs_base_build_parse.add((canon, caller_scope))
                if sp.method == "getFieldParse":
                    tern_m = _RETURN_TERNARY_RE.search(body)
                    ret_matches = list(_RETURN_IDENT_RE.finditer(body))
                    if tern_m:
                        qual_bool_returns.append((rel_path, sp_ns, sp.cls, sp.method, tern_m.group(1), tern_m.group(2)))
                        bool_returning_fns.add((rel_path, sp.cls, sp.method))
                    elif len(ret_matches) > 1:
                        bool_returning_fns.add((rel_path, sp.cls, sp.method))
                        _register_qual_name(
                            sp.cls,
                            sp.method,
                            [],
                            {f"conditional:{sp.cls}::{sp.method}"},
                            (rel_path, sp.start),
                        )
                        info.unresolved_field_refs.add(f"conditional:{sp.cls}::{sp.method}")
                    else:
                        for ret_m in ret_matches:
                            qual_fn_returns.append((rel_path, sp_ns, sp.cls, sp.method, ret_m.group(1), sp.start))
            else:
                body = cleaned[sp.body_start + 1 : sp.body_end]
                for ret_m in _RETURN_IDENT_RE.finditer(body):
                    qual_fn_returns.append((rel_path, sp_ns, sp.cls, sp.method, ret_m.group(1), sp.start))

        for sp in free_fp_spans:
            body = cleaned[sp.body_start + 1 : sp.body_end]
            if _RETURN_TERNARY_RE.search(body) or len(_RETURN_IDENT_RE.findall(body)) > 1:
                conditional_free_fns.add((rel_path, sp.method, sp.start))

        for cls_name, method_name in in_class_methods:
            info = _get_class(cls_name, rel_path)
            info.methods.add(method_name)
            file_canon_classes.add(info.canonical)

        file_public_free_fns: dict[tuple[str, str], tuple[list[str], set[str]]] = {}
        fn_local_table_fields: dict[tuple[str, str], dict[str, list[str] | None]] = defaultdict(dict)
        for tbl_m in _FIELD_PARSE_HEADER_RE.finditer(cleaned):
            raw_qualifier = tbl_m.group(1) or ""
            qualifier = type_aliases.get(raw_qualifier, raw_qualifier)
            tbl_name = tbl_m.group(2)
            open_idx = tbl_m.end() - 1
            close_idx = _find_matching_brace(cleaned, open_idx)
            if close_idx == -1:
                raise ParityError(f"Unterminated FieldParse table '{tbl_name}' in {rel_path}")
            body = cleaned[open_idx + 1 : close_idx]
            active_macros = _active_macros_at(macro_events, tbl_m.start())
            enc = _enclosing_function(all_fn_spans, tbl_m.start())
            enc_cls = enc.cls if enc else ""
            enc_method = enc.method if enc else ""
            local_map = fn_local_table_fields.get((enc_cls, enc_method)) if (enc_cls or enc_method) else None
            tbl_unres: set[str] = set()
            fields = _extract_table_fields(body, active_macros, local_table_fields=local_map, unresolved=tbl_unres)
            if enc_cls or enc_method:
                slot_map = fn_local_table_fields[(enc_cls, enc_method)]
                # Only allow table[i] indexing when this local table is unique and has no unparsed rows shifting indices.
                if tbl_name in slot_map or tbl_unres:
                    slot_map[tbl_name] = None
                else:
                    slot_map[tbl_name] = fields
            tbl = FieldTable(
                name=tbl_name,
                qualifier=qualifier,
                fields=fields,
                rel_path=rel_path,
                enclosing_cls=enc_cls,
                enclosing_method=enc_method,
                unresolved=tbl_unres,
            )
            all_tables.append(tbl)
            if enc_cls or enc_method:
                loc_key = (rel_path, enc_cls, enc_method, tbl_name)
                if loc_key in local_tables:
                    local_tables[loc_key] = FieldTable(
                        name=tbl_name,
                        qualifier=qualifier,
                        fields=[],
                        rel_path=rel_path,
                        enclosing_cls=enc_cls,
                        enclosing_method=enc_method,
                        unresolved={f"ambiguous:{tbl_name}"},
                    )
                else:
                    local_tables[loc_key] = tbl
            elif not qualifier:
                tbl_ns = _enclosing_namespace(ns_spans, tbl_m.start())
                fs_key = (rel_path, tbl_ns, tbl_name)
                if fs_key in file_scope_tables:
                    file_scope_tables[fs_key] = FieldTable(
                        name=tbl_name,
                        qualifier="",
                        fields=[],
                        rel_path=rel_path,
                        unresolved={f"ambiguous:{tbl_name}"},
                    )
                else:
                    file_scope_tables[fs_key] = tbl
            if not enc_cls and enc_method and enc is not None:
                # Free helper function returning const FieldParse * (e.g. tunnelFieldParse()).
                enc_ns = _enclosing_namespace(ns_spans, enc.start)
                enc_anon = _in_anonymous_namespace(ns_spans, enc.start)
                is_cond = (rel_path, enc_method, enc.start) in conditional_free_fns
                eff_fields = [] if is_cond else fields
                eff_unres = {f"conditional:{enc_method}"} if is_cond else tbl_unres
                free_fn_tables_by_file[(rel_path, enc_ns, enc_method)].extend(eff_fields)
                free_fn_unres_by_file[(rel_path, enc_ns, enc_method)].update(eff_unres)
                if enc_ns:
                    if enc.is_static or enc_anon:
                        sf_f, sf_u = same_file_qual_tables.setdefault((rel_path, enc_ns, enc_method), ([], set()))
                        sf_f.extend(eff_fields)
                        sf_u.update(eff_unres)
                    else:
                        _register_qual_name(enc_ns, enc_method, eff_fields, eff_unres, (rel_path, enc.start))
                if not enc.is_static and not enc_anon:
                    pf, pu = file_public_free_fns.setdefault((enc_ns, enc_method), ([], set()))
                    pf.extend(eff_fields)
                    pu.update(eff_unres)
            if qualifier:
                _register_qual_name(qualifier, tbl_name, fields, tbl_unres, (rel_path, tbl_m.start()))
                info = _get_class(qualifier, rel_path)
                file_canon_classes.add(info.canonical)
            elif enc_cls and enc_method in FIELD_PARSE_METHODS:
                info = _get_class(enc_cls, rel_path)
                file_canon_classes.add(info.canonical)
                if enc_method == "getFieldParse" and (rel_path, enc_cls, enc_method) not in bool_returning_fns and enc is not None:
                    _register_qual_name(enc_cls, "getFieldParse", fields, tbl_unres, (rel_path, enc.start))
            elif enc_cls and enc_method and enc is not None:
                # Qualified helper method/function defining a local FieldParse table (e.g. Ns::helper() or Cls::getSubFieldParse()).
                _register_qual_name(enc_cls, enc_method, fields, tbl_unres, (rel_path, enc.start))

        # Free helper functions that return a file-scope FieldParse table (e.g. DieMuxContainFieldParse() { return kDieMuxParse; }).
        for sp in free_fp_spans:
            body = cleaned[sp.body_start + 1 : sp.body_end]
            sp_ns = _enclosing_namespace(ns_spans, sp.start)
            sp_anon = _in_anonymous_namespace(ns_spans, sp.start)
            is_cond = (rel_path, sp.method, sp.start) in conditional_free_fns
            if is_cond:
                cond_unres = {f"conditional:{sp.method}"}
                free_fn_unres_by_file[(rel_path, sp_ns, sp.method)].update(cond_unres)
                if sp_ns:
                    if sp.is_static or sp_anon:
                        sf_f, sf_u = same_file_qual_tables.setdefault((rel_path, sp_ns, sp.method), ([], set()))
                        sf_u.update(cond_unres)
                    else:
                        _register_qual_name(sp_ns, sp.method, [], cond_unres, (rel_path, sp.start))
                if not sp.is_static and not sp_anon:
                    pf, pu = file_public_free_fns.setdefault((sp_ns, sp.method), ([], set()))
                    pu.update(cond_unres)
                continue
            for ret_m in _RETURN_IDENT_RE.finditer(body):
                ident = ret_m.group(1)
                if (rel_path, "", sp.method, ident) in local_tables:
                    continue
                file_tbl = _lookup_file_scope_table(rel_path, sp_ns, ident)
                if file_tbl is not None:
                    free_fn_tables_by_file[(rel_path, sp_ns, sp.method)].extend(file_tbl.fields)
                    free_fn_unres_by_file[(rel_path, sp_ns, sp.method)].update(file_tbl.unresolved)
                    if sp_ns:
                        if sp.is_static or sp_anon:
                            sf_f, sf_u = same_file_qual_tables.setdefault((rel_path, sp_ns, sp.method), ([], set()))
                            sf_f.extend(file_tbl.fields)
                            sf_u.update(file_tbl.unresolved)
                        else:
                            _register_qual_name(sp_ns, sp.method, file_tbl.fields, file_tbl.unresolved, (rel_path, sp.start))
                    if not sp.is_static and not sp_anon:
                        pf, pu = file_public_free_fns.setdefault((sp_ns, sp.method), ([], set()))
                        pf.extend(file_tbl.fields)
                        pu.update(file_tbl.unresolved)

        for fn_key, fn_pair in file_public_free_fns.items():
            public_free_fn_tables[fn_key].append(fn_pair)

        if rw_count or bfme2_count:
            for canon in sorted(file_canon_classes):
                classes[canon].rw_cites += rw_count
                classes[canon].bfme2_cites += bfme2_count

    # Resolve #include edges among scanned files for cross-TU helper visibility checks.
    # Only accept a suffix fallback when it uniquely identifies a single header (never union ambiguous headers).
    rel_path_set = set(all_rel_paths)
    resolved_includes: dict[str, list[str]] = {}
    for rel_path, incs in file_includes.items():
        parent_dir = str(Path(rel_path).parent.as_posix())
        targets: list[str] = []
        for inc in incs:
            cand_rel = f"{parent_dir}/{inc}" if parent_dir and parent_dir != "." else inc
            if cand_rel in rel_path_set:
                targets.append(cand_rel)
                continue
            if inc in rel_path_set:
                targets.append(inc)
                continue
            suffix = "/" + inc
            suffix_matches = [p for p in all_rel_paths if p.endswith(suffix)]
            if len(suffix_matches) == 1:
                targets.append(suffix_matches[0])
        resolved_includes[rel_path] = targets

    visible_files_cache: dict[str, set[str]] = {}

    def _visible_files(rel_path: str) -> set[str]:
        cached = visible_files_cache.get(rel_path)
        if cached is not None:
            return cached
        vis: set[str] = {rel_path}
        stack = list(resolved_includes.get(rel_path, ()))
        while stack:
            cur = stack.pop()
            if cur in vis:
                continue
            vis.add(cur)
            stack.extend(resolved_includes.get(cur, ()))
        visible_files_cache[rel_path] = vis
        return vis

    # Associate direct tables (qualified or inside buildFieldParse/buildBaseFieldParse/getFieldParse).
    own_fields_raw: dict[str, list[str]] = defaultdict(list)
    own_base_fields_raw: dict[str, list[str]] = defaultdict(list)
    own_base_unres: dict[str, set[str]] = defaultdict(set)
    for tbl in all_tables:
        if tbl.qualifier:
            c = canonical_name(tbl.qualifier)
            own_fields_raw[c].extend(tbl.fields)
            if tbl.unresolved and c in classes:
                classes[c].unresolved_field_refs.update(tbl.unresolved)
        elif tbl.enclosing_cls and tbl.enclosing_method in FIELD_PARSE_METHODS:
            if (tbl.rel_path, tbl.enclosing_cls, tbl.enclosing_method) not in bool_returning_fns:
                c = canonical_name(tbl.enclosing_cls)
                if tbl.enclosing_method == "buildBaseFieldParse":
                    own_base_fields_raw[c].extend(tbl.fields)
                    own_base_unres[c].update(tbl.unresolved)
                else:
                    own_fields_raw[c].extend(tbl.fields)
                    if tbl.unresolved and c in classes:
                        classes[c].unresolved_field_refs.update(tbl.unresolved)

    # Associate bool-parameterized getFieldParse(bool) helpers strictly per literal branch
    # (never install a guessed default without a literal true/false argument at the call site; flag collisions).
    for rel_path, sp_ns, cls_name, meth_name, true_ident, false_ident in qual_bool_returns:
        true_tbl = local_tables.get((rel_path, cls_name, meth_name, true_ident)) or _lookup_file_scope_table(rel_path, sp_ns, true_ident)
        false_tbl = local_tables.get((rel_path, cls_name, meth_name, false_ident)) or _lookup_file_scope_table(rel_path, sp_ns, false_ident)
        for branch_name, branch_tbl in (("true", true_tbl), ("false", false_tbl)):
            if branch_tbl is None:
                continue
            arg_key = (cls_name, meth_name, branch_name)
            if arg_key in tables_by_qual_arg:
                tables_by_qual_arg[arg_key] = ([], {f"ambiguous:{cls_name}::{meth_name}({branch_name})"})
            else:
                tables_by_qual_arg[arg_key] = (list(branch_tbl.fields), set(branch_tbl.unresolved))

    # Associate qualified helper functions/methods (including getFieldParse) returning a file-scope FieldParse table.
    for rel_path, sp_ns, cls_name, meth_name, ident, owner_start in qual_fn_returns:
        if (rel_path, cls_name, meth_name, ident) in local_tables:
            continue
        file_tbl = _lookup_file_scope_table(rel_path, sp_ns, ident)
        if file_tbl is not None:
            _register_qual_name(cls_name, meth_name, file_tbl.fields, file_tbl.unresolved, (rel_path, owner_start))
            if meth_name == "getFieldParse":
                c = canonical_name(cls_name)
                own_fields_raw[c].extend(file_tbl.fields)
                if file_tbl.unresolved and c in classes:
                    classes[c].unresolved_field_refs.update(file_tbl.unresolved)

    # Resolve qualified Parent::buildFieldParse / Parent::buildBaseFieldParse calls.
    # Keep buildBaseFieldParse inheritance separate from buildFieldParse so Child calling Parent::buildBaseFieldParse(p)
    # does not inherit Parent's buildFieldParse-only fields.
    for (canon, caller_scope), calls in raw_parent_calls.items():
        for raw_parent, parent_canon, parent_meth in calls:
            target_scope = "base" if parent_meth == "buildBaseFieldParse" else "all"
            target_set = has_build_base_fn if parent_meth == "buildBaseFieldParse" else has_build_field_parse
            if parent_canon in target_set:
                parent_calls[(canon, caller_scope)].add((parent_canon, target_scope))
                if canon in classes and parent_canon != canon:
                    classes[canon].parent_classes.add(parent_canon)
                continue
            # Also check inherited static definitions via scanned C++ bases of parent_canon.
            stack = list(sorted(cpp_bases.get(parent_canon, ())))
            visited = {parent_canon}
            found_anc = False
            while stack:
                anc = stack.pop()
                if anc in visited:
                    continue
                visited.add(anc)
                if anc in target_set:
                    parent_calls[(canon, caller_scope)].add((anc, target_scope))
                    if canon in classes and anc != canon:
                        classes[canon].parent_classes.add(anc)
                    found_anc = True
                else:
                    stack.extend(sorted(cpp_bases.get(anc, ())))
            if not found_anc and canon in classes:
                target_unres = own_base_unres[canon] if caller_scope == "base" else classes[canon].unresolved_field_refs
                target_unres.add(f"{raw_parent}::{parent_meth}")

    # Resolve unqualified buildBaseFieldParse(p) calls (self-defined or through C++ base-class inheritance).
    for canon, caller_scope in sorted(needs_base_build_parse):
        if canon in has_build_base_fn:
            if caller_scope == "all":
                parent_calls[(canon, "all")].add((canon, "base"))
            continue
        stack = list(sorted(cpp_bases.get(canon, ())))
        visited = {canon}
        found_anc = False
        while stack:
            anc = stack.pop()
            if anc in visited:
                continue
            visited.add(anc)
            if anc in has_build_base_fn:
                parent_calls[(canon, caller_scope)].add((anc, "base"))
                if canon in classes:
                    classes[canon].parent_classes.add(anc)
                found_anc = True
            else:
                stack.extend(sorted(cpp_bases.get(anc, ())))
        if not found_anc and canon in classes:
            target_unres = own_base_unres[canon] if caller_scope == "base" else classes[canon].unresolved_field_refs
            target_unres.add("buildBaseFieldParse")

    # Classes defining buildBaseFieldParse without a separate buildFieldParse expose their base fields directly.
    for canon in sorted(has_build_base_fn - has_build_field_parse):
        parent_calls[(canon, "all")].add((canon, "base"))

    # Associate tables referenced via p.add(...) inside buildFieldParse/buildBaseFieldParse/getFieldParse.
    # Never silently discard a qualifier, ignore an explicit bool argument, or adopt an invisible helper.
    for canon, refs in build_refs.items():
        for rel_path, sp_ns, sp_cls, sp_meth, qual, tbl_name, bool_arg, raw_unres in refs:
            dest_fields = own_base_fields_raw[canon] if sp_meth == "buildBaseFieldParse" else own_fields_raw[canon]
            dest_unres = own_base_unres[canon] if sp_meth == "buildBaseFieldParse" else classes[canon].unresolved_field_refs
            if raw_unres:
                dest_unres.add(raw_unres)
                continue
            if qual:
                if bool_arg:
                    arg_hit = tables_by_qual_arg.get((qual, tbl_name, bool_arg))
                    if arg_hit is not None:
                        dest_fields.extend(arg_hit[0])
                        dest_unres.update(arg_hit[1])
                    else:
                        dest_unres.add(f"{qual}::{tbl_name}({bool_arg})")
                    continue
                same_file_qual = same_file_qual_tables.get((rel_path, qual, tbl_name))
                if same_file_qual is not None:
                    dest_fields.extend(same_file_qual[0])
                    dest_unres.update(same_file_qual[1])
                    continue
                qual_fields = tables_by_qual_name.get((qual, tbl_name))
                if qual_fields is not None:
                    dest_fields.extend(qual_fields)
                    dest_unres.update(unres_by_qual_name.get((qual, tbl_name), ()))
                else:
                    dest_unres.add(f"{qual}::{tbl_name}")
                continue
            if bool_arg:
                arg_hit = tables_by_qual_arg.get((sp_cls, tbl_name, bool_arg))
                if arg_hit is not None:
                    dest_fields.extend(arg_hit[0])
                    dest_unres.update(arg_hit[1])
                else:
                    dest_unres.add(f"{tbl_name}({bool_arg})")
                continue
            # Prefer a table declared inside the same enclosing function (never steal another function's local).
            local_tbl = local_tables.get((rel_path, sp_cls, sp_meth, tbl_name))
            if local_tbl is not None:
                dest_fields.extend(local_tbl.fields)
                dest_unres.update(local_tbl.unresolved)
                continue
            # Check plain member helper on the same class.
            member_fields = tables_by_qual_name.get((sp_cls, tbl_name))
            if member_fields is not None:
                dest_fields.extend(member_fields)
                dest_unres.update(unres_by_qual_name.get((sp_cls, tbl_name), ()))
                continue
            # Otherwise check file-scope tables in the same translation unit (respecting namespace & collisions).
            file_tbl = _lookup_file_scope_table(rel_path, sp_ns, tbl_name)
            if file_tbl is not None:
                dest_fields.extend(file_tbl.fields)
                dest_unres.update(file_tbl.unresolved)
                continue
            # Otherwise check same-file free FieldParse helper functions in visible namespaces.
            fn_ns_candidates = _ns_search_chain(sp_ns)
            resolved_same_file_fn = False
            for cand_ns in fn_ns_candidates:
                if (rel_path, cand_ns, tbl_name) in free_fn_tables_by_file or (rel_path, cand_ns, tbl_name) in free_fn_unres_by_file:
                    dest_fields.extend(free_fn_tables_by_file.get((rel_path, cand_ns, tbl_name), ()))
                    dest_unres.update(free_fn_unres_by_file.get((rel_path, cand_ns, tbl_name), ()))
                    resolved_same_file_fn = True
                    break
            if resolved_same_file_fn:
                continue
            # Cross-file non-static helpers must be visible in the call site's namespace AND declared via an included header.
            vis_files = _visible_files(rel_path)
            resolved_cross_file_fn = False
            for cand_ns in fn_ns_candidates:
                if any((cand_ns, tbl_name) in file_free_fp_decls.get(vf, ()) for vf in vis_files):
                    pub_list = public_free_fn_tables.get((cand_ns, tbl_name))
                    if pub_list is not None and len(pub_list) == 1:
                        dest_fields.extend(pub_list[0][0])
                        dest_unres.update(pub_list[0][1])
                        resolved_cross_file_fn = True
                    break
            if resolved_cross_file_fn:
                continue
            dest_unres.add(tbl_name)

    # Classes without their own buildFieldParse / FieldParse definition inherit fields from scanned C++ bases
    # (e.g. StructureBody : public ActiveBody, FellBeastSwoopPower : public SpecialAbilityUpdate).
    for canon in sorted(classes):
        has_own_fp = (
            canon in has_build_field_parse
            or canon in has_build_base_fn
            or bool(own_fields_raw.get(canon))
            or bool(own_base_fields_raw.get(canon))
            or bool(build_refs.get(canon))
            or bool(raw_parent_calls.get((canon, "all")))
            or bool(classes[canon].unresolved_field_refs)
        )
        if has_own_fp:
            continue
        for base_canon in sorted(cpp_bases.get(canon, ())):
            if base_canon in classes:
                parent_calls[(canon, "all")].add((base_canon, "all"))
                classes[canon].parent_classes.add(base_canon)

    # Resolve inheritance chains with cycle protection (skip caching truncated cycle results).
    resolved_cache: dict[tuple[str, str], tuple[list[str], set[str]]] = {}

    def _resolve_fields(canon: str, scope: str, visiting: set[tuple[str, str]]) -> tuple[list[str], set[str], bool]:
        node = (canon, scope)
        if node in resolved_cache:
            cached_fields, cached_unres = resolved_cache[node]
            return cached_fields, cached_unres, False
        if node in visiting:
            return [], set(), True
        visiting.add(node)
        combined: list[str] = []
        if scope == "base":
            combined_unres: set[str] = set(own_base_unres.get(canon, ()))
        else:
            combined_unres = set(classes[canon].unresolved_field_refs) if canon in classes else set()
        hit_cycle = False
        for parent_node in sorted(parent_calls.get(node, ())):
            parent_fields, parent_unres, parent_cycled = _resolve_fields(parent_node[0], parent_node[1], visiting)
            combined.extend(parent_fields)
            combined_unres.update(parent_unres)
            hit_cycle = hit_cycle or parent_cycled
        if scope == "base":
            combined.extend(own_base_fields_raw.get(canon, ()))
        else:
            combined.extend(own_fields_raw.get(canon, ()))
        visiting.remove(node)
        deduped = _unescape_c_string_list(combined)
        if not hit_cycle:
            resolved_cache[node] = (deduped, combined_unres)
        return deduped, combined_unres, hit_cycle

    for canon in sorted(classes):
        info = classes[canon]
        own_combined = list(own_fields_raw.get(canon, ()))
        if (canon, "base") in parent_calls.get((canon, "all"), ()):
            own_combined = list(own_base_fields_raw.get(canon, ())) + own_combined
        info.own_fields = _unescape_c_string_list(own_combined)
        info.fields, resolved_unres, _ = _resolve_fields(canon, "all", set())
        info.unresolved_field_refs = set(resolved_unres)

    return classes


def load_module_status(path: Path) -> list[ModuleStatusRow]:
    """Load engine/tests/data/module_status.tsv (3- or 6-column, headerless or with header)."""
    if not path.is_file():
        raise ParityError(f"module_status.tsv not found: {path}")
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as exc:
        raise ParityError(f"Failed to read module_status.tsv {path}: {exc}") from exc

    rows: list[ModuleStatusRow] = []
    seen_canons: dict[str, str] = {}
    saw_data = False
    for lineno, raw_line in enumerate(text.splitlines(), start=1):
        line = raw_line.strip("\r")
        if not line.strip():
            continue
        cols = line.split("\t")
        if not saw_data and len(cols) in (3, 6):
            lower_cols = tuple(c.strip().lower() for c in cols)
            if lower_cols == EXPECTED_HEADER_3 or lower_cols == EXPECTED_HEADER_6:
                continue
            if lower_cols[0] == "class" or lower_cols[2] not in VALID_STATUSES:
                raise ParityError(
                    f"Malformed module_status.tsv header or row at {path}:{lineno}: {raw_line!r}"
                )
        if len(cols) not in (3, 6):
            raise ParityError(
                f"Malformed module_status.tsv row at {path}:{lineno}: expected 3 or 6 tab-separated columns, got {len(cols)}"
            )
        cls, mod_type, status = (c.strip() for c in cols[:3])
        if not cls or not mod_type or not status:
            raise ParityError(f"Empty required field in module_status.tsv at {path}:{lineno}: {raw_line!r}")
        if status not in VALID_STATUSES:
            raise ParityError(
                f"Unknown status {status!r} in module_status.tsv at {path}:{lineno} (expected one of {', '.join(VALID_STATUSES)})"
            )
        canon = canonical_name(cls)
        if canon in seen_canons:
            raise ParityError(
                f"Duplicate canonical class {canon!r} ({seen_canons[canon]!r} vs {cls!r}) in module_status.tsv at {path}:{lineno}"
            )
        seen_canons[canon] = cls
        saw_data = True
        typed, ai, drawkind = (c.strip() for c in cols[3:6]) if len(cols) == 6 else ("", "", "")
        rows.append(ModuleStatusRow(cls=cls, mod_type=mod_type, status=status, typed=typed, ai=ai, drawkind=drawkind))
    if not rows:
        raise ParityError(f"module_status.tsv contains no module rows: {path}")
    return rows


def load_xmap(path: Path) -> XmapData:
    """Load rw_map.csv and aggregate tier counts / counterparts per canonical class name."""
    if not path.is_file():
        raise ParityError(f"xmap file not found: {path}")
    try:
        with path.open("r", encoding="utf-8", newline="") as fh:
            reader = csv.DictReader(fh)
            fieldnames = set(reader.fieldnames or ())
            if "tier" not in fieldnames or not (fieldnames & {"decomp_qualname", "rtti", "decomp_source"}):
                raise ParityError(
                    f"Malformed xmap CSV {path}: requires 'tier' and at least one of decomp_qualname, rtti, decomp_source"
                )
            buckets: dict[str, dict[str, object]] = {}
            unattributed_rows = 0
            unattributed_tiers: Counter[str] = Counter()
            for lineno, row in enumerate(reader, start=2):
                tier = (row.get("tier") or "").strip()
                if not tier:
                    raise ParityError(f"Empty 'tier' in xmap CSV {path}:{lineno}")
                raw_cpp = (row.get("decomp_cpp") or "").strip()
                has_cpp = False
                if raw_cpp:
                    try:
                        cpp_val = float(raw_cpp)
                    except ValueError as exc:
                        raise ParityError(f"Invalid decomp_cpp {raw_cpp!r} in xmap CSV {path}:{lineno}") from exc
                    if not math.isfinite(cpp_val) or cpp_val < 0.0:
                        raise ParityError(f"Invalid decomp_cpp {raw_cpp!r} in xmap CSV {path}:{lineno}")
                    has_cpp = cpp_val > 0.0
                candidates: set[str] = set()
                dq = (row.get("decomp_qualname") or "").strip()
                if "::" in dq:
                    cand = canonical_name(dq.rsplit("::", 1)[0].split("::")[-1])
                    if cand:
                        candidates.add(cand)
                rtti = (row.get("rtti") or "").strip()
                for part in rtti.split("|"):
                    part = part.strip()
                    if part:
                        cand = canonical_name(part.split("::")[-1])
                        if cand:
                            candidates.add(cand)
                if not candidates:
                    src = (row.get("decomp_source") or "").strip()
                    if src:
                        stem = Path(src).stem
                        cand = canonical_name(stem) if stem else ""
                        if cand:
                            candidates.add(cand)
                if not candidates:
                    unattributed_rows += 1
                    unattributed_tiers[tier] += 1
                    continue
                for cand in candidates:
                    entry = buckets.get(cand)
                    if entry is None:
                        entry = {"tiers": Counter(), "matched_count": 0, "decomp_cpp_count": 0, "examples": set()}
                        buckets[cand] = entry
                    tiers: Counter[str] = entry["tiers"]  # type: ignore[assignment]
                    tiers[tier] += 1
                    if tier != "-":
                        entry["matched_count"] = int(entry["matched_count"]) + 1  # type: ignore[arg-type]
                    if has_cpp:
                        entry["decomp_cpp_count"] = int(entry["decomp_cpp_count"]) + 1  # type: ignore[arg-type]
                    if dq:
                        examples: set[str] = entry["examples"]  # type: ignore[assignment]
                        examples.add(dq)
    except (OSError, UnicodeDecodeError, csv.Error) as exc:
        raise ParityError(f"Failed to read xmap CSV {path}: {exc}") from exc

    if not buckets:
        raise ParityError(f"xmap CSV contains no class entries: {path}")

    result: dict[str, dict[str, object]] = {}
    for key in sorted(buckets):
        entry = buckets[key]
        tiers = entry["tiers"]  # type: ignore[assignment]
        examples = entry["examples"]  # type: ignore[assignment]
        result[key] = {
            "tiers": {k: tiers[k] for k in sorted(tiers)},
            "matched_count": entry["matched_count"],
            "decomp_cpp_count": entry["decomp_cpp_count"],
            "examples": sorted(examples)[:5],
        }
    return XmapData(
        by_class=result,
        unattributed_rows=unattributed_rows,
        unattributed_tiers={k: unattributed_tiers[k] for k in sorted(unattributed_tiers)},
    )


def _diff_fields(decomp_fields: list[str], engine_fields: list[str]) -> tuple[list[str], list[str]]:
    """Compare FieldParse token names case-sensitively (matching INI findFieldParse std::strcmp)."""
    decomp_set = set(decomp_fields)
    engine_set = set(engine_fields)
    missing = sorted(decomp_set - engine_set)
    extra = sorted(engine_set - decomp_set)
    return missing, extra


def build_report(
    status_rows: list[ModuleStatusRow],
    engine_classes: dict[str, ClassInfo],
    decomp_classes: dict[str, ClassInfo],
    xmap: XmapData | dict[str, dict[str, object]] | None = None,
    only: str | None = None,
    include_boilerplate: bool = False,
) -> dict[str, object]:
    """Join status rows, engine scan, decomp scan, and optional xmap into a deterministic report dict."""
    xmap_by_class: dict[str, dict[str, object]] | None
    xmap_unattributed_rows = 0
    xmap_unattributed_tiers: dict[str, int] = {}
    if isinstance(xmap, XmapData):
        xmap_by_class = xmap.by_class
        xmap_unattributed_rows = xmap.unattributed_rows
        xmap_unattributed_tiers = dict(xmap.unattributed_tiers)
    else:
        xmap_by_class = xmap
    only_lower = only.lower() if only else None

    filtered_rows = [
        r for r in status_rows if not only_lower or only_lower in r.cls.lower() or only_lower in canonical_name(r.cls).lower()
    ]
    status_canons = {canonical_name(r.cls) for r in status_rows}

    modules: list[dict[str, object]] = []
    by_status: dict[str, dict[str, int]] = {
        st: {"total": 0, "with_decomp": 0, "missing_fields": 0, "missing_methods": 0}
        for st in VALID_STATUSES
    }
    total_missing_fields_all = 0
    total_missing_fields_ported_or_parsed = 0
    total_missing_methods_matched = 0
    boilerplate_methods_filtered = 0

    for row in sorted(filtered_rows, key=lambda r: r.cls):
        canon = canonical_name(row.cls)
        eng = engine_classes.get(canon)
        dec = decomp_classes.get(canon)
        has_decomp = dec is not None and (bool(dec.fields) or bool(dec.methods) or bool(dec.unresolved_field_refs))
        eng_fields = eng.fields if eng else []
        dec_fields = dec.fields if dec else []
        missing_fields, extra_engine_fields = _diff_fields(dec_fields, eng_fields)

        raw_eng_methods = sorted(eng.methods) if eng else []
        raw_dec_methods = sorted(dec.methods) if dec else []
        if include_boilerplate:
            eng_methods = raw_eng_methods
            dec_methods = raw_dec_methods
        else:
            eng_methods = [m for m in raw_eng_methods if not SAGE_BOILERPLATE_METHOD_RE.match(m)]
            dec_methods = [m for m in raw_dec_methods if not SAGE_BOILERPLATE_METHOD_RE.match(m)]
            boilerplate_methods_filtered += len(raw_dec_methods) - len(dec_methods)
        eng_mset = set(eng_methods)
        dec_mset = set(dec_methods)
        missing_methods = sorted(dec_mset - eng_mset)
        engine_only_methods = sorted(eng_mset - dec_mset)

        eng_unres = sorted(eng.unresolved_field_refs) if eng else []
        dec_unres = sorted(dec.unresolved_field_refs) if dec else []
        fields_unverified = bool(eng_unres or dec_unres)

        st_bucket = by_status[row.status]
        st_bucket["total"] += 1
        if has_decomp:
            st_bucket["with_decomp"] += 1
        if not fields_unverified:
            st_bucket["missing_fields"] += len(missing_fields)
            total_missing_fields_all += len(missing_fields)
            if row.status in ("ported", "parsed-only"):
                total_missing_fields_ported_or_parsed += len(missing_fields)
        if eng is not None and dec is not None:
            st_bucket["missing_methods"] += len(missing_methods)
            total_missing_methods_matched += len(missing_methods)

        entry: dict[str, object] = {
            "class": row.cls,
            "type": row.mod_type,
            "status": row.status,
            "has_engine": eng is not None,
            "has_decomp": has_decomp,
            "engine_raw_names": sorted(eng.raw_names) if eng else [],
            "decomp_raw_names": sorted(dec.raw_names) if dec else [],
            "engine_files": sorted(eng.files) if eng else [],
            "decomp_files": sorted(dec.files) if dec else [],
            "engine_field_count": len(eng_fields),
            "decomp_field_count": len(dec_fields),
            "missing_fields": missing_fields,
            "extra_engine_fields": extra_engine_fields,
            "fields_unverified": fields_unverified,
            "engine_method_count": len(eng_methods),
            "decomp_method_count": len(dec_methods),
            "missing_methods": missing_methods,
            "engine_only_methods": engine_only_methods,
            "unresolved_engine_field_refs": eng_unres,
            "unresolved_decomp_field_refs": dec_unres,
            "rw_cites": eng.rw_cites if eng else 0,
            "bfme2_cites": eng.bfme2_cites if eng else 0,
        }
        if xmap_by_class is not None:
            entry["xmap"] = xmap_by_class.get(canon)
        modules.append(entry)

    extra_decomp: list[dict[str, object]] = []
    for canon in sorted(decomp_classes):
        if canon in status_canons:
            continue
        dec = decomp_classes[canon]
        if only_lower and only_lower not in canon.lower() and not any(only_lower in rn.lower() for rn in dec.raw_names):
            continue
        if not dec.fields and not dec.methods and not dec.unresolved_field_refs:
            continue
        eng = engine_classes.get(canon)
        missing_fields, extra_engine_fields = _diff_fields(dec.fields, eng.fields if eng else [])
        extra_eng_unres = sorted(eng.unresolved_field_refs) if eng else []
        extra_dec_unres = sorted(dec.unresolved_field_refs)
        extra_entry: dict[str, object] = {
            "class": canon,
            "has_engine": eng is not None,
            "decomp_raw_names": sorted(dec.raw_names),
            "decomp_files": sorted(dec.files),
            "decomp_field_count": len(dec.fields),
            "engine_field_count": len(eng.fields) if eng else 0,
            "missing_fields": missing_fields,
            "extra_engine_fields": extra_engine_fields,
            "fields_unverified": bool(extra_eng_unres or extra_dec_unres),
            "unresolved_engine_field_refs": extra_eng_unres,
            "unresolved_decomp_field_refs": extra_dec_unres,
            "decomp_method_count": len(dec.methods),
            "engine_method_count": len(eng.methods) if eng else 0,
        }
        if xmap_by_class is not None:
            extra_entry["xmap"] = xmap_by_class.get(canon)
        extra_decomp.append(extra_entry)

    unverified_engine_refs = (
        sum(len(m["unresolved_engine_field_refs"]) for m in modules)  # type: ignore[arg-type]
        + sum(len(e["unresolved_engine_field_refs"]) for e in extra_decomp)  # type: ignore[arg-type]
    )
    unverified_decomp_refs = (
        sum(len(m["unresolved_decomp_field_refs"]) for m in modules)  # type: ignore[arg-type]
        + sum(len(e["unresolved_decomp_field_refs"]) for e in extra_decomp)  # type: ignore[arg-type]
    )
    summary = {
        "total_modules": len(modules),
        "by_status": by_status,
        "total_missing_fields": total_missing_fields_all,
        "total_missing_fields_ported_or_parsed": total_missing_fields_ported_or_parsed,
        "total_missing_methods_matched": total_missing_methods_matched,
        "boilerplate_methods_filtered": boilerplate_methods_filtered,
        "extra_decomp_class_count": len(extra_decomp),
        "unverified_engine_field_refs": unverified_engine_refs,
        "unverified_decomp_field_refs": unverified_decomp_refs,
        "xmap_loaded": xmap_by_class is not None,
        "xmap_unattributed_rows": xmap_unattributed_rows,
        "xmap_unattributed_tiers": xmap_unattributed_tiers,
        "filter_only": only,
    }
    return {
        "summary": summary,
        "modules": modules,
        "extra_decomp_classes": extra_decomp,
    }


def _fmt_list_preview(items: list[str], limit: int = 8) -> str:
    if not items:
        return "-"
    shown = ", ".join(f"`{x}`" for x in items[:limit])
    if len(items) > limit:
        shown += f" (+{len(items) - limit} more)"
    return shown


def render_markdown(report: dict[str, object]) -> str:
    """Render deterministic human-readable Markdown report."""
    summary: dict[str, object] = report["summary"]  # type: ignore[assignment]
    by_status: dict[str, dict[str, int]] = summary["by_status"]  # type: ignore[assignment]
    modules: list[dict[str, object]] = report["modules"]  # type: ignore[assignment]
    extra: list[dict[str, object]] = report["extra_decomp_classes"]  # type: ignore[assignment]

    lines: list[str] = [
        "# Decompilation Parity Report",
        "",
    ]
    if summary.get("filter_only"):
        lines.append(f"Filter: `--only {summary['filter_only']}`")
        lines.append("")

    lines.extend([
        "## Summary",
        "",
        "| Status | Modules | With Decomp | Missing Fields | Missing Methods (Matched) |",
        "|---|---:|---:|---:|---:|",
    ])
    for st in VALID_STATUSES:
        b = by_status[st]
        lines.append(f"| `{st}` | {b['total']} | {b['with_decomp']} | {b['missing_fields']} | {b['missing_methods']} |")
    lines.extend([
        "",
        f"- Total modules tracked: **{summary['total_modules']}**",
        f"- Missing `FieldParse` fields (`ported` / `parsed-only`): **{summary['total_missing_fields_ported_or_parsed']}**",
        f"- Missing `FieldParse` fields (all statuses): **{summary['total_missing_fields']}**",
        f"- Missing methods (matched classes): **{summary['total_missing_methods_matched']}**",
        f"- Extra decomp classes not in `module_status.tsv`: **{summary['extra_decomp_class_count']}**",
    ])
    if summary.get("boilerplate_methods_filtered"):
        lines.append(
            f"- SAGE boilerplate/slot methods filtered: **{summary['boilerplate_methods_filtered']}** "
            f"(pass `--include-boilerplate` to include)"
        )
    if summary.get("unverified_engine_field_refs") or summary.get("unverified_decomp_field_refs"):
        lines.append(
            f"- `unverified`: unresolved field-parse refs — "
            f"engine: **{summary['unverified_engine_field_refs']}**, "
            f"decomp: **{summary['unverified_decomp_field_refs']}**"
        )
    if summary.get("xmap_unattributed_rows"):
        unattr_tiers: dict[str, int] = summary.get("xmap_unattributed_tiers", {})  # type: ignore[assignment]
        tier_str = ", ".join(f"{k}:{v}" for k, v in sorted(unattr_tiers.items()))
        lines.append(
            f"- `unverified`: xmap rows without class attribution: **{summary['xmap_unattributed_rows']}** (`{tier_str}`)"
        )
    lines.append("")

    # Section 2: Top ported / parsed-only modules with missing FieldParse fields
    field_gaps = [
        m for m in modules
        if m["status"] in ("ported", "parsed-only") and m["missing_fields"] and not m.get("fields_unverified")
    ]
    field_gaps.sort(key=lambda m: (-len(m["missing_fields"]), m["class"]))  # type: ignore[arg-type]
    lines.extend([
        "## Top Ported / Parsed-Only Modules Missing `FieldParse` Fields",
        "",
    ])
    if field_gaps:
        lines.append("| Module | Status | Missing | Decomp Fields | Engine Fields | RW/BFME2 Cites | Sample Missing Fields |")
        lines.append("|---|---|---:|---:|---:|---:|---|")
        for m in field_gaps[:30]:
            cites = f"{m['rw_cites']}/{m['bfme2_cites']}"
            lines.append(
                f"| `{m['class']}` | `{m['status']}` | {len(m['missing_fields'])} "  # type: ignore[arg-type]
                f"| {m['decomp_field_count']} | {m['engine_field_count']} | {cites} "
                f"| {_fmt_list_preview(m['missing_fields'])} |"  # type: ignore[arg-type]
            )
    else:
        lines.append("_None._")
    lines.append("")

    # Section 3: Unported modules with decomp C++ available
    unported = [
        m for m in modules
        if m["status"] in ("missing", "base-ai", "parsed-only") and m["has_decomp"]
    ]
    status_rank = {"missing": 0, "parsed-only": 1, "base-ai": 2}
    unported.sort(
        key=lambda m: (
            status_rank.get(str(m["status"]), 9),
            -int(m["decomp_field_count"]),  # type: ignore[arg-type]
            -int(m["decomp_method_count"]),  # type: ignore[arg-type]
            str(m["class"]),
        )
    )
    lines.extend([
        "## Unported Modules With Decomp C++ Available",
        "",
    ])
    if unported:
        has_xmap = bool(summary.get("xmap_loaded"))
        header = "| Module | Type | Status | Decomp Fields | Decomp Methods |"
        sep = "|---|---|---|---:|---:|"
        if has_xmap:
            header += " RotWK Tiers |"
            sep += "---|"
        lines.extend([header, sep])
        for m in unported[:30]:
            row_str = (
                f"| `{m['class']}` | `{m['type']}` | `{m['status']}` "
                f"| {m['decomp_field_count']} | {m['decomp_method_count']} |"
            )
            if has_xmap:
                xm = m.get("xmap")
                if isinstance(xm, dict):
                    tiers = xm.get("tiers", {})
                    tier_str = (", ".join(f"{k}:{v}" for k, v in tiers.items()) or "-") if isinstance(tiers, dict) else "-"
                else:
                    tier_str = "-"
                row_str += f" {tier_str} |"
            lines.append(row_str)
    else:
        lines.append("_None._")
    lines.append("")

    # Section 4: Modules with largest method gaps (matched classes)
    method_gaps = [
        m for m in modules
        if m["has_engine"] and m["has_decomp"] and m["missing_methods"]
    ]
    method_gaps.sort(key=lambda m: (-len(m["missing_methods"]), str(m["class"])))  # type: ignore[arg-type]
    lines.extend([
        "## Modules With Largest Method Gaps",
        "",
    ])
    if method_gaps:
        lines.append("| Module | Status | Missing Methods | Decomp Methods | Engine Methods | Sample Missing Methods |")
        lines.append("|---|---|---:|---:|---:|---|")
        for m in method_gaps[:30]:
            lines.append(
                f"| `{m['class']}` | `{m['status']}` | {len(m['missing_methods'])} "  # type: ignore[arg-type]
                f"| {m['decomp_method_count']} | {m['engine_method_count']} "
                f"| {_fmt_list_preview(m['missing_methods'])} |"  # type: ignore[arg-type]
            )
    else:
        lines.append("_None._")
    lines.append("")

    # Section 5: Extra decomp classes not in module_status.tsv
    extra_sorted = sorted(
        extra,
        key=lambda e: (-int(e["decomp_field_count"]), -int(e["decomp_method_count"]), str(e["class"])),  # type: ignore[arg-type]
    )
    lines.extend([
        "## Extra Decomp Classes Not in `module_status.tsv`",
        "",
    ])
    if extra_sorted:
        lines.append("| Class | In Engine | Decomp Fields | Missing Fields | Decomp Methods |")
        lines.append("|---|---|---:|---:|---:|")
        for e in extra_sorted[:30]:
            missing_col = "`unverified`" if e.get("fields_unverified") else str(len(e["missing_fields"]))  # type: ignore[arg-type]
            lines.append(
                f"| `{e['class']}` | {'yes' if e['has_engine'] else 'no'} "
                f"| {e['decomp_field_count']} | {missing_col} | {e['decomp_method_count']} |"
            )
        if len(extra_sorted) > 30:
            lines.append("")
            lines.append(f"_Showing top 30 of {len(extra_sorted)} extra decomp classes._")
    else:
        lines.append("_None._")
    lines.append("")
    return "\n".join(lines)


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    default_repo = Path(__file__).resolve().parents[2]
    ap.add_argument(
        "--decomp",
        type=Path,
        required=True,
        help="Root directory of a local C++ decompilation clone (e.g., Open-BFME/BFME2-Rebuild).",
    )
    ap.add_argument(
        "--repo",
        type=Path,
        default=default_repo,
        help="OpenBFME repository root (default: repo containing this script).",
    )
    ap.add_argument(
        "--module-status",
        type=Path,
        default=None,
        help="Path to module_status.tsv (default: <repo>/engine/tests/data/module_status.tsv).",
    )
    ap.add_argument(
        "--xmap",
        type=Path,
        default=None,
        help="Optional path to rw_map.csv from tools/re/match_rotwk.py.",
    )
    ap.add_argument(
        "--out-json",
        type=Path,
        default=None,
        help="Write structured deterministic JSON report to this path.",
    )
    ap.add_argument(
        "--out-md",
        type=Path,
        default=None,
        help="Write human-readable Markdown parity report to this path.",
    )
    ap.add_argument(
        "--only",
        type=str,
        default=None,
        help="Case-insensitive substring filter on canonical module/class name.",
    )
    ap.add_argument(
        "--include-reference",
        action="store_true",
        help="Scan the entire --decomp tree instead of skipping bundled reference/ and vendor/ directories.",
    )
    ap.add_argument(
        "--include-boilerplate",
        action="store_true",
        help="Include SAGE boilerplate/placeholder methods (GetSnapshotName, friend_newModule*, containSlot*, rva*) in method diffs.",
    )
    return ap


def main(argv: list[str] | None = None) -> int:
    ap = build_parser()
    args = ap.parse_args(argv)

    try:
        decomp_dir: Path = args.decomp.resolve()
        if not decomp_dir.exists():
            raise ParityError(f"--decomp path does not exist: {args.decomp}")
        if not decomp_dir.is_dir():
            raise ParityError(f"--decomp path is not a directory: {args.decomp}")

        repo_dir: Path = args.repo.resolve()
        if not repo_dir.is_dir():
            raise ParityError(f"--repo path is not a directory: {args.repo}")

        status_path: Path = (
            args.module_status.resolve()
            if args.module_status is not None
            else repo_dir / "engine" / "tests" / "data" / "module_status.tsv"
        )

        status_rows = load_module_status(status_path)
        xmap_data = load_xmap(args.xmap.resolve()) if args.xmap is not None else None

        decomp_roots = _resolve_decomp_roots(decomp_dir, include_reference=args.include_reference)
        decomp_classes = scan_source_tree(decomp_roots, decomp_dir)
        engine_roots = [repo_dir / sub for sub in ENGINE_SUBDIRS]
        engine_classes = scan_source_tree(engine_roots, repo_dir)

        report = build_report(
            status_rows=status_rows,
            engine_classes=engine_classes,
            decomp_classes=decomp_classes,
            xmap=xmap_data,
            only=args.only,
            include_boilerplate=args.include_boilerplate,
        )
        md_text = render_markdown(report)

        if args.out_json is not None:
            args.out_json.parent.mkdir(parents=True, exist_ok=True)
            args.out_json.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        if args.out_md is not None:
            args.out_md.parent.mkdir(parents=True, exist_ok=True)
            args.out_md.write_text(md_text, encoding="utf-8")
        if args.out_json is None and args.out_md is None:
            sys.stdout.write(md_text)
    except ParityError as exc:
        print(f"decomp_parity: ERROR: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
