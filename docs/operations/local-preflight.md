# Local pre-push checks

Install the hook from the repository root with:

    npm --prefix firmware/ports/moddable run install-hook

Use Node 22.14 or later, Bash, Git and a C++20 g++. On POSIX systems the
interactive hardware CLI test also needs `python3` with pseudo-terminal support.
Install the locked npm dependencies in `firmware/ports/moddable` and `web`.
The default hook does not install tools, flash devices or require an embedded SDK.

## What runs on push

- ESP-IDF changes run host syntax checks for the live exchange and neck motion
  fixtures. These cannot compile arbitrary IDF components. CI builds the CoreS3 host.
- Moddable changes run Biome, the test project's TypeScript check without
  emission, manifest and module structure tests, runner completion tests,
  hardware CLI tests and installer mocks.
- Web changes run the type check, editor artifact checks, editor tests and gallery archive tests.
- Mixed changes combine these groups. Shared code, partition maps, unknown
  paths, new branches and unavailable comparison objects run all three groups.
- Ordinary Markdown, case and schematics changes skip local builds. CI selects
  the relevant CAD and schematic jobs.

The hook validates the checked-out commit against the remote OID supplied by Git.
Commit or stash work first. Pushing a different checked-out commit is rejected;
use its own clean worktree. Existing branches use their actual remote-to-local tree diff, including deletions. When
an existing same-repository GitHub PR has merged its verified current target,
preflight may instead include both the old PR’s changes and the updated PR’s
changes, excluding only changes already on the target. It verifies the open PR’s
head with the push’s old OID and the target’s advertised OID, and checks that
both are ancestors of the local head. The current target must also contain the
PR’s recorded base SHA (which GitHub may lag). Only `develop` and `main` are
eligible: both the Build and Bundle hosted workflows must have succeeded for
the exact target SHA (push runs), including successful firmware/XS, smoke, web
and release jobs, not merely a green workflow with skipped jobs. The hook
rechecks this evidence after local
checks and rejects a stale selection. If GitHub CLI or any evidence is
unavailable, it uses the original remote-to-local diff. No target branch is guessed; forks, new branches and unverifiable ancestry
retain the previous conservative behavior.
Branch deletions and tag pushes do not run this hook. GitHub CI remains required.

## Run the previous checks

Set `STACKCHAN_PREFLIGHT=full` for a push to restore the previous change-aware
selection. This includes six release builds for a new branch. Use Linux or WSL
with the pinned Moddable and ESP-IDF SDKs, Emscripten, simulator dependencies
and Chromium. See the setup action for versions.

Run the whole gate manually from a clean checkout:

    node firmware/ports/moddable/scripts/preflight.mjs --all

Preview the plan without running checks:

    node firmware/ports/moddable/scripts/preflight.mjs --all --dry-run

To reproduce an individual group (for example an XS failure):

    node firmware/ports/moddable/scripts/preflight.mjs --check xs

A failed command or unavailable prerequisite blocks the push. CI also checks
additional conditions (including clean checkout, sanitizer runs, dependency
audit, packaging and deployment); this hook is not a replacement for Actions.

## Require the PR gate before rollout

Bundle runs on every pull request. It compares the merge candidate with its
first parent after checking both parent SHAs. It calls Build, CoreS3, Avatar
DSL, SolidCraft, schematics and release validation as needed. The `PR quality`
job requires success for each selected check and an explicit skip for every
other check. A documentation-only PR still reports this job. Push workflows
retain their release and deployment jobs.

To enforce the gate, an administrator must require pull requests and
the `PR quality` status from GitHub Actions on develop and main. Require the
branch to be up to date. Keep other required reviews and checks. Confirm
that a failing candidate cannot merge and a docs-only candidate reports
success. Until enforcement is active, a red job alone cannot prevent a merge.
Review workflow and classifier edits as part of the PR.

## Measure the first 30 days

For a local audit, record one JSON line per attempt outside the checkout.
Keep only date, HEAD SHA, selected groups, elapsed milliseconds, exit code
and a manually assigned cause (product, tooling, environment or unknown).
Exclude command output and remote URLs. Keep at most 500 records and remove
records after 30 days. The hook does not collect or upload this data.
