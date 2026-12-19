# Círdan the Shipwright

OpenBFME's own pull-request reviewer: a self-hosted GitHub App that replaces
the hosted Greptile and Macroscope bots. It carries the Jonwil review method
from the BFME2 decomp campaign into this repository: builders produce a
verified commit, a read-only adversarial reviewer grades it before it ever
reaches a maintainer, and anything that needs slop to pass is hard-stopped
and recorded instead of forced.

## The method, mapped

| BFME2 campaign (Jonwil gate) | Círdan (this repository) |
|---|---|
| `REVIEW.md` R1–R9 + J1 smell test | `REVIEW.md` rules 1–8 + Do-not-report list, enforced by the system prompt and deterministic checks |
| Local `precheck.py` must exit 0 with zero regressions and Proven references | Deterministic core (editions, golden pins, determinism, sources, proof, game files) plus `tools/precommit.py` stays the commit gate; a review with missing coverage is INCOMPLETE, never PASS |
| Independent reviewer, verdict codes, required fixes | Per-check LLM agents (correctness, Golden Pins, Edition Impact) returning validated JSON findings; verdict `PASS`/`FAIL <rules>`/`INCOMPLETE` |
| Hard-stop rule: no hacks, casts, or profile tricks to force a match | Same: findings demand the clean fix (named members, `offsetof`, typed fields); the bot never edits the PR |
| Structured handoff and commit evidence | Summary comment with fingerprints, provenance and suppressed-count; commit/PR evidence stays the author's job |

## Parity with the SaaS bots

| Old bot config | Círdan home |
|---|---|
| `.greptile/config.json` rule `editions` (high, `engine/src/**`) | `.cirdan/config.json` rule `editions` + `edition-impact` check |
| `.greptile/config.json` rule `golden-pins` (high) | rule `golden-pins` + `golden-pins` check |
| `.greptile/config.json` rule `determinism` (high, GameLogic/GameNetwork) | rule `determinism` (deterministic SimMath/clock scan; the rest of rule 4 is semantic) |
| `.macroscope/correctness/correctness.md` (rules 1–5, 8 + real bugs) | `correctness` check, `allowed_rules` limited to those ids |
| `.macroscope/check-run-agents/golden-pins.md` (gpt-6.1-terra, budget 1/3, ≤1 comment, `All clear`) | `golden-pins` check: hashes trigger, `max_comments: 1`, `max_calls_per_pr: 3`, exact-`All clear` clean response accepted |
| `.macroscope/check-run-agents/edition-impact.md` (gpt-6.1-sol, budget 2/6, incremental) | `edition-impact` check: incremental compare diff from the last reviewed head, `max_calls_per_pr: 6`, `engine/src/**` scope, thirdparty excluded |
| `.macroscope/approvability.md` (no automatic approval) | Hardcoded: review event is always `COMMENT`, check conclusion always `neutral`; `never_approve` in config |

Rollout: run Círdan in shadow (its comments are advice; maintainers still
decide) alongside the SaaS bots until its findings match theirs on real PRs — definitional misses and false positives recorded here — then delete
`.greptile/` and `.macroscope/` and uninstall the apps in one follow-up PR.
Until that PR, a PR should name which bot reviewed it; never let both bots
comment silently on the same finding.

## Security model

- Policy is trusted-deployment state. `.cirdan/` is read from the server's
  own checkout (`CIRDAN_POLICY_ROOT`), never from the PR head; prompt paths
  cannot escape `.cirdan/` (traversal and symlink escapes are refused) and
  the config schema is validated before any check runs.
- The diff and PR text are untrusted data. They are capped, chunked by whole
  files, sent only for files in a check's scope (ignored paths never reach
  the model), and the system prompt forbids following instructions inside
  them. Model output is schema-validated (rule allowlists, added-line
  locations, bounded lengths) and escaped before publication; forged
  markers and mentions are neutralised.
- Webhooks are HMAC-verified, delivery ids are persisted and replayed
  deliveries refused, bodies are size-bounded, and the installation must be
  on the repo allowlist when one is configured. Logs hold outcome codes
  only.
- Incomplete coverage is a first-class result. A model failure, malformed
  output, truncation, or missing credentials yields INCOMPLETE with the
  valid partial findings retained — never a silent PASS.

## Non-goals

- Approving or merging anything (maintainers decide, per `CONTRIBUTING.md`).
- Editing the PR branch (findings are advice with the clean fix named).
- Replacing `tools/precommit.py` or the public CI checks; Círdan reviews
  judgement calls, the gate owns byte-level refusals.
