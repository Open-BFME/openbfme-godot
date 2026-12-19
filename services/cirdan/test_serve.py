"""Tests for the Cirdan server (serve.py). Fakes only; no network."""
import importlib.util
import json
import os
import sys
import unittest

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
        client2.get_pr_diff = lambda *a, **k: "diff --git a/README.md b/README.md\n--- a/README.md\n+++ b/README.md\n@@ -1,1 +1,2 @@\n x\n+y\n"
        client2.list_comments = lambda *a, **k: [{"author": "cirdan[bot]", "id": 99, "body": "<!-- cirdan -->\nold"}]
        trusted = {**untrusted, "comment": {"body": "/cirdan review", "author_association": "COLLABORATOR"},
                   "sender": {"login": "admiraly"}}
        outcome = serve.process_event("issue_comment", trusted, client2, self.config(), ".", None, "cirdan[bot]")
        self.assertEqual(outcome, "reviewed_no_fresh_comments")
        self.assertEqual(len(client2.issue_comments), 1)
        self.assertIn("commit `abc123`", client2.issue_comments[0])

    def test_auto_merge_only_on_complete_pass_for_trusted_non_draft_pr(self):
        class CleanLLM:
            def chat(self, messages, model):
                return '{"findings": []}'

        cfg = self.config()
        cfg["checks"] = [{"id": "correctness", "model": "m1", "trigger": "always", "scope": ["**"], "prompt": "check"}]
        clean_diff = "diff --git a/README.md b/README.md\n--- a/README.md\n+++ b/README.md\n@@ -1,1 +1,2 @@\n x\n+y\n"

        def run_case(assoc="COLLABORATOR", draft=False, llm=CleanLLM(), diff=clean_diff):
            client = FakeClient()
            client.auto_merged = []
            client.get_pr_diff = lambda *a, **k: diff
            client.get_pr = lambda o, r, n, i: {
                "number": n, "node_id": "PR_node123", "draft": draft, "author_association": assoc,
                "head": {"sha": "abc123"}, "body": "", "base": {"repo": {"full_name": f"{o}/{r}"}},
            }
            client.enable_auto_merge = lambda o, r, n, nid, sha, i: client.auto_merged.append((n, nid, sha))
            serve.process_event("pull_request", pr_payload(), client, cfg, ".", llm, "cirdan[bot]", auto_merge=True)
            return client.auto_merged

        self.assertEqual(run_case(), [(42, "PR_node123", "abc123")])
        self.assertEqual(run_case(assoc="NONE"), [])
        self.assertEqual(run_case(draft=True), [])
        self.assertEqual(run_case(llm=None), [])
        self.assertEqual(run_case(diff=DIFF), [])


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
            store.set_last_sha("o/r", 5, "abc")
            self.assertEqual(store.get_last_sha("o/r", 5), "abc")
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
