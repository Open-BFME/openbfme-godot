# Claude Code Contributor Note

Read and follow [`AGENTS.md`](AGENTS.md) first — it is the canonical contributor and coding-agent handbook for OpenBFME (game editions, architecture, sources of truth, determinism, build/test commands, pre-commit checks, and Círdan review rules).

## Quick reminders

- **No game files, no personal data.** Retail installs, extracted data, and reference decomp clones (e.g., [Open-BFME/BFME2-Rebuild](https://github.com/Open-BFME/BFME2-Rebuild) and [Open-BFME/Open-BFME-1](https://github.com/Open-BFME/Open-BFME-1)) live under the gitignored `workspace/` directory. Never commit retail-format bytes or local paths.
- **No silent fallbacks.** A missing file, unknown archive, failed parse, or unverified edition rule is a named error, `unverified` line, or registered stop (`docs/STOPS.md`), never a quiet default.
- **Commit gate.** Stage explicit paths and run `python3 tools/precommit.py` (install it as `.git/hooks/pre-commit` and never bypass it), plus `python3 tools/release/pr_audit.py --tree $(git write-tree)`.
- **Zero-conflict file layout.** Never append new tests, modules, stops, or exemptions to legacy shared lists — see *Where new things go* in `AGENTS.md` and `CONTRIBUTING.md`.
- **Platform builds.** Linux uses `cmake -S engine -B engine/build -G Ninja` (see `AGENTS.md`); Windows uses `build.bat` / `run_tests.bat` with Windows-native commands (see `docs/WINDOWS.md`); macOS arm64 instructions live in `docs/MACOS.md`.
- **Standing specs and review rules.** Follow `docs/PLAN.md`, `REVIEW.md`, `CONTRIBUTING.md`, `docs/EDITIONS.md`, `docs/CIRDAN.md`, and `docs/ROADMAP.md`.
