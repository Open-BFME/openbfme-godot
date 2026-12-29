# Círdan the Shipwright

OpenBFME's own pull-request reviewer: a self-hosted GitHub App (`services/cirdan/`) that
replaced the former hosted Greptile and Macroscope bots. It carries the Jonwil review method
from the BFME2 decomp campaign into this repository: builders produce a verified commit, a
read-only adversarial reviewer grades it before heavy CI or maintainer review, and anything
that needs slop to pass is hard-stopped and recorded instead of forced.

## The method, mapped

| BFME2 campaign (Jonwil gate) | Círdan (this repository) |
|---|---|
| `REVIEW.md` R1–R9 + J1 smell test | `REVIEW.md` rules 1–6 and 8 + Do-not-report list, enforced by the system prompt and deterministic checks (rule 7 is checked via the PR template and maintainer review) |
| Local `precheck.py` must exit 0 with zero regressions and Proven references | Deterministic core (`editions`, `golden-pins`, `determinism`, `sources`, `proof`, `game-files`) plus `tools/precommit.py` stays the commit gate; a review with missing coverage is `INCOMPLETE`, never `PASS` |
| Independent reviewer, verdict codes, required fixes | Per-check LLM agents (`correctness`, `golden-pins`, `edition-impact`) returning validated JSON findings; verdict `PASS` / `FAIL <rules>` / `INCOMPLETE` |
| Hard-stop rule: no hacks, casts, or profile tricks to force a match | Same: findings demand the clean fix (named members, `offsetof`, typed fields); the bot never edits the PR |
| Structured handoff and commit evidence | Summary comment with fingerprints, provenance, and suppressed-count; commit/PR evidence stays the author's job |

## How Círdan runs in production

- **Automatic triggers (all PRs, including external forks):** Círdan runs on `pull_request`
  events (`opened`, `reopened`, `synchronize`, `ready_for_review`), posts deduped inline
  findings (`COMMENT` review), upserts its summary comment, and reports the `Cirdan review`
  check run (`conclusion: neutral`; Círdan never submits a GitHub PR approval).
- **Manual re-run:** Maintainers and repository collaborators (`OWNER`, `MEMBER`,
  `COLLABORATOR`) can comment `/cirdan review` on a PR to re-run it on the current head.
- **CI gate (`Cirdan review gate`):** `.github/workflows/pr.yml` runs `gate` (commit gate, workflow lint, public tree audit, and gate Python tests) in parallel with `Cirdan review gate`, which polls `Cirdan review` before starting heavy C++ builds. A `FAIL` verdict fails `Cirdan review gate` (and the aggregate `CI` check) until resolved; `PASS`, `INCOMPLETE`, or a 240s poll timeout allow the remaining CI jobs to proceed. A review that waits for its turn (`QUEUED`) can take longer than that, so read its verdict before merging by hand.
- **Load:** the server runs two reviews at once (`CIRDAN_MAX_PARALLEL`); the others wait. A review cut off by a restart is closed as `INCOMPLETE`; comment `/cirdan review` to run it again.
- **Auto-merge policy:** When `CIRDAN_AUTO_MERGE` is enabled on the server, Círdan enables
  GitHub auto-merge (or merges immediately if the PR is already clean) **only** on open,
  non-draft PRs authored by trusted repository members (`OWNER`, `MEMBER`, `COLLABORATOR`)
  when coverage is `complete` with zero findings. **External fork PRs never auto-merge** —
  they are still reviewed by Círdan, and a maintainer always reviews and merges them.
- **Local deterministic check:** Contributors can run Círdan's deterministic checks locally
  after committing and before pushing (`--head HEAD` diffs committed commits, not uncommitted staged edits):
  `python3 services/cirdan/cirdan.py review --no-llm --repo . --base origin/main --head HEAD`

## Active rules and checks (`.cirdan/config.json`)

| Check / Rule | Scope | What it checks |
|---|---|---|
| Deterministic rules | `engine/src/**`, `engine/tests/**`, `**` | `editions`, `golden-pins`, `determinism`, `sources`, `proof`, `game-files` (`REVIEW.md` rules 1–6 and 8) |
| `correctness` (LLM) | `engine/src/**`, `engine/tests/**`, `godot/**`, `launcher/**`, `services/**`, `tools/**`, `.github/**`, `.cirdan/**` | Real bugs and `REVIEW.md` rules 1–5 and 8 on the full diff (`max_calls_per_pr: 10`) |
| `golden-pins` (LLM) | `engine/tests/**`, `engine/src/GameLogic/**`, `engine/src/GameNetwork/**` (triggered when `.hashes` change) | Verifies golden pin updates match the gameplay change (`max_comments: 1`, `max_calls_per_pr: 3`) |
| `edition-impact` (LLM) | `engine/src/**` (`skip_unchanged`, see below) | Cross-edition impact across BFME1, BFME2, and RotWK (`max_calls_per_pr: 6`) |

Every check reads the pull request's own diff, never what its author merged in from the target branch. A check
with `skip_unchanged` does not ask the model again while its prompt, the pull request's description and its part
of the diff are byte for byte what it last passed: merging `main` costs an attempt only when `main` changed the
same files. A check that failed, was cut off or had findings has not passed and reads everything again, and so
does a second `/cirdan review` of the same commit.

One check reads at most `max_diff_chars` characters (300,000), prompt and description included. Files that do not
fit are left out whole and the review is `INCOMPLETE` (`truncated_files`); running it again does not change that, the
pull request has to be split or a maintainer reviews and merges it.

## Security model

- **Policy is trusted-deployment state.** `.cirdan/` is read from the server's own checkout
  (`CIRDAN_POLICY_ROOT`), never from the PR head; prompt paths cannot escape `.cirdan/`
  (traversal and symlink escapes are refused) and the config schema is validated before any
  check runs.
- **The diff and PR text are untrusted data.** They are capped, chunked by whole files, sent
  only for files in a check's scope (ignored paths never reach the model), and the system
  prompt forbids following instructions inside them. Model output is schema-validated (rule
  allowlists, added-line locations, bounded lengths) and escaped before publication; forged
  markers and mentions are neutralised.
- **Webhook & delivery hardening.** Webhooks are HMAC-verified, delivery IDs are persisted
  and replayed deliveries refused, bodies are size-bounded, and the installation must be on
  the repo allowlist when configured. Logs hold outcome codes only.
- **Incomplete coverage is a first-class result.** A model failure, malformed output,
  truncation, or missing credentials yields `INCOMPLETE` with valid partial findings retained
  — never a silent `PASS`.

## Non-goals

- Submitting GitHub PR approvals (Círdan always uses `COMMENT` reviews and `neutral` check
  runs; `never_approve` is hardcoded).
- Auto-merging external fork pull requests (maintainers always review and merge those).
- Editing the PR branch (findings are advice with the clean fix named).
- Replacing `tools/precommit.py` or the public CI checks; Círdan reviews judgement calls,
  while the commit gate and `pr_audit.py` own byte-level and policy refusals.
