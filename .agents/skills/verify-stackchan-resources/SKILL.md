---
name: verify-stackchan-resources
description: Check the Stack-chan C++ MOD SDK resource lifetime contracts after changes to volume preview, camera frame release, or ModScope cleanup. Use ESBMC for bounded checks and replay the closed-scope finding on Linux.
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
bash stackchan-idf/tests/formal/verify.sh check
bash stackchan-idf/tests/formal/verify.sh controls
```

The first command runs the production checks and native replay. At the sync commit it exits 1 for the finding below. Exit 0 means all properties passed. A solver error or disagreement with the native replay requires investigation. Both commands print a fresh evidence directory with full logs. Set `TMPDIR` to an existing persistent directory to retain evidence across OS restarts.

The control command mutates temporary copies and exits 0 only after observing each named violation. Run the production check again after the controls.

## What the checks cover

The original resource checks come from `65c1d4fb`. The screen check was exercised on `1cf5ef21` with the shared conversation core and MOD lifetime changes applied.

| Check | Production code under test | Scope and observable property |
|---|---|---|
| Audio preview | `stackchan-idf/packages/default_behavior/volume_settings.hpp` (`slide`, `timeout`, `start`, `close`) and the SDK audio wrappers in `sdk/include/stackchan/mod.hpp` under `stackchan-idf` | One conversation owns audio. Initial preview acquisition must attempt and fail. Up to three further timeout, slider or exit decisions may follow before closing. Conversation microphone read must still succeed and no foreign gain change or release may have been sent. |
| Camera frame | `stackchan-idf/sdk/include/stackchan/mod.hpp`, `Camera::capture` and `Frame::close` | One captured token. The first release may succeed or fail before taking effect. Failure must retain the token for one retry. After success, closing again must send no release. |
| Scope rollback | Same SDK header, `ModScope<1>::acquire`, `own`, `close` | Two attempted acquisitions, one slot. A failed acquisition leaves no extra live resource, preserves the earlier lease, and repeated close does not release it twice. |
| Closed scope | Same functions | The model can close the scope between acquisitions. Check the candidate contract that a successful acquisition returns a live resource. The native replay uses the public API and a real Linux file descriptor. |
| RFID overwrite | `host/drivers/rfid/type2.hpp`, `writeTestUri` | A writable Type 2 tag starts with one text record. Any one four-byte page write can fail before taking effect or lose its acknowledgment after taking effect. Readers can see the old record, an empty NDEF, or the complete URI. A retry with working I/O must publish the complete URI. The model assumes atomic page writes. |
| Replacement screen | `main/main_event.hpp` routes the same owner-tagged events as `InstalledMod::touchEnded`. SDK `setMain`, `close`, `dispatch` and `setText` run their production implementations. | Close and reopen, retry one failed open, then deliver three touch, button or timer events from either session. A current-screen query or text write can fail. Stale events must leave the new callbacks and text unchanged. Current events must reach the correct callback, including when its write fails. |

ESBMC checks serialized calls. The loop unwind bounds are 330 for the audio guest and 4 for the camera and scope harnesses. The audio and camera harnesses substitute the host ABI at `stackchan_call`; the capacity and closed-scope checks execute the SDK scope itself with user-provided resource callbacks. These checks do not establish FreeRTOS interleaving safety, driver timing, or recovery from a device failure that takes effect before returning an error.

The screen check uses unwind 4. Its display fixture supplies increasing session IDs, one button, the mounted text and ABI results. The native `widget-session-events` test runs the actual DrawerModel and wasm3 guest. Neither test samples the physical touchscreen.

## Current counterexample

Close a scope, then ask it to acquire a file. Opening the file succeeds. The closed branch of `own` immediately invokes its cleanup and returns success. Consequently `acquire` returns success too. A caller that reads through the returned handle immediately gets `EBADF`. The native replay prints `acquire=OK close_callback=0 read=-1 errno=9` on Linux.

The existing `stackchan-idf/sdk/tests/rop.cpp` explicitly expects late acquisition to report success. This finding exposes a conflict with the candidate live-handle contract. Determine which API semantics callers should rely on before changing behavior or updating that test. No product fix is included here.

## Review after changes

Inspect the first violated assertion and its preceding operations. In particular, confirm ownership, callback order, and the outcome of each host operation. Compare the harness boundary with `main/stackchan_mod_installed.cpp`, `main/stackchan_camera.cpp` and `components/voice/cores3_audio.cpp` under `stackchan-idf` before interpreting a simulated failure as a board failure. The controls remove the audio close guard, clear a camera token on failed close, and omit cleanup after scope registration fails. If a mutation anchor or expected assertion changes, review the change and exercise an equivalent defect.

Use `/maintain-formal-verification-skill` when the covered code changes. Advance the sync commit after confirming the modeled boundaries and rerunning the production checks, native replay and negative controls.

The two screen controls independently allow a stale touch or stale timeout through the host event router. Each must produce its own named callback violation.
