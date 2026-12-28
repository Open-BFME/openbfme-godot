"""Cirdan HTTP server: GitHub App webhook receiver. GPL-3.0.

Self-hosted replacement for the hosted Greptile/Macroscope bots. Stdlib HTTP
server; GitHub App JWT signing uses `cryptography` (see requirements.txt),
imported lazily so the core and its tests run without it.

Security posture (see README.md):
  * webhook HMAC verified before anything else; delivery ids are persisted
    in sqlite and replays are refused;
  * the reviewed repo must be on CIRDAN_ALLOWED_REPOS when that is set;
  * reviews are bound to the exact head SHA that was fetched;
  * Cirdan never approves: review event is always COMMENT, check conclusion
    is always neutral;
  * logs hold only delivery ids and outcome codes - never payloads, diffs,
    tokens, or secrets.

Run: CIRDAN_WEBHOOK_SECRET=... CIRDAN_APP_ID=... CIRDAN_APP_PRIVATE_KEY_PATH=... \
     CIRDAN_LLM_API_KEY=... python3 serve.py [--host 127.0.0.1] [--port 8000]
"""

from __future__ import annotations

import argparse
import base64
import contextlib
import io
import json
import os
import re
import signal
import sqlite3
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cirdan  # noqa: E402

MAX_BODY = 5 * 1024 * 1024
API_BASE = "https://api.github.com"
# Each review runs its own agent on its own copy of the PR's files. From 2026-12-20 to 2026-12-27 all
# reviews finished while one or two ran at once; of those that ran five or more at once, 45 of 50 were lost.
DEFAULT_MAX_PARALLEL = 2
SLOT_WAIT_SECONDS = 3600  # longer than any real queue: the reviews ahead must be stuck
FINALIZE_PAUSES = (0, 2, 5)  # seconds before each try to complete a check run


class GitHubError(RuntimeError):
    def __init__(self, status, message="github request failed", detail=""):
        super().__init__(message)
        self.status = status
        self.detail = detail


# ---------------------------------------------------------------- delivery store

class DeliveryStore:
    """Persisted webhook state (sqlite, stdlib): delivery lifecycle, what each
    PR's checks last passed, and per-PR LLM call spend for budgets."""

    def __init__(self, db_path=":memory:"):
        self._lock = threading.Lock()
        self._conn = sqlite3.connect(db_path, check_same_thread=False)
        self._conn.execute("CREATE TABLE IF NOT EXISTS deliveries (id TEXT PRIMARY KEY, state TEXT NOT NULL, seen_at INTEGER NOT NULL)")
        self._conn.execute("DROP TABLE IF EXISTS pr_heads")  # until 2026-12-28: the last head, also of a review that did not finish
        self._conn.execute("CREATE TABLE IF NOT EXISTS pr_passes (repo TEXT NOT NULL, number INTEGER NOT NULL, check_id TEXT NOT NULL, sha TEXT NOT NULL, request TEXT NOT NULL, PRIMARY KEY (repo, number, check_id))")
        self._conn.execute("CREATE TABLE IF NOT EXISTS pr_budgets (repo TEXT NOT NULL, number INTEGER NOT NULL, check_id TEXT NOT NULL, calls INTEGER NOT NULL, PRIMARY KEY (repo, number, check_id))")
        self._conn.execute("CREATE TABLE IF NOT EXISTS open_checks (check_run_id INTEGER PRIMARY KEY, repo TEXT NOT NULL, installation_id INTEGER NOT NULL, sha TEXT NOT NULL)")
        self._conn.commit()

    def close(self):
        with self._lock:
            self._conn.close()

    def claim(self, delivery_id, now=None):
        """-> 'new' | 'retry' | 'completed' | 'running'. Failed/stale rows retry."""
        now = int(now if now is not None else time.time())
        with self._lock:
            row = self._conn.execute("SELECT state, seen_at FROM deliveries WHERE id = ?", (delivery_id,)).fetchone()
            if row is None:
                self._conn.execute("INSERT INTO deliveries (id, state, seen_at) VALUES (?, 'pending', ?)", (delivery_id, now))
                self._conn.commit()
                return "new"
            state, seen_at = row
            if state == "completed":
                return "completed"
            if state in ("running", "pending") and now - seen_at < 600:
                return "running"
            if state in ("failed", "running", "pending"):
                self._conn.execute("UPDATE deliveries SET state = 'pending', seen_at = ? WHERE id = ?", (now, delivery_id))
                self._conn.commit()
                return "retry"
            return "completed"

    def mark_running(self, delivery_id):
        with self._lock:
            self._conn.execute("UPDATE deliveries SET state = 'running', seen_at = ? WHERE id = ?",
                               (int(time.time()), delivery_id))
            self._conn.commit()

    def complete(self, delivery_id):
        self._finish(delivery_id, "completed")

    def fail(self, delivery_id):
        self._finish(delivery_id, "failed")

    def _finish(self, delivery_id, state):
        with self._lock:
            self._conn.execute("UPDATE deliveries SET state = ?, seen_at = ? WHERE id = ?",
                               (state, int(time.time()), delivery_id))
            self._conn.execute("DELETE FROM deliveries WHERE state = 'completed' AND seen_at < ?",
                               (int(time.time()) - 7 * 86400,))
            self._conn.commit()

    def passed_requests(self, repo_full_name, number, sha):
        """-> {check: the request (cirdan.llm_findings) it last passed}, for a review of `sha` that starts now.

        A pass at `sha` itself is forgotten first: a second review of the same commit reads everything again, and what
        it finds must not be undone by the older pass, however that review ends.
        """
        with self._lock:
            self._conn.execute("DELETE FROM pr_passes WHERE repo = ? AND number = ? AND sha = ?", (repo_full_name, number, sha))
            self._conn.commit()
            return dict(self._conn.execute("SELECT check_id, request FROM pr_passes WHERE repo = ? AND number = ?",
                                           (repo_full_name, number)).fetchall())

    def set_passed_request(self, repo_full_name, number, check_id, sha, request):
        with self._lock:
            self._conn.execute("INSERT INTO pr_passes (repo, number, check_id, sha, request) VALUES (?, ?, ?, ?, ?) "
                               "ON CONFLICT(repo, number, check_id) DO UPDATE SET sha = excluded.sha, request = excluded.request",
                               (repo_full_name, number, check_id, sha, request))
            self._conn.commit()

    def get_spent(self, repo_full_name, number):
        with self._lock:
            rows = self._conn.execute("SELECT check_id, calls FROM pr_budgets WHERE repo = ? AND number = ?",
                                      (repo_full_name, number)).fetchall()
            return {check_id: calls for check_id, calls in rows}

    def add_spent(self, repo_full_name, number, delta):
        with self._lock:
            for check_id, calls in (delta or {}).items():
                if calls:
                    self._conn.execute("INSERT INTO pr_budgets (repo, number, check_id, calls) VALUES (?, ?, ?, ?) "
                                       "ON CONFLICT(repo, number, check_id) DO UPDATE SET calls = calls + excluded.calls",
                                       (repo_full_name, number, check_id, calls))
            self._conn.commit()

    def track_check(self, check_run_id, repo_full_name, installation_id, sha):
        """Remember a check run that GitHub shows as unfinished, so that a restart can close it."""
        with self._lock:
            self._conn.execute("INSERT OR REPLACE INTO open_checks (check_run_id, repo, installation_id, sha) VALUES (?, ?, ?, ?)",
                               (check_run_id, repo_full_name, installation_id, sha))
            self._conn.commit()

    def untrack_check(self, check_run_id):
        with self._lock:
            self._conn.execute("DELETE FROM open_checks WHERE check_run_id = ?", (check_run_id,))
            self._conn.commit()

    def tracked_checks(self):
        with self._lock:
            return self._conn.execute("SELECT check_run_id, repo, installation_id, sha FROM open_checks "
                                      "ORDER BY check_run_id").fetchall()


# ---------------------------------------------------------------- GitHub App auth

class AppTokenProvider:
    """Mints and caches installation tokens from the App private key (RS256 JWT)."""

    def __init__(self, app_id, private_key_pem, http=None):
        self.app_id = str(app_id)
        self.private_key_pem = private_key_pem
        self._cache = {}
        self._lock = threading.Lock()
        self._http = http  # injectable: callable(method, url, headers, body_bytes) -> (status, bytes)

    def _sign_jwt(self):
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric import padding
        now = int(time.time())
        header = base64.urlsafe_b64encode(json.dumps({"alg": "RS256", "typ": "JWT"}).encode()).rstrip(b"=")
        payload = base64.urlsafe_b64encode(json.dumps({"iss": self.app_id, "iat": now - 60, "exp": now + 540}).encode()).rstrip(b"=")
        signing_input = header + b"." + payload
        key = serialization.load_pem_private_key(self.private_key_pem.encode("utf-8"), password=None)
        signature = key.sign(signing_input, padding.PKCS1v15(), hashes.SHA256())
        return (signing_input + b"." + base64.urlsafe_b64encode(signature).rstrip(b"=")).decode("ascii")

    def token_for(self, installation_id):
        with self._lock:
            cached = self._cache.get(installation_id)
            if cached and cached[1] > time.time() + 60:
                return cached[0]
        jwt_token = self._sign_jwt()
        body = self._request("POST", f"{API_BASE}/app/installations/{installation_id}/access_tokens",
                             {"Authorization": f"Bearer {jwt_token}", "Accept": "application/vnd.github+json",
                              "X-GitHub-Api-Version": "2022-11-28"}, b"")
        token = body["token"]
        with self._lock:
            self._cache[installation_id] = (token, _expiry(body.get("expires_at")))
        return token

    def _request(self, method, url, headers, body):
        if self._http is not None:
            status, raw = self._http(method, url, headers, body)
        else:
            req = urllib.request.Request(url, data=body or None, method=method, headers=headers)
            try:
                with urllib.request.urlopen(req, timeout=30) as resp:
                    status, raw = resp.status, resp.read(1_000_000)
            except urllib.error.HTTPError as exc:
                raise GitHubError(exc.code) from exc
        if status >= 300:
            raise GitHubError(status)
        return json.loads(raw.decode("utf-8", "replace"))


def _expiry(iso):
    if not iso:
        return int(time.time()) + 3000
    try:
        import datetime
        return int(datetime.datetime.fromisoformat(iso.replace("Z", "+00:00")).timestamp())
    except ValueError:
        return int(time.time()) + 3000


# ---------------------------------------------------------------- GitHub client

class GitHubClient:
    def __init__(self, token_provider, api_base=API_BASE, http=None):
        self.tokens = token_provider
        self.api_base = api_base.rstrip("/")
        self._http = http

    def request(self, method, path, installation_id, body=None, accept=None, raw=False):
        headers = {"Authorization": f"Bearer {self.tokens.token_for(installation_id)}",
                   "Accept": accept or "application/vnd.github+json",
                   "X-GitHub-Api-Version": "2022-11-28"}
        data = json.dumps(body).encode("utf-8") if body is not None else None
        url = self.api_base + path
        if self._http is not None:
            status, payload = self._http(method, url, headers, data)
        else:
            req = urllib.request.Request(url, data=data, method=method, headers=headers)
            try:
                with urllib.request.urlopen(req, timeout=60) as resp:
                    status, payload = resp.status, resp.read(6 * 1024 * 1024 + 1)
            except urllib.error.HTTPError as exc:
                raise GitHubError(exc.code) from exc
            if len(payload) > 6 * 1024 * 1024:
                raise GitHubError(413)
        if status >= 300:
            raise GitHubError(status)
        if raw:
            return payload.decode("utf-8", "replace")
        return json.loads(payload.decode("utf-8", "replace")) if payload else {}

    def get_pr_diff(self, owner, repo, number, installation_id):
        return self.request("GET", f"/repos/{owner}/{repo}/pulls/{number}", installation_id,
                            accept="application/vnd.github.diff", raw=True)

    def list_commits(self, owner, repo, number, installation_id):
        commits = []
        for page in (1, 2):
            items = self.request("GET", f"/repos/{owner}/{repo}/pulls/{number}/commits?per_page=100&page={page}", installation_id)
            if not items:
                break
            commits.extend(items)
            if len(items) < 100:
                break
        return commits

    def get_pr(self, owner, repo, number, installation_id):
        return self.request("GET", f"/repos/{owner}/{repo}/pulls/{number}", installation_id)

    def list_comments(self, owner, repo, number, installation_id):
        comments = []
        for kind in ("pulls", "issues"):
            page = 1
            while page <= 5:
                items = self.request("GET", f"/repos/{owner}/{repo}/{kind}/{number}/comments?per_page=100&page={page}", installation_id)
                if not items:
                    break
                comments.extend({"author": (c.get("user") or {}).get("login", ""), "body": c.get("body") or "",
                                 "id": c.get("id"), "kind": kind}
                                for c in items)
                if len(items) < 100:
                    break
                page += 1
        return comments

    def get_file_text(self, owner, repo, path, ref, installation_id):
        data = self.request("GET", f"/repos/{owner}/{repo}/contents/{path}?ref={ref}", installation_id)
        if data.get("encoding") != "base64" or not data.get("content"):
            return None
        try:
            return base64.b64decode(data["content"]).decode("utf-8", "replace")
        except Exception:
            return None

    def create_review(self, owner, repo, number, installation_id, payload):
        payload = {k: v for k, v in payload.items() if not k.startswith("_")}
        return self.request("POST", f"/repos/{owner}/{repo}/pulls/{number}/reviews", installation_id, body=payload)

    def create_check_run(self, owner, repo, installation_id, payload):
        return self.request("POST", f"/repos/{owner}/{repo}/check-runs", installation_id, body=payload)

    def update_check_run(self, owner, repo, check_run_id, installation_id, payload):
        return self.request("PATCH", f"/repos/{owner}/{repo}/check-runs/{check_run_id}", installation_id, body=payload)

    def get_check_run(self, owner, repo, check_run_id, installation_id):
        return self.request("GET", f"/repos/{owner}/{repo}/check-runs/{check_run_id}", installation_id)

    def add_comment_reaction(self, owner, repo, comment_id, installation_id, content):
        return self.request("POST", f"/repos/{owner}/{repo}/issues/comments/{comment_id}/reactions",
                            installation_id, body={"content": content})

    def create_issue_comment(self, owner, repo, number, installation_id, body):
        return self.request("POST", f"/repos/{owner}/{repo}/issues/{number}/comments", installation_id, body={"body": body})

    def update_issue_comment(self, owner, repo, comment_id, installation_id, body):
        return self.request("PATCH", f"/repos/{owner}/{repo}/issues/comments/{comment_id}", installation_id, body={"body": body})

    def enable_auto_merge(self, owner, repo, number, node_id, head_sha, installation_id, merge_method="MERGE", mergeable_state=None):
        if mergeable_state == "clean":
            self.request("PUT", f"/repos/{owner}/{repo}/pulls/{number}/merge", installation_id,
                         body={"sha": head_sha, "merge_method": merge_method.lower()})
            return "merged"
        query = (
            "mutation($id: ID!, $method: PullRequestMergeMethod!) { "
            "enablePullRequestAutoMerge(input: {pullRequestId: $id, mergeMethod: $method}) { "
            "pullRequest { autoMergeRequest { enabledAt } } } }"
        )
        res = self.request("POST", "/graphql", installation_id,
                           body={"query": query, "variables": {"id": node_id, "method": merge_method}})
        errors = res.get("errors") or []
        if errors:
            msg = " ".join(str(e.get("message") or "") for e in errors).lower()
            if "clean status" in msg:
                self.request("PUT", f"/repos/{owner}/{repo}/pulls/{number}/merge", installation_id,
                             body={"sha": head_sha, "merge_method": merge_method.lower()})
                return "merged"
            err_types = ",".join(sorted({str(e.get("type") or "UNKNOWN") for e in errors}))
            raise GitHubError(422, detail=err_types[:60])
        return "armed"


# ---------------------------------------------------------------- event processing

def split_repo(full_name):
    parts = (full_name or "").split("/", 1)
    return (parts[0], parts[1]) if len(parts) == 2 and all(parts) else (None, None)


_PR_LOCKS = {}
_PR_LOCKS_GUARD = threading.Lock()


def _pr_lock(key):
    with _PR_LOCKS_GUARD:
        return _PR_LOCKS.setdefault(key, threading.Lock())


def _current_head_sha(client, owner, repo, number, installation_id):
    pr = client.get_pr(owner, repo, number, installation_id)
    return ((pr.get("head") or {}).get("sha") or ""), pr


_HEX_SHA = re.compile(r"^[0-9a-f]{40}$")
_SAFE_REPO = re.compile(r"^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$")
MAX_TREE_FILES = 25_000
MAX_TREE_BYTES = 512 * 1024 * 1024
_SKIPPED_AGENT_CONFIGS = frozenset({
    ".opencode", ".claude", ".cursor", ".vscode", ".agents",
    "opencode.json", "opencode.jsonc", ".mcp.json",
    "agents.md", "claude.md", "gemini.md", "copilot-instructions.md",
})
_TRUSTED_COMMAND_ASSOCIATIONS = frozenset({"OWNER", "MEMBER", "COLLABORATOR"})
_REPO_LOCKS = {}
_REPO_LOCKS_GUARD = threading.Lock()


def _repo_lock(repo_full):
    with _REPO_LOCKS_GUARD:
        return _REPO_LOCKS.setdefault(repo_full, threading.Lock())


def _safe_extract_stream(stream, dest_dir):
    """Stream-extract regular files/dirs from a tar stream into dest_dir, stripping symlinks and agent configs."""
    root = Path(dest_dir).resolve()
    count, total_bytes = 0, 0
    with tarfile.open(fileobj=stream, mode="r|") as tf:
        for member in tf:
            if not (member.isfile() or member.isdir()):
                continue  # skip symlinks, hardlinks, devices, fifos
            rel = Path(member.name)
            if rel.is_absolute() or ".." in rel.parts:
                continue
            if any(part.lower() in _SKIPPED_AGENT_CONFIGS for part in rel.parts):
                continue
            target = (root / rel).resolve()
            if target != root and root not in target.parents:
                continue
            if member.isdir():
                target.mkdir(parents=True, exist_ok=True)
                continue
            count += 1
            if count > MAX_TREE_FILES or total_bytes + member.size > MAX_TREE_BYTES:
                raise RuntimeError("review_tree_too_large")
            target.parent.mkdir(parents=True, exist_ok=True)
            src = tf.extractfile(member)
            if src is None:
                continue
            with src, open(target, "wb") as dst:
                while True:
                    chunk = src.read(65536)
                    if not chunk:
                        break
                    total_bytes += len(chunk)
                    if total_bytes > MAX_TREE_BYTES:
                        raise RuntimeError("review_tree_too_large")
                    dst.write(chunk)


def safe_extract_tar(tar_bytes, dest_dir):
    """Extract only regular files and directories from tar bytes into dest_dir."""
    _safe_extract_stream(io.BytesIO(tar_bytes), dest_dir)


@contextlib.contextmanager
def prepare_review_tree(repo_cache_dir, repo_full, pr_number, head_sha, token=""):
    """Fetch PR head into a bare mirror and yield a disposable, hook-free, symlink-free snapshot."""
    if not repo_cache_dir or not _SAFE_REPO.fullmatch(repo_full or "") or not _HEX_SHA.fullmatch(head_sha or ""):
        yield None
        return
    if not isinstance(pr_number, int) or isinstance(pr_number, bool) or pr_number < 1:
        yield None
        return
    cache = Path(repo_cache_dir) / repo_full.replace("/", "__")
    cache.parent.mkdir(parents=True, exist_ok=True)
    base_env = {"PATH": os.environ.get("PATH", "/usr/local/bin:/usr/bin:/bin"), "GIT_TERMINAL_PROMPT": "0"}
    with tempfile.TemporaryDirectory(prefix="cirdan-tree-") as tmp:
        snap = Path(tmp) / "repo"
        snap.mkdir()
        try:
            with _repo_lock(repo_full):
                if not (cache / "HEAD").is_file():
                    subprocess.run(["git", "init", "--bare", "--quiet", str(cache)], env=base_env,
                                   check=True, capture_output=True, timeout=60)
                fetch_env = dict(base_env)
                if token:
                    askpass = Path(tmp) / "askpass.sh"
                    askpass.write_text("#!/bin/sh\ncase \"$1\" in *Username*) printf 'x-access-token\\n';; *) printf '%s\\n' \"$CIRDAN_GIT_TOKEN\";; esac\n", encoding="utf-8")
                    askpass.chmod(0o700)
                    fetch_env["GIT_ASKPASS"] = str(askpass)
                    fetch_env["CIRDAN_GIT_TOKEN"] = token
                url = f"https://github.com/{repo_full}.git"
                ref = f"refs/cirdan/pr-{pr_number}"
                subprocess.run(["git", "-C", str(cache), "-c", "core.hooksPath=/dev/null",
                                "fetch", "--quiet", "--no-tags", "--depth=1", url, f"+refs/pull/{pr_number}/head:{ref}"],
                               env=fetch_env, check=True, capture_output=True, timeout=120)
                rev = subprocess.run(["git", "-C", str(cache), "rev-parse", ref],
                                     env=base_env, check=True, capture_output=True, text=True, timeout=30).stdout.strip()
                matched = (rev == head_sha)
                if matched:
                    proc = subprocess.Popen(["git", "-C", str(cache), "archive", "--format=tar", head_sha],
                                            env=base_env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
                    try:
                        _safe_extract_stream(proc.stdout, snap)
                    finally:
                        if proc.stdout:
                            proc.stdout.close()
                        if proc.poll() is None:
                            try:
                                proc.kill()
                            except OSError:
                                pass
                        rc = proc.wait(timeout=120)
                    if rc != 0:
                        raise RuntimeError(f"git_archive_exit_{rc}")
            if not matched:
                yield None
                return
        except Exception as exc:
            print(json.dumps({"outcome": f"tree_prep_failed:{type(exc).__name__}"}), file=sys.stderr)
            yield None
            return
        yield str(snap)


def _safe_branch_ref(ref):
    if not isinstance(ref, str) or not ref or len(ref) > 200:
        return False
    if not re.fullmatch(r"[A-Za-z0-9._/-]+", ref):
        return False
    if ref.startswith(("/", ".")) or ref.endswith(("/", ".", ".lock")) or ".." in ref or "//" in ref or "/." in ref:
        return False
    return True


def _fetch_local_pr_diff(repo_cache_dir, repo_full, pr_number, base_ref, base_sha, head_sha,
                         ignore_paths=None, max_chars=cirdan.MAX_INPUT_CHARS, token="", remote_url=None):
    """Fallback diff from a dedicated non-shallow bare mirror when GitHub rejects /pulls/N.diff (406/413)
    or when the raw diff exceeds max_input_chars.

    Excludes configured ignore_paths (e.g. engine/thirdparty/**) so large vendored
    deletions/additions still allow the remaining in-scope files to be reviewed.
    """
    if not repo_cache_dir or not _SAFE_REPO.fullmatch(repo_full or ""):
        return None
    if not _HEX_SHA.fullmatch(base_sha or "") or not _HEX_SHA.fullmatch(head_sha or ""):
        return None
    if not isinstance(pr_number, int) or isinstance(pr_number, bool) or pr_number < 1:
        return None
    cache = Path(repo_cache_dir) / (repo_full.replace("/", "__") + ".diff")
    cache.parent.mkdir(parents=True, exist_ok=True)
    base_env = {"PATH": os.environ.get("PATH", "/usr/local/bin:/usr/bin:/bin"), "GIT_TERMINAL_PROMPT": "0"}
    with tempfile.TemporaryDirectory(prefix="cirdan-diff-") as tmp:
        try:
            with _repo_lock(repo_full + ":diff"):
                if not (cache / "HEAD").is_file():
                    subprocess.run(["git", "init", "--bare", "--quiet", str(cache)], env=base_env,
                                   check=True, capture_output=True, timeout=60)
                fetch_env = dict(base_env)
                if token:
                    askpass = Path(tmp) / "askpass.sh"
                    askpass.write_text("#!/bin/sh\ncase \"$1\" in *Username*) printf 'x-access-token\\n';; *) printf '%s\\n' \"$CIRDAN_GIT_TOKEN\";; esac\n", encoding="utf-8")
                    askpass.chmod(0o700)
                    fetch_env["GIT_ASKPASS"] = str(askpass)
                    fetch_env["CIRDAN_GIT_TOKEN"] = token
                url = remote_url or f"https://github.com/{repo_full}.git"
                head_ref = f"refs/cirdan/pr-{pr_number}"
                base_local = f"refs/cirdan/base-{pr_number}"
                refspecs = [f"+refs/pull/{pr_number}/head:{head_ref}"]
                if _safe_branch_ref(base_ref):
                    refspecs.append(f"+refs/heads/{base_ref}:{base_local}")
                subprocess.run(["git", "-C", str(cache), "-c", "core.hooksPath=/dev/null",
                                "fetch", "--quiet", "--no-tags", url, *refspecs],
                               env=fetch_env, check=True, capture_output=True, timeout=180)
                rev = subprocess.run(["git", "-C", str(cache), "rev-parse", head_ref],
                                     env=base_env, check=True, capture_output=True, text=True, timeout=30).stdout.strip()
                if rev != head_sha:
                    return None
                has_base = subprocess.run(["git", "-C", str(cache), "cat-file", "-e", f"{base_sha}^{{commit}}"],
                                          env=base_env, capture_output=True, timeout=15).returncode == 0
                if not has_base:
                    subprocess.run(["git", "-C", str(cache), "-c", "core.hooksPath=/dev/null",
                                    "fetch", "--quiet", "--no-tags", url, base_sha],
                                   env=fetch_env, check=True, capture_output=True, timeout=120)
                pathspecs = ["."]
                for pat in (ignore_paths or []):
                    if isinstance(pat, str) and pat and not pat.startswith(":"):
                        pathspecs.append(f":(glob,exclude){pat}")
                proc = subprocess.Popen(
                    ["git", "-C", str(cache), "-c", "core.quotepath=false", "diff",
                     "--no-ext-diff", "--no-textconv", f"{base_sha}...{head_sha}", "--", *pathspecs],
                    env=base_env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, start_new_session=True,
                )

                def _kill_group():
                    try:
                        os.killpg(proc.pid, signal.SIGKILL)
                    except OSError:
                        try:
                            proc.kill()
                        except OSError:
                            pass

                timed_out = threading.Event()
                timer = threading.Timer(60, lambda: (timed_out.set(), _kill_group()))
                timer.daemon = True
                timer.start()
                chunks, total, overflow = [], 0, False
                limit = max_chars + 1
                try:
                    while proc.stdout is not None:
                        chunk = proc.stdout.read(min(65536, limit - total))
                        if not chunk:
                            break
                        chunks.append(chunk)
                        total += len(chunk)
                        if total >= limit:
                            overflow = True
                            _kill_group()
                            break
                    rc = proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    timed_out.set()
                    _kill_group()
                    proc.wait()
                    rc = -1
                finally:
                    timer.cancel()
                    if proc.poll() is None:
                        _kill_group()
                        try:
                            proc.wait(timeout=5)
                        except subprocess.TimeoutExpired:
                            pass
                    if proc.stdout:
                        try:
                            proc.stdout.close()
                        except OSError:
                            pass
                if timed_out.is_set() or overflow or rc != 0:
                    return None
                return b"".join(chunks).decode("utf-8", "replace")
        except Exception as exc:
            print(json.dumps({"outcome": f"local_diff_failed:{type(exc).__name__}"}), file=sys.stderr)
            return None


def process_event(event_name, payload, client, config, policy_root, llm_client, bot_login,
                  allowed_repos=None, store=None, repo_cache_dir=None, auto_merge=False, review_slots=None):
    """Returns an outcome code string. Never raises for expected GitHub failures."""
    installation_id = (payload.get("installation") or {}).get("id")
    if installation_id is None:
        return "skipped_no_installation"
    target = None
    if event_name == "pull_request":
        if payload.get("action") not in ("opened", "reopened", "synchronize", "ready_for_review"):
            return "skipped_action"
        pr = payload.get("pull_request") or {}
        target = pr
    elif event_name == "issue_comment":
        if payload.get("action") != "created":
            return "skipped_action"
        issue = payload.get("issue") or {}
        body = (payload.get("comment") or {}).get("body") or ""
        if "pull_request" not in issue or not any(ln.strip() == "/cirdan review" for ln in body.splitlines()):
            return "skipped_not_command"
        sender = (payload.get("sender") or {}).get("login", "")
        if sender == bot_login:
            return "skipped_own_comment"
        assoc = (payload.get("comment") or {}).get("author_association") or ""
        if assoc not in _TRUSTED_COMMAND_ASSOCIATIONS:
            return "skipped_untrusted_sender"
        owner, repo = split_repo((payload.get("repository") or {}).get("full_name", ""))
        if not owner:
            return "skipped_no_repo"
        target = client.get_pr(owner, repo, issue["number"], installation_id)
    else:
        return "skipped_event"

    full_name = ((target.get("base") or {}).get("repo") or {}).get("full_name") or ""
    owner, repo = split_repo(full_name) if event_name == "pull_request" else split_repo((payload.get("repository") or {}).get("full_name", ""))
    if not owner:
        return "skipped_no_repo"
    if allowed_repos and f"{owner}/{repo}" not in allowed_repos:
        return "skipped_repo_not_allowed"
    number = target.get("number")
    if not number:
        return "skipped_no_head"

    with _pr_lock((owner, repo, number)):
        return _process_locked(event_name, payload, client, config, policy_root, llm_client, bot_login, store,
                               owner, repo, number, installation_id, target,
                               repo_cache_dir=repo_cache_dir, auto_merge=auto_merge, review_slots=review_slots)


def _finalize_check_run(client, owner, repo, check_run_id, installation_id, payload):
    """Returns whether the check run `check_run_id` itself was completed."""
    if check_run_id and hasattr(client, "update_check_run"):
        for pause in FINALIZE_PAUSES:
            time.sleep(pause)
            try:
                client.update_check_run(owner, repo, check_run_id, installation_id, payload)
                return True
            except Exception:
                pass  # after the last try: create a fresh completed check run so the gate never hangs
    try:
        client.create_check_run(owner, repo, installation_id, payload)
    except Exception:
        pass  # summary/review already landed; a missing check run is not fatal
    return False


def _superseded_payload(sha):
    return {"name": "Cirdan review", "head_sha": sha, "status": "completed", "conclusion": "neutral",
            "output": {"title": "Cirdan review: SUPERSEDED",
                       "summary": f"Commit `{sha[:10]}` was superseded before review finished."}}


def close_interrupted_checks(client, store, checks):
    """Reviews live in this process, so a crash or restart loses them. Say so on GitHub, where they
    would otherwise show RUNNING for ever. `checks` are the store's tracked_checks() from before this
    process accepted its first webhook."""
    for check_run_id, repo_full, installation_id, sha in checks:
        owner, repo = split_repo(repo_full)
        try:
            if client.get_check_run(owner, repo, check_run_id, installation_id).get("status") == "completed":
                store.untrack_check(check_run_id)  # its verdict did land; keep it
                continue
            client.update_check_run(owner, repo, check_run_id, installation_id, {
                "name": "Cirdan review", "head_sha": sha, "status": "completed", "conclusion": "neutral",
                "output": {"title": "Cirdan review: INCOMPLETE",
                           "summary": f"The review of commit `{sha[:10]}` was interrupted by a restart of the review "
                                      "server. Comment `/cirdan review` to run it again."},
            })
            store.untrack_check(check_run_id)
        except Exception as exc:  # stays tracked: the next start looks at it again
            print(json.dumps({"outcome": f"interrupted_check_not_closed:{type(exc).__name__}"}), file=sys.stderr)
            continue
        print(json.dumps({"outcome": "interrupted_check_closed"}), file=sys.stderr)


def _react_safely(client, owner, repo, comment_id, installation_id, content):
    if not comment_id or not hasattr(client, "add_comment_reaction"):
        return
    try:
        client.add_comment_reaction(owner, repo, comment_id, installation_id, content)
    except Exception:
        pass


def _process_locked(event_name, payload, client, config, policy_root, llm_client, bot_login, store,
                    owner, repo, number, installation_id, target, repo_cache_dir=None, auto_merge=False,
                    review_slots=None):
    repo_full = f"{owner}/{repo}"
    reviewed_sha, target = _current_head_sha(client, owner, repo, number, installation_id)
    if not reviewed_sha:
        return "skipped_no_head"
    trigger_comment_id = (payload.get("comment") or {}).get("id") if event_name == "issue_comment" else None
    _react_safely(client, owner, repo, trigger_comment_id, installation_id, "eyes")

    check_run_id = None
    if hasattr(client, "update_check_run"):
        try:
            cr = client.create_check_run(owner, repo, installation_id,
                                         cirdan.build_in_progress_check_run_payload(reviewed_sha))
            if isinstance(cr, dict):
                check_run_id = cr.get("id")
        except Exception:
            check_run_id = None

    finalized = False

    def finish_check(payload):
        nonlocal finalized
        finalized = True
        if _finalize_check_run(client, owner, repo, check_run_id, installation_id, payload) and store is not None:
            try:
                store.untrack_check(check_run_id)
            except sqlite3.Error as exc:  # the next start sees that it is completed and drops the row
                print(json.dumps({"outcome": f"check_not_untracked:{type(exc).__name__}"}), file=sys.stderr)

    def show_progress(payload):
        if check_run_id:
            try:
                client.update_check_run(owner, repo, check_run_id, installation_id, payload)
            except Exception:
                pass  # only the label is out of date; the review goes on

    slot_held = False
    try:
        if check_run_id and store is not None:
            store.track_check(check_run_id, repo_full, installation_id, reviewed_sha)
        if review_slots is not None:
            slot_held = review_slots.acquire(blocking=False)
            if not slot_held:
                show_progress(cirdan.build_queued_check_run_payload(reviewed_sha))
                slot_held = review_slots.acquire(timeout=SLOT_WAIT_SECONDS)
                if not slot_held:
                    return "error:no_review_slot"
                now_sha, target = _current_head_sha(client, owner, repo, number, installation_id)
                if now_sha != reviewed_sha:
                    finish_check(_superseded_payload(reviewed_sha))
                    return "superseded_head"
                show_progress(cirdan.build_in_progress_check_run_payload(reviewed_sha))
        max_input_chars = int(config.get("max_input_chars", cirdan.MAX_INPUT_CHARS))
        diff_text = None
        diff_reason = None
        try:
            diff_text = client.get_pr_diff(owner, repo, number, installation_id)
            if len(diff_text) > max_input_chars:
                diff_text = None
                diff_reason = "diff_exceeds_max_input_chars"
        except GitHubError as exc:
            if exc.status in (406, 413):
                diff_reason = f"diff_too_large_http_{exc.status}"
            else:
                raise
        if diff_text is None:
            token = client.tokens.token_for(installation_id) if getattr(client, "tokens", None) else ""
            base_info = target.get("base") or {}
            local_diff = _fetch_local_pr_diff(
                repo_cache_dir, repo_full, number, base_info.get("ref") or "",
                base_info.get("sha") or "", reviewed_sha,
                ignore_paths=config.get("ignore_paths") or [],
                max_chars=max_input_chars,
                token=token,
            )
            if local_diff is not None:
                diff_text = local_diff

        if diff_text is None:
            result = {
                "findings": [],
                "coverage": [{"check": "diff", "state": "failed", "reason": diff_reason or "diff_unavailable"}],
                "status": "incomplete",
                "suppressed": 0,
                "head_sha": reviewed_sha,
            }
            result["summary"] = cirdan.render_summary(result)
            existing = client.list_comments(owner, repo, number, installation_id)
            _upsert_summary(client, owner, repo, number, installation_id, result["summary"], existing, bot_login)
            finish_check(cirdan.build_check_run_payload(result, reviewed_sha))
            _react_safely(client, owner, repo, trigger_comment_id, installation_id, "confused")
            return "reviewed_diff_unavailable"

        parsed = cirdan.parse_diff(diff_text, int(config.get("max_input_chars", cirdan.MAX_INPUT_CHARS)))
        head_files, fetch_failures = {}, 0
        eligible = sorted(f["path"] for f in parsed
                          if f["path"].startswith("engine/tests/")
                          and Path(f["path"]).suffix.lower() in cirdan.CPP_SUFFIXES and f["added"])
        for path in eligible[:20]:
            try:
                text = client.get_file_text(owner, repo, path, reviewed_sha, installation_id)
            except Exception:
                fetch_failures += 1
                continue
            if text is None:
                fetch_failures += 1
            else:
                head_files[path] = text
        head_files_incomplete = fetch_failures > 0 or len(eligible) > 20
        try:
            commit_messages = [c.get("commit", {}).get("message", "")
                               for c in client.list_commits(owner, repo, number, installation_id)]
        except Exception:
            commit_messages = []
        spent_before = store.get_spent(repo_full, number) if store else {}
        context = cirdan.build_context(policy_root, target.get("body") or "", commit_messages, head_files)
        context["head_sha"] = reviewed_sha
        context["head_files_incomplete"] = head_files_incomplete
        context["spent_calls"] = dict(spent_before)
        context["passed_requests"] = store.passed_requests(repo_full, number, reviewed_sha) if store else {}
        if repo_cache_dir and hasattr(llm_client, "chat_in_dir"):
            token = client.tokens.token_for(installation_id) if getattr(client, "tokens", None) else ""
            with prepare_review_tree(repo_cache_dir, repo_full, number, reviewed_sha, token=token) as tree_dir:
                if tree_dir:
                    context["review_cwd"] = tree_dir
                result = cirdan.review_diff(diff_text, policy_root, config=config, context=context,
                                            llm_client=llm_client, require_llm=True)
        else:
            result = cirdan.review_diff(diff_text, policy_root, config=config, context=context,
                                        llm_client=llm_client, require_llm=True)
        # Discard stale work: the head must not have moved while we reviewed.
        now_sha, fresh_target = _current_head_sha(client, owner, repo, number, installation_id)
        if now_sha != reviewed_sha:
            if store is not None:
                spent_after = context.get("spent_calls") or {}
                store.add_spent(repo_full, number, {k: v - spent_before.get(k, 0) for k, v in spent_after.items()})
            finish_check(_superseded_payload(reviewed_sha))
            return "superseded_head"
        if fresh_target:
            target = fresh_target

        existing = client.list_comments(owner, repo, number, installation_id)
        trusted = {bot_login} if bot_login else ("cirdan[bot]", "cirdan")
        payload_review = cirdan.build_review_payload(result, existing, commit_id=reviewed_sha, trusted_bots=trusted)
        posted_review = False
        if payload_review["comments"]:
            client.create_review(owner, repo, number, installation_id, payload_review)
            posted_review = True
            # Keep any existing sticky issue comment current so it never shows a stale PASS.
            _update_existing_summary(client, owner, repo, installation_id, result["summary"], existing, bot_login)
        else:
            created = _upsert_summary(client, owner, repo, number, installation_id, result["summary"], existing, bot_login)
            if isinstance(created, dict) and created.get("id"):
                existing = list(existing) + [{"author": bot_login, "id": created["id"], "kind": "issues", "body": result["summary"]}]

        finish_check(cirdan.build_check_run_payload(result, reviewed_sha))

        # Arm auto-merge ONLY after summary and completed check run have landed, and only on open trusted non-draft PRs.
        if (auto_merge and result.get("status") == "complete" and not result.get("findings")
                and target.get("state", "open") == "open"
                and not target.get("draft")
                and (target.get("author_association") or "") in _TRUSTED_COMMAND_ASSOCIATIONS
                and target.get("node_id") and hasattr(client, "enable_auto_merge")):
            try:
                am_state = client.enable_auto_merge(owner, repo, number, target["node_id"], reviewed_sha,
                                                    installation_id)
                result["auto_merge_state"] = am_state if am_state in ("armed", "merged") else "armed"
            except Exception as exc:
                status_part = f":{exc.status}" if isinstance(exc, GitHubError) else ""
                detail_part = f":{exc.detail}" if isinstance(exc, GitHubError) and exc.detail else ""
                print(json.dumps({"outcome": f"auto_merge_failed:{type(exc).__name__}{status_part}{detail_part}"}),
                      file=sys.stderr)
                result["auto_merge_state"] = "failed"
            result["summary"] = cirdan.render_summary(result)
            try:
                _update_existing_summary(client, owner, repo, installation_id, result["summary"], existing, bot_login)
            except Exception:
                pass

        verdict, _ = cirdan.verdict_of(result)
        reaction = "rocket" if (verdict == "PASS" and result.get("status") == "complete") else "confused"
        _react_safely(client, owner, repo, trigger_comment_id, installation_id, reaction)

        if store is not None:
            spent_after = context.get("spent_calls") or {}
            delta = {k: v - spent_before.get(k, 0) for k, v in spent_after.items()}
            store.add_spent(repo_full, number, delta)
            for entry in result.get("coverage") or []:
                if entry.get("passed_request"):
                    store.set_passed_request(repo_full, number, entry["check"], reviewed_sha, entry["passed_request"])
        return "reviewed" if posted_review else "reviewed_no_fresh_comments"
    finally:
        if slot_held:
            review_slots.release()
        if check_run_id and not finalized:
            finish_check({
                "name": "Cirdan review", "head_sha": reviewed_sha, "status": "completed", "conclusion": "neutral",
                "output": {"title": "Cirdan review: INCOMPLETE",
                           "summary": f"Review of commit `{reviewed_sha[:10]}` ended early due to a service error."},
            })


def _update_existing_summary(client, owner, repo, installation_id, summary, existing, bot_login):
    for comment in existing:
        if (comment.get("kind", "issues") == "issues"
                and comment.get("author") == bot_login
                and cirdan.MARKER in (comment.get("body") or "")):
            if comment["body"] != summary and comment.get("id"):
                client.update_issue_comment(owner, repo, comment["id"], installation_id, summary)
            return True
    return False


def _upsert_summary(client, owner, repo, number, installation_id, summary, existing, bot_login):
    if _update_existing_summary(client, owner, repo, installation_id, summary, existing, bot_login):
        return None
    return client.create_issue_comment(owner, repo, number, installation_id, summary)


# ---------------------------------------------------------------- HTTP layer

def make_handler(deps):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, *args):
            pass

        def _answer(self, status, outcome):
            body = json.dumps({"ok": status < 300, "outcome": outcome}).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path == "/healthz":
                self._answer(200, "ok")
            else:
                self._answer(404, "not_found")

        def do_POST(self):
            if self.path != "/webhook":
                self._answer(404, "not_found")
                return
            try:
                length = int(self.headers.get("Content-Length") or 0)
            except ValueError:
                self._answer(400, "bad_content_length")
                return
            if length <= 0 or length > MAX_BODY:
                self._answer(413, "bad_size")
                return
            body = self.rfile.read(length)
            delivery = self.headers.get("X-GitHub-Delivery", "")
            if not cirdan.verify_signature(deps["secret"], body, self.headers.get("X-Hub-Signature-256", "")):
                self._answer(401, "bad_signature")
                return
            claim = deps["store"].claim(delivery) if delivery else "new"
            if claim == "completed":
                self._answer(200, "duplicate_delivery")
                return
            if claim == "running":
                self._answer(200, "in_progress")
                return
            try:
                payload = json.loads(body.decode("utf-8", "replace"))
            except ValueError:
                self._answer(400, "bad_json")
                return
            event_name = self.headers.get("X-GitHub-Event", "")

            def work():
                try:
                    if delivery:
                        deps["store"].mark_running(delivery)
                    outcome = process_event(event_name, payload, deps["client"], deps["config"], deps["policy_root"],
                                            deps["llm_client"], deps["bot_login"], deps["allowed_repos"],
                                            store=deps["store"], repo_cache_dir=deps.get("repo_cache_dir"),
                                            auto_merge=bool(deps.get("auto_merge")),
                                            review_slots=deps.get("review_slots"))
                    if delivery:
                        deps["store"].fail(delivery) if outcome.startswith("error") else deps["store"].complete(delivery)
                    print(json.dumps({"delivery": delivery, "outcome": outcome}), file=sys.stderr)
                except Exception as exc:  # outcome class only; internals never leak anywhere
                    if delivery:
                        deps["store"].fail(delivery)
                    print(json.dumps({"delivery": delivery, "outcome": f"error:{type(exc).__name__}"}), file=sys.stderr)

            threading.Thread(target=work, daemon=True).start()
            self._answer(202, "accepted")

    return Handler


def main(argv=None):
    parser = argparse.ArgumentParser(prog="cirdan-serve", description="Cirdan GitHub App webhook server")
    parser.add_argument("--host", default=os.environ.get("CIRDAN_HOST", "127.0.0.1"))
    parser.add_argument("--port", type=int, default=int(os.environ.get("CIRDAN_PORT", "8000")))
    parser.add_argument("--policy-root", default=os.environ.get("CIRDAN_POLICY_ROOT", "."))
    args = parser.parse_args(argv)
    secret = os.environ.get("CIRDAN_WEBHOOK_SECRET", "")
    app_id = os.environ.get("CIRDAN_APP_ID", "")
    key_path = os.environ.get("CIRDAN_APP_PRIVATE_KEY_PATH", "")
    if not secret or not app_id or not key_path:
        print("cirdan-serve: CIRDAN_WEBHOOK_SECRET, CIRDAN_APP_ID and CIRDAN_APP_PRIVATE_KEY_PATH are required", file=sys.stderr)
        return 3
    max_parallel = os.environ.get("CIRDAN_MAX_PARALLEL", str(DEFAULT_MAX_PARALLEL))
    if not re.fullmatch(r"[1-9][0-9]?", max_parallel):
        print("cirdan-serve: CIRDAN_MAX_PARALLEL must be a whole number from 1 to 99", file=sys.stderr)
        return 3
    pem = Path(key_path).read_text(encoding="utf-8")
    bot_login = os.environ.get("CIRDAN_APP_SLUG", "cirdan") + "[bot]"
    provider = AppTokenProvider(app_id, pem)
    client = GitHubClient(provider)
    backend = os.environ.get("CIRDAN_LLM_BACKEND", "openai").strip().lower()
    if backend == "opencode":
        llm = cirdan.OpenCodeClient()
    elif os.environ.get("CIRDAN_LLM_API_KEY") or os.environ.get("OPENAI_API_KEY"):
        llm = cirdan.OpenAICompatibleClient()
    else:
        llm = None
    allowed = {r.strip() for r in os.environ.get("CIRDAN_ALLOWED_REPOS", "").split(",") if r.strip()} or None
    default_db = str(Path(__file__).resolve().parent / ".state" / "cirdan.db")
    Path(default_db).parent.mkdir(parents=True, exist_ok=True)
    deps = {"secret": secret, "store": DeliveryStore(os.environ.get("CIRDAN_DB", default_db)),
            "client": client, "config": cirdan.load_config(args.policy_root), "policy_root": args.policy_root,
            "llm_client": llm, "bot_login": bot_login, "allowed_repos": allowed,
            "repo_cache_dir": os.environ.get("CIRDAN_REPO_CACHE") or None,
            "auto_merge": os.environ.get("CIRDAN_AUTO_MERGE", "") == "1",
            "review_slots": threading.BoundedSemaphore(int(max_parallel))}
    interrupted = deps["store"].tracked_checks()  # read before the first webhook can add its own
    server = ThreadingHTTPServer((args.host, args.port), make_handler(deps))
    threading.Thread(target=close_interrupted_checks, args=(client, deps["store"], interrupted), daemon=True).start()
    print(f"cirdan-serve: listening on {args.host}:{args.port}", file=sys.stderr)
    server.serve_forever()
    return 0


if __name__ == "__main__":
    sys.exit(main())
