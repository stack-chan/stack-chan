#!/usr/bin/env bash
set -eu

if [[ -n "$MANUAL_BASE" ]]; then
  base=$(git rev-parse --verify --end-of-options "$MANUAL_BASE^{commit}")
elif [[ -n "$PR_BASE" ]]; then
  base=$(git merge-base HEAD "$PR_BASE")
elif [[ -n "$PUSH_BASE" && ! "$PUSH_BASE" =~ ^0+$ ]]; then
  base=$(git rev-parse --verify --end-of-options "$PUSH_BASE^{commit}")
else
  base=$(git merge-base HEAD "origin/$DEFAULT_BRANCH")
  # Only a new ref can inherit the integration baseline. Require its published
  # tip strictly between the default fork point and HEAD to avoid losing work.
  integration=refs/remotes/origin/codex/stackchan-core-layout
  if [[ "$PUSH_BASE" == 0000000000000000000000000000000000000000 ]] &&
    tip=$(git rev-parse --verify --quiet "$integration^{commit}") &&
    [[ "$tip" != "$(git rev-parse HEAD)" ]] &&
    git merge-base --is-ancestor "$base" "$tip" &&
    git merge-base --is-ancestor "$tip" HEAD; then
    base=$tip
  fi
  if [[ "$base" == "$(git rev-parse HEAD)" ]]; then
    base=$(git rev-parse --verify --quiet HEAD^ || git hash-object -w -t tree /dev/null)
  fi
fi
printf '%s\n' "$base"
