#!/usr/bin/env python3
"""Run a doctest binary in parallel shards across CPU cores using --first/--last.

Designed for CI runners where openbfme_tests otherwise executes 6,200+ cases on
a single core. Timing-sensitive source files (e.g. network lag/disconnect tests)
can be passed via --serial-files so they run alone after the parallel pool
without CPU contention, while respecting any -sfe/--source-file-exclude already
supplied by the caller.

Each shard runs with its own isolated TMPDIR/TEMP/TMP directory so tests that
write fixed filenames under temp_directory_path() cannot race across shards.

Fails closed if --count cannot be parsed, if 0 tests run, if any shard exits
non-zero or reports a failure, or if any shard observes a different filtered
test count.
"""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import os
import re
import subprocess
import sys
import tempfile
import time
from typing import Sequence

COUNT_RE = re.compile(r"^\[doctest\]\s+unskipped test cases passing the current filters:\s+(\d+)\s*$", re.MULTILINE)
CASES_RE = re.compile(r"^\[doctest\]\s+test cases:\s+(\d+)\s+\|\s+(\d+)\s+passed\s+\|\s+(\d+)\s+failed\b", re.MULTILINE)
ASSERT_RE = re.compile(r"^\[doctest\]\s+assertions:\s+(\d+)\s+\|\s+(\d+)\s+passed\s+\|\s+(\d+)\s+failed\b", re.MULTILINE)
FORBIDDEN_RANGE_FLAGS = ("-f", "--first", "-l", "--last")


def split_sfe(doctest_args: Sequence[str]) -> tuple[list[str], list[str]]:
    """Extract any -sfe/--source-file-exclude patterns from doctest_args."""
    rest: list[str] = []
    excluded: list[str] = []
    i = 0
    while i < len(doctest_args):
        arg = doctest_args[i]
        if arg.startswith("-sfe=") or arg.startswith("--source-file-exclude="):
            _, val = arg.split("=", 1)
            excluded.extend(p for p in val.split(",") if p)
            i += 1
        elif arg in ("-sfe", "--source-file-exclude") and i + 1 < len(doctest_args):
            excluded.extend(p for p in doctest_args[i + 1].split(",") if p)
            i += 2
        else:
            rest.append(arg)
            i += 1
    return rest, excluded


def has_range_flag(doctest_args: Sequence[str]) -> bool:
    for arg in doctest_args:
        if arg in FORBIDDEN_RANGE_FLAGS or any(arg.startswith(f + "=") for f in FORBIDDEN_RANGE_FLAGS):
            return True
    return False


def make_chunks(total: int, num_chunks: int) -> list[tuple[int, int]]:
    """Partition 1..total into at most num_chunks contiguous 1-based inclusive ranges."""
    if total <= 0:
        return []
    n = max(1, min(num_chunks, total))
    base, rem = divmod(total, n)
    chunks: list[tuple[int, int]] = []
    start = 1
    for idx in range(n):
        size = base + (1 if idx < rem else 0)
        end = start + size - 1
        chunks.append((start, end))
        start = end + 1
    return chunks


def _run(cmd: Sequence[str], env: dict[str, str] | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", env=env)


def query_count(exe: str, args: Sequence[str]) -> int:
    proc = _run([exe, "--count", *args])
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        raise RuntimeError(f"{exe} --count failed with exit code {proc.returncode}")
    matches = list(COUNT_RE.finditer(proc.stdout))
    if not matches:
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        raise RuntimeError(f"could not parse doctest --count output from {exe}")
    return int(matches[-1].group(1))


def parse_summary(stdout: str) -> tuple[int, int, int, int, int]:
    """Return (cases_total, cases_failed, assertions_total, assertions_passed, assertions_failed)."""
    c_matches = list(CASES_RE.finditer(stdout))
    a_matches = list(ASSERT_RE.finditer(stdout))
    if not c_matches or not a_matches:
        raise RuntimeError("missing doctest summary line in shard output")
    cm = c_matches[-1]
    am = a_matches[-1]
    return int(cm.group(1)), int(cm.group(3)), int(am.group(1)), int(am.group(2)), int(am.group(3))


def run_shard(exe: str, args: Sequence[str], first: int, last: int, expected_total: int) -> tuple[int, int, str]:
    cmd = [exe, f"--first={first}", f"--last={last}", *args]
    with tempfile.TemporaryDirectory(prefix="doctest-shard-") as tmpdir:
        env = dict(os.environ)
        env["TMPDIR"] = tmpdir
        env["TEMP"] = tmpdir
        env["TMP"] = tmpdir
        proc = _run(cmd, env=env)
    combined = proc.stdout + (("\n" + proc.stderr) if proc.stderr else "")
    if proc.returncode != 0:
        return proc.returncode, 0, f"--- shard [{first}..{last}] FAILED (rc={proc.returncode}) ---\n{combined}"
    try:
        cases_total, cases_failed, _, assert_passed, assert_failed = parse_summary(proc.stdout)
    except RuntimeError as exc:
        return 1, 0, f"--- shard [{first}..{last}] PARSE ERROR ({exc}) ---\n{combined}"
    if cases_total != expected_total or cases_failed != 0 or assert_failed != 0:
        return 1, 0, (
            f"--- shard [{first}..{last}] SUMMARY MISMATCH "
            f"(cases={cases_total}/{expected_total}, failed={cases_failed}, assert_failed={assert_failed}) ---\n"
            f"{combined}"
        )
    return 0, assert_passed, ""


def run_serial(exe: str, base_args: Sequence[str], caller_sfe: Sequence[str], serial_patterns: Sequence[str]) -> tuple[int, int, int]:
    if not serial_patterns:
        return 0, 0, 0
    args = [*base_args, f"-sf={','.join(serial_patterns)}"]
    if caller_sfe:
        args.append(f"-sfe={','.join(caller_sfe)}")
    try:
        count = query_count(exe, args)
    except RuntimeError as exc:
        sys.stderr.write(f"ERROR: {exc}\n")
        return 1, 0, 0
    if count == 0:
        return 0, 0, 0
    with tempfile.TemporaryDirectory(prefix="doctest-serial-") as tmpdir:
        env = dict(os.environ)
        env["TMPDIR"] = tmpdir
        env["TEMP"] = tmpdir
        env["TMP"] = tmpdir
        proc = _run([exe, *args], env=env)
    if proc.returncode != 0:
        sys.stderr.write(f"--- serial pass (-sf={','.join(serial_patterns)}) FAILED (rc={proc.returncode}) ---\n")
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        return proc.returncode, 0, 0
    try:
        cases_total, cases_failed, _, assert_passed, assert_failed = parse_summary(proc.stdout)
    except RuntimeError as exc:
        sys.stderr.write(f"--- serial pass PARSE ERROR ({exc}) ---\n")
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        return 1, 0, 0
    if cases_total != count or cases_failed != 0 or assert_failed != 0:
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        return 1, 0, 0
    return 0, count, assert_passed


def main(argv: Sequence[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--jobs", "-j", type=int, default=min(4, os.cpu_count() or 1), help="Parallel worker processes (default: min(4, cpu_count))")
    ap.add_argument("--chunks-per-job", type=int, default=4, help="Contiguous shards per worker for dynamic load balancing (default: 4)")
    ap.add_argument("--serial-files", default="", help="Comma-separated source-file globs to run alone after parallel shards")
    ap.add_argument("exe", help="Path to the doctest executable")
    ap.add_argument("doctest_args", nargs=argparse.REMAINDER, help="Extra arguments forwarded to doctest (prefix with --)")
    ns = ap.parse_args(list(argv))

    if ns.jobs < 1 or ns.chunks_per_job < 1:
        sys.stderr.write("ERROR: --jobs and --chunks-per-job must be >= 1\n")
        return 2

    extra = list(ns.doctest_args)
    if extra and extra[0] == "--":
        extra = extra[1:]

    if has_range_flag(extra):
        sys.stderr.write("ERROR: do not pass --first/--last/-f/-l to run_doctest_parallel.py\n")
        return 2

    base_args, caller_sfe = split_sfe(extra)
    has_explicit_sf = any(a == "-sf" or a == "--source-file" or a.startswith("-sf=") or a.startswith("--source-file=") for a in base_args)
    serial_req = [] if has_explicit_sf else [p for p in ns.serial_files.split(",") if p]
    caller_sfe_set = set(caller_sfe)
    # Respect caller exclusions: never run a file serially if the caller already excluded it.
    serial_active = [p for p in serial_req if p not in caller_sfe_set]
    parallel_sfe = list(dict.fromkeys([*caller_sfe, *serial_active]))
    parallel_args = [*base_args, f"-sfe={','.join(parallel_sfe)}"] if parallel_sfe else list(base_args)

    t0 = time.monotonic()
    try:
        total = query_count(ns.exe, parallel_args)
    except RuntimeError as exc:
        sys.stderr.write(f"ERROR: {exc}\n")
        return 1

    chunks = make_chunks(total, ns.jobs * ns.chunks_per_job)
    failures: list[str] = []
    total_assertions = 0

    if chunks:
        with ThreadPoolExecutor(max_workers=ns.jobs) as pool:
            futs = [pool.submit(run_shard, ns.exe, parallel_args, lo, hi, total) for lo, hi in chunks]
            for fut in as_completed(futs):
                rc, asserts, err = fut.result()
                total_assertions += asserts
                if rc != 0:
                    failures.append(err)

    if failures:
        for msg in failures:
            sys.stderr.write(msg)
            if not msg.endswith("\n"):
                sys.stderr.write("\n")
        return 1

    serial_rc, serial_cases, serial_asserts = run_serial(ns.exe, base_args, caller_sfe, serial_active)
    if serial_rc != 0:
        return serial_rc

    if total == 0 and serial_cases == 0:
        sys.stderr.write("ERROR: 0 doctest cases matched filters (failing closed)\n")
        return 1

    elapsed = time.monotonic() - t0
    print(
        f"DOCTEST PARALLEL OK: {total} parallel + {serial_cases} serial test cases "
        f"({total_assertions + serial_asserts} assertions) across {len(chunks)} chunks / {ns.jobs} workers in {elapsed:.1f}s"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
