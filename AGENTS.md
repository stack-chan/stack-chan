# AGENTS.md

This file provides repository-wide guidance for coding agents working in this repository.

## Project Overview

Stack-chan is an M5Stack-embedded robot with two actively maintained firmware ports:

- **Moddable port** (`firmware/ports/moddable/`): TypeScript/JavaScript firmware on the Moddable SDK.
- **ESP-IDF C++ port** (`firmware/ports/esp_idf/`): C++ host and WebAssembly MOD SDK (`firmware/sdk/`, `firmware/abi/`, `firmware/runtime/`, `firmware/packages/`) for CoreS3.

Shared modules live under `firmware/core/`, 3D-printable cases under `case/`, PCB designs under `schematics/`, and browser tools under `web/`.

## Port Commands and Docs

Run Moddable npm commands from `firmware/ports/moddable/` (there is no `package.json` at `firmware/`). See each port's README for full setup, target, build, flash, and test commands:

- Moddable port: `firmware/ports/moddable/README.md` (docs index: `firmware/ports/moddable/docs/README.md`)
- ESP-IDF C++ port: `firmware/ports/esp_idf/README.md` and `firmware/sdk/README.md` (docs index: `firmware/ports/esp_idf/docs/README.md`)

### Moddable Build Output Contract

- Use the repository npm scripts from `firmware/ports/moddable/` instead of invoking `mcconfig`, `mcrun`, or `mcpack` directly. The wrappers supply the managed Moddable `-o` argument.
- Normal host, MOD, and test builds write programs to `firmware/ports/moddable/dist/bin/` and intermediate files to `firmware/ports/moddable/dist/tmp/`. Do not edit or commit `dist/`.
- The host application name is always `stack-chan-host`.
- Use one build configuration per target. Run `npm run clean` explicitly or use a separate worktree when switching configuration.
- Do not pass a custom `-o`, `--target`, or `npm_config_target`; the firmware wrappers reject generic overrides so platform and application manifests stay paired.
- `npm run bundle` builds every release target under `firmware/ports/moddable/dist/`, stages validated artifacts in `firmware/ports/moddable/dist/bundle-targets/`, and writes the assembled bundle under `firmware/ports/moddable/host/app/`.
- `npm run mod` builds an archive with `mcrun -t build` and flashes the device's `xs` partition with `esptool`.

## Git Hooks

Uses lefthook for pre-commit and pre-push hooks (run from `firmware/ports/moddable/`):

- Install: `npm run install-hook` / Uninstall: `npm run uninstall-hook`
- Install the hook in each development clone or worktree before pushing. Push only a clean checked-out commit; do not bypass the pre-push gate.
- Pre-push runs the change-aware preflight using the remote and local OIDs supplied by Git. See [local pre-push checks](docs/operations/local-preflight.md).

## Testing Approach

- Co-locate Moddable tests under `firmware/ports/moddable/host`, `firmware/ports/moddable/mods`, or the target platform directory. Keep shared-code tests under `firmware/core/` and C++ SDK/host tests under `firmware/sdk/tests/` and `firmware/ports/esp_idf/tests/`.
- Moddable test modules use `manifest.test.json`; consolidate cheap constructor smokes into shared manifests (`firmware/ports/moddable/host/modules/__tests__/module-smoke`, `firmware/ports/moddable/host/modules/ai/__tests__/dialogue-smoke`) because each manifest pays a full `mcconfig` build.
- Node.js unit tests live next to pure helpers and run via `npm run test:unit` from `firmware/ports/moddable/`.
- Prefer XS-driven Moddable tests for platform behavior (Piu, Timer, drivers) and Node.js tests for pure logic.
- Tests must verify observable behavior or relational invariants.

Do not:

- Read production source as text merely to assert exact constants, configuration values, code fragments, or regular-expression matches.
- Add tests that fail on a legitimate implementation-literal change without detecting a behavioral or architectural regression.

It is valid to:

- Parse generated artifacts or manifests and validate their schema.
- Compare independently maintained files or dynamically discovered entries.
