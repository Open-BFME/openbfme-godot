"""Tests for Cirdan (cirdan.py). Plain unittest; no network, no real LLM.

python3 -m unittest services/cirdan/test_cirdan.py  (pytest runs them too)
"""

import json
import os
import signal
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cirdan  # noqa: E402


def diff_of(path, added, old_path=None):
    lines = [f"diff --git a/{old_path or path} b/{path}"]
    if old_path:
        lines += [f"rename from {old_path}", f"rename to {path}"]
    lines += [f"--- a/{old_path or path}", f"+++ b/{path}", f"@@ -1,1 +1,{len(added) + 1} @@", " ctx"]
    lines += ["+" + ln for ln in added]
    return "\n".join(lines) + "\n"


class FakeLLM:
    def __init__(self, responses):
        self.responses = list(responses)
        self.calls = []

    def chat(self, messages, model):
        self.calls.append((messages, model))
        item = self.responses.pop(0)
        if isinstance(item, Exception):
            raise item
        return item


def base_config(**overrides):
    cfg = {"max_findings": 20, "max_diff_chars": 120000, "ignore_paths": ["engine/thirdparty/**"],
           "rules": [], "checks": []}
    cfg.update(overrides)
    return cfg


class DiffParserTests(unittest.TestCase):
    def test_plus_plus_content_is_not_a_header(self):
        text = ("diff --git a/src/x.cpp b/src/x.cpp\n--- a/src/x.cpp\n+++ b/src/x.cpp\n"
                "@@ -1,2 +1,4 @@\n ctx\n+++ counter;\n+int y;\n end\n")
        files = cirdan.parse_diff(text)
        self.assertEqual(files[0]["path"], "src/x.cpp")
        self.assertEqual(files[0]["added"], {2: "++ counter;", 3: "int y;"})

    def test_quoted_rename_with_spaces(self):
        text = ('diff --git "a/src/my file.cpp" "b/src/my file.cpp"\nsimilarity index 90%\n'
                'rename from src/my file.cpp\nrename to src/my file.cpp\n'
                '--- "a/src/my file.cpp"\n+++ "b/src/my file.cpp"\n@@ -1 +1 @@\n-old\n+new\n')
        files = cirdan.parse_diff(text)
        self.assertEqual(files[0]["path"], "src/my file.cpp")
        self.assertEqual(files[0]["added"], {1: "new"})

    def test_malformed_hunk_rejected(self):
        with self.assertRaises(cirdan.DiffParseError):
            cirdan.parse_diff("diff --git a/x b/x\n--- a/x\n+++ b/x\n@@ -1 +1 @@\n-a\n+b\n+extra\n")

    def test_no_newline_marker_after_completed_hunk(self):
        text = ("diff --git a/x b/x\n--- a/x\n+++ b/x\n@@ -1 +1 @@\n-a\n+b\n"
                "\\ No newline at end of file\ndiff --git a/y b/y\n--- a/y\n+++ b/y\n@@ -1 +1 @@\n-c\n+d\n")
        files = cirdan.parse_diff(text)
        self.assertEqual(files[0]["added"], {1: "b"})
        self.assertEqual(files[1]["added"], {1: "d"})

    def test_pure_rename_without_hunk(self):
        text = ("diff --git a/a.cpp b/b.cpp\nsimilarity index 100%\nrename from a.cpp\nrename to b.cpp\n")
        files = cirdan.parse_diff(text)
        self.assertEqual(files[0]["path"], "b.cpp")
        self.assertEqual(files[0]["added"], {})

    def test_incomplete_hunk_at_eof_rejected(self):
        with self.assertRaises(cirdan.DiffParseError):
            cirdan.parse_diff("diff --git a/x b/x\n--- a/x\n+++ b/x\n@@ -1,1 +1,2 @@\n-a\n+b\n")

    def test_incomplete_hunk_at_next_file_rejected(self):
        text = ("diff --git a/x b/x\n--- a/x\n+++ b/x\n@@ -1,1 +1,2 @@\n-a\n+b\n"
                "diff --git a/y b/y\n--- a/y\n+++ b/y\n@@ -1 +1 @@\n-c\n+d\n")
        with self.assertRaises(cirdan.DiffParseError):
            cirdan.parse_diff(text)

    def test_new_and_deleted_flags(self):
        text = ("diff --git a/new.cpp b/new.cpp\nnew file mode 100644\n--- /dev/null\n+++ b/new.cpp\n@@ -0,0 +1 @@\n+hi\n"
                "diff --git a/old.cpp b/old.cpp\ndeleted file mode 100644\n--- a/old.cpp\n+++ /dev/null\n@@ -1 +0,0 @@\n-bye\n")
        files = cirdan.parse_diff(text)
        self.assertTrue(files[0]["new_file"])
        self.assertTrue(files[1]["deleted"])

    def test_glob_components(self):
        self.assertTrue(cirdan.glob_match("engine/tests/data/b.hashes", "engine/tests/data/**/*.hashes"))
        self.assertTrue(cirdan.glob_match("engine/tests/data/a/b.hashes", "engine/tests/data/**/*.hashes"))
        self.assertFalse(cirdan.glob_match("engine/src/Foobar.cpp", "engine/src/Foo"))
        self.assertFalse(cirdan.glob_match("foo/bar.cpp", "engine/src/**"))


class PolicyTests(unittest.TestCase):
    def test_prompt_traversal_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / ".cirdan" / "checks").mkdir(parents=True)
            (root / "secret.md").write_text("secret", encoding="utf-8")
            with self.assertRaises(cirdan.OperationalError):
                cirdan.load_check_prompt(root, {"prompt_file": "../secret.md"})

    def test_prompt_symlink_escape_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / ".cirdan" / "checks").mkdir(parents=True)
            (root / "outside.md").write_text("outside", encoding="utf-8")
            (root / ".cirdan" / "checks" / "link.md").symlink_to(root / "outside.md")
            with self.assertRaises(cirdan.OperationalError):
                cirdan.load_check_prompt(root, {"prompt_file": "checks/link.md"})

    def test_bad_config_rejected(self):
        with self.assertRaises(cirdan.OperationalError):
            cirdan.validate_config({"rules": [{"id": "x"}, {"id": "x"}]})
        with self.assertRaises(cirdan.OperationalError):
            cirdan.validate_config({"max_findings": -1})


class DeterministicTests(unittest.TestCase):
    def review(self, text, context=None, config=None):
        return cirdan.review_diff(text, ".", config=config or base_config(), context=context or {})

    def test_golden_pin_missing_and_uppercase(self):
        result = self.review(diff_of("engine/tests/data/x.HASHES", ["deadbeef"]))
        self.assertEqual([f["rule"] for f in result["findings"]], ["golden-pins"])

    def test_golden_pin_in_string_does_not_count(self):
        diff = diff_of("engine/tests/data/x.hashes", ["abc"]) + diff_of("engine/tests/test_x.cpp", ['const char *s = "// pin: because";'])
        result = self.review(diff, {"head_files": {"engine/tests/test_x.cpp": 'int ctx;\nconst char *s = "// pin: because";\n'}})
        self.assertEqual([f["rule"] for f in result["findings"]], ["golden-pins"])

    def test_golden_pin_real_comment_counts(self):
        diff = diff_of("engine/tests/data/x.hashes", ["abc"]) + diff_of("engine/tests/test_x.cpp", ["// pin: damage change moves hashes"])
        result = self.review(diff, {"head_files": {"engine/tests/test_x.cpp": "int ctx;\n// pin: damage change moves hashes\n"}})
        self.assertNotIn("golden-pins", [f["rule"] for f in result["findings"]])

    def test_determinism_simmath_and_network_clock(self):
        sim = self.review(diff_of("engine/src/GameLogic/Foo.cpp", ["float y = SimMath::sqrt(x);"]))
        self.assertNotIn("determinism", [f["rule"] for f in sim["findings"]])
        raw = self.review(diff_of("engine/src/GameLogic/Foo.cpp", ["float y = sqrt(x);"]))
        self.assertIn("determinism", [f["rule"] for f in raw["findings"]])
        net = self.review(diff_of("engine/src/GameNetwork/Foo.cpp", ["auto now = std::chrono::steady_clock::now();"]))
        self.assertNotIn("determinism", [f["rule"] for f in net["findings"]])
        sim_clock = self.review(diff_of("engine/src/GameLogic/Foo.cpp", ["auto now = std::chrono::steady_clock::now();"]))
        det_clock = [f for f in sim_clock["findings"] if f["rule"] == "determinism"]
        self.assertEqual(len(det_clock), 1)
        self.assertNotIn("`None`", det_clock[0]["message"])
        self.assertIn("steady_clock", det_clock[0]["message"])

    def test_determinism_member_calls_are_not_raw_functions(self):
        for line in ["const int first = obj->logic().random().getValue(1, n, kFile, 0x74);",
                     "float y = box.floor(x);", "int t = timer->time();", "auto v = engine.sqrt(x);"]:
            result = self.review(diff_of("engine/src/GameLogic/Foo.cpp", [line]))
            self.assertNotIn("determinism", [f["rule"] for f in result["findings"]], line)
        for line in ["int r = rand();", "int r = std::rand();", "float y = std::sqrt(x);", "long t = time(nullptr);", "int r = random();"]:
            result = self.review(diff_of("engine/src/GameLogic/Foo.cpp", [line]))
            self.assertIn("determinism", [f["rule"] for f in result["findings"]], line)

    def test_editions_finished_cpp_no_finding(self):
        result = self.review(diff_of("engine/src/GameLogic/Finished.cpp", ["int x = 1;"]))
        self.assertNotIn("editions", [f["rule"] for f in result["findings"]])

    def test_game_files_bse(self):
        result = self.review(diff_of("engine/data/x.bse", ["bytes"]))
        self.assertIn("game-files", [f["rule"] for f in result["findings"]])

    def test_game_files_binary_addition_is_caught_file_level(self):
        binary_diff = (
            "diff --git a/engine/data/leak.big b/engine/data/leak.big\n"
            "new file mode 100644\n"
            "Binary files /dev/null and b/engine/data/leak.big differ\n"
        )
        result = self.review(binary_diff)
        gf = [f for f in result["findings"] if f["rule"] == "game-files"]
        self.assertEqual(len(gf), 1)
        self.assertTrue(gf[0]["file_level"])
        self.assertIsNone(gf[0]["line"])
        self.assertIn("engine/data/leak.big", result["summary"])
        payload = cirdan.build_review_payload(result)
        self.assertEqual(payload["comments"], [])  # file-level stays summary-only, never 422 inline

    def test_comment_only_change_no_source_or_proof(self):
        result = self.review(diff_of("engine/src/GameLogic/Foo.cpp", ["// just a comment"]))
        rules = [f["rule"] for f in result["findings"]]
        self.assertNotIn("sources", rules)
        self.assertNotIn("proof", rules)

    def test_sources_original_edit_without_citation_fails(self):
        diff = diff_of("engine/src/GameLogic/Foo.cpp", ["int damage = 42;"]) + diff_of("engine/tests/test_foo.cpp", ["CHECK(1 == 1);"])
        result = self.review(diff)
        sources = [f for f in result["findings"] if f["rule"] == "sources"]
        self.assertEqual(len(sources), 1)
        self.assertEqual(sources[0]["path"], "engine/src/GameLogic/Foo.cpp")

    def test_sources_enhanced_gated_edit_with_divergence_note_passes(self):
        test_diff = diff_of("engine/tests/test_foo.cpp", ["CHECK(1 == 1);"])
        # Code comment divergence marker + uber() guard
        diff_comment = diff_of("engine/src/GameLogic/Foo.cpp", [
            "// enhanced-only: batch partition queries on worker pool",
            "if (logic.uber()) { runBatch(); }",
        ]) + test_diff
        res_comment = self.review(diff_comment)
        self.assertNotIn("sources", [f["rule"] for f in res_comment["findings"]])

        # PR body divergence marker + SimulationProfile::Uber guard
        diff_pr = diff_of("engine/src/GameLogic/Foo.cpp", [
            "if (m_simulationProfile == SimulationProfile::Uber) { runBatch(); }",
        ]) + test_diff
        res_pr = self.review(diff_pr, {"pr_body": "Enhanced-only: parallel path smoothing"})
        self.assertNotIn("sources", [f["rule"] for f in res_pr["findings"]])

        # Negated SimulationProfile::Faithful guard + Enhanced divergence marker
        diff_neg = diff_of("engine/src/GameLogic/Foo.cpp", [
            "if (m_simulationProfile != SimulationProfile::Faithful) { runBatch(); }",
        ]) + test_diff
        res_neg = self.review(diff_neg, {"commit_messages": ["Enhanced divergence: faster flocking"]})
        self.assertNotIn("sources", [f["rule"] for f in res_neg["findings"]])

    def test_sources_ungated_or_spoofed_enhanced_edit_fails(self):
        test_diff = diff_of("engine/tests/test_foo.cpp", ["CHECK(1 == 1);"])
        cases = [
            # Un-gated edit claiming Enhanced in comment
            (diff_of("engine/src/GameLogic/Foo.cpp", ["// enhanced-only: smarter targeting", "int x = 1;"]), {}),
            # Un-gated edit claiming Enhanced in PR body
            (diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), {"pr_body": "Enhanced-only: smarter targeting"}),
            # Guard only inside comment or string literal (not real code)
            (diff_of("engine/src/GameLogic/Foo.cpp", ["// enhanced-only: fake guard", "// if (logic.uber())", 'const char *s = "SimulationProfile::Uber";']), {}),
            # Non-negated Faithful assignment is not an Enhanced guard
            (diff_of("engine/src/GameLogic/Foo.cpp", ["// enhanced-only: not guarded", "SimulationProfile p = SimulationProfile::Faithful;"]), {}),
            # Divergence marker inside string literal (not a comment)
            (diff_of("engine/src/GameLogic/Foo.cpp", ['const char *s = "enhanced-only: in string";', "if (logic.uber()) { runBatch(); }"]), {}),
            # Empty divergence reason
            (diff_of("engine/src/GameLogic/Foo.cpp", ["// enhanced-only:", "if (logic.uber()) { runBatch(); }"]), {}),
            # Profile guard without any divergence note or retail citation
            (diff_of("engine/src/GameLogic/Foo.cpp", ["if (logic.uber()) { runBatch(); }"]), {}),
        ]
        for code_diff, ctx in cases:
            result = self.review(code_diff + test_diff, ctx)
            sources = [f for f in result["findings"] if f["rule"] == "sources"]
            self.assertEqual(len(sources), 1, (code_diff, ctx))

        # head_files block comment spoofing guard must still fail
        spoof_src = "int ctx;\n/*\nif (logic.uber()) { runBatch(); }\n*/\nint x = 1;\n"
        spoof_diff = (
            "diff --git a/engine/src/GameLogic/Foo.cpp b/engine/src/GameLogic/Foo.cpp\n"
            "--- a/engine/src/GameLogic/Foo.cpp\n+++ b/engine/src/GameLogic/Foo.cpp\n"
            "@@ -1,2 +1,5 @@\n int ctx;\n+/*\n+if (logic.uber()) { runBatch(); }\n+*/\n int x = 1;\n"
        )
        res_block = self.review(spoof_diff + test_diff, {
            "pr_body": "Enhanced-only: block comment spoof",
            "head_files": {"engine/src/GameLogic/Foo.cpp": spoof_src},
        })
        self.assertEqual(len([f for f in res_block["findings"] if f["rule"] == "sources"]), 1)

    def test_config_rule_disable_and_severity(self):
        cfg = base_config(rules=[{"id": "determinism", "enabled": False}])
        result = self.review(diff_of("engine/src/GameLogic/Foo.cpp", ["float y = sqrt(x);"]), config=cfg)
        self.assertNotIn("determinism", [f["rule"] for f in result["findings"]])
        cfg = base_config(rules=[{"id": "determinism", "severity": "low"}])
        result = self.review(diff_of("engine/src/GameLogic/Foo.cpp", ["float y = sqrt(x);"]), config=cfg)
        det = [f for f in result["findings"] if f["rule"] == "determinism"]
        self.assertEqual(det[0]["severity"], "low")


class LlmTests(unittest.TestCase):
    def config_with_check(self):
        return base_config(checks=[{"id": "correctness", "model": "m1", "trigger": "always",
                                     "prompt": "Be adversarial.", "allowed_rules": ["correctness", "determinism"]}])

    def test_all_clear_is_completed_clean(self):
        fake = FakeLLM(["All clear"])
        result = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                     config=self.config_with_check(), llm_client=fake)
        self.assertEqual(result["status"], "complete")
        self.assertNotIn("correctness", [f["rule"] for f in result["findings"]])
        self.assertEqual(result["coverage"][0]["state"], "completed")

    def test_llm_failure_is_incomplete_not_pass(self):
        fake = FakeLLM([RuntimeError("boom")])
        result = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                     config=self.config_with_check(), llm_client=fake)
        self.assertEqual(result["status"], "incomplete")
        self.assertIn("INCOMPLETE", result["summary"])

    def test_malformed_llm_output_fails_check(self):
        for bad in (None, '{"findings": 1}', '{"findings": [{"rule": "correctness", "severity": "high", '
                    '"path": "engine/src/GameLogic/Foo.cpp", "line": 999, "message": "x"}]}',
                    '{"findings": [{"rule": "correctness", "severity": "high", '
                    '"path": "engine/src/GameLogic/Foo.cpp", "line": true, "message": "x"}]}'):
            fake = FakeLLM([bad])
            result = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                         config=self.config_with_check(), llm_client=fake)
            self.assertEqual(result["coverage"][0]["state"], "failed", bad)

    def test_ignored_paths_never_reach_llm(self):
        fake = FakeLLM(['{"findings": []}'])
        text = diff_of("engine/thirdparty/secret.cpp", ["TOPSECRETCODE"]) + diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"])
        cirdan.review_diff(text, ".", config=self.config_with_check(), llm_client=fake)
        prompt = fake.calls[0][0][1]["content"]
        self.assertNotIn("TOPSECRETCODE", prompt)
        self.assertNotIn("thirdparty", prompt)

    def test_require_llm_without_client_is_incomplete(self):
        result = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                     config=self.config_with_check(), llm_client=None, require_llm=True)
        self.assertEqual(result["status"], "incomplete")

    def test_truncation_marked_incomplete(self):
        cfg = self.config_with_check()
        cfg["max_diff_chars"] = 300
        fake = FakeLLM(['{"findings": []}'])
        text = diff_of("a.cpp", ["int a;"]) + diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"])
        result = cirdan.review_diff(text, ".", config=cfg, llm_client=fake)
        states = {c["state"] for c in result["coverage"]}
        self.assertTrue(states & {"completed_truncated", "failed"})

    def test_a_large_pull_request_fits_the_configured_limit(self):
        # PR 785 (224,000 characters) could not pass with 120,000: a review that leaves files out is never complete
        cfg = self.config_with_check()
        cfg["max_diff_chars"] = cirdan.load_config(Path(__file__).resolve().parents[2])["max_diff_chars"]
        fake = FakeLLM(['{"findings": []}'])
        text = "".join(diff_of(f"engine/src/GameLogic/Foo{i}.cpp", [f"int x{k:04d} = {k:04d};" for k in range(2500)]) for i in range(5))
        self.assertGreater(len(text), 224_000)
        result = cirdan.review_diff(text, ".", config=cfg, llm_client=fake)
        self.assertEqual([c["state"] for c in result["coverage"]], ["completed"])

    def test_opencode_client_readonly_and_ndjson_parsing(self):
        calls = []

        def runner(cmd, *, cwd, env, timeout, input_text):
            calls.append((cmd, cwd, env, timeout, input_text))
            ndjson = "\n".join([
                json.dumps({"type": "step_start", "part": {"type": "step-start"}}),
                json.dumps({"type": "text", "part": {"type": "text", "text": '{"find'}}),
                json.dumps({"type": "text", "part": {"type": "text", "text": 'ings": []}'}}),
                json.dumps({"type": "step_finish", "part": {"type": "step-finish", "reason": "stop"}}),
            ])
            return 0, ndjson

        client = cirdan.OpenCodeClient(binary="opencode", api_key="k-test", runner=runner)
        cfg = cirdan.load_config(Path(__file__).resolve().parents[2])
        for chk in cfg["checks"]:
            chk["model"] = "opencode-go/muse-ember-1.1"
        ctx = {"review_cwd": "/tmp/fake-snap"}
        result = cirdan.review_diff(diff_of("services/online/lobby/src/lobby.mjs", ["const x = 1;"]),
                                     Path(__file__).resolve().parents[2], config=cfg, context=ctx, llm_client=client)
        self.assertEqual(result["status"], "complete")
        self.assertEqual(len(calls), 1)
        cmd, cwd, env, _, input_text = calls[0]
        self.assertEqual(cwd, "/tmp/fake-snap")
        self.assertEqual(cmd, ["opencode", "run", "--standalone", "--archived", "--format", "json", "--model", "opencode-go/muse-ember-1.1"])
        self.assertIn("services/online/lobby/src/lobby.mjs", input_text)
        self.assertEqual(env["OPENCODE_API_KEY"], "k-test")
        self.assertEqual(env["OPENCODE_DISABLE_PROJECT_CONFIG"], "true")
        self.assertEqual(env["OPENCODE_DISABLE_CLAUDE_CODE"], "true")
        perms = json.loads(env["OPENCODE_CONFIG_CONTENT"])["permission"]
        self.assertEqual(perms["*"], "deny")
        self.assertEqual(perms["read"], "allow")

    def test_opencode_error_event_marks_incomplete(self):
        def runner(cmd, *, cwd, env, timeout, input_text):
            return 0, json.dumps({"type": "error", "error": {"message": "boom"}})

        client = cirdan.OpenCodeClient(api_key="k-test", runner=runner)
        result = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                     config=self.config_with_check(), llm_client=client)
        self.assertEqual(result["status"], "incomplete")

    def test_check_allowed_rules_is_strict_and_missing_prompt_is_incomplete(self):
        cfg = base_config(
            rules=[{"id": "editions", "severity": "high", "scope": ["**"]}],
            checks=[{"id": "golden-pins", "model": "m1", "trigger": "always",
                     "scope": ["**"], "allowed_rules": ["golden-pins"], "prompt": "check pins"}],
        )
        fake = FakeLLM([json.dumps({"findings": [{"rule": "editions", "severity": "high",
                                                  "path": "a.cpp", "line": 2, "message": "wrong rule"}]})])
        result = cirdan.review_diff(diff_of("a.cpp", ["int x = 1;"]), ".", config=cfg, llm_client=fake)
        self.assertEqual(result["status"], "incomplete")
        self.assertEqual(result["findings"], [])

        cfg_missing = base_config(checks=[{"id": "broken", "model": "m1", "trigger": "always",
                                           "scope": ["**"], "prompt_file": "checks/does-not-exist.md"}])
        res2 = cirdan.review_diff(diff_of("a.cpp", ["int x = 1;"]), ".", config=cfg_missing,
                                  llm_client=FakeLLM(['{"findings": []}']))
        self.assertEqual(res2["status"], "incomplete")
        self.assertEqual(res2["coverage"][0]["reason"], "prompt_unavailable")

    def test_summary_includes_head_sha_and_checks(self):
        result = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                     config=self.config_with_check(), context={"head_sha": "abcdef1234567890"},
                                     llm_client=FakeLLM(['{"findings": []}']))
        self.assertIn("`abcdef1234`", result["summary"])
        self.assertIn("`correctness` ✅", result["summary"])
        self.assertIn("| **Verdict** |", result["summary"])
        self.assertIn("| Severity | Rule | Location | Finding |", result["summary"])

    def test_opencode_bounded_stdout_kills_overflowing_process(self):
        client = cirdan.OpenCodeClient(binary=sys.executable, api_key="", timeout=10, max_response_chars=128)
        with self.assertRaisesRegex(cirdan.OperationalError, "size limit"):
            client._run_bounded([sys.executable, "-c", "print('A' * 100000)"], cwd=".", env=os.environ.copy(), input_text="")

    def run_agent_with_helper(self, agent_seconds, timeout, helper="import time; time.sleep(60)", **popen):
        """The agent starts a helper that inherits its output, prints the helper's pid and goes on for agent_seconds."""
        agent = ("import subprocess, sys, time\n"
                 f"p = subprocess.Popen([sys.executable, '-c', {helper!r}], **{popen!r})\n"
                 f"print(p.pid, flush=True)\ntime.sleep({agent_seconds})\nprint('answer')\n")
        client = cirdan.OpenCodeClient(binary=sys.executable, api_key="", timeout=timeout)
        return client._run_bounded([sys.executable, "-c", agent], cwd=".", env=os.environ.copy(), input_text="")

    def ends(self, pid):
        for _ in range(200):
            try:
                if Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] == "Z":
                    return True
            except OSError:
                return True
            time.sleep(0.01)
        return False

    @unittest.skipUnless(sys.platform.startswith("linux"), "looks at processes through /proc")
    def test_opencode_helpers_are_killed_with_the_run(self):
        rc, out = self.run_agent_with_helper(0, 30, start_new_session=True)
        self.assertEqual((rc, out.split()[1]), (0, "answer"))
        self.assertTrue(self.ends(int(out.split()[0])))
        with mock.patch.object(cirdan, "_kill_leftover_helpers"):  # as on macOS: the process group must do
            rc, out = self.run_agent_with_helper(0, 30)
        self.assertEqual(rc, 0)
        self.assertTrue(self.ends(int(out.split()[0])))
        started = time.monotonic()
        with self.assertRaisesRegex(cirdan.OperationalError, "TimeoutExpired"):
            self.run_agent_with_helper(60, 1, start_new_session=True)
        self.assertLess(time.monotonic() - started, 20)

    @unittest.skipUnless(sys.platform.startswith("linux"), "looks at processes through /proc")
    def test_opencode_helper_that_cannot_be_found_does_not_block_the_review(self):
        # Its own session and an empty environment: nothing finds it, and it keeps writing to the output.
        helper = "import time\nwhile True: print('noise', flush=True); time.sleep(0.01)"
        threads, started = threading.active_count(), time.monotonic()
        rc, out = self.run_agent_with_helper(0.5, 30, helper=helper, start_new_session=True, env={})
        pid = int(out.split()[0])
        try:
            self.assertLess(time.monotonic() - started, 20)
            self.assertEqual(rc, 0)
            self.assertIn("answer", out.split())
            self.assertFalse(self.ends(pid))
            self.assertEqual(threading.active_count(), threads)
        finally:
            os.kill(pid, signal.SIGKILL)

    def test_opencode_output_is_complete_and_exit_code_kept(self):
        client = cirdan.OpenCodeClient(binary=sys.executable, api_key="", timeout=30)
        code = "import sys; sys.stdout.write(sys.stdin.read() * 3); sys.exit(4)"
        rc, out = client._run_bounded([sys.executable, "-c", code], cwd=".", env=os.environ.copy(), input_text="x" * 300_000)
        self.assertEqual((rc, len(out)), (4, 900_000))

    def test_llm_json_extraction_tolerates_prose_with_braces_and_classifies_errors(self):
        prose = 'Checked {foo} and `bar`.\n```json\n{"findings": []}\n```\n'
        result = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                     config=self.config_with_check(), llm_client=FakeLLM([prose]))
        self.assertEqual(result["status"], "complete")
        bad_line = json.dumps({"findings": [{"rule": "correctness", "severity": "high",
                                             "path": "engine/src/GameLogic/Foo.cpp", "line": 999, "message": "x"}]})
        res2 = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                   config=self.config_with_check(), llm_client=FakeLLM([bad_line]))
        self.assertEqual(res2["coverage"][0]["reason"], "llm_invalid_line")
        res3 = cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                                   config=self.config_with_check(),
                                   llm_client=FakeLLM([cirdan.OperationalError("opencode_exec_failed:TimeoutExpired")]))
        self.assertEqual(res3["coverage"][0]["reason"], "llm_timeout")

    def test_llm_prompt_lists_exact_allowed_rules(self):
        fake = FakeLLM(['{"findings": []}'])
        cirdan.review_diff(diff_of("engine/src/GameLogic/Foo.cpp", ["int x = 1;"]), ".",
                           config=self.config_with_check(), llm_client=fake)
        prompt = fake.calls[0][0][1]["content"]
        self.assertIn('Allowed "rule" values for this check', prompt)
        self.assertIn("correctness, determinism", prompt)


class PublicationTests(unittest.TestCase):
    def test_signature_format_and_non_ascii(self):
        import hashlib, hmac
        body = b"{}"
        sig = "sha256=" + hmac.new(b"s3cret", body, hashlib.sha256).hexdigest()
        self.assertTrue(cirdan.verify_signature("s3cret", body, sig))
        self.assertFalse(cirdan.verify_signature("s3cret", body, "sha256=éé"))
        self.assertFalse(cirdan.verify_signature("", body, sig))

    def test_payload_never_approves_and_marks_right(self):
        result = {"findings": [cirdan._finding("determinism", "high", "a.cpp", 2, "bad @user")],
                  "coverage": [], "status": "complete", "suppressed": 0}
        result["summary"] = cirdan.render_summary(result)
        payload = cirdan.build_review_payload(result, commit_id="abc123")
        self.assertEqual(payload["event"], "COMMENT")
        self.assertEqual(payload["commit_id"], "abc123")
        self.assertEqual(payload["comments"][0]["side"], "RIGHT")
        self.assertIn("@\u200buser", payload["comments"][0]["body"])

    def test_dedupe_requires_bot_author(self):
        finding = cirdan._finding("determinism", "high", "a.cpp", 2, "bad")
        body = cirdan.fingerprint_comment(finding)
        self.assertEqual(len(cirdan.without_posted([finding], [{"author": "mallory", "body": body}])), 1)
        self.assertEqual(len(cirdan.without_posted([finding], [{"author": "cirdan[bot]", "body": body}])), 0)

    def test_check_run_neutral_and_capped(self):
        findings = [cirdan._finding("determinism", "high", "a.cpp", i + 1, "m") for i in range(60)]
        result = {"findings": findings, "coverage": [], "status": "complete", "suppressed": 0}
        result["summary"] = cirdan.render_summary(result)
        payload = cirdan.build_check_run_payload(result, "deadbeef")
        self.assertEqual(payload["conclusion"], "neutral")
        self.assertTrue(payload["output"]["title"].startswith("Cirdan review: FAIL"))
        self.assertEqual(len(payload["output"]["annotations"]), 50)

    def test_check_run_does_not_mask_fail_behind_incomplete(self):
        findings = [cirdan._finding("determinism", "high", "a.cpp", 2, "raw sqrt")]
        result = {"findings": findings, "coverage": [{"check": "correctness", "state": "failed", "reason": "boom"}],
                  "status": "incomplete", "suppressed": 0}
        result["summary"] = cirdan.render_summary(result)
        payload = cirdan.build_check_run_payload(result, "deadbeef")
        self.assertTrue(payload["output"]["title"].startswith("Cirdan review: FAIL"))
        self.assertIn("partial coverage", payload["output"]["title"])
        self.assertIn("FAIL (1 finding · partial coverage)", result["summary"])

    def test_inline_comment_has_severity_badge_and_marker(self):
        finding = cirdan._finding("correctness", "high", "a.cpp", 5, "null deref")
        body = cirdan.fingerprint_comment(finding)
        self.assertIn("🔴 High · `correctness`", body)
        self.assertIn("null deref", body)
        self.assertIn(f"<!-- cirdan:{cirdan.fingerprint(finding)} -->", body)

    def test_markdown_escaping_and_plain_annotations(self):
        msg = "see ![px](https://evil) [click](https://evil) \\| col\n# heading\n// pin: <reason>"
        finding = cirdan._finding("correctness", "high", "a\\|b.cpp", 2, msg)
        result = {"findings": [finding], "coverage": [], "status": "complete", "suppressed": 0}
        result["summary"] = cirdan.render_summary(result)
        self.assertNotIn("![px](", result["summary"])
        self.assertNotIn("[click](", result["summary"])
        self.assertIn("\\\\\\|", result["summary"])
        inline = cirdan.fingerprint_comment(finding)
        self.assertIn("\\# heading", inline)
        payload = cirdan.build_check_run_payload(result, "deadbeef")
        # Check Run annotations are plain text: keep `<reason>` readable without `&lt;`
        self.assertIn("// pin: <reason>", payload["output"]["annotations"][0]["message"])
        self.assertNotIn("&lt;", payload["output"]["annotations"][0]["message"])


if __name__ == "__main__":
    unittest.main()
