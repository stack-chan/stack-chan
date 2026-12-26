---
name: verify-stackchan-resources
description: Check the Stack-chan C++ MOD SDK resource lifetime contracts after changes to volume preview, camera frame release, or ModScope cleanup. Use ESBMC for bounded checks and exercise closed-scope acquisition on Linux.
---

# Verify Stack-chan resource lifetimes

Start in the repository root on Linux x86-64 or WSL with Bash, Python 3 and a C++17 compiler. These checks use the checked-out guest and SDK headers. They need no board, network service, credentials or ESP-IDF checkout.

## Run

Use ESBMC 8.8.0. The tested Linux binary is in the [v8.8 release](https://github.com/esbmc/esbmc/releases/tag/v8.8). For a local installation:

```sh
dir="$HOME/.cache/stackchan-esbmc/v8.8"
mkdir -p "$dir"
curl -fLsS --retry 2 -o "$dir/linux.zip" https://github.com/esbmc/esbmc/releases/download/v8.8/esbmc-linux.zip
(cd "$dir" && echo '6ca6ea531ce680924145fd3058fc3a22a8485153dea0ccd7e4a213cf59da230a  linux.zip' | sha256sum -c - && unzip -oq linux.zip release/bin/esbmc)
export ESBMC="$dir/release/bin/esbmc"
```

```sh
bash firmware/ports/esp_idf/tests/formal/verify.sh check
bash firmware/ports/esp_idf/tests/formal/verify.sh controls
```

The first command runs the production checks and native replay. Exit 0 means all properties passed. A solver error or disagreement with the native replay requires investigation. Both commands print a fresh evidence directory with full logs. Set `TMPDIR` to an existing persistent directory to retain evidence across OS restarts.

The control command mutates temporary copies and exits 0 only after observing each named violation. Run the production check again after the controls.

## What the checks cover

The original resource checks come from `65c1d4fb`. The screen check was exercised on `1cf5ef21` with the shared conversation core and MOD lifetime changes applied.

| Check | Production code under test | Scope and observable property |
|---|---|---|
| Audio preview | `firmware/packages/default_behavior/volume_settings.hpp` (`slide`, `timeout`, `start`, `close`) and the SDK audio wrappers in `firmware/sdk/core/include/stackchan/mod.hpp` | One conversation owns audio. Initial preview acquisition must attempt and fail. Up to three further timeout, slider or exit decisions may follow before closing. Conversation microphone read must still succeed and no foreign gain change or release may have been sent. |
| Camera frame | `firmware/sdk/core/include/stackchan/mod.hpp`, `Camera::capture` and `Frame::close` | One captured token. The first release may succeed or fail before taking effect. Failure must retain the token for one retry. After success, closing again must send no release. |
| Scope rollback | Same SDK header, `ModScope<1>::acquire`, `own`, `close` | Two attempted acquisitions, one slot. A failed acquisition leaves no extra live resource, preserves the earlier lease, and repeated close does not release it twice. |
| Closed scope | Same functions | Close before or during the second acquisition. Starting on a closed scope must skip the open callback. A successful result must refer to a live lease. Closing the scope from the callback must roll back the new lease exactly once. The native replay uses a file-opening callback on Linux. |
| RFID overwrite | `firmware/drivers/rfid/type2.hpp`, `writeTestUri` | A writable Type 2 tag starts with one text record. Any one four-byte page write can fail before taking effect or lose its acknowledgment after taking effect. Readers can see the old record, an empty NDEF, or the complete URI. A retry with working I/O must publish the complete URI. The model assumes atomic page writes. |
| Replacement screen | `firmware/runtime/main_event.hpp` routes the same owner-tagged events as `InstalledMod::touchEnded`. SDK `setMain`, `close`, `dispatch` and `setText` run their production implementations. | Close and reopen, retry one failed open, then deliver three touch, button or timer events from either session. A current-screen query or text write can fail. Stale events must leave the new callbacks and text unchanged. Current events must reach the correct callback, including when its write fails. |

ESBMC checks serialized calls. The loop unwind bounds are 330 for the audio guest and 4 for the camera and scope harnesses. The audio and camera harnesses substitute the host ABI at `stackchan_call`; the capacity and closed-scope checks execute the SDK scope itself with user-provided resource callbacks. These checks do not establish FreeRTOS interleaving safety, driver timing, or recovery from a device failure that takes effect before returning an error.

The screen check uses unwind 4. Its display fixture supplies increasing session IDs, one button, the mounted text and ABI results. The native `widget-session-events` test runs the actual DrawerModel and wasm3 guest. Neither test samples the physical touchscreen.

## Closed-scope acquisition

At `3e225797`, closing a scope before acquiring a file produced `acquire=OK close_callback=0 read=-1 errno=9` on Linux. The corrected SDK reports `SC_UNAVAILABLE` through the caller's error mapper when acquisition starts during or after closure. If the open callback closes the scope and returns a new resource, the SDK runs its cleanup before returning the error.

The original Moddable MOD scope exposes `own(cleanup)`. C++ preserves late cleanup registration while giving `acquire` callers a live handle on success. The SDK guest regression exercises both operations. The two acquisition controls remove the guard before or after the callback and must reproduce their corresponding violations.

## Review after changes

Inspect the first violated assertion and its preceding operations. In particular, confirm ownership, callback order, and the outcome of each host operation. Compare the harness boundary with `firmware/runtime/installed_mod.cpp`, `firmware/ports/esp_idf/main/stackchan_camera.cpp` and `firmware/ports/esp_idf/components/voice/cores3_audio.cpp` before interpreting a simulated failure as a board failure. The controls remove the audio close guard, clear a camera token on failed close, and omit cleanup after scope registration fails. If a mutation anchor or expected assertion changes, review the change and exercise an equivalent defect.

Use `/maintain-formal-verification-skill` when the covered code changes. Advance the sync commit after confirming the modeled boundaries and rerunning the production checks, native replay and negative controls.

The four screen controls let a stale touch, timeout, pixel scroll or slider release reach the host event router independently. Each must produce its own named callback violation.
