<!-- Thanks for helping! Read AGENTS.md, CONTRIBUTING.md, and REVIEW.md first. Keep what applies, delete the rest. -->

## What this changes

<!-- One or two sentences: what a player or developer will notice. Link the issue it fixes, if any: "Fixes #123". -->

## Editions and mode

<!-- Required for engine/gameplay changes (AGENTS.md):
     - Editions: "RotWK only", "BFME2 only", "both", or "N/A (docs/tooling only)".
     - Mode: "Original + Enhanced", "Original only", "Enhanced only", or "Presentation / client only".
     If touching a shared parser, data table, module, or startup path, say how BFME1, BFME2, and RotWK were checked (REVIEW.md rule 1). -->

## Sources

<!-- Required for Original (or shared) gameplay behaviour changes (REVIEW.md rule 5):
     Cite verified sources (`RW 0x...`, `BFME2 0x...`, `Open-BFME/BFME2-Rebuild` / `Open-BFME-1` file, or Zero Hour).
     Keep target facts, donor facts, and inference apart. Never guess or fabricate addresses.
     For Enhanced-only logic/scaling changes, document the intentional divergence (`Enhanced-only: <reason>`), confirm Original behaviour/hashes are untouched,
     and ensure the diff guards the behaviour behind the Enhanced simulation profile (`SimulationProfile::Uber` / `uber()`).
     Delete if not a gameplay change. -->

## How it was checked

<!-- What you ran locally:
     - Logic, data, state, and protocol fixes: name the test that fails without the fix (REVIEW.md rule 6).
     - Visual fixes: attach before/after captures to this PR description; never commit them.
     - Retail coverage (REVIEW.md rule 7): public CI has no game files, so retail tests SKIP there. State explicitly which retail tests or in-game checks you ran with ROTWK_INSTALL/BFME2_INSTALL set (or state clearly that no retail tests were run locally). -->

## Checklist

- [ ] Ran the commit gate (`python3 tools/precommit.py`) on staged changes.
- [ ] Ran the public tree audit (`python3 tools/release/pr_audit.py --tree $(git write-tree)`).
- [ ] Ran Círdan's deterministic checks locally on the committed branch before pushing (`python3 services/cirdan/cirdan.py review --no-llm --repo . --base origin/main --head HEAD`).
- [ ] New things have files of their own, not entries in legacy shared lists ("Where new things go" in `AGENTS.md` / `CONTRIBUTING.md`).
- [ ] No game files: nothing from the games' installs (`.big`, `.w3d`, `.dds`, `.tga`, `.wav`, `.mp3`, `.map`, `.str`, `.csf`, `game.dat`, ...), nothing extracted or converted from them.
- [ ] No personal data: no local machine paths, no e-mail addresses, no logs of my install.
- [ ] I own and reviewed every line in this PR (including any AI-assisted code), stated any third-party source/licence below, and agree to publish it under GPL-3.0.
- [ ] If this fixes a regression, the description names what introduced it (`Regression from <sha or #PR>`).
