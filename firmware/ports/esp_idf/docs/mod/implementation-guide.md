# C++ MOD Implementation Guide (ESP-IDF / ABI v1)

[日本語](./implementation-guide_ja.md)

This guide explains how to design, build, install, and verify C++ MODs for the ESP-IDF CoreS3 host. For complete type and status summaries, see the [C++ MOD API Reference](./api.md).

## 1. Build, Install, and Verify a Minimal MOD

### Minimal MOD (`hello_balloon`)

A MOD needs only [`stackchan/mod.hpp`](../../../../sdk/core/include/stackchan/mod.hpp), a `stackchan::Mod` callback table, and `STACKCHAN_MOD(...)` (see [`packages/examples/hello_balloon/mod.cpp`](../../../../packages/examples/hello_balloon/mod.cpp)):

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

Status setup(StackchanContext& ctx) {
    return ctx.showBalloon("Hello from a MOD!");
}

constexpr Mod mod{nullptr, setup};
} // namespace
STACKCHAN_MOD(mod)
```

### Build and Flash Workflow

MOD builds require Python 3.10+, a `wasm32`-capable `clang++`, and the matching `wasm-ld` (ESP-IDF is not needed to compile `.scmod` files). `mod.py build` accepts **any `.cpp` file path** (or multiple `.cpp` files) and automatically passes the SDK include directories. Run from `firmware/` (or the extracted `mod-sdk.zip` directory):

```sh
# Any custom MOD source file (C++17 default; multiple .cpp files can be listed)
python3 ports/esp_idf/tools/mod.py build path/to/my_mod.cpp -o my_mod.scmod

# Bundled C++17 minimal sample
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o hello.scmod

# C++20 (required when using SceneBuilder or C++20 examples)
python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o ai.scmod
```

Install onto a CoreS3 already running the C++ host (use the ESP-IDF 6.1 Python environment with `esptool` and `pyserial`; for initial host flashing, see [`firmware/sdk/README.md`](../../../../sdk/README.md)):

```sh
python3 ports/esp_idf/tools/mod.py install my_mod.scmod --port PORT
```

### Verification

- `mod.py install` writes the package to the inactive A/B partition (`mod_a` or `mod_b` in [`partitions.csv`](../../partitions.csv)) with an incremented generation, resets the board, and waits for `mod-boot: ready slot=mod_a|mod_b generation=N` over USB Serial/JTAG.
- Do not switch MODs from an SD card (`/sdcard/mods/*.scmod`) while running `mod.py install`. If the installer stops with a slot-change error, reboot the device and retry.
- Do not install `.scmod` packages onto a Moddable JS host; the partition table and binary format are incompatible.

## 2. Core Design Rules for C++ MODs

### Work Within the Wasm3 Sandbox

[`mod.py`](../../tools/mod.py) compiles MODs with `-nostdlib -ffreestanding -fno-builtin -fno-exceptions -fno-rtti` and a 512 KiB linear memory limit. Each event has a 2,000,000-unit gas budget in [`mod_loader.cpp`](../../components/mod_loader/mod_loader.cpp):

- Avoid the C++ standard library (`std::string`, `std::vector`, `printf`); prefer fixed-size buffers, `stackchan::Text`, `stackchan::Bytes`, and SDK helpers (`JsonView`, `MessageBuffer<N>`, `Http::Request<N>`).
- Keep per-event work short. Split heavy initialization or multi-step UI construction across timer ticks (for example, [`media_player/players.hpp`](../../../../packages/examples/media_player/players.hpp) creates widgets incrementally with `screen.schedule(1)`).
- Never block inside callbacks waiting for external input. Schedule the next step with `ctx.lifecycle.schedule(delayMs)` and return `Status::ok({})`.

### Go Through `StackchanContext` and Check Every `Result`

Hardware peripherals (LCD, camera, mic, speaker, servos, radios) are shared with the host. All access goes through `StackchanContext` and returns `Result<T, E>` (or `Status`):

- Check `isErr()` / `isOk()` or chain operations with `.andThen(...)`.
- Returning an error from a `Mod` callback unloads the MOD and triggers host cleanup. Catch expected runtime failures (`SC_BUSY`, `SC_UNAVAILABLE`, `SC_IO`) inside your callback and show user feedback instead of returning the error if the MOD should stay alive.
- Check `available()` for optional hardware (such as physical buttons, head `touchPanel`, `imu`, and `camera`) instead of failing startup. On CoreS3, [`main/stackchan_inputs.cpp`](../../main/stackchan_inputs.cpp) exposes only `ctx.input.button.power`, so requiring `button.a` in `onContextCreated` fails boot with `SC_UNAVAILABLE`.

### Release One-Shot Resources Early and Use `ModScope`

Although the host cleans up all MOD-owned resources when the MOD closes or fails, one-shot hardware borrows should be released as soon as the task finishes:

- **Camera**: Close every `Camera::Frame` and call `ctx.camera.stop()` right after capturing so RAM and shared buses are freed.
- **Servos**: Wrap one-shot moves in `temporary_motion::begin()` / `end()` instead of leaving `setTorque(true)` active.
- **Multi-step setup**: Register cleanup hooks in `ModScope<N>` and run initialization inside `withResourceScope(scope, ...)` so partial acquisitions unwind in reverse order on failure.

### Resident MOD vs. Mini-App

A single `.scmod` package can provide both resident behaviors (Drawer items, button handlers, background timers, HTTP server) and up to 8 Mini-Apps registered with `ctx.ui.miniApps.registerApp`. Unlike Moddable JS, C++ Mini-Apps share the MOD's `StackchanContext` and event table (`onMiniAppCreate` / `onMiniAppDispose`), so always reset Mini-App state and stop Mini-App audio/timers in `onMiniAppDispose`.

## 3. Recipes by Goal

### Quick Reference

| Goal | Header / API | Key Point |
| --- | --- | --- |
| Drawer button & balloon | `mod.hpp`: `ui.addDrawerButton`, `ui.showBalloon` | Handle taps in `onDrawerAction` |
| Expression, LED & one-shot neck | `mod.hpp` + `temporary_motion.hpp` | Call `temporary_motion::end()` after moving |
| Synchronized timeline scene | `scene.hpp` (`--std c++20`): `SceneBuilder<Mask>` | Declare required `SC_RES_*` bitmask at compile time |
| Face screen LCD tap | `mod.hpp`: `Mod::onTouchEnded` | Unconsumed tap release on the CoreS3 face screen (no `(x, y)`) |
| On-screen face button (A fallback) | `mod.hpp`: `ui.addFaceButton`, `Mod::onFaceButton` | Press/release overlay button; CoreS3 fallback when `button.a` is absent |
| Physical buttons, head touch & IMU | `mod.hpp` (`inputs.hpp`): `input.button.power` / `touchPanel` / `imu` | CoreS3 exposes only `power`; `touchPanel` is head sensor (not LCD); check `available()` first |
| Speech, SFX & PCM playback | `mod.hpp` (`AudioLease`) or `koe.hpp` | Handle `onSpeechEnded` for `AudioLease` |
| AI voice conversation | `cascaded_conversation.hpp` / `live.hpp` | Drain `readReply` to `0` before `close(drain)` |
| Mini-App screen & LCD coordinates | `mod.hpp`: `ui.miniApps`, `onMiniAppTouch*` | 320×196 canvas/widgets with `(x, y)` touch; see [Mini-Apps](./mini-apps_ja.md) |
| Local HTTP server | `http_server.hpp`: `web::HttpServerService` | Poll from `onTimer`; LAN plaintext only |
| Local peer (ESP-NOW / BLE) | `mod.hpp`: `connectivity.localPeer` | See [Local Peer Messaging](./local-peer-communication.md) |
| MP3 / Web Radio streaming | `media.hpp`: `media::MediaPlayer` | Drive with `pump()` from `onTimer` |
| Still camera capture | `mod.hpp`: `camera.start` / `capture` / `Frame::read` | Call `frame.close()` and `camera.stop()` |
| Wi-Fi status & localization | `mod.hpp`: `connectivity.network`, `i18n.localize` | See [Firmware Localization](./localization.md) |

### Recipe 1: Add a Drawer Button and Show a Balloon

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

Status setup(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({1, "my-mod:hello", "Say Hello", ""});
}

Status onAction(StackchanContext& ctx, uint16_t actionId) {
    if (actionId == 1)
        return ctx.ui.showBalloon("Hello from Drawer!");
    return Status::ok({});
}

constexpr Mod mod{nullptr, setup, nullptr, nullptr, onAction};
} // namespace
STACKCHAN_MOD(mod)
```

For multi-choice menus or color pickers, pass a `DrawerChoices<N>` to `ctx.ui.addDrawerItem` and handle `onDrawerSelection` (see [`packages/examples/pose_sync/mod.cpp`](../../../../packages/examples/pose_sync/mod.cpp)).

### Recipe 2: Change Expression, Light LED, and Move the Neck Once

`temporary_motion::setPose({yaw, pitch, roll, seconds})` returns immediately while the servos travel over `seconds`, and `temporary_motion::end()` disables servo torque right away unless torque is explicitly held (`setTorque(true)`). Do **not** call `end()` right after `setPose`; wait at least the move duration (`>= 500` ms for a `0.5f` s move, plus a short margin) with `ctx.lifecycle.schedule(...)` and release in `onTimer`, as well as on failure and in `onClose`. Do not swallow release errors—keep `motionActive` set until `end()` succeeds and return any error from `releaseMotion(ctx)` directly so the host can run cleanup:

```cpp
#include "stackchan/mod.hpp"
#include "stackchan/temporary_motion.hpp"

namespace {
using namespace stackchan;

constexpr uint32_t kMotionReleaseDelayMs = 600; // >= 500 ms for 0.5 s travel + margin
bool motionActive{};

Status releaseMotion(StackchanContext& ctx) {
    auto timer = ctx.lifecycle.cancelTimer();
    if (!motionActive)
        return timer;
    auto ended = temporary_motion::end();
    if (ended.isErr())
        return ended;
    motionActive = false;
    return timer;
}

Status greet(StackchanContext& ctx) {
    if (motionActive)
        return Status::ok({});

    ctx.face.setEmotion(Emotion::happy);
    ctx.lighting.lightOn("head", 0, 128, 255, 1000);

    if (temporary_motion::begin().isErr())
        return ctx.ui.showBalloon("Motion unavailable");
    motionActive = true;

    // sc_pose uses radians: {yaw, pitch, roll, seconds}.
    auto moved = temporary_motion::setPose({0.3f, -0.1f, 0.0f, 0.5f});
    if (moved.isErr()) {
        auto released = releaseMotion(ctx);
        if (released.isErr())
            return released;
        return ctx.ui.showBalloon("Move failed");
    }
    if (ctx.lifecycle.schedule(kMotionReleaseDelayMs).isErr()) {
        auto released = releaseMotion(ctx);
        if (released.isErr())
            return released;
        return ctx.ui.showBalloon("Timer failed");
    }
    return Status::ok({});
}

Status setup(StackchanContext& ctx) {
    return ctx.ui.addDrawerButton({1, "my-mod:greet", "Greet", ""});
}

Status onAction(StackchanContext& ctx, uint16_t actionId) {
    return actionId == 1 ? greet(ctx) : Status::ok({});
}

Status onTimer(StackchanContext& ctx) {
    return releaseMotion(ctx);
}

Status onClose(StackchanContext& ctx) {
    return releaseMotion(ctx);
}

constexpr Mod mod{nullptr, setup, nullptr, onClose, onAction, onTimer};
} // namespace
STACKCHAN_MOD(mod)
```

> [!WARNING]
> `sc_pose` takes angles in **radians**, not degrees (`+yaw` turns left, `+pitch` looks down; see [Coordinate System and Motion](./api.md#coordinate-system-and-motion)). Keep target angles small and within your body's mechanical range of motion (for example, test gently within about `±0.5 rad` yaw and small pitch angles, with `roll = 0.0f` on 2-axis bodies), watch for cable or case interference, and avoid driving the neck against physical hard stops.

### Recipe 3: Play a Synchronized Scene (C++20)

Build with `--std c++20`. `SceneBuilder<Mask>` checks at compile time that every track you add matches `Mask`.

```cpp
#include "stackchan/scene.hpp"

namespace {
using namespace stackchan;

SceneHandle activeScene;

Status playGreeting(StackchanContext& ctx) {
    SceneBuilder<SC_RES_EXPRESSION | SC_RES_EFFECT> builder({.durationMs = 1200});
    auto status = builder.addExpression(0, Emotion::happy)
                      .andThen([&] { return builder.addEffect(0, "heart"); })
                      .andThen([&] { return builder.addExpression(600, Emotion::neutral); })
                      .andThen([&] { return builder.addMarker(1200, 1); });
    if (status.isErr())
        return status;
    auto built = builder.build();
    if (built.isErr())
        return Status::err(built.error());
    auto started = Scene::start(built.value());
    if (started.isErr())
        return ctx.ui.showBalloon("Scene busy");
    activeScene = started.value();
    return Status::ok({});
}
} // namespace
```

### Recipe 4: CoreS3 Inputs (LCD Tap, Face Button Fallback for A, Power Button, and Head Touch)

Choose the input mechanism by physical surface (see the full table in [API Reference — Inputs and Touch Surfaces](./api.md#inputs-and-touch-surfaces-lcd-tap-face-buttons-mini-apps-physical-inputs)):

- **Face screen LCD tap**: Implement `Mod::onTouchEnded(ctx)` (always available on CoreS3; fires on unconsumed tap release without coordinates).
- **On-screen face button (Button A fallback)**: Register `ctx.ui.addFaceButton(...)` and handle `Mod::onFaceButton(ctx, token, pressed)` when `ctx.input.button.a.available()` is `false` (the same fallback pattern used in [`packages/examples/ai_conversation/ptt/mode.hpp`](../../../../packages/examples/ai_conversation/ptt/mode.hpp)).
- **Mini-App LCD touch with `(x, y)`**: Handle `Mod::onMiniAppTouchBegin` / `onMiniAppTouch` or `MainScreen` widget callbacks.
- **Physical buttons & head sensor**: [`main/stackchan_inputs.cpp`](../../main/stackchan_inputs.cpp) provides **only `ctx.input.button.power`** on CoreS3 (`a`, `b`, and `c` are unavailable). `ctx.input.touchPanel` is the optional capacitive sensor on the head, **not** the front LCD touchscreen.

Save the complete C++17 example below as `my_inputs.cpp` and build it directly with `python3 ports/esp_idf/tools/mod.py build my_inputs.cpp -o my_inputs.scmod`:

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

StackchanContext* robot{};
uint32_t faceBtnToken{};
bool hasButtonA{}, hasPower{}, hasHeadTouch{};

void onActionPress(bool pressed) {
    if (robot)
        robot->ui.showBalloon(pressed ? Text{"Action pressed"} : Text{"Action released"});
}

void onButtonA(const InputEvent& ev) {
    onActionPress(ev.pressed != 0);
}

void onPowerButton(const InputEvent& ev) {
    if (robot && ev.pressed)
        robot->ui.showBalloon("Power button pressed");
}

void onHeadTouch(const InputEvent& ev) {
    if (!robot)
        return;
    if (ev.code == SC_RELEASE && ev.has_tap)
        robot->ui.showBalloon("Head tapped");
    else if (ev.code == SC_FORWARD_SWIPE)
        robot->ui.showBalloon("Head swiped forward");
}

Status setup(StackchanContext& ctx) {
    robot = &ctx;

    // Button A is not present on CoreS3; fall back to an on-screen face button.
    auto aOk = ctx.input.button.a.available();
    if (aOk.isOk() && aOk.value()) {
        if (ctx.input.button.a.onEvent(onButtonA).isOk())
            hasButtonA = true;
    } else {
        auto btn = ctx.ui.addFaceButton({0, 88, 168, 144, 40, 0x21a8, 0x134e, 0xffff, "Action"});
        if (btn.isErr())
            return Status::err(btn.error());
        faceBtnToken = btn.value();
    }

    // CoreS3 exposes only the physical power button in main/stackchan_inputs.cpp.
    auto pwrOk = ctx.input.button.power.available();
    if (pwrOk.isOk() && pwrOk.value() && ctx.input.button.power.onEvent(onPowerButton).isOk())
        hasPower = true;

    // Optional head capacitive touch sensor (distinct from the front LCD).
    auto panelOk = ctx.input.touchPanel.available();
    if (panelOk.isOk() && panelOk.value()) {
        if (ctx.input.touchPanel.start().isOk() && ctx.input.touchPanel.subscribe(onHeadTouch).isOk())
            hasHeadTouch = true;
    }

    return ctx.ui.showBalloon("Tap face, Action, or Power");
}

Status onFaceTap(StackchanContext& ctx) {
    return ctx.ui.showBalloon("Face LCD tapped");
}

Status onFaceButton(StackchanContext&, uint32_t token, bool pressed) {
    if (faceBtnToken && token == faceBtnToken)
        onActionPress(pressed);
    return Status::ok({});
}

Status teardown(StackchanContext& ctx) {
    if (hasButtonA)
        ctx.input.button.a.onEvent(nullptr);
    if (hasPower)
        ctx.input.button.power.onEvent(nullptr);
    if (hasHeadTouch)
        ctx.input.touchPanel.close();
    if (faceBtnToken)
        ctx.ui.removeFaceButton(faceBtnToken);
    hasButtonA = hasPower = hasHeadTouch = false;
    faceBtnToken = 0;
    robot = nullptr;
    return Status::ok({});
}

constexpr Mod makeMod() {
    Mod m{};
    m.onContextCreated = setup;
    m.onTouchEnded = onFaceTap;
    m.onClose = teardown;
    m.onFaceButton = onFaceButton;
    return m;
}

constexpr Mod mod = makeMod();
} // namespace
STACKCHAN_MOD(mod)
```

### Recipe 5: Speak, Play SFX, or Synthesize Japanese Speech

Use `AudioLease` for non-blocking speech/SFX with completion notifications, or `voice::speakJapanese` from [`koe.hpp`](../../../../sdk/providers/include/stackchan/koe.hpp) for blocking Japanese synthesis:

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

AudioLease speechLease;

Status speakHello(StackchanContext& ctx) {
    auto lease = ctx.audio.acquire(AudioChannel::speech);
    if (lease.isErr())
        return ctx.ui.showBalloon("Audio busy");
    speechLease = lease.value();
    auto started = speechLease.startSay("こんにちは");
    if (started.isErr()) {
        speechLease.close();
        return ctx.ui.showBalloon("Speech failed");
    }
    return Status::ok({});
}

Status onSpeechEnded(StackchanContext&, SpeechEnded) {
    return speechLease.close();
}
} // namespace
```

For beeps, acquire `AudioChannel::sfx` and call `playSfx({880, 200})`.

### Recipe 6: Voice Conversation (Cascaded and Live WebRTC)

- **Cascaded (Push-to-Talk)**: Combine an STT/Agent/TTS provider with `voice::CascadedConversation` ([`cascaded_conversation.hpp`](../../../../sdk/core/include/stackchan/cascaded_conversation.hpp)). When finishing playback, loop `readReply` until it returns `0`, then call `close({CloseOptions::Mode::drain})` (`timeoutMs` must be `0`).
- **Live WebRTC**: Open a host-managed WebRTC session via [`live.hpp`](../../../../sdk/core/include/stackchan/live.hpp) (`live::configured()`, `live::open(...)`, `live::nextEvent(...)`, `live::close()`).
- Working reference: [`packages/examples/ai_conversation/mod.cpp`](../../../../packages/examples/ai_conversation/mod.cpp).

### Recipe 7: Register a Mini-App

Register up to 8 Mini-Apps with `ctx.ui.miniApps.registerApp({handle, id, title, icon, 0})` and render via `MiniAppCanvas` or `ctx.ui.miniApps.openWidgets`. See [Mini-Apps](./mini-apps_ja.md) and [`packages/examples/stackchan_minigames/mod.cpp`](../../../../packages/examples/stackchan_minigames/mod.cpp).

### Recipe 8: Run a Polled Local HTTP Server

[`http_server.hpp`](../../../../sdk/core/include/stackchan/http_server.hpp) queues incoming HTTP requests on the host; poll them periodically from `onTimer`:

```cpp
#include "stackchan/http_server.hpp"

namespace {
using namespace stackchan;

web::HttpServerService<2, 1024> server;
bool running{};

web::Response statusRoute(StackchanContext&, const web::Request&) {
    return web::Response::object(R"({"device":"Stack-chan","status":"ready"})");
}

Status setup(StackchanContext& ctx) {
    server.get("/status", statusRoute);
    if (server.open(8080).isErr())
        return ctx.ui.showBalloon("HTTP open failed");
    running = true;
    return ctx.lifecycle.schedule(50);
}

Status tick(StackchanContext& ctx) {
    if (!running)
        return Status::ok({});
    server.poll(ctx);
    return ctx.lifecycle.schedule(50);
}

Status close(StackchanContext&) {
    running = false;
    return server.close();
}

constexpr Mod mod{nullptr, setup, nullptr, close, nullptr, tick};
} // namespace
STACKCHAN_MOD(mod)
```

Plain HTTP is unencrypted and reachable from any device on the same LAN. Use an isolated network and stop the server when finished (see [`packages/examples/mcp/mod.cpp`](../../../../packages/examples/mcp/mod.cpp)).

### Recipe 9: Communicate with Nearby Devices (Local Peer)

```cpp
constexpr sc_peer_open options{"com.example.my-mod", "my-stackchan", "", 2}; // 0/1: ESP-NOW, 2: BLE
auto opened = ctx.connectivity.localPeer.open(options);
if (opened.isOk()) {
    sc_peer_list list{};
    opened.value().discover(list, 1000);
}
```

See [Local Peer Messaging](./local-peer-communication.md) and [`packages/examples/pose_sync/mod.cpp`](../../../../packages/examples/pose_sync/mod.cpp).

### Recipe 10: Stream MP3 or Web Radio

Use `media::MediaPlayer` from [`media.hpp`](../../../../sdk/core/include/stackchan/media.hpp) and call `player.pump()` from `onTimer` using the returned millisecond delay. See [`packages/examples/media_player/mod.cpp`](../../../../packages/examples/media_player/mod.cpp) for a complete implementation handling HTTP redirects, seekable podcasts, and live web radio.

### Recipe 11: Capture One Camera Frame and Release Immediately

```cpp
#include "stackchan/mod.hpp"

stackchan::Status snap(stackchan::StackchanContext& ctx) {
    using namespace stackchan;
    auto present = ctx.camera.available();
    if (present.isErr() || !present.value())
        return ctx.ui.showBalloon("Camera unavailable");

    constexpr Camera::Options opts{160, 120, SC_RGB565_LE};
    if (ctx.camera.start(opts).isErr())
        return ctx.ui.showBalloon("Camera start failed");

    auto captured = ctx.camera.capture(opts);
    if (captured.isErr()) {
        auto stopped = ctx.camera.stop();
        return stopped.isErr() ? stopped : Status::err(captured.error());
    }

    auto frame = captured.value();
    Camera::Frame::Chunk<1024> chunk{};
    auto first = frame.read(0, chunk);
    auto closed = frame.close();
    auto stopped = ctx.camera.stop();
    if (closed.isErr())
        return closed;
    if (stopped.isErr())
        return stopped;
    if (first.isErr())
        return Status::err(first.error());
    return ctx.ui.showBalloon("Photo captured");
}
```

### Recipe 12: Wait for Wi-Fi and Localize Strings

```cpp
auto net = ctx.connectivity.wait(5000);
if (net.isOk() && net.value() == NetworkState::connected) {
    MessageBuffer<128> buf;
    auto msg = ctx.i18n.localize("status.connected", buf);
    if (msg.isOk())
        ctx.ui.showBalloon(msg.value());
}
```

See [Firmware Localization](./localization.md) for registering MOD-specific catalogs with `ctx.i18n.useCatalog`.

## 4. Common Pitfalls and Troubleshooting

### Build-Time Issues

| Symptom | Cause | Fix |
| --- | --- | --- |
| `SceneBuilder` or `requires` syntax errors | Built with default C++17 | Pass `--std c++20` to `mod.py build` |
| Undefined symbols (`memcpy`, `__cxa_*`, `operator new`) | Used C++ standard library, exceptions, or RTTI | Remove STL/exceptions/RTTI; use `detail::copy` or static buffers |
| Linker fails to find `wasm-ld` | `clang++` and `wasm-ld` versions or PATH mismatch | Pass `--compiler` and `--linker /path/to/wasm-ld` |
| `.scmod` exceeds 512 KiB | Large embedded assets or unstripped code | Trim embedded tables/images; `mod.py` already applies `-Oz` and `--strip-all` |

### Runtime and Installation Issues

| Symptom | Cause | Fix |
| --- | --- | --- |
| `SC_BUSY` on audio, camera, motion, or scene | Overlapping operation or active `Scene` owns neck/LED | Guard with state flags; finish/close prior handle before starting a new one |
| Event fails with Wasm3 gas exhaustion | Too much work or large struct copy in one callback | Split work across `ctx.lifecycle.schedule(1)` ticks; pass large structs by reference/pointer |
| `USB recovery: install a MOD` balloon on boot | Both `mod_a` and `mod_b` failed validation or startup (`onLaunch` / `onContextCreated` returned an error — commonly `SC_UNAVAILABLE` from requiring `ctx.input.button.a` on CoreS3) | Inspect `A:` / `B:` reason on screen or serial (`mod-boot: reject`); check `available()` and fall back to `addFaceButton` / `onTouchEnded` instead of requiring `button.a`, then re-run `mod.py install` |
| LCD taps do not trigger `ctx.input.touchPanel` | `touchPanel` is the optional head capacitive sensor, not the CoreS3 front LCD | Use `Mod::onTouchEnded` for face screen taps, `ctx.ui.addFaceButton` + `onFaceButton` for face overlay buttons, or `onMiniAppTouch*` inside a Mini-App |
| `MOD slots changed. Reboot and retry installation.` | SD card MOD installer modified slots concurrently | Reboot CoreS3 without touching SD MOD menu and rerun `mod.py install` |
