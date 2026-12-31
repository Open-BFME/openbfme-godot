# Contributing to OpenBFME

Thanks for wanting to help. Bug fixes, ports of missing game behaviour, performance improvements, tests, tools, and documentation are all welcome.

Read [`AGENTS.md`](AGENTS.md) first for the architecture map, game-edition rules, sources of truth, build commands, and engineering invariants. This page covers how a pull request gets from your branch into `main`.

## Before you start

1. **Check open issues and PRs.** Browse [GitHub Issues](https://github.com/Open-BFME/openbfme-godot/issues) and [open pull requests](https://github.com/Open-BFME/openbfme-godot/pulls). For anything larger than a quick fix, comment on an issue (or open one using the issue templates) to claim it before writing code so contributors do not duplicate work.
2. **Pick the right track (`Original` vs `Enhanced` vs `Rendering`).**
   - **Original mode** (default) ports retail RotWK 2.01 / BFME2 1.06 behaviour faithfully from the binary/decomp and must never invent rules or break retail parity.
   - **Enhanced mode** (opt-in; currently backed by `SimulationProfile::Uber` in code while expanding per `docs/ROADMAP.md` and `docs/UBER.md`) pushes modern hardware and better game logic to the limit — strictly isolated from Original, compatible only with other Enhanced peers, and still deterministic across OSes and core counts.
   - **Client rendering, graphics, and FPS optimizations** (`GodotDevice/`, `godot/`) stay strictly outside simulation so both Original and Enhanced players benefit.
3. **Start small if you are new.** A focused bug fix, INI parser field, unit test, rendering speedup, or single module port is much faster to review and merge than a multi-system rewrite.

## The one rule: no game files

OpenBFME runs on the player's own copy of The Rise of the Witch-king 2.01 and The Battle for Middle-earth II 1.06. This repository
never contains anything from those games, and a pull request that adds any of it cannot be merged:

- no files from the game's install or its archives (`.big`, `.w3d`, `.dds`, `.tga`, `.wav`, `.mp3`, `.map`, `.str`, `.csf`, `.apt`,
  `game.dat` ...), whatever their name;
- nothing extracted, converted or re-encoded from them (textures saved as PNG, sounds as OGG, maps as JSON, string tables as text);
- no screenshots or recordings of the original game in the repository (attach visual before/after captures to the pull request description instead).

Code reads the game's files at runtime from the folders in `ROTWK_INSTALL` and `BFME2_INSTALL`. A test that needs them uses the shared
retail mount (`engine/tests/RetailTestMount.cpp`) and skips, saying so, when the folders are not set. Test data you need is generated
by the test or committed as plain numbers you measured, never as game bytes. The commit gate, `tools/precommit.py`, refuses game file
types by name and by content; install it as your pre-commit hook:

```sh
ln -s ../../tools/precommit.py .git/hooks/pre-commit      # Windows: copy it there instead
```

Please also keep personal data out: no paths of your own machine, no e-mail addresses in files, no logs of your install.

The gate also refuses conflict-marker lines in the **staged blob**, not the working tree, reporting the file and 1-based line number.
It checks every changed text file (including pure renames): lines starting with seven `<` or seven `>`, and lines consisting of exactly
seven `=` (LF or CRLF). NUL-containing binary blobs are skipped by this check only; the byte-format checks still apply. Markdown and
AsciiDoc underlines of other lengths, such as `=====`, are allowed. The current tree has no matching documentation underlines or
literal test fixtures, so there is **no allowlist and no path exemption**; tests should generate marker lines at runtime. Reads use one
`git cat-file --batch` process, one blob at a time, to keep large commits fast without buffering all their contents.

## Using AI coding agents

AI-assisted contributions are welcome — OpenBFME itself is built with AI assistance — provided they meet the exact same engineering bar as human-written code:

- **Point your agent at `AGENTS.md`.** Most tools (Claude Code, Codex, Antigravity, Cursor, OpenCode, Copilot) read `AGENTS.md` or `CLAUDE.md` automatically. Make sure it also follows `REVIEW.md` and `docs/PLAN.md`.
- **You own every line in your PR.** Read the diff yourself before opening the PR. Do not paste unreviewed agent output.
- **Never submit fabricated citations or fake verification.** Every `RW 0x...` / `BFME2 0x...` address or decomp reference must be genuinely verified, and never claim retail tests or in-game checks passed unless you actually ran them with game files present.
- **Unverified or sprawling PRs will be closed.** PRs that ignore `REVIEW.md`, dump unrelated changes, invent gameplay rules inside Original mode instead of porting retail behaviour (or leak Enhanced-only logic into Original), or bypass checks with loose tolerances will not be merged.

## Opening a pull request

1. Fork the repository and branch from `main` (repository collaborators can branch directly in `Open-BFME/openbfme-godot`).
2. Build and run the unit tests as [Build from source](README.md#build-from-source) describes. Without the game folders the tests that
   need the game skip; that is fine for most changes. If you have the games, run them with the folders set too and report what you ran.
3. Keep the pull request to one change. Follow the code around it: keep the original SAGE (Zero Hour) class and file names. For **Original** (or shared) game behaviour, name the source it follows in a comment (the retail binary `RW 0x...` / `BFME2 0x...`, [Open-BFME/BFME2-Rebuild](https://github.com/Open-BFME/BFME2-Rebuild), [Open-BFME/Open-BFME-1](https://github.com/Open-BFME/Open-BFME-1), or the Zero Hour source) — do not invent rules in Original mode. For **Enhanced-only** logic or parallel-scaling improvements, gate them strictly behind the Enhanced simulation profile so Original hashes never change, document the intentional divergence (`// enhanced-only: <reason>` or an `Enhanced-only: <reason>` note in the commit/PR), and state the affected mode in both the commit message and PR description. Simulation code in both modes must stay deterministic across Windows, Linux, and macOS (and across thread counts): its maths goes through `engine/src/GameLogic/SimMath.h`.
4. Open the pull request against `main` and fill in `.github/pull_request_template.md` completely (including the **Editions and mode** section).

## Where new things go

Two pull requests that add different things must not edit the same lines, so every new thing gets a file of its own and the build and the
tools collect them. Please do not add to the old shared lists.

| You add | Where it goes |
|---|---|
| A test | `engine/tests/test_<name>.cpp`; it is built without an entry anywhere |
| Engine sources, or a module class | `engine/cmake/features/<Name>.cmake` ([how](engine/cmake/Features.cmake)) |
| A ported module's status | its own row in `engine/tests/data/module_status.tsv` |
| A stop | `docs/stops/S-<number>.md` ([how](docs/stops/README.md)) |
| A reason for the save audit | `tools/save/closed_sets.d/<Name>.json`, in the format of `closed_sets.json` |
| A source that is not simulation | `tools/sim/sim_policy.d/<Name>.json`, a list of `{"glob", "reason"}` |
| What a module saves | a comment above its `xfer`; no row in `docs/SAVES.md` |

## Before you open a PR

- Stage your changes with `git add`, then run `python3 tools/precommit.py` from the repository root. The commit gate checks staged
  files, not unstaged edits.
- Run the public tree audit on your staged tree: `python3 tools/release/pr_audit.py --tree $(git write-tree)`.
- Run Círdan's deterministic checks locally before pushing:
  `python3 services/cirdan/cirdan.py review --no-llm --repo . --base origin/main --head HEAD`
- Assert exact expected values in tests: for an expected count of 3, use `CHECK(count == 3);`, not `CHECK(count > 0);` or
  `doctest::Approx`. If a bound really is needed, explain why with `// tolerance: <reason>` (GDScript `# tolerance: <reason>`) on the
  same line or the line above.
- A fix for logic, data, state or a protocol comes with a test that fails without the fix. A purely visual fix comes with before and
  after captures attached to the pull request; never commit them.
- If you re-measure a golden hash pin (`engine/tests/data/**/*.hashes`), stage the gameplay change that explains it and add
  `// pin: <reason>` to a C++ test under `engine/tests/` in the same commit. The commit gate refuses a pin change without it.
- If you add or close a stop, run `python3 tools/stops_count.py`: it checks the register.
- Retail-data tests need your own game files through `ROTWK_INSTALL` and `BFME2_INSTALL`; they skip without them, as on public CI.
  The Godot smoke test also needs the installed games. Never add game files to your PR.
- Install the Python test dependencies with `python3 -m pip install -r tools/requirements-test.txt` (a virtual environment is handy).
- Run the Python tests with `python3 -m pytest -n 6 -q tools`. Some tests also need game files, built helpers or extra dependencies;
  public CI runs the subset that needs none of those.

## What we check

Every pull request runs `.github/workflows/pr.yml` on GitHub's own runners, with no secrets and read-only access. Pull requests classify
changed paths first so docs-only or tooling-only PRs skip untouched C++ toolchains; pushes to `main` always run every job. The check
named **CI** sums it up: it passes only when every applicable job passed (and every skipped job was explicitly path-filtered on a PR).

- **Cirdan review gate:** waits for **Círdan** (`docs/CIRDAN.md`) to finish reviewing the PR against `REVIEW.md` rules 1–6 and 8 (rule 7 is checked by maintainers via the PR template) and fails the aggregate **CI** check if Círdan reports `FAIL`. It runs beside the builds, so no build waits for the verdict;
- the commit gate (`tools/precommit.py`) on the files your pull request changes;
- the public tree audit (`tools/release/pr_audit.py`): no game files, no private paths, no binaries or archives that are not listed,
  nothing in a folder that must stay out, and the rules for this `.github` folder (workflows and issue templates that parse, read-only
  permissions, no secrets, actions pinned by commit, GitHub's runners only);
- actionlint and zizmor on the workflows;
- a Linux build of the engine and its unit tests without game files. This build and the two Windows ones run as two halves on two runners,
  each with half of the test files (`engine/cmake/TestProgram.cmake`); a helper that several test files share goes in a file not named `test_*`;
- a Windows build (the release's llvm-mingw cross build), whose unit tests and asset-free Godot scripts then run on real Windows;
- a Windows build with MSVC through `build.bat`, followed by the unit tests without game files;
- a macOS arm64 build of the game library and unit test executable, followed by the unit tests without game files;
- the Python tests that need no game files.

`.github/workflows/sanitizers.yml` also runs the Linux unit tests under the memory, undefined behaviour and thread sanitizers. It is not
part of **CI**, so it does not block a pull request yet.

**Círdan** (`docs/CIRDAN.md`) reviews every pull request automatically (including pull requests from external forks) against `REVIEW.md`
rules 1–6 and 8, posting a summary comment, inline findings, and a `neutral` `Cirdan review` check run (it never submits a GitHub PR
approval). Because `Cirdan review gate` is part of **CI**, a `FAIL` verdict blocks **CI** until findings are fixed (or, for a genuine false
positive, a maintainer reviews the explanation and overrides or re-triggers `/cirdan review`). Check each finding against the code, fix every
real issue, and answer any false positive with a written technical reason — never resolve a thread silently. Maintainers can re-trigger
Círdan manually by commenting `/cirdan review` on the pull request.

A maintainer then reviews the change. We may ask for changes, or for a test that shows the behaviour against the original game.

## How a pull request lands

`main` is the one line of development, and nightly builds are made from it.

1. **Checked.** **Círdan** passes (or any findings are resolved) and the **CI** check passes on your pull request's current head.
2. **Reviewed.** External fork pull requests always wait for a maintainer to review and merge them (even after Círdan reports `PASS`),
   including running retail-data tests locally when the change touches retail behaviour. Trusted repository collaborators' open,
   non-draft PRs may auto-merge once Círdan reports a clean `PASS` with full coverage and **CI** is green.
3. **Merged.** It is merged into `main` so your commits keep you as their author.

Please do not push to a pull request after its review unless we ask you to: the review is for the commit it looked at.

## Licence

OpenBFME is licensed under the GNU General Public License v3.0 (see `LICENSE`). By opening a pull request you agree that your
contribution is published under it. Say in the pull request where any code you did not write yourself comes from, and under which
licence.
