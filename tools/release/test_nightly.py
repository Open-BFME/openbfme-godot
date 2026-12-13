"""Lane NIGHTLY-1: the nightly versions (autorelease.py) and the nightly notes (nightly_notes.py)."""
from __future__ import annotations

import datetime as dt
import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import autorelease as ar  # noqa: E402
import nightly_notes as nn  # noqa: E402

SHA = "a" * 40
SHB = "b" * 40
SHC = "c" * 40


def test_nightly_version_is_the_next_plain_release_with_the_half_day():
    # NIGHTLY-2: <YYMMDD><1 morning | 2 evening>00 from the run's UTC clock YYYYMMDDHH
    tags = ["refs/tags/v0.4.11", "refs/tags/v0.4.9", "refs/tags/v0.4.0-alpha.5", "refs/tags/v0.4.12-nightly.20261022"]
    assert ar.nightly_version(tags, "2026102307") == "v0.4.12-nightly.261023100"
    tags.append("refs/tags/v0.4.12-nightly.261023100")
    assert ar.nightly_version(tags, "2026102319") == "v0.4.12-nightly.261023200"
    tags.append("refs/tags/v0.4.12-nightly.261023200")
    assert ar.nightly_version(tags, "2026102400") == "v0.4.12-nightly.261024100"
    # the same half day again is refused (one per half day), an earlier one too
    for c in ("2026102312", "2026102323", "2026102311", "2026102207"):
        with pytest.raises(SystemExit, match="one nightly per half day"):
            ar.nightly_version(tags, c)
    # the stable release v0.4.12 is above its nightlies; the next nightly is of v0.4.13
    tags.append("refs/tags/v0.4.12")
    assert ar.nightly_version(tags, "2026102407") == "v0.4.13-nightly.261024100"
    assert ar.next_version(tags) == "v0.4.13"
    for bad in ("20261023", "2026102324", "2026132307", "2026103207", "2025102307", "2026-10-23T07", "202610230", "20261023077"):
        with pytest.raises(SystemExit):
            ar.nightly_version(tags, bad)


def test_nightly_numbers_sort_in_run_order():
    # every NIGHTLY-2 number is above every NIGHTLY-1 date (the shipped v0.4.12-nightly.20261022 first), and in run order
    runs = ["v0.4.12-nightly.20261022", "v0.4.12-nightly.20261023", "v0.4.12-nightly.20991231"]
    day = dt.date(2026, 10, 23)
    while day.year < 2100:
        for hour in (7, 19):
            runs.append(f"v0.4.12-nightly.{ar.nightly_number(day.strftime('%Y%m%d') + f'{hour:02d}')}")
        day += dt.timedelta(days=3)
    assert all(ar.TAG.fullmatch(t) for t in runs)
    assert sorted(runs, key=ar.version_key) == runs and len(set(runs)) == len(runs)
    assert ar.version_key("v0.4.11") < ar.version_key(runs[0]) and ar.version_key(runs[-1]) < ar.version_key("v0.4.12")


def shipped_nightly_text(core: str, n: int) -> str:
    """semver.gd nightly_text() as NIGHTLY-1 shipped it (v0.4.12-nightly.20261022 and every launcher before NIGHTLY-2)"""
    y, mo, d = n // 10000, (n // 100) % 100, n % 100
    if n >= 10000000 and 1 <= mo <= 12 and 1 <= d <= 31:
        return f"Nightly {core} ({y:04d}-{mo:02d}-{d:02d})"
    return f"Nightly {core} build {n}"


def test_a_shipped_launcher_never_shows_a_wrong_date():
    # every half day to 2099: an installed NIGHTLY-1 launcher shows "Nightly 0.4.13 build <n>", the new names show the date and the half
    day = dt.date(2026, 1, 1)
    while day.year < 2100:
        for hour, half in ((0, "morning"), (11, "morning"), (12, "evening"), (23, "evening")):
            n = ar.nightly_number(day.strftime("%Y%m%d") + f"{hour:02d}")
            assert shipped_nightly_text("0.4.13", int(n)) == f"Nightly 0.4.13 build {n}"
            assert ar.display_name(f"v0.4.13-nightly.{n}") == f"Nightly 0.4.13 ({day.isoformat()}, {half})"
        day += dt.timedelta(days=1)
    assert shipped_nightly_text("0.4.12", 20261022) == "Nightly 0.4.12 (2026-10-22)"


def test_nightly_names_lines_and_intents():
    v = "v0.4.12-nightly.20261022"
    assert ar.display_name(v) == "Nightly 0.4.12 (2026-10-22)"
    assert ar.release_title(v) == "OpenBFME Nightly 0.4.12 (2026-10-22)"
    assert ar.channel_of(v) == "preview"
    assert ar.line_of(v) == "nightly" and ar.line_of("v0.4.12-nightly.20261399") == ""
    assert ar.version_key("v0.4.11") < ar.version_key(v) < ar.version_key("v0.4.12")
    assert ar.intent_version_ok(v, "", ["refs/tags/v0.4.11", f"refs/tags/{v}"])
    # a stable release (or a later nightly) tagged meanwhile ends a resumed nightly
    assert not ar.intent_version_ok(v, "", ["refs/tags/v0.4.12"])
    assert not ar.intent_version_ok(v, "", ["refs/tags/v0.4.12-nightly.20261023"])
    assert not ar.intent_version_ok(v, "", ["refs/tags/v0.4.12-nightly.261023100"])
    with pytest.raises(SystemExit):
        ar.nightly_date("v0.4.12")
    # NIGHTLY-2's numbers
    e = "v0.4.12-nightly.261023200"
    assert ar.display_name(e) == "Nightly 0.4.12 (2026-10-23, evening)"
    assert ar.release_title("v0.4.12-nightly.261023100") == "OpenBFME Nightly 0.4.12 (2026-10-23, morning)"
    assert ar.nightly_date(e) == "2026-10-23" and ar.channel_of(e) == "preview" and ar.line_of(e) == "nightly"
    assert ar.intent_version_ok(e, "", ["refs/tags/v0.4.12-nightly.261023100", f"refs/tags/{e}"])
    assert not ar.intent_version_ok("v0.4.12-nightly.261023100", "", ["refs/tags/v0.4.12-nightly.261023200"])
    for bad in ("261023300", "261023000", "261023210", "261023101", "261323100", "261000100", "251023100", "202610231", "2610231"):
        assert ar.line_of(f"v0.4.12-nightly.{bad}") == "", bad
        with pytest.raises(SystemExit):
            ar.display_name(f"v0.4.12-nightly.{bad}")


def test_tester_readme_titles():
    import readme_testers as rt
    assert rt.title_of("v0.4.12-nightly.20261022", "Linux") == "OpenBFME Nightly 0.4.12 (2026-10-22) for Linux"
    assert rt.title_of("v0.4.13-nightly.261023200", "Linux") == "OpenBFME Nightly 0.4.13 (2026-10-23, evening) for Linux"
    assert rt.title_of("v0.4.13-nightly.261023100", "Windows") == "OpenBFME Nightly 0.4.13 (2026-10-23, morning) for Windows"
    assert rt.title_of("v0.4.13-nightly.261023300", "Linux") == "OpenBFME v0.4.13-nightly.261023300 - alpha build for Linux"


def change(sha, notes=(), tests=(), player=True, community=(), inner=(), note_credits=None):
    return {"sha": sha, "subject": "Merge lane/x: something", "notes": list(notes),
            "hidden": any(not t or t.lower() == "none" for t in notes), "tests": list(tests), "player": player,
            "files": ["godot/scripts/x.gd"] if player else ["tools/x.py"], "inner": list(inner), "community": list(community),
            "note_credits": note_credits if note_credits is not None else [[] for _ in notes]}


PR = {"pr": 67, "login": "daisyhasacat", "title": "Fix road corners", "subjects": ["Fix road corners"]}
PR2 = {"pr": 69, "login": "daisyhasacat", "title": "Restore terrain sunlight", "subjects": []}


def ctx_of(*changes):
    return {"from": "x", "to": "y", "changes": list(changes)}


def good_draft(ctx):
    out = []
    for u in nn.units(ctx):
        if u["need"] == "none":
            continue
        e = {"id": u["id"], "test": ["Start a skirmish as Isengard.", "Build a lumber mill and check it earns resources."]}
        if u["need"] != "steps":
            e.update(visible=True, kind="fixed", area="Buildings", text="Lumber mills earn resources again.")
        out.append(e)
    return {"changes": out}


def test_units_split_community_merges_and_follow_the_override_rules():
    ctx = ctx_of(change(SHA, notes=["Fixed [Gameplay]: Arrows hit."], tests=["Shoot arrows."]),
                 change(SHB, community=[PR, PR2]),
                 change(SHC, player=False),
                 change("d" * 40, notes=["none"]),
                 change("e" * 40, notes=["Added: A thing."]))
    us = {u["id"]: u["need"] for u in nn.units(ctx)}
    assert us == {SHA: "none", f"{SHB}:pr67": "all", f"{SHB}:pr69": "all", SHC: "none", "d" * 40: "none", "e" * 40: "steps"}
    p = nn.prompt(ctx)
    assert f"{SHB}:pr67" in p and SHA not in p and SHC not in p   # nothing asked for the changes the merge lines already describe


def test_check_draft_refuses_jargon_markup_and_gaps():
    ctx = ctx_of(change(SHA), change(SHB, notes=["Added: A thing."]))
    assert nn.check_draft(ctx, good_draft(ctx)) == []
    for bad_text in ("Fixed S-1234 in the sim.", "Ported RW 0x6DA95E.", "Updated game.gd.", "Thanks @someone.", "See `code`.",
                     "The LANE-1 gate passed.", "callFunction now works."):
        d = good_draft(ctx)
        d["changes"][0]["text"] = bad_text
        assert nn.check_draft(ctx, d), bad_text
    d = good_draft(ctx)
    d["changes"].pop()
    assert any("has no entry" in p for p in nn.check_draft(ctx, d))
    d = good_draft(ctx)
    d["changes"].append({"id": SHC, "test": ["x x x"]})
    assert any("names no change" in p for p in nn.check_draft(ctx, d))
    d = good_draft(ctx)
    d["changes"][0]["test"] = []
    assert nn.check_draft(ctx, d)
    d = good_draft(ctx)
    d["changes"][0]["test"] = ["Step."] * (nn.MAX_STEPS + 1)
    assert nn.check_draft(ctx, d)
    assert nn.check_draft(ctx, {"nope": 1}) and nn.check_draft(ctx, None)
    # a change judged invisible needs nothing else
    d = good_draft(ctx)
    d["changes"][0] = {"id": SHA, "visible": False}
    assert nn.check_draft(ctx, d) == []


def test_make_draft_retries_once_with_the_problems_then_fails(monkeypatch):
    ctx = ctx_of(change(SHA))
    answers = [json.dumps({"changes": [{"id": SHA, "visible": True, "kind": "fixed", "area": "", "text": "S-1 fixed.", "test": ["Do it now."]}]}),
               json.dumps(good_draft(ctx))]
    prompts = []
    monkeypatch.setattr(nn, "run_model", lambda cmd, text: (prompts.append(text), answers.pop(0))[1])
    assert nn.make_draft(ctx, "model") == good_draft(ctx)
    assert "previous answer had these problems" in prompts[1]
    answers[:] = ["no json", "still none"]
    with pytest.raises(SystemExit):
        nn.make_draft(ctx, "model")


def test_render_puts_the_community_first_and_credits_it():
    ctx = ctx_of(change(SHA, notes=["Fixed [Gameplay]: Arrows hit their target."], tests=["Shoot arrows at a wall."]),
                 change(SHB, community=[PR, PR2]))
    d = good_draft(ctx)
    for e in d["changes"]:
        if e["id"].endswith("pr69"):
            e["text"] = "Terrain sunlight is brighter again."
    text, lines, sources = nn.render(ctx, d, "v0.4.12-nightly.20261022", ["A known issue."], "Open-BFME/openbfme-godot", SHA, "2026-10-22",
                                     True, True, True)
    assert text.startswith("# OpenBFME Nightly 0.4.12 (2026-10-22)\n")
    assert "## Thanks to our community" in text and "- Thanks to @daisyhasacat (#67): Lumber mills earn resources again." in text
    test = text[text.index("## What to test"):]
    assert test.index("Thanks to @daisyhasacat (#67)") < test.index("Arrows hit their target")
    assert "   - Shoot arrows at a wall." in test        # Test: lines are the steps of their change
    assert "Fix road corners" not in text              # the pull requests' own titles are not published
    assert "openbfme-v0.4.12-nightly.20261022-windows-x64.zip" in text and "## Known issues" in text
    assert "Arrows hit their target." in lines and "Fix road corners" in sources
    assert nn.credit_text([PR, PR2]) == "Thanks to @daisyhasacat (#67, #69)"
    with pytest.raises(SystemExit):
        nn.credit_text([{"pr": 1, "login": "bad login"}])


def test_render_refuses_a_draft_of_another_range():
    ctx = ctx_of(change(SHA))
    with pytest.raises(SystemExit):
        nn.render(ctx, good_draft(ctx_of(change(SHB))), "v0.4.12-nightly.20261022", [], "Open-BFME/openbfme-godot", "", "", True, False, False)


def test_prune_keeps_the_newest_nightlies_only(tmp_path, monkeypatch, capsys):
    rels = [(i, f"v0.4.12-nightly.202610{d:02d}", "false") for i, d in enumerate(range(10, 20))] + \
           [(100, "v0.4.11", "false"), (101, "v0.4.12-nightly.20261020", "true")]
    deleted = []

    class R:
        def __init__(self, out="", rc=0):
            self.stdout, self.stderr, self.returncode = out, "", rc

    def run(cmd, capture_output=True, text=True):
        if "--paginate" in cmd:
            return R("".join(f"{i}\t{t}\t{d}\n" for i, t, d in rels))
        deleted.append(cmd[-1])
        return R()
    monkeypatch.setattr(nn.subprocess, "run", run)
    nn.prune("gh", "o/r", 7, dry=True)
    assert deleted == [] and capsys.readouterr().out.count("WOULD RUN") == 3
    nn.prune("gh", "o/r", 7, dry=False)
    assert deleted == ["repos/o/r/releases/2", "repos/o/r/releases/1", "repos/o/r/releases/0"]   # the stable release and the draft stay


def test_pulls_of_retries_an_empty_github_answer_and_fails_closed_when_it_persists(monkeypatch):
    class R:
        def __init__(self, out="", err="", rc=0):
            self.stdout, self.stderr, self.returncode = out, err, rc
    answers = [R(err="unexpected end of JSON input", rc=1), R(err="unexpected end of JSON input", rc=1),
               R(out='[{"number": 69, "user": {"login": "daisyhasacat"}, "title": "t", "base": {"repo": {"full_name": "o/r"}}}]')]
    monkeypatch.setattr(nn.subprocess, "run", lambda cmd, capture_output=True, text=True: answers.pop(0))
    assert nn.GitHub("gh", "o/r", attempts=4, backoff=0).pulls_of(SHA) == [{"pr": 69, "login": "daisyhasacat", "title": "t"}]
    monkeypatch.setattr(nn.subprocess, "run", lambda cmd, capture_output=True, text=True: R(err="unexpected end of JSON input", rc=1))
    with pytest.raises(SystemExit):
        nn.GitHub("gh", "o/r", attempts=3, backoff=0).pulls_of(SHB)
    monkeypatch.setattr(nn.subprocess, "run", lambda cmd, capture_output=True, text=True: R(err="HTTP 422: No commit found", rc=1))
    assert nn.GitHub("gh", "o/r", attempts=3, backoff=0).pulls_of(SHB) == []   # an internal cherry-pick: GitHub does not know it


@pytest.mark.parametrize("body", ["", " \n", "{}", "null", "false", "0", '"no PRs"', "["])
def test_pulls_of_retries_non_array_bodies_and_does_not_cache_failures(monkeypatch, body):
    good = json.dumps([{"number": 69, "user": {"login": "daisyhasacat"}, "title": "t", "base": {"repo": {"full_name": "o/r"}}}])
    answers = [body, body, good]
    calls, sleeps = [], []

    def run(cmd, **kwargs):
        calls.append(cmd)
        return nn.subprocess.CompletedProcess(cmd, 0, answers.pop(0), "")

    monkeypatch.setattr(nn.subprocess, "run", run)
    monkeypatch.setattr(nn.time, "sleep", sleeps.append)
    github = nn.GitHub("gh", "o/r", attempts=3, backoff=2)
    expected = [{"pr": 69, "login": "daisyhasacat", "title": "t"}]
    assert github.pulls_of(SHA) == expected
    assert calls == [["gh", "api", f"repos/o/r/commits/{SHA}/pulls"]] * 3
    assert sleeps == [2, 4]
    assert github.pulls_of(SHA) == expected and len(calls) == 3

    answers[:] = [body] * 3
    with pytest.raises(SystemExit, match="fail closed.*JSON array"):
        github.pulls_of(SHB)
    assert SHB not in github.cache and len(calls) == 6 and not answers
    answers[:] = [good]
    assert github.pulls_of(SHB) == expected and len(calls) == 7


@pytest.mark.parametrize("body, rc, err", [("[]", 0, ""), ("", 1, "HTTP 404: Not Found"), ("", 1, "HTTP 422: No commit found")])
def test_pulls_of_caches_valid_no_pr_answers_without_retry(monkeypatch, body, rc, err):
    calls = []

    def run(cmd, **kwargs):
        calls.append(cmd)
        return nn.subprocess.CompletedProcess(cmd, rc, body, err)

    monkeypatch.setattr(nn.subprocess, "run", run)
    monkeypatch.setattr(nn.time, "sleep", lambda seconds: pytest.fail("a valid no-PR answer must not retry"))
    github = nn.GitHub("gh", "o/r")
    assert github.pulls_of(SHA) == [] and github.pulls_of(SHA) == []
    assert len(calls) == 1


@pytest.mark.parametrize("attempts", [0, -2])
@pytest.mark.parametrize("body", ["[]", "{}"])
def test_pulls_of_makes_one_attempt_for_nonpositive_attempts(monkeypatch, attempts, body):
    calls = []

    def run(cmd, **kwargs):
        calls.append(cmd)
        return nn.subprocess.CompletedProcess(cmd, 0, body, "")

    monkeypatch.setattr(nn.subprocess, "run", run)
    monkeypatch.setattr(nn.time, "sleep", lambda seconds: pytest.fail("a single attempt must not sleep"))
    github = nn.GitHub("gh", "o/r", attempts=attempts)
    if body == "[]":
        assert github.pulls_of(SHA) == []
    else:
        with pytest.raises(SystemExit, match="fail closed"):
            github.pulls_of(SHA)
    assert len(calls) == 1


# ---- RELNOTES-1: each Release-note line credited to its own pull requests only -------------------------------------------------------
AUTHORS = {133: "daisyhasacat", 137: "Ancalgonn", 140: "daisyhasacat", 141: "Ancalgonn", 144: "Ancalgonn", 156: "NotNBR",
           159: "NotNBR", 164: "NotNBR", 165: "NotNBR", 166: "NotNBR", 169: "NotNBR", 132: "daisyhasacat", 178: "NotNBR", 179: "NotNBR"}


class FakeGitHub:
    """GitHub links the cherry-picks of `linked` to their pull requests only (a port's rewritten commits it does not know)"""
    repo = "Open-BFME/openbfme-godot"

    def __init__(self, linked=()):
        self.linked = set(linked)

    def pulls_of(self, sha):
        n = int(sha[:3])
        return [self.pull(n)] if n in self.linked else []

    def pull(self, n):
        if n not in AUTHORS:
            raise SystemExit(f"#{n} is not a pull request")
        return {"pr": n, "login": AUTHORS[n], "title": f"PR {n}"}


def merge(monkeypatch, sha, subject, lines, cherries=()):
    body = "".join(f"Release-note: {t}\n" for t in lines)
    monkeypatch.setattr(nn.ar, "first_parent_commits", lambda g, a, b: [{"sha": sha, "subject": subject, "body": body,
                                                                         "files": ["engine/src/x.cpp"]}])
    inner = [{"sha": f"{n}".ljust(40, "0"), "subject": f"port of {n}", "body": f"(cherry picked from commit {f'{n}'.ljust(40, 'e')})"}
             for n in cherries]
    monkeypatch.setattr(nn, "inner_commits", lambda g, s: inner)


PLAIN = ["Terrain textures stay sharp at shallow camera angles.", "Glowing models light up the screen.",
         "Large battles render faster.", "Clicking and hovering over units on the HUD is faster in large battles."]
MQ32 = ["The BFME2 campaigns are playable.", "The BFME2 tutorials start from the main menu.", "A destroyed creep lair leaves a hole.",
        "Melee units whose target died now pick a nearby enemy building again.", "Mods' AI scripts that build upgrades now run.",
        "Map teams set to run their actions when created now do so.",
        "Fixed: Computer players' capture squads no longer stand at a flag forever.", "Ramps now join the wall tops only at their ends."]


def rendered(ctx):
    d = good_draft(ctx)
    return nn.render(ctx, d, "v0.4.12-nightly.261030200", [], "Open-BFME/openbfme-godot", "", "", True, False, False)[0]


def test_a_batch_whose_github_links_one_author_credits_each_line_to_its_own_pull_request(monkeypatch):
    # the 10-30 plain batch: GitHub linked only #141 / #144 (Ancalgonn); #165 and #169 (NotNBR) were credited to Ancalgonn
    sha = "27b8f5bafd9b81fddd53a4eae007ba8b03cc2c92"
    subject = "Merge the 10-30 plain batch: terrain, glow, render frame and HUD picking (#141, #144, #165, #169)"
    merge(monkeypatch, sha, subject, PLAIN, cherries=(141, 144, 165, 169))
    gh = FakeGitHub(linked=(141, 144))
    # without per-line credits the merge's four pull requests can't be placed: fail closed, never spread
    with pytest.raises(SystemExit, match="#141, #144, #165, #169 but none"):
        nn.build_context(None, "a", "b", gh)
    # the lines' own endings
    merge(monkeypatch, sha, subject, [f"{t} (#{n})" for t, n in zip(PLAIN, (141, 144, 165, 169))], cherries=(141, 144, 165, 169))
    ctx = nn.build_context(None, "a", "b", gh)
    assert ctx["changes"][0]["notes"] == PLAIN          # the ending is not part of the text
    text = rendered(ctx)
    assert "- Large battles render faster. Thanks to @NotNBR (#165)." in text
    assert "- Clicking and hovering over units on the HUD is faster in large battles. Thanks to @NotNBR (#169)." in text
    assert "- Terrain textures stay sharp at shallow camera angles. Thanks to @Ancalgonn (#141)." in text
    thanks = text[text.index("## Thanks to our community"):text.index("## What's new")]
    assert thanks.splitlines()[2:6] == ["- Thanks to @Ancalgonn (#141): Terrain textures stay sharp at shallow camera angles.",
                                        "- Thanks to @Ancalgonn (#144): Glowing models light up the screen.",
                                        "- Thanks to @NotNBR (#165): Large battles render faster.",
                                        "- Thanks to @NotNBR (#169): Clicking and hovering over units on the HUD is faster in large battles."]
    # the same merge, as it is in the history (no endings), placed by nightly_credits.json
    merge(monkeypatch, sha, subject, PLAIN, cherries=(141, 144, 165, 169))
    ctx2 = nn.build_context(None, "a", "b", gh, nn.load_credits(HERE / "nightly_credits.json"))
    assert rendered(ctx2) == text
    with pytest.raises(SystemExit, match="lists 3 lines"):
        nn.build_context(None, "a", "b", gh, {sha: [[141], [144], [165, 169]]})


def test_a_merge_queue_credits_its_contributors_line_by_line_and_our_own_lines_not_at_all(monkeypatch):
    # MERGEQ-32: GitHub linked #137 only; every line read "Thanks to @Ancalgonn (#137)", our mod AI and team lines included
    sha = "207e9b632d2c5985700be9e21d220f3be9d830a3"
    merge(monkeypatch, sha, "Merge MERGEQ-32: campaigns, rebuild holes, the capture release, ramps (#137, #140, #156, #159)", MQ32,
          cherries=(137,))
    rows = [[137], [137], [137], [140], [], [], [156], [159]]
    text = rendered(nn.build_context(None, "a", "b", FakeGitHub(linked=(137,)), {sha: rows}))
    assert "- Mods' AI scripts that build upgrades now run.\n" in text and "- Map teams set to run their actions when created now do so.\n" in text
    assert "now pick a nearby enemy building again. Thanks to @daisyhasacat (#140)." in text
    assert "no longer stand at a flag forever. Thanks to @NotNBR (#156)." in text
    assert "only at their ends. Thanks to @NotNBR (#159)." in text
    assert text.count("Thanks to @Ancalgonn (#137)") == 3 * 2 + 1   # three lines (community section, What's new), What to test
    test = text[text.index("## What to test"):]
    assert "Thanks to @Ancalgonn (#137), @daisyhasacat (#140) and @NotNBR (#156, #159)." in test   # the steps cover the whole merge
    # MERGEQ-33: GitHub links none of the port's commits; the subject's numbers still credit their lines
    sha = "cf38c5d40de8423efd24472fbbfb3ddbb6e57933"
    merge(monkeypatch, sha, "Merge MERGEQ-33: a faster logic frame, straight production exits and the Uber cap (#164, #133, #166)",
          ["The game logic runs faster.", "Structures change their footprint.", "Soldiers leave on one straight path.",
           "In Uber mode one long path search can no longer stall a frame."])
    with pytest.raises(SystemExit, match="#133, #164, #166 but none"):
        nn.build_context(None, "a", "b", FakeGitHub())
    text = rendered(nn.build_context(None, "a", "b", FakeGitHub(), {sha: [[164], [], [133], [166]]}))
    assert "- The game logic runs faster. Thanks to @NotNBR (#164)." in text
    assert "- Structures change their footprint.\n" in text
    assert "- Soldiers leave on one straight path. Thanks to @daisyhasacat (#133)." in text
    # a single line takes every pull request its merge carries; a number that is no pull request fails closed
    merge(monkeypatch, sha, "Merge #164", ["The game logic runs faster."])
    assert "- The game logic runs faster. Thanks to @NotNBR (#164)." in rendered(nn.build_context(None, "a", "b", FakeGitHub()))
    merge(monkeypatch, sha, "Merge the fix of issue #9999", ["The game logic runs faster."])
    with pytest.raises(SystemExit, match="#9999"):
        nn.build_context(None, "a", "b", FakeGitHub())


MQ35 = ["A building that collapses to rubble loses its experience, as in the original game.",
        "Destroyed bridges, bridge towers and wall upgrades that stay on the field can be healed again, as in the original game.",
        "Arcing projectiles from weapons with a preferred target bone aim at that bone, as in the original game.",
        "Large battles run faster: more of the logic frame, the collision pass and the partition update share the work across CPU cores "
        "(#178, #179).",
        "Melee units attack a large building from its edge instead of crowding towards its middle, and structures created by powers block "
        "paths where they stand (#132)."]


def test_a_merge_queue_and_a_later_credits_fix_describe_each_pull_request_once(monkeypatch):
    # NOTESDUP-1, nightly 261101200 (bf43aae1f..22f897213): MERGEQ-35's five lines credit #178 / #179 / #132; the credits fix after it
    # (a plain commit, tools only) names the three numbers in its subject. #132, #178 and #179 each appeared twice: the merge's own lines
    # plus a model text per pull request ("6 changes, 8 for the model"), and the lines' "(#178, #179)." endings showed full-width signs.
    mq35, fix = "83c1a0476f5a51a433f3e73ce53aa0aa6fd9ad78", "22f8972134a9978e2a3a79135f9de7286fcce9a0"
    commits = [{"sha": mq35, "subject": "Merge MERGEQ-35: rubble experience, dead-but-kept heals, preferred-bone aim, faster logic frames and "
                "melee reach on large buildings (SIMSMALL-1, #178, #179, #132)", "body": "".join(f"Release-note: {t}\n" for t in MQ35),
                "files": ["engine/src/x.cpp"]},
               {"sha": fix, "subject": "Nightly credits: the MERGEQ-35 merge's lines credit #178, #179 and #132", "body": "",
                "files": ["tools/release/nightly_credits.json"]}]
    monkeypatch.setattr(nn.ar, "first_parent_commits", lambda g, a, b: commits)
    inner = {mq35: [{"sha": f"{n}".ljust(40, "0"), "subject": f"Merge community PR {n}", "body": ""} for n in (132, 178, 179)]}
    monkeypatch.setattr(nn, "inner_commits", lambda g, s: inner.get(s, []))
    for rows in (None, nn.load_credits(nn.HERE / "nightly_credits.json")):   # the lines' own endings, and the credits file's row
        ctx = nn.build_context(None, "bf43aae1f", "22f897213", FakeGitHub(), rows)
        assert [u["id"] for u in nn.units(ctx)] == [mq35, fix]            # two changes, two units: no pull request goes to the model
        assert not any("pr" in u["id"] for u in nn.units(ctx))
        assert ctx["changes"][0]["notes"][3].endswith("share the work across CPU cores.")
        text = rendered(ctx)
        assert "\uff03" not in text and "cores (#178" not in text and "stand (#132" not in text
        assert "- Large battles run faster: more of the logic frame, the collision pass and the partition update share the work across CPU " \
               "cores. Thanks to @NotNBR (#178, #179)." in text
        assert "block paths where they stand. Thanks to @daisyhasacat (#132)." in text
        thanks = text[text.index("## Thanks to our community"):text.index("## What's new")]
        assert len([x for x in thanks.splitlines() if x.startswith("- ")]) == 2   # one line per credited Release-note line
        assert text.count("Thanks to @NotNBR (#178, #179)") == 2                  # its community line + its What's new line
        assert "Thanks to @daisyhasacat (#132) and @NotNBR (#178, #179)." in text[text.index("## What to test"):]   # the merge's steps
        assert "Thanks to @NotNBR (#178):" not in text and "Thanks to @NotNBR (#179):" not in text
    # a plain commit naming a pull request no line credits is still described, once
    commits[1]["subject"] = "Nightly credits: #164"
    assert [u["id"] for u in nn.units(nn.build_context(None, "a", "b", FakeGitHub()))] == [mq35, f"{fix}:pr164"]


def test_note_refs_and_the_stable_notes_drop_the_ending():
    assert nn.ar.note_refs("Fixed [AI]: Squads take orders. (#156)") == ("Fixed [AI]: Squads take orders.", [156])
    assert nn.ar.note_refs("Faster. ( #165 , #164 )") == ("Faster.", [164, 165])
    assert nn.ar.note_refs("Water on the grid (#154, Ancalgonn).") == ("Water on the grid (#154, Ancalgonn).", [])
    assert nn.ar.note_refs("Share the work across CPU cores (#178, #179).") == ("Share the work across CPU cores.", [178, 179])
    assert nn.ar.note_refs("Block paths (#132) .") == ("Block paths.", [132])
    assert nn.ar.parse_note("Fixed [AI]: Squads take orders. (#156)") == ("fixed", "AI", "Squads take orders.")


# Public sync 2ef821567be0fc796648221b621f6a85433c0112 shipped these assignments
# (nightly_credits.json blob f6a6025024e8ef4b222b72e9718cd3560cc999ba).
# The original merge messages are outside the public history.
PUBLISHED_LINES = {
    "27b8f5bafd9b81fddd53a4eae007ba8b03cc2c92": [[141], [144], [165], [169]],
    "207e9b632d2c5985700be9e21d220f3be9d830a3": [[137], [137], [137], [140], [], [], [156], [159]],
    "cf38c5d40de8423efd24472fbbfb3ddbb6e57933": [[164], [], [], [], [], [], [133], [166]],
    "c57fbb1ccad4f09c9b695c0996c2c1f8ae47462e": [[171], [], [], [160], [161], []],
    "83c1a0476f5a51a433f3e73ce53aa0aa6fd9ad78": [[], [], [], [178, 179], [132]],
}
PUBLISHED_EXCLUSIONS = {"26c08791b5a3fd07e869efbdf710dbc979e21fc1": [229]}


def release_note_count(sha):
    # Only Git's explicit "missing" response means unavailable. A bad repository,
    # unreadable object, wrong type or failed log is still a test failure.
    git = ["git", "--no-replace-objects", "-C", str(HERE)]
    env = dict(os.environ, GIT_NO_LAZY_FETCH="1", GIT_ALLOW_PROTOCOL="")
    probe = subprocess.run([*git, "cat-file", "--batch-check=%(objectname) %(objecttype)"],
                           input=f"{sha}\n".encode("ascii"), capture_output=True, check=True, env=env)
    assert not probe.stderr, probe.stderr
    response = probe.stdout.decode("ascii").splitlines()
    if response == [f"{sha} missing"]:
        return None
    assert response == [f"{sha} commit"], f"{sha} is not a commit"
    result = subprocess.check_output([*git, "log", "-1", "--format=%H%x00%b", sha], encoding="utf-8", env=env)
    oid, body = result.split("\0", 1)
    assert oid == sha
    return len(ar.release_note_texts(body))


def check_public_credits(path):
    def distinct(pairs):
        obj = dict(pairs)
        assert len(obj) == len(pairs), "duplicate key in nightly_credits.json"
        return obj

    data = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=distinct)
    merges = nn.load_credits(path)
    excluded = nn.load_not_carried(path)
    assert {k for k in data if not k.startswith("_")} == {"merges", "not_carried"}
    for sha, lines in PUBLISHED_LINES.items():
        assert merges.get(sha) == lines, f"changed or missing published credits for {sha}"
    for sha, numbers in PUBLISHED_EXCLUSIONS.items():
        assert data["not_carried"].get(sha) == numbers, f"changed or missing published exclusion for {sha}"
        assert excluded[sha] == set(numbers)
    for sha in merges.keys() - PUBLISHED_LINES.keys():
        assert release_note_count(sha) == len(merges[sha]), f"missing commit or wrong Release-note count for {sha}"
    for sha in excluded.keys() - PUBLISHED_EXCLUSIONS.keys():
        assert release_note_count(sha) is not None, f"missing commit for exclusion {sha}"
    return merges


def test_nightly_credits_preserve_published_assignments_and_check_new_commits():
    check_public_credits(HERE / "nightly_credits.json")


def check_original_counts(merges, count):
    missing = []
    for sha in PUBLISHED_LINES:
        actual = count(sha)
        if actual is None:
            missing.append(sha)
        else:
            assert actual == len(merges[sha]), f"wrong Release-note count for {sha}"
    return missing


def test_the_credits_file_names_real_merges_line_by_line():
    merges = check_public_credits(HERE / "nightly_credits.json")
    missing = check_original_counts(merges, release_note_count)
    if missing:
        pytest.skip("unverified original Release-note counts for unavailable archive commits " +
                    ", ".join(sha[:10] for sha in missing))


def test_missing_history_does_not_hide_an_available_original():
    # Exercise the partial-history case with the MERGEQ-32 note fixture.
    sha = "207e9b632d2c5985700be9e21d220f3be9d830a3"
    counts = {sha: len(MQ32)}
    assert check_original_counts(PUBLISHED_LINES, counts.get) == [k for k in PUBLISHED_LINES if k != sha]
    counts[sha] -= 1
    with pytest.raises(AssertionError, match=sha):
        check_original_counts(PUBLISHED_LINES, counts.get)


@pytest.mark.parametrize("section, sha, value, error", [
    ("merges", "27b8f5bafd9b81fddd53a4eae007ba8b03cc2c92", [[144], [141], [165], [169]], "changed or missing"),
    ("merges", "c57fbb1ccad4f09c9b695c0996c2c1f8ae47462e", None, "changed or missing"),
    ("not_carried", "26c08791b5a3fd07e869efbdf710dbc979e21fc1", [228], "changed or missing"),
    ("not_carried", "26c08791b5a3fd07e869efbdf710dbc979e21fc1", None, "changed or missing"),
    ("merges", SHA, [[123]], "missing commit"),
    ("not_carried", SHA, [123], "missing commit"),
])
def test_invalid_credits_fail_even_without_originals(tmp_path, section, sha, value, error):
    path = tmp_path / "nightly_credits.json"
    data = json.loads((HERE / path.name).read_text(encoding="utf-8"))
    if value is None:
        del data[section][sha]
    else:
        data[section][sha] = value
    path.write_text(json.dumps(data), encoding="utf-8")
    with pytest.raises(AssertionError, match=error):
        check_public_credits(path)


def test_malformed_or_duplicate_credit_ids_are_rejected(tmp_path):
    path = tmp_path / "nightly_credits.json"
    text = json.dumps(json.loads((HERE / path.name).read_text(encoding="utf-8")))
    sha = "27b8f5bafd9b81fddd53a4eae007ba8b03cc2c92"
    path.write_text(text.replace(sha, sha[:-1]), encoding="utf-8")
    with pytest.raises(SystemExit, match="full commit id"):
        check_public_credits(path)
    path.write_text(text.replace(f'"{sha}":', f'"{sha}": [], "{sha}":'), encoding="utf-8")
    with pytest.raises(AssertionError, match="duplicate key"):
        check_public_credits(path)


def test_an_existing_noncommit_is_not_missing_history():
    blob = subprocess.check_output(["git", "-C", str(HERE), "rev-parse", "HEAD:tools/release/nightly_credits.json"],
                                   encoding="ascii").strip()
    with pytest.raises(AssertionError, match="is not a commit"):
        release_note_count(blob)


def test_a_reverted_pull_request_the_merge_names_is_not_carried(monkeypatch):
    # MERGEQ-43 (2026-11-06) merged #229, reverted it inside the queue and says "without #229" in its subject: nightly_credits.json's
    # not_carried row drops #229 from the merge's carried pull requests, so the fail-closed credit check passes; without it, it fails.
    mq = "26c08791b5a3fd07e869efbdf710dbc979e21fc1"
    commits = [{"sha": mq, "subject": "Merge MERGEQ-43: the AI series (#226-#239 without #229)",
                "body": "Release-note: Necromancers cast Soul Freeze. (#226)\nRelease-note: Devastation on trees. (#239)\n",
                "files": ["engine/src/x.cpp"]}]
    monkeypatch.setattr(nn.ar, "first_parent_commits", lambda g, a, b: commits)
    monkeypatch.setattr(nn, "inner_commits", lambda g, s: [])
    monkeypatch.setitem(AUTHORS, 226, "admiraly")
    monkeypatch.setitem(AUTHORS, 229, "admiraly")
    monkeypatch.setitem(AUTHORS, 239, "admiraly")
    with pytest.raises(SystemExit, match="carries #229"):
        nn.build_context(None, "a", "b", FakeGitHub())
    rows = nn.load_not_carried(nn.HERE / "nightly_credits.json")
    assert rows[mq] == {229}
    ctx = nn.build_context(None, "a", "b", FakeGitHub(), None, rows)
    assert [c["sha"] for c in ctx["changes"]] == [mq]
