# Scenes in ESP-IDF MODs

Include `<stackchan/scene.hpp>` and build the MOD with `tools/mod.py build --std c++20`.
Use `SceneBuilder<>` to add cues directly. To constrain which cues can be
added, use `SceneBuilder<Mask>`, or `SceneDesc::dynamic(mask, options)` if the
set of allowed cues is chosen at runtime. The Scene only claims resources for
cues actually added.

```cpp
SceneBuilder<SC_RES_EXPRESSION> builder({.durationMs = 500});
auto started = builder.addExpression(0, Emotion::happy)
    .andThen([&] { return builder.addMarker(250, 42); })
    .andThen([&] { return builder.build(); })
    .andThen([](const SceneDesc& scene) { return Scene::start(scene); });
```

`Scene::start` returns an owned handle. `Mod::onSceneEvent` reports marker and SFX
tags and one terminal event, keyed by `sceneId`. The callback can call
`AudioLease::startSay` or start another scene. Speech runs on its own lease;
closing a scene does not abort speech launched by its callback. For speech tied
to the scene, abort or close its lease explicitly.

Closing a live handle yields a cancellation event, but drops any marker that
has not yet been delivered. Closing an already-ended handle is harmless.
Unloading the MOD drops all remaining notices, stops its scenes and restores
the underlying expression. Scene layers do not rewrite the application's
underlying face, hands or effect.

The first version supports absolute and relative neck poses in radians.
On native-timed serial motion, a compatible segment sends its target with
the remaining duration. PWM and interpolated curves send sampled positions.
An active native neck movement must finish or be closed before starting another
neck Scene; replacing it mid-move would otherwise reuse an unconfirmed pose.
Scene and direct MOD calls cannot own the neck or head LED simultaneously.
Before handing off direct control, release torque or turn the full head strip off.
A neck or light resource requires at least one corresponding cue; it cannot
be claimed by a marker-only scene. Same-axis neck cues may not overlap, and
light steps must be added in chronological order. Hand, prop and effect names
must be nonempty. The host checks admission before it powers the neck.
When all six active-or-pending completion records are reserved, even a
replacement returns `SC_BUSY`; retry after the next step drains completions.
Native neck segments longer than 65,535 ms use sampled positions.

The host schedules sparse cues and uses sampled RGB for animated light steps.
No policy relies on the background media decoder sharing a physical PCM
output with speech: media pauses, then resumes after the foreground lease job.

## 3D pose tracks and existing MODs

`Scene::start(desc, keys)` accepts an `sc_scene_visual` with up to eight
keyframes. Set the first key at 0 ms, increase offsets strictly and set a
positive duration on the scene. Every key needs a scale in [0.5, 1.6].
The mask must allow expression, and hands if either bit of `hands_mask`
is set. The pose and cues share a start time, loop period and lifetime.
Closing or replacing a scene removes its pose at the next host tick.
Hand gestures and props share the hands resource. The most recent of
these two cues in a scene selects the rig or object to display.
See the [four-scene tap example](../../../packages/probes/scene_tap/README.md).

C++17 MODs can continue to use `scene::play`, `scene::animate`, `scene::poll`
and `scene::stop` with their original packets. These MODs advance the
timeline by polling. To switch to callbacks, poll to completion or call
`scene::stop()` first. Starting a polling plan while callback scenes are
active, or starting a callback scene while a polling plan is pending,
returns `SC_BUSY`. Polling and stopping never consume callback notices.

## Verify locally

From `firmware/ports/esp_idf`, run `python prepare.py`, configure
`tests/installed_mod` with CMake, and build `installed_mod_test`. With a wasm32
Clang/LLD on PATH, run
`ctest --test-dir <build-dir> --output-on-failure -R 'installed-scene-events|installed-mod-audio-channels'`.
The tests use real wasm3 and the local formant synthesizer, but substitute the
speaker and motion hardware.
