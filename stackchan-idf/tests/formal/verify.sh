#!/usr/bin/env bash
set -eu
here=$(cd "$(dirname "$0")" && pwd)
project=$(cd "$here/../.." && pwd)
evidence=$(mktemp -d "${TMPDIR:-/tmp}/stackchan-formal-XXXXXXXX")
echo "Evidence: $evidence"
tool=${ESBMC:-esbmc}
version=$("$tool" --version)
if [[ "$version" != "ESBMC version 8.8.0 "* ]]; then
    echo "Expected ESBMC 8.8.0; found $version" >&2
    exit 2
fi
printf '%s\n' "$version" > "$evidence/version.txt"
if revision=$(git -C "$project" rev-parse HEAD 2>/dev/null); then
    echo "$revision" >> "$evidence/version.txt"
elif command -v git.exe >/dev/null; then
    (cd "$project" && git.exe rev-parse HEAD) >> "$evidence/version.txt"
fi

# Preserve solver logs even when a property or tool fails.
check() {
    local id=$1 source=$2 unwind=$3
    shift 3
    local rc=0
    "$tool" "$project/tests/formal/$source" \
        -I "$project/../abi/include" -I "$project/../core/include" -I "$project/sdk/core/include" \
        --std c++17 --unwind "$unwind" --timeout 100s "$@" > "$evidence/$id.log" 2>&1 || rc=$?
    if [[ $rc == 0 ]] && grep -qx 'VERIFICATION SUCCESSFUL' "$evidence/$id.log"; then
        echo "PASS $id"
        return 0
    fi
    if grep -qx 'VERIFICATION FAILED' "$evidence/$id.log"; then
        echo "FAIL $id"
        grep -A3 'Violated property:' "$evidence/$id.log"
        return 1
    fi
    tail -10 "$evidence/$id.log" >&2
    return 2
}

case "${1:-check}" in
    check)
        status=0
        check audio audio_preview.cpp 330 || exit $?
        check camera camera_frame.cpp 4 || exit $?
        check rollback scope.cpp 4 || exit $?
        check rfid rfid_write.cpp 34 || exit $?
        check screen screen_session.cpp 4 || exit $?
        check late-acquire scope.cpp 4 -DCHECK_LATE_ACQUIRE || status=$?
        "${CXX:-c++}" -std=c++17 -Wno-attributes \
            -I "$project/../abi/include" -I "$project/../core/include" -I "$project/sdk/core/include" \
            "$here/scope_native.cpp" -o "$evidence/scope-native"
        native=0
        "$evidence/scope-native" > "$evidence/native.log" 2>&1 || native=$?
        cat "$evidence/native.log"
        if [[ $native != "$status" ]]; then
            echo "Native replay and bounded check disagree; inspect evidence" >&2
            exit 2
        fi
        exit "$status"
        ;;
    controls)
        clean=$project
        scratch=$(mktemp -d)
        trap 'rm -rf -- "$scratch"' EXIT
        project=$scratch/stackchan-idf
        mkdir -p "$project/packages/default_behavior" "$project/sdk/core" "$project/tests"
        mkdir -p "$scratch/host/drivers/rfid" "$scratch/host/runtime"
        cp "$clean/../host/runtime/main_event.hpp" "$scratch/host/runtime/"
        cp -R "$clean/../abi" "$scratch/"
        cp -R "$clean/../core" "$scratch/"
        cp -R "$clean/sdk/core/include" "$project/sdk/core/"
        cp "$clean/../host/drivers/rfid/type2.hpp" "$scratch/host/drivers/rfid/"
        cp -R "$here" "$project/tests/formal"
        header=packages/default_behavior/volume_settings.hpp
        cp "$clean/$header" "$project/$header"
        # Mutate only private copies; reject a stale mutation anchor.
        python3 - "$project" <<'PY'
from pathlib import Path
import sys
root = Path(sys.argv[1])
edits = [
    ("packages/default_behavior/volume_settings.hpp", "if (playing_)\n            ctx.audio.speaker.runtime.abortPlayback();", "ctx.audio.speaker.runtime.abortPlayback();"),
    ("sdk/core/include/stackchan/mod.hpp", "if (status.isOk()) info.token = 0;", "info.token = 0;"),
    ("sdk/core/include/stackchan/mod.hpp", "            cleanup(opened.value());", "            /* rollback omitted */"),
    ("../host/drivers/rfid/type2.hpp", "if (!tag.writePage(4, empty))", "if (false)"),
]
for filename, old, new in edits:
    path = root / filename
    content = path.read_text()
    if content.count(old) != 1:
        sys.exit(f"Review mutation anchor in {filename}")
    path.write_text(content.replace(old, new))
PY
        expect_violation() {
            local id=$1 property=$2 rc=0
            shift 2
            check "$id" "$@" || rc=$?
            if [[ $rc != 1 ]] || ! grep -A3 'Violated property:' "$evidence/$id.log" | grep -Fq "$property"; then
                echo "Missing expected counterexample: $id" >&2
                exit 2
            fi
        }
        expect_violation audio-control 'Conversation can still record' audio_preview.cpp 330
        expect_violation camera-control 'Failed close must retain' camera_frame.cpp 4
        expect_violation rollback-control '!second.live' scope.cpp 4
        for guard in before after; do
            python3 - "$clean/sdk/core/include/stackchan/mod.hpp" "$project/sdk/core/include/stackchan/mod.hpp" "$guard" <<'PY'
from pathlib import Path
import sys
source, target = map(Path, sys.argv[1:3])
text = source.read_text()
old, new = {
    "before": ("if (state_ != State::open) return Opened::err(mapError(SC_UNAVAILABLE));", ""),
    "after": ("state_ == State::open ? own(cleanup, opened.value()) : Status::err(SC_UNAVAILABLE)", "own(cleanup, opened.value())"),
}[sys.argv[3]]
if text.count(old) != 1:
    sys.exit("Review acquisition lifetime guard")
target.write_text(text.replace(old, new))
PY
            property='Successful acquire must return a live resource'
            if [[ $guard == before ]]; then property='Closed scope must not call open'; fi
            expect_violation "scope-$guard-control" "$property" scope.cpp 4 -DCHECK_LATE_ACQUIRE
        done
        expect_violation rfid-control 'previous || empty || completeUri' rfid_write.cpp 34
        for event in touch timer 'pixel scroll' 'slider release'; do
            python3 - "$clean/../host/runtime/main_event.hpp" "$scratch/host/runtime/main_event.hpp" "$event" <<'PY'
from pathlib import Path
import sys
source, target = map(Path, sys.argv[1:3])
text = source.read_text()
event = sys.argv[3]
old = "owner != drawer->currentMain()" if event != "slider release" else "drawer->widgetSlider(owner, id)"
if text.count(old) != 1:
    sys.exit("Review source-session check in main_event.hpp")
if event == "slider release":
    changed = "drawer->widgetSlider((event & 128) ? drawer->currentMain() : owner, id)"
else:
    guard = {"touch": "!touch", "timer": "event != SC_WIDGET_TIMEOUT", "pixel scroll": "!scroll"}[event]
    changed = f"({old} && {guard})"
target.write_text(text.replace(old, changed))
PY
            expect_violation "screen-$event-control" "Stale $event reached replacement" screen_session.cpp 4
        done
        echo 'Detected all injected defects.'
        ;;
    *) echo "Usage: $0 [check|controls]" >&2; exit 2 ;;
esac
