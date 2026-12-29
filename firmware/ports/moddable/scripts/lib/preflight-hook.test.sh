#!/usr/bin/env bash
set -euo pipefail

# Run from firmware/, as in CI. Exercise the installed Lefthook version
# against a real local remote, without invoking expensive firmware builds.
firmware="$(pwd)"
root="$(cd ../../.. && pwd)"
export PATH="$firmware/node_modules/.bin:$PATH"
command -v lefthook >/dev/null
unset LEFTHOOK LEFTHOOK_EXCLUDE LEFTHOOK_INCLUDE
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
export PREFLIGHT_CAPTURE="$tmp/stdin"
export PREFLIGHT_STATUS=1
export PREFLIGHT_REMOTE="$tmp/remote.git"

git init --bare -b main "$tmp/remote.git"
git init -b main "$tmp/work"
cd "$tmp/work"
git config user.name 'Preflight Test'
git config user.email 'preflight@example.invalid'
git config commit.gpgsign false
git config core.hooksPath "$tmp/work/.git/hooks"
git remote add origin "$tmp/remote.git"

mkdir -p .lefthook/pre-push firmware/ports/moddable/scripts
cp "$root/lefthook.yml" lefthook.yml
cp "$root/.lefthook/pre-push/preflight.sh" .lefthook/pre-push/preflight.sh
cat > firmware/ports/moddable/scripts/preflight.mjs <<'JS'
import { readFileSync, writeFileSync } from 'node:fs'
import assert from 'node:assert/strict'
assert.deepEqual(process.argv.slice(2), ['--hook', 'origin', process.env.PREFLIGHT_REMOTE])
writeFileSync(process.env.PREFLIGHT_CAPTURE, readFileSync(0))
process.exitCode = Number(process.env.PREFLIGHT_STATUS)
JS
printf 'delete this file\n' > remove-me.txt
git add .
git commit -m initial
git push -u origin main
before="$(git rev-parse HEAD)"

git rm remove-me.txt
git commit -m deletion
after="$(git rev-parse HEAD)"

# A linked worktree's hooks receive GIT_DIR for the pushing repository.
# Build a web-only update whose checks must use an independent Git repository.
git worktree add -b linked "$tmp/linked"
(
  cd "$tmp/linked"
  cp "$root/firmware/ports/moddable/scripts/preflight.mjs" firmware/ports/moddable/scripts/preflight.mjs
  mkdir -p firmware/ports/moddable/scripts/lib web/src web/editor
  cp "$root/firmware/ports/moddable/scripts/lib/check-scope.mjs" firmware/ports/moddable/scripts/lib/
  touch web/editor/example.test.mjs web/gallery-archives.test.mjs web/check-editor-artifacts.mjs
  echo '{"scripts":{"typecheck":"node typecheck.mjs"}}' > web/package.json
  cat > web/typecheck.mjs <<'JS'
import { execFileSync } from 'node:child_process'
import { writeFileSync } from 'node:fs'
writeFileSync(process.env.PREFLIGHT_FOREIGN_HEAD, execFileSync('git', ['-C', process.env.PREFLIGHT_FOREIGN_REPO, 'rev-parse', 'HEAD']))
JS
  git add .
  git commit -m 'prepare linked worktree'
  git push origin linked
  touch web/src/change.ts
  git add web/src/change.ts
  git commit -m 'change web source'
)
git worktree add -b plans "$tmp/plans" linked
(
  cd "$tmp/plans"
  script=firmware/ports/moddable/scripts/preflight.mjs
  head="$(git rev-parse HEAD)"
  zero=0000000000000000000000000000000000000000
  update() { printf 'refs/heads/plans %s refs/heads/linked %s\n' "$head" "$1"; }
  preview() { node "$script" --hook --dry-run; }
  expect() {
    local plan
    plan="$(preview | sed -n 's/^\[preflight\] //p' | paste -sd, -)"
    test "$plan" = "$1" || { echo "Expected $1, got $plan" >&2; exit 1; }
  }

  update "$zero" | expect cpp,moddable,web,Complete
  printf 'HEAD~0 %s refs/heads/linked %s\n' "$head" "$zero" | expect cpp,moddable,web,Complete
  if printf 'HEAD~1 %s refs/heads/linked %s\n' "$head" "$zero" | preview; then exit 1; fi
  if printf 'unknown %s refs/heads/linked %s\n' "$head" "$zero" | preview; then exit 1; fi
  update "$zero" | STACKCHAN_PREFLIGHT=full preview | grep 'build:release:takao_core2_sg90'
  node "$script" --all --dry-run | grep 'build:release:takao_core2_sg90'
  if printf 'HEAD %s refs/unknown/bad %s\n' "$head" "$zero" | preview; then exit 1; fi
  if printf 'HEAD %s refs/heads/linked %s\n' "$after" "$zero" | preview; then exit 1; fi
  touch untracked
  if update "$zero" | preview; then exit 1; fi
  rm untracked

  change() {
    before="$head"
    git add -A
    git commit -qm fixture
    head="$(git rev-parse HEAD)"
    update "$before" | expect "$1"
  }
  mkdir -p docs firmware/ports/esp_idf firmware/abi
  touch docs/info.md
  change 'No applicable checks'
  touch firmware/ports/esp_idf/main.cpp
  change cpp,Complete
  cpp_base="$head"
  mv firmware/ports/esp_idf/main.cpp web/src/moved.ts
  change cpp,web,Complete
  rm web/src/moved.ts
  change web,Complete
  touch firmware/ports/moddable/mod.js
  change moddable,Complete
  { update "$cpp_base"; update "$before"; } | expect cpp,moddable,Complete
  touch firmware/abi/test.h
  change cpp,moddable,web,Complete
  touch unknown
  change cpp,moddable,web,Complete
)
lefthook install

# The only outgoing file has been deleted. The script must still receive the
# actual ref-update stream and its non-zero status must prevent the push.
if git push origin main; then
  echo 'Expected the deletion-only push to fail' >&2
  exit 1
fi
expected="refs/heads/main $after refs/heads/main $before"
grep -Fx "$expected" "$PREFLIGHT_CAPTURE"
test "$(git --git-dir="$tmp/remote.git" rev-parse refs/heads/main)" = "$before"

export PREFLIGHT_STATUS=0
git push origin main
test "$(git --git-dir="$tmp/remote.git" rev-parse refs/heads/main)" = "$after"
echo 'Deletion-only push hook: passed'

if command -v cygpath >/dev/null; then tmp="$(cygpath -m "$tmp")"; fi
export PREFLIGHT_FOREIGN_REPO="$tmp/remote.git"
export PREFLIGHT_FOREIGN_HEAD="$tmp/foreign-head"
git -C "$tmp/linked" push origin linked
test "$(cat "$PREFLIGHT_FOREIGN_HEAD")" = "$after"
echo 'Linked worktree push uses the dependency repository: passed'
