#!/usr/bin/env bash
set -euo pipefail

firmware="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
scratch="$(mktemp -d "${TMPDIR:-/tmp}/stackchan-external-mod.XXXXXXXX")"
trap 'rm -rf -- "$scratch"' EXIT

create_project() {
  local project="$scratch/${scratch##*/}-$1"
  mkdir "$project"
  cp "$firmware/typings/mod/example.ts" "$project/mod.ts"
  node --input-type=module - "$project" "$firmware" "$1" <<'JS'
import { writeFileSync } from 'node:fs'
import { join } from 'node:path'
const [project, firmware, version] = process.argv.slice(2)
const include = version === 'current'
  ? [join(firmware, 'typings/mod/manifest.json')]
  : ['$(MODDABLE)/examples/manifest_mod.json', join(firmware, 'typings/voice-api/manifest.json')]
writeFileSync(join(project, 'manifest.json'), JSON.stringify({ include, modules: { mod: './mod' } }))
JS
  printf '%s\n' "$project/manifest.json"
}

cd "$firmware"
current="$(create_project current)"
legacy="$(create_project legacy)"
STACKCHAN_LIN_SMOKE_ARCHIVE_MANIFEST="$current" \
  STACKCHAN_LIN_SMOKE_EXPECT='[external-mod] setup ran' bash scripts/smoke-lin.sh
STACKCHAN_LIN_SMOKE_ARCHIVE_MANIFEST="$legacy" STACKCHAN_LIN_SMOKE_CLEAN=0 \
  STACKCHAN_LIN_SMOKE_EXPECT='[main] MOD host API incompatible' \
  bash scripts/smoke-lin.sh | tee "$scratch/legacy.log"

legacy_runtime_log="$(sed -n 's/^xsbug log: //p' "$scratch/legacy.log")"
if ! grep -Fq '[main] app behaviors ready' "$legacy_runtime_log" \
    || grep -Fq '[external-mod] setup ran' "$legacy_runtime_log"; then
  echo 'A legacy archive executed on the new host, or the default app did not start' >&2
  exit 1
fi
