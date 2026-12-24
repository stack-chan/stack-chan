#!/usr/bin/env bash
set -euo pipefail

# Lefthook script jobs receive stdin even when all changed files were deleted.
exec node firmware/scripts/preflight.mjs --hook "$@"
