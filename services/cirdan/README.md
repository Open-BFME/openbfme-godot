# Círdan the Shipwright — OpenBFME's own PR reviewer

Círdan replaces the hosted Greptile and Macroscope bots for this repository
with a self-hosted implementation, following the Jonwil review method from
the BFME2 decomp campaign: an adversarial, read-only reviewer that judges
only the changed lines, applies `REVIEW.md` strictly, and returns a verdict
with rule codes. Design and parity mapping: `docs/CIRDAN.md`.

- Deterministic checks ported 1:1 from `.greptile/config.json` (editions,
  golden pins, determinism) and the `.macroscope` check-run agents
  (correctness, Golden Pins, Edition Impact), now in `.cirdan/`.
- An LLM pass runs the same check prompts adversarially over the diff via either
  an OpenAI-compatible HTTP endpoint (`CIRDAN_LLM_BACKEND=openai`) or a read-only
  OpenCode CLI agent (`CIRDAN_LLM_BACKEND=opencode`, with `edit`/`write`/`bash`
  denied and optional disposable PR tree snapshots via `CIRDAN_REPO_CACHE`). The
  diff is untrusted data: it is never executed and the prompt forbids following
  instructions inside it.
- Advice only. Círdan never approves a pull request (`.macroscope/approvability.md`
  policy, kept): it posts a `COMMENT` review with deduped inline findings, an
  upserted summary comment, and a neutral check run. A maintainer decides.

Files: `cirdan.py` (core: config, diff parser, deterministic checks, LLM
pass, verdict/payloads, webhook verification, local CLI), `serve.py`
(stdlib HTTP server + GitHub App client), `test_cirdan.py` / `test_serve.py`
(fake LLM/GitHub; no network).

## Configuration

| Variable | Value |
|---|---|
| `CIRDAN_WEBHOOK_SECRET` | GitHub App webhook secret |
| `CIRDAN_APP_ID` | GitHub App id |
| `CIRDAN_APP_PRIVATE_KEY_PATH` | PEM private key for the App (RS256) |
| `CIRDAN_APP_SLUG` | App slug; the bot login is `<slug>[bot]` (default `cirdan[bot]`) |
| `CIRDAN_LLM_API_KEY` (or `OPENAI_API_KEY`) | LLM key. Without it the semantic pass is skipped and reviews report INCOMPLETE coverage, never a false PASS |
| `CIRDAN_LLM_BASE_URL` | OpenAI-compatible base URL (default `https://api.openai.com/v1`); HTTPS required except localhost (`CIRDAN_ALLOW_INSECURE_LLM=1` overrides for a trusted local endpoint) |
| `CIRDAN_LLM_BACKEND` | `openai` (default) or `opencode` (read-only `opencode run` agent) |
| `CIRDAN_OPENCODE_BIN` | Path to `opencode` binary when `CIRDAN_LLM_BACKEND=opencode` (default `opencode`) |
| `CIRDAN_REPO_CACHE` | Optional bare-mirror cache directory for disposable hook-free PR snapshots under OpenCode |
| `CIRDAN_MAX_PARALLEL` | How many reviews run at once (default `2`); the others show QUEUED until it is their turn |
| `CIRDAN_MODEL` / `CIRDAN_MODEL_<CHECK>` | Default / per-check model override |
| `CIRDAN_ALLOWED_REPOS` | Comma-separated `owner/repo` allowlist; empty = any installation repo |
| `CIRDAN_DB` | sqlite state path (deliveries, what each PR's checks last passed, per-PR budgets, unfinished check runs; default `services/cirdan/.state/cirdan.db`, gitignored) |
| `CIRDAN_POLICY_ROOT` | Trusted checkout holding `.cirdan/` policy (default `.`) |
| `CIRDAN_HOST` / `CIRDAN_PORT` | Listen address (default `127.0.0.1:8000`; put HTTPS in front) |

Policy is loaded only from the trusted policy root. A pull request cannot
change its own review rules: `.cirdan/` is read from the deployment
checkout, prompt paths must stay inside `.cirdan/`, and the config schema is
validated before any check runs.

## Deploy (GitHub App)

1. Create a GitHub App (own the shipyard, not GitHub's): permissions
   *Pull requests: read & write*, *Contents: read*, *Checks: write*,
   *Metadata: read*; subscribe to `pull_request` and `issue_comment`.
   Webhook URL: `https://your-host/webhook`, secret as above.
2. Install the App on this repository.
3. Run the server (behind an HTTPS reverse proxy):

   ```sh
   python3 -m venv .venv && .venv/bin/pip install -r services/cirdan/requirements.txt
   CIRDAN_WEBHOOK_SECRET=... CIRDAN_APP_ID=... CIRDAN_APP_PRIVATE_KEY_PATH=... \
   CIRDAN_LLM_API_KEY=... CIRDAN_MODEL=gpt-6.1-sol CIRDAN_POLICY_ROOT=/path/to/trusted/checkout \
   CIRDAN_ALLOWED_REPOS=Open-BFME/openbfme-godot \
     .venv/bin/python services/cirdan/serve.py --host 127.0.0.1 --port 8000
   ```

   `GET /healthz` answers `{"ok": true}`. Logs hold delivery ids and outcome
   codes only — never payloads, diffs, tokens, or secrets.

Triggers: `pull_request` opened/reopened/synchronize/ready-for-review, and
the `/cirdan review` command in a PR comment. Reviews are bound to the exact
head SHA fetched; already-posted findings (verified by bot authorship) are
not re-posted.

Reviews live in the server's memory. A review that a crash or restart cuts off
is closed as INCOMPLETE on the next start; comment `/cirdan review` to run it
again.

## Local CLI

```sh
python3 services/cirdan/cirdan.py review --repo . --base origin/main --head HEAD
python3 services/cirdan/cirdan.py review --no-llm --json /tmp/cirdan.json
```

Exit codes: 0 PASS, 1 findings (FAIL verdict), 2 INCOMPLETE coverage,
3 operational error. `--policy-root` defaults to the repo top level for
local self-review; the server always passes the deployment root.

Tests: `python3 -m unittest services/cirdan/test_cirdan.py services/cirdan/test_serve.py`
(needs `cryptography` only for the token-minting test, which skips without it).

## Migration

`.greptile/` and `.macroscope/` have been removed now that Círdan replaces
them as the repository's PR reviewer (see `docs/CIRDAN.md`).
