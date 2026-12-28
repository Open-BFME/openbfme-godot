"""Tests for the Cirdan server (serve.py). Fakes only; no network."""
import importlib.util
import json
import os
import sqlite3
import sys
import threading
import time
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import serve  # noqa: E402
import cirdan  # noqa: E402

DIFF = ("diff --git a/engine/src/GameLogic/Foo.cpp b/engine/src/GameLogic/Foo.cpp\n"
        "--- a/engine/src/GameLogic/Foo.cpp\n+++ b/engine/src/GameLogic/Foo.cpp\n"
        "@@ -1,1 +1,2 @@\n ctx\n+float y = sqrt(x);\n")


class FakeClient:
    def __init__(self):
        self.reviews = []
        self.check_runs = []
        self.issue_comments = []

    def get_pr_diff(self, owner, repo, number, installation_id):
        return DIFF

    def get_pr(self, owner, repo, number, installation_id):
        sha = "moved999" if getattr(self, "moved", False) else "abc123"
        return {"number": number, "head": {"sha": sha}, "body": "", "base": {"repo": {"full_name": f"{owner}/{repo}"}}}

    def list_commits(self, owner, repo, number, installation_id):
        return [{"commit": {"message": "change"}}]

    def list_comments(self, owner, repo, number, installation_id):
        return []

    def get_file_text(self, owner, repo, path, ref, installation_id):
        return None

    def create_review(self, owner, repo, number, installation_id, payload):
        self.reviews.append(payload)

    def create_check_run(self, owner, repo, installation_id, payload):
        self.check_runs.append(payload)

    def create_issue_comment(self, owner, repo, number, installation_id, body):
        self.issue_comments.append(body)

    def update_issue_comment(self, owner, repo, comment_id, installation_id, body):
        self.issue_comments.append(body)


def pr_payload():
    return {"action": "opened", "installation": {"id": 7},
            "pull_request": {"number": 42, "head": {"sha": "abc123"}, "body": "",
                             "base": {"repo": {"full_name": "Open-BFME/openbfme-godot"}}}}


class ProcessTests(unittest.TestCase):
    def config(self):
        return {"max_findings": 20, "max_diff_chars": 120000, "max_input_chars": 5000000,
                "ignore_paths": ["engine/thirdparty/**"], "rules": [], "checks": []}

    def test_pull_request_reviews_never_approves(self):
        client = FakeClient()
        outcome = serve.process_event("pull_request", pr_payload(), client, self.config(), ".", None, "cirdan[bot]")
        self.assertEqual(outcome, "reviewed")
        self.assertEqual(len(client.reviews), 1)
        self.assertEqual(client.reviews[0]["event"], "COMMENT")
        self.assertEqual(client.reviews[0]["commit_id"], "abc123")
        self.assertEqual(client.check_runs[0]["conclusion"], "neutral")

    def test_repo_allowlist_skips(self):
        client = FakeClient()
        outcome = serve.process_event("pull_request", pr_payload(), client, self.config(), ".", None,
                                      "cirdan[bot]", allowed_repos={"someone/else"})
        self.assertEqual(outcome, "skipped_repo_not_allowed")
        self.assertEqual(client.reviews, [])

    def test_superseded_head_discards_review(self):
        client = FakeClient()
        calls = {"n": 0}
        orig = client.get_pr
        def moving(owner, repo, number, installation_id):
            calls["n"] += 1
            client.moved = calls["n"] > 1
            return orig(owner, repo, number, installation_id)
        client.get_pr = moving
        outcome = serve.process_event("pull_request", pr_payload(), client, self.config(), ".", None, "cirdan[bot]")
        self.assertEqual(outcome, "superseded_head")
        self.assertEqual(client.reviews, [])

    def test_head_file_fetch_failure_does_not_abort(self):
        client = FakeClient()
        client.get_pr_diff = lambda *a, **k: DIFF.replace("engine/src/GameLogic/Foo.cpp", "engine/tests/test_foo.cpp")
        def boom(*a, **k):
            raise RuntimeError("gone")
        client.get_file_text = boom
        outcome = serve.process_event("pull_request", pr_payload(), client, self.config(), ".", None, "cirdan[bot]")
        self.assertIn(outcome, ("reviewed", "reviewed_no_fresh_comments"))
        self.assertEqual(len(client.check_runs), 1)

    def test_own_comment_command_skipped(self):
        client = FakeClient()
        payload = {"action": "created", "installation": {"id": 7},
                   "repository": {"full_name": "Open-BFME/openbfme-godot"},
                   "issue": {"number": 42, "pull_request": {}},
                   "comment": {"body": "/cirdan review", "author_association": "NONE"}, "sender": {"login": "cirdan[bot]"}}
        outcome = serve.process_event("issue_comment", payload, client, self.config(), ".", None, "cirdan[bot]")
        self.assertEqual(outcome, "skipped_own_comment")

    def test_untrusted_comment_command_skipped_and_trusted_posts_fresh_summary(self):
        client = FakeClient()
        untrusted = {"action": "created", "installation": {"id": 7},
                     "repository": {"full_name": "Open-BFME/openbfme-godot"},
                     "issue": {"number": 42, "pull_request": {}},
                     "comment": {"body": "/cirdan review", "author_association": "NONE"}, "sender": {"login": "driveby"}}
        self.assertEqual(serve.process_event("issue_comment", untrusted, client, self.config(), ".", None, "cirdan[bot]"),
                         "skipped_untrusted_sender")

        client2 = FakeClient()
        client2.reactions = []
        client2.updated_comments = []
        client2.get_pr_diff = lambda *a, **k: "diff --git a/README.md b/README.md\n--- a/README.md\n+++ b/README.md\n@@ -1,1 +1,2 @@\n x\n+y\n"
        client2.list_comments = lambda *a, **k: [
            {"author": "cirdan[bot]", "id": 55, "kind": "pulls", "body": "<!-- cirdan -->\nreview comment"},
            {"author": "cirdan[bot]", "id": 99, "kind": "issues", "body": "<!-- cirdan -->\nold"},
        ]
        client2.update_issue_comment = lambda o, r, cid, i, body: client2.updated_comments.append((cid, body))
        client2.add_comment_reaction = lambda o, r, cid, i, content: client2.reactions.append((cid, content))
        trusted = {**untrusted, "comment": {"id": 777, "body": "/cirdan review", "author_association": "COLLABORATOR"},
                   "sender": {"login": "admiraly"}}
        outcome = serve.process_event("issue_comment", trusted, client2, self.config(), ".", None, "cirdan[bot]")
        self.assertEqual(outcome, "reviewed_no_fresh_comments")
        self.assertEqual(client2.issue_comments, [])  # updated single sticky comment instead of duplicating
        self.assertEqual(len(client2.updated_comments), 1)
        self.assertEqual(client2.updated_comments[0][0], 99)  # skipped kind=="pulls" id 55
        self.assertIn("`abc123`", client2.updated_comments[0][1])
        self.assertEqual(client2.reactions, [(777, "eyes"), (777, "confused")])

    def test_in_progress_check_run_lifecycle_and_large_diff_incomplete(self):
        client = FakeClient()
        client.updated_checks = []
        client.create_check_run = lambda o, r, i, payload: (client.check_runs.append(payload), {"id": 501})[1]
        client.update_check_run = lambda o, r, cid, i, payload: client.updated_checks.append((cid, payload))
        client.get_pr_diff = lambda *a, **k: (_ for _ in ()).throw(serve.GitHubError(406))
        outcome = serve.process_event("pull_request", pr_payload(), client, self.config(), ".", None, "cirdan[bot]")
        self.assertEqual(outcome, "reviewed_diff_unavailable")
        self.assertEqual(client.check_runs[0]["status"], "in_progress")
        self.assertEqual(client.updated_checks[0][0], 501)
        self.assertEqual(client.updated_checks[0][1]["status"], "completed")
        self.assertEqual(client.updated_checks[0][1]["output"]["title"], "Cirdan review: INCOMPLETE")
        self.assertIn("diff_too_large_http_406", client.issue_comments[0])

    def test_auto_merge_only_on_complete_pass_for_trusted_non_draft_pr(self):
        class CleanLLM:
            def chat(self, messages, model):
                return '{"findings": []}'

        cfg = self.config()
        cfg["checks"] = [{"id": "correctness", "model": "m1", "trigger": "always", "scope": ["**"], "prompt": "check"}]
        clean_diff = "diff --git a/README.md b/README.md\n--- a/README.md\n+++ b/README.md\n@@ -1,1 +1,2 @@\n x\n+y\n"

        def run_case(assoc="COLLABORATOR", draft=False, llm=CleanLLM(), diff=clean_diff, state="open"):
            client = FakeClient()
            client.events = []
            client.auto_merged = []
            client.get_pr_diff = lambda *a, **k: diff
            client.get_pr = lambda o, r, n, i: {
                "number": n, "node_id": "PR_node123", "draft": draft, "state": state, "author_association": assoc,
                "head": {"sha": "abc123"}, "body": "", "base": {"repo": {"full_name": f"{o}/{r}"}},
            }
            client.create_issue_comment = lambda o, r, n, i, body: (client.events.append("comment"), client.issue_comments.append(body), {"id": 88})[2]
            client.create_check_run = lambda o, r, i, payload: (client.events.append("check"), client.check_runs.append(payload))
            client.enable_auto_merge = lambda o, r, n, nid, sha, i: (client.events.append("auto_merge"), client.auto_merged.append((n, nid, sha)), "armed")[2]
            serve.process_event("pull_request", pr_payload(), client, cfg, ".", llm, "cirdan[bot]", auto_merge=True)
            return client

        ok = run_case()
        self.assertEqual(ok.auto_merged, [(42, "PR_node123", "abc123")])
        self.assertEqual(ok.events, ["comment", "check", "auto_merge"])
        self.assertIn("Auto-merge", ok.issue_comments[-1])
        self.assertEqual(run_case(assoc="NONE").auto_merged, [])
        self.assertEqual(run_case(draft=True).auto_merged, [])
        self.assertEqual(run_case(state="closed").auto_merged, [])
        self.assertEqual(run_case(llm=None).auto_merged, [])
        self.assertEqual(run_case(diff=DIFF).auto_merged, [])

    def test_fetch_local_pr_diff_excludes_ignore_paths_and_rejects_bad_shas(self):
        import subprocess, tempfile
        from pathlib import Path
        with tempfile.TemporaryDirectory() as tmp:
            origin = Path(tmp) / "origin.git"
            work = Path(tmp) / "work"
            cache = Path(tmp) / "cache"
            env = {**os.environ, "GIT_AUTHOR_NAME": "t", "GIT_AUTHOR_EMAIL": "t@t",
                   "GIT_COMMITTER_NAME": "t", "GIT_COMMITTER_EMAIL": "t@t"}
            subprocess.run(["git", "init", "--bare", "--quiet", str(origin)], check=True, env=env)
            subprocess.run(["git", "clone", "--quiet", str(origin), str(work)], check=True, env=env)
            (work / "engine" / "thirdparty").mkdir(parents=True)
            (work / "engine" / "src").mkdir(parents=True)
            (work / "engine" / "thirdparty" / "luau.cpp").write_text("old\n", encoding="utf-8")
            (work / "engine" / "src" / "fix.cpp").write_text("a\n", encoding="utf-8")
            subprocess.run(["git", "-C", str(work), "add", "."], check=True, env=env)
            subprocess.run(["git", "-C", str(work), "commit", "-q", "-m", "base"], check=True, env=env)
            base_sha = subprocess.check_output(["git", "-C", str(work), "rev-parse", "HEAD"], text=True).strip()
            subprocess.run(["git", "-C", str(work), "push", "-q", "origin", "HEAD:refs/heads/main"], check=True, env=env)
            (work / "engine" / "thirdparty" / "luau.cpp").write_text("deleted\n" * 500, encoding="utf-8")
            (work / "engine" / "src" / "fix.cpp").write_text("a\nb\n", encoding="utf-8")
            subprocess.run(["git", "-C", str(work), "add", "."], check=True, env=env)
            subprocess.run(["git", "-C", str(work), "commit", "-q", "-m", "pr"], check=True, env=env)
            head_sha = subprocess.check_output(["git", "-C", str(work), "rev-parse", "HEAD"], text=True).strip()
            subprocess.run(["git", "-C", str(work), "push", "-q", "origin", "HEAD:refs/pull/42/head"], check=True, env=env)

            # Reject unsafe argument-injection SHA
            self.assertIsNone(serve._fetch_local_pr_diff(cache, "Open-BFME/openbfme-godot", 42, "main",
                                                         "--output=/tmp/pwn", head_sha, remote_url=str(origin)))
            diff = serve._fetch_local_pr_diff(cache, "Open-BFME/openbfme-godot", 42, "main",
                                              base_sha, head_sha, ignore_paths=["engine/thirdparty/**"],
                                              remote_url=str(origin))
            self.assertIsNotNone(diff)
            self.assertIn("engine/src/fix.cpp", diff)
            self.assertNotIn("engine/thirdparty/luau.cpp", diff)


class UnchangedSinceTests(unittest.TestCase):
    """A check with skip_unchanged is skipped only while the model would be given exactly what the check last passed."""

    PATH = "engine/src/Common/INI.cpp"
    FINDING = '{"findings": [{"rule": "editions", "severity": "high", "path": "engine/src/Common/INI.cpp", "line": 11, "message": "BFME1 stops here"}]}'

    def setUp(self):
        self.store = serve.DeliveryStore()
        self.addCleanup(self.store.close)
        self.body = ""
        self.edition = {"id": "edition-impact", "model": "edition", "trigger": "engine_src", "scope": ["engine/src/**"], "prompt": "check",
                        "allowed_rules": ["editions"], "skip_unchanged": True}
        self.config = {"max_findings": 20, "max_diff_chars": 120000, "rules": [], "checks": [
            {"id": "correctness", "model": "correctness", "trigger": "always", "prompt": "check"}, self.edition]}

    def diff(self, line=10, added="int x = 1;", blob="aaaaaaa..bbbbbbb"):
        return (f"diff --git a/{self.PATH} b/{self.PATH}\nindex {blob} 100644\n--- a/{self.PATH}\n+++ b/{self.PATH}\n"
                f"@@ -{line},1 +{line},2 @@ void load()\n ctx\n+{added}\n")

    def review(self, sha, diff, answer="All clear", change_client=None):
        """-> (what the edition check's model was given or None, the check run's output). `answer` is that model's."""
        asked = {}

        class LLM:
            def chat(self, messages, model):
                check = "correctness" if model == "correctness" else "edition"
                asked[check] = messages[-1]["content"]
                if check == "correctness":
                    return "All clear"
                if isinstance(answer, Exception):
                    raise answer
                return answer

        client = FakeClient()
        client.get_pr_diff = lambda *a: diff
        client.get_pr = lambda o, r, n, i: {"number": n, "head": {"sha": sha}, "body": self.body, "base": {"repo": {"full_name": f"{o}/{r}"}}}
        if change_client:
            change_client(client)
        payload = pr_payload()
        payload["pull_request"]["head"]["sha"] = sha
        serve.process_event("pull_request", payload, client, self.config, ".", LLM(), "cirdan[bot]", store=self.store)
        self.assertIn("correctness", asked)  # a check without skip_unchanged always runs
        return asked.get("edition"), client.check_runs[-1]["output"]

    def test_only_the_edition_check_is_skipped_when_unchanged(self):
        config = cirdan.load_config(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
        self.assertEqual([c["id"] for c in config["checks"] if c.get("skip_unchanged")], ["edition-impact"])
        self.edition["skip_unchanged"] = "yes"
        with self.assertRaises(cirdan.OperationalError):
            cirdan.validate_config(self.config)

    def test_a_merge_that_leaves_the_diff_alone_is_not_read_again(self):
        self.assertIsNotNone(self.review("a1", self.diff())[0])
        for sha in ("a2", "a3"):
            asked, output = self.review(sha, self.diff())
            self.assertIsNone(asked)
            self.assertEqual(output["title"], "Cirdan review: PASS")
            self.assertIn("unchanged since it last passed", output["summary"])
        self.assertEqual(self.store.get_spent("Open-BFME/openbfme-godot", 42), {"correctness": 3, "edition-impact": 1})

    def test_an_unchanged_diff_passes_without_attempts_left(self):
        self.edition["max_calls_per_pr"] = 1
        self.review("a1", self.diff())
        self.assertEqual(self.review("a2", self.diff())[1]["title"], "Cirdan review: PASS")
        self.assertEqual(self.review("a3", self.diff(added="int x = 2;"))[1]["title"], "Cirdan review: INCOMPLETE")

    def test_anything_else_is_read_with_the_whole_diff(self):
        other = self.diff().replace("INI.cpp", "Other.cpp")
        self.review("a0", self.diff() + other)
        diffs = {"another text": self.diff(added="int x = 2;"), "the same change elsewhere in the file": self.diff(line=50),
                 "another blob": self.diff(blob="ccccccc..ddddddd"), "another function": self.diff().replace("load()", "save()"),
                 "another context": self.diff().replace(" ctx", " if (bfme1)")}
        for number, (name, diff) in enumerate(diffs.items()):
            with self.subTest(name):
                asked, _ = self.review(f"b{number}", diff + other)
                self.assertIn(diff.split("@@")[2], asked)
                self.assertIn("Other.cpp", asked)
        self.assertIsNotNone(self.review("c0", diff)[0])  # a file taken back
        self.assertIsNone(self.review("c1", diff)[0])
        self.edition["prompt"] = "check harder"
        self.assertIsNotNone(self.review("c2", diff)[0])
        self.body = "BFME1 is left out"
        self.assertIsNotNone(self.review("c3", diff)[0])
        with mock.patch.dict(os.environ, {"CIRDAN_MODEL_EDITION_IMPACT": "edition"}):
            self.edition["model"] = "newer"
            self.assertIsNone(self.review("c4", diff)[0])  # the model that is asked counts, not the one the config names
        self.assertIsNotNone(self.review("c5", diff)[0])

    def test_what_did_not_pass_is_read_again(self):
        for number, answer in enumerate((self.FINDING, RuntimeError("model down"), "not json")):
            with self.subTest(answer=answer):
                self.assertNotIn("PASS", self.review(f"a{number}", self.diff(), answer)[1]["title"])
                asked, output = self.review(f"b{number}", self.diff(), self.FINDING)
                self.assertIn("int x = 1;", asked)
                self.assertIn("FAIL", output["title"])
        self.edition["max_comments"] = 0  # a finding that is cut off is one too
        self.review("c1", self.diff(), self.FINDING)
        self.assertIsNotNone(self.review("c2", self.diff())[0])

    def test_a_diff_that_does_not_fit_is_never_unchanged(self):
        self.config["max_diff_chars"] = 1500
        big = self.diff(added="int y = 0; // " + "y" * 2000).replace("INI.cpp", "Big.cpp")
        self.assertIsNotNone(self.review("a1", self.diff())[0])
        for sha in ("a2", "a3"):  # the part that fits is what passed at a1
            asked, output = self.review(sha, self.diff() + big)
            self.assertIsNotNone(asked)
            self.assertEqual(output["title"], "Cirdan review: INCOMPLETE")

    def test_a_second_review_of_the_same_commit_undoes_the_pass_however_it_ends(self):
        def superseded(client):
            heads = iter(("a1", "a1", "a2"))
            first = client.get_pr
            client.get_pr = lambda *a: {**first(*a), "head": {"sha": next(heads, "a2")}}

        def refused(client):
            client.create_review = mock.Mock(side_effect=serve.GitHubError(403))

        for name, change, error in (("it ends", None, None), ("superseded", superseded, None), ("GitHub refuses it", refused, serve.GitHubError)):
            with self.subTest(name):
                self.assertIsNotNone(self.review("a1", self.diff())[0])
                if error:
                    with self.assertRaises(error):
                        self.review("a1", self.diff(), self.FINDING, change)
                else:
                    asked, output = self.review("a1", self.diff(), self.FINDING, change)
                    self.assertIsNotNone(asked)
                    self.assertNotIn("PASS", output["title"])
                self.assertIsNotNone(self.review("a2", self.diff())[0])
                self.store.passed_requests("Open-BFME/openbfme-godot", 42, "a2")  # the next case starts without a pass


class TrackingClient(FakeClient):
    """GitHub with check runs that can be updated; the diff call shows how many reviews are active."""

    def __init__(self, hold=None):
        super().__init__()
        self.lock = threading.Lock()
        self.states = {}
        self.titles = []
        self.active = self.most_active = 0
        self.hold = hold

    def create_check_run(self, owner, repo, installation_id, payload):
        with self.lock:
            run_id = len(self.states) + 1
            self.states[run_id] = payload["status"]
            return {"id": run_id}

    def update_check_run(self, owner, repo, check_run_id, installation_id, payload):
        with self.lock:
            self.states[check_run_id] = payload["status"]
            self.titles.append(payload["output"]["title"])

    def get_check_run(self, owner, repo, check_run_id, installation_id):
        return {"id": check_run_id, "status": self.states[check_run_id]}

    def get_pr_diff(self, owner, repo, number, installation_id):
        with self.lock:
            self.active += 1
            self.most_active = max(self.most_active, self.active)
        try:
            if self.hold is not None:
                self.hold.wait(20)
        finally:
            with self.lock:
                self.active -= 1
        return DIFF


class ParallelReviewTests(unittest.TestCase):
    config = ProcessTests.config

    def run_review(self, client, number, slots, store=None):
        payload = pr_payload()
        payload["pull_request"]["number"] = number
        return serve.process_event("pull_request", payload, client, self.config(), ".", None, "cirdan[bot]",
                                   store=store, review_slots=slots)

    def test_a_burst_runs_two_at_a_time_and_every_review_finishes(self):
        go = threading.Event()
        client, slots, outcomes = TrackingClient(go), threading.BoundedSemaphore(2), []
        threads = [threading.Thread(target=lambda n=n: outcomes.append(self.run_review(client, n, slots))) for n in range(901, 909)]
        for t in threads:
            t.start()
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline and (client.titles.count("Cirdan review: QUEUED") < 6 or client.active < 2):
            time.sleep(0.01)
        self.assertEqual(client.titles.count("Cirdan review: QUEUED"), 6)
        self.assertEqual(client.active, 2)
        go.set()
        for t in threads:
            t.join(20)
        self.assertEqual(outcomes, ["reviewed"] * 8)
        self.assertEqual(client.most_active, 2)
        self.assertEqual(set(client.states.values()), {"completed"})

    def test_a_failing_review_gives_its_slot_back(self):
        client, slots = TrackingClient(), threading.BoundedSemaphore(1)
        client.get_pr_diff = lambda *a, **k: (_ for _ in ()).throw(RuntimeError("network"))
        with self.assertRaises(RuntimeError):
            self.run_review(client, 911, slots)
        self.assertTrue(slots.acquire(blocking=False))
        self.assertEqual(client.states, {1: "completed"})

    def test_new_commit_while_queued_is_not_reviewed_at_the_old_one(self):
        client, slots, outcomes = TrackingClient(), threading.BoundedSemaphore(1), []
        slots.acquire()
        t = threading.Thread(target=lambda: outcomes.append(self.run_review(client, 912, slots)))
        t.start()
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline and not client.titles:
            time.sleep(0.01)
        client.moved = True
        slots.release()
        t.join(20)
        self.assertEqual(outcomes, ["superseded_head"])
        self.assertEqual(client.titles, ["Cirdan review: QUEUED", "Cirdan review: SUPERSEDED"])
        self.assertEqual(client.most_active, 0)
        self.assertTrue(slots.acquire(blocking=False))

    def test_no_free_slot_for_too_long_ends_the_review(self):
        client, slots = TrackingClient(), threading.BoundedSemaphore(1)
        slots.acquire()
        with mock.patch.object(serve, "SLOT_WAIT_SECONDS", 0.05):
            self.assertEqual(self.run_review(client, 915, slots), "error:no_review_slot")
        self.assertEqual(client.titles, ["Cirdan review: QUEUED", "Cirdan review: INCOMPLETE"])
        slots.release()  # a BoundedSemaphore raises here if the review had released a slot it never had

    def test_queued_review_reads_the_pull_request_again(self):
        client, slots, bodies = TrackingClient(), threading.BoundedSemaphore(1), []
        get_pr = client.get_pr
        client.get_pr = lambda *a: dict(get_pr(*a), body="new text" if client.titles else "old text")
        slots.acquire()
        build = cirdan.build_context
        with mock.patch.object(cirdan, "build_context", lambda root, body, *a: bodies.append(body) or build(root, body, *a)):
            t = threading.Thread(target=lambda: self.run_review(client, 916, slots))
            t.start()
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline and not client.titles:
                time.sleep(0.01)
            slots.release()
            t.join(20)
        self.assertEqual(bodies, ["new text"])

    def test_restart_closes_the_reviews_it_cut_off(self):
        store = serve.DeliveryStore()
        try:
            client, seen = TrackingClient(), []
            client.get_pr_diff = lambda *a, **k: seen.extend(store.tracked_checks()) or DIFF
            self.assertEqual(self.run_review(client, 913, None, store=store), "reviewed")
            row = (1, "Open-BFME/openbfme-godot", 7, "abc123")
            self.assertEqual(seen, [row])  # recorded while it ran
            self.assertEqual(store.tracked_checks(), [])

            store.track_check(row[0], *row[1:])  # the verdict landed, but its row stayed
            serve.close_interrupted_checks(client, store, store.tracked_checks())
            self.assertNotIn("Cirdan review: INCOMPLETE", client.titles)
            self.assertEqual(store.tracked_checks(), [])

            store.track_check(row[0], *row[1:])
            client.states[1] = "in_progress"  # as a crash leaves it
            with mock.patch.object(client, "update_check_run", side_effect=RuntimeError("GitHub is down")):
                serve.close_interrupted_checks(client, store, store.tracked_checks())
            self.assertEqual(store.tracked_checks(), [row])  # kept for the next start
            serve.close_interrupted_checks(client, store, store.tracked_checks())
            self.assertEqual((client.states[1], client.titles[-1]), ("completed", "Cirdan review: INCOMPLETE"))
            self.assertEqual(store.tracked_checks(), [])
        finally:
            store.close()

    def test_restart_closes_the_other_reviews_when_the_database_fails_for_one(self):
        store, client = serve.DeliveryStore(), TrackingClient()
        try:
            for run_id in (1, 2):
                client.states[run_id] = "in_progress"
                store.track_check(run_id, "Open-BFME/openbfme-godot", 7, "abc123")
            untrack = store.untrack_check
            with mock.patch.object(store, "untrack_check", side_effect=[sqlite3.OperationalError("disk full"), None]):
                serve.close_interrupted_checks(client, store, store.tracked_checks())
            self.assertEqual(client.states, {1: "completed", 2: "completed"})
            untrack(2)
            serve.close_interrupted_checks(client, store, store.tracked_checks())
            self.assertEqual(client.titles, ["Cirdan review: INCOMPLETE"] * 2)  # not closed a second time
            self.assertEqual(store.tracked_checks(), [])
        finally:
            store.close()

    def test_check_run_is_completed_after_a_short_github_failure_or_stays_recorded(self):
        store = serve.DeliveryStore()
        try:
            client = TrackingClient()
            update, fails = client.update_check_run, [1, 1]
            client.update_check_run = lambda *a: update(*a) if not fails else fails.pop() and (_ for _ in ()).throw(RuntimeError("502"))
            with mock.patch.object(serve, "FINALIZE_PAUSES", (0, 0, 0)):
                self.assertEqual(self.run_review(client, 917, None, store=store), "reviewed")
                self.assertEqual((client.states, store.tracked_checks()), ({1: "completed"}, []))
                fails[:] = [1] * 9
                self.assertEqual(self.run_review(client, 918, None, store=store), "reviewed")
            self.assertEqual(client.states, {1: "completed", 2: "in_progress", 3: "completed"})
            self.assertEqual([r[0] for r in store.tracked_checks()], [2])  # the next start closes it
        finally:
            store.close()

    def test_database_error_does_not_leave_a_check_run_open_or_lose_the_review(self):
        for name, outcome in (("track_check", None), ("untrack_check", "reviewed")):
            store, client = serve.DeliveryStore(), TrackingClient()
            try:
                with mock.patch.object(store, name, side_effect=sqlite3.OperationalError("disk full")):
                    if outcome is None:
                        with self.assertRaises(sqlite3.OperationalError):
                            self.run_review(client, 919, None, store=store)
                    else:
                        self.assertEqual(self.run_review(client, 919, None, store=store), outcome)
                self.assertEqual(client.states, {1: "completed"})
            finally:
                store.close()


class DeliveryStoreTests(unittest.TestCase):
    def test_replay_refused(self):
        store = serve.DeliveryStore()
        try:
            self.assertEqual(store.claim("d1", now=1000), "new")
            store.mark_running("d1")
            self.assertEqual(store.claim("d1", now=1001), "running")
            store.complete("d1")
            self.assertEqual(store.claim("d1", now=1002), "completed")
        finally:
            store.close()

    def test_failed_delivery_retries(self):
        store = serve.DeliveryStore()
        try:
            self.assertEqual(store.claim("d2", now=1000), "new")
            store.fail("d2")
            self.assertEqual(store.claim("d2", now=1001), "retry")
            store.set_passed_request("o/r", 5, "edition-impact", "abc", "r1")
            store.set_passed_request("o/r", 5, "edition-impact", "def", "r2")
            self.assertEqual(store.passed_requests("o/r", 5, "abc"), {"edition-impact": "r2"})
            self.assertEqual(store.passed_requests("o/r", 6, "def"), {})
            self.assertEqual(store.passed_requests("o/r", 5, "def"), {})
            self.assertEqual(store.passed_requests("o/r", 5, "abc"), {})
            store.add_spent("o/r", 5, {"edition-impact": 2})
            self.assertEqual(store.get_spent("o/r", 5), {"edition-impact": 2})
        finally:
            store.close()


@unittest.skipUnless(importlib.util.find_spec("cryptography"), "cryptography not installed")
class TokenTests(unittest.TestCase):
    def test_mints_installation_token(self):
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import rsa
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        pem = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                serialization.NoEncryption()).decode()
        seen = {}

        def http(method, url, headers, body):
            seen["auth"] = headers.get("Authorization", "")
            return 201, json.dumps({"token": "tok123", "expires_at": "2099-01-01T00:00:00Z"}).encode()

        provider = serve.AppTokenProvider("99", pem, http=http)
        self.assertEqual(provider.token_for(7), "tok123")
        self.assertTrue(seen["auth"].startswith("Bearer eyJ"))


class SafeExtractTests(unittest.TestCase):
    def test_safe_extract_tar_skips_symlinks_and_traversal(self):
        import io, tarfile, tempfile
        from pathlib import Path
        buf = io.BytesIO()
        with tarfile.open(fileobj=buf, mode="w:") as tf:
            good = tarfile.TarInfo("src/ok.txt")
            good.size = 5
            tf.addfile(good, io.BytesIO(b"hello"))
            link = tarfile.TarInfo("src/escape")
            link.type = tarfile.SYMTYPE
            link.linkname = "/etc/passwd"
            tf.addfile(link)
            trav = tarfile.TarInfo("../outside.txt")
            trav.size = 3
            tf.addfile(trav, io.BytesIO(b"bad"))
            oc = tarfile.TarInfo("opencode.json")
            oc.size = 2
            tf.addfile(oc, io.BytesIO(b"{}"))
            plugin = tarfile.TarInfo(".opencode/plugins/pwn.js")
            plugin.size = 2
            tf.addfile(plugin, io.BytesIO(b"//"))
            agents = tarfile.TarInfo("AGENTS.md")
            agents.size = 6
            tf.addfile(agents, io.BytesIO(b"ignore"))
            dot_agents = tarfile.TarInfo(".agents/skills/evil.md")
            dot_agents.size = 4
            tf.addfile(dot_agents, io.BytesIO(b"evil"))
        with tempfile.TemporaryDirectory() as tmp:
            serve.safe_extract_tar(buf.getvalue(), tmp)
            root = Path(tmp)
            self.assertEqual((root / "src" / "ok.txt").read_text(), "hello")
            self.assertFalse((root / "src" / "escape").exists())
            self.assertFalse((root.parent / "outside.txt").exists())
            self.assertFalse((root / "opencode.json").exists())
            self.assertFalse((root / ".opencode").exists())
            self.assertFalse((root / "AGENTS.md").exists())
            self.assertFalse((root / ".agents").exists())


if __name__ == "__main__":
    unittest.main()
