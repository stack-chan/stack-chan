# Local pre-push checks

Install the hook from the repository root with:

    npm --prefix firmware/ports/moddable run install-hook

Use the same Linux/WSL environment as CI: Node 22, installed firmware and web npm
dependencies, the pinned Moddable SDK and ESP-IDF, Emscripten, Linux simulator
dependencies, and Chromium for visual tests. See the setup action for versions.
The hook does not install dependencies or flash hardware.

The hook validates the checked-out commit against the remote OID supplied by Git.
Commit or stash work first. Pushing a different checked-out commit is rejected;
use its own clean worktree. New branches and unavailable remote OIDs use the
full suite, as do shared firmware/API changes and unclassified paths. Existing
branches use their actual remote-to-local tree diff, including deletions. When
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

- Web source: web types, tests, editor artifact verification and build.
- Web tooling: also WASM build and visual browser checks.
- Standalone example MOD: firmware checks, XS tests, package tests, targeted MOD
  build, gallery generation and web verification.
- Standalone hardware test CLI and its tests/docs (when the CLI and its test
  are present): pinned Biome, fast Node checks, the hardware-test and installer
  mock tests, and CLI help. The only `firmware/ports/moddable/package.json` exception is adding
  the exact `test:hardware` script and registering its test without other
  changes; dependency changes select full checks.
- Shared firmware, API, workflow or unknown changes: the full suite, including
  both Linux smokes, native AVDS, WASM and all six release targets.

The first version deliberately runs the complete XS manifest suite for firmware
changes rather than assuming that a path substring captures transitive users.
The release checks catch the small original M5Stack partition as well as the
current CoreS3. Incremental builds are reused; clean generated build output when
switching toolchain or manifest mappings as described in AGENTS.md.

Run the whole gate manually from a clean checkout:

    node firmware/ports/moddable/scripts/preflight.mjs --all

Preview the plan without running checks:

    node firmware/ports/moddable/scripts/preflight.mjs --all --dry-run

To reproduce an individual group (for example an XS failure):

    node firmware/ports/moddable/scripts/preflight.mjs --check xs

A failed command or unavailable prerequisite blocks the push. CI also checks
additional conditions (including clean checkout, sanitizer runs, dependency
audit, packaging and deployment); this hook is not a replacement for Actions.
The ESP-IDF C++ quality gate is not present on this develop baseline and is
outside this initial integration.
