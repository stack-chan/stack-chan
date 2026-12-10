# Local pre-push checks

Install the hook from the repository root with:

    npm --prefix firmware run install-hook

Use the same Linux/WSL environment as CI: Node 22, installed firmware and web npm
dependencies, the pinned Moddable SDK and ESP-IDF, Emscripten, Linux simulator
dependencies, and Chromium for visual tests. See the setup action for versions.
The hook does not install dependencies or flash hardware.

The hook validates the checked-out commit against the remote OID supplied by Git.
Commit or stash work first. Pushing a different checked-out commit is rejected;
use its own clean worktree. New branches and unavailable remote OIDs use the
full suite, as do shared firmware/API changes and unclassified paths. Existing
branches use their actual remote-to-local tree diff, including deletions.
Branch deletions and tag pushes do not run this hook. GitHub CI remains required.

- Web source: web types, tests, editor artifact verification and build.
- Web tooling: also WASM build and visual browser checks.
- Standalone example MOD: firmware checks, XS tests, package tests, targeted MOD
  build, gallery generation and web verification.
- Shared firmware, API, workflow or unknown changes: the full suite, including
  both Linux smokes, native AVDS, WASM and all six release targets.

The first version deliberately runs the complete XS manifest suite for firmware
changes rather than assuming that a path substring captures transitive users.
The release checks catch the small original M5Stack partition as well as the
current CoreS3. Incremental builds are reused; clean generated build output when
switching toolchain or manifest mappings as described in AGENTS.md.

Run the whole gate manually from a clean checkout:

    node firmware/scripts/preflight.mjs --all

Preview the plan without running checks:

    node firmware/scripts/preflight.mjs --all --dry-run

To reproduce an individual group (for example an XS failure):

    node firmware/scripts/preflight.mjs --check xs

A failed command or unavailable prerequisite blocks the push. CI also checks
additional conditions (including clean checkout, sanitizer runs, dependency
audit, packaging and deployment); this hook is not a replacement for Actions.
The ESP-IDF C++ quality gate is not present on this develop baseline and is
outside this initial integration.
