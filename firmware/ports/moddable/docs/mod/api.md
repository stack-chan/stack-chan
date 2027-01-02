# API

[日本語](./api_ja.md)

For a walkthrough of Host API 9 concepts and copy-pasteable recipes, start with the [MOD Implementation Guide](./implementation-guide.md).
For voice conversations from an external MOD, use `context.conversation` as shown in the [MOD Implementation Guide](./implementation-guide.md) and [03-conversation](../../tools/mod-cli/examples/03-conversation/). Host-internal voice pipeline contributors can use the [Voice quickstart](../voice/voice-quickstart.md), and adapter authors can use the [PCM and speech contracts](../voice/stackchan-voice-adapters.md).

Stack-chan firmware sources include `TSDoc` style comments.
The repository keeps `firmware/ports/moddable/tsconfig.json` for Node-side checks and API document generation.

Generate API documents under `docs/api` by running:

```console
$ npm run generate-apidoc
```

## Architecture

A Host API 9 MOD registers its entrypoint with `defineMod` from `mod-kit`:

```ts
import { defineMod } from 'mod-kit'

export default defineMod({
	setup(context) {
		context.ui.showBalloon('Hello, Stack-chan!')
	},
})
```

`defineMod` wraps the low-level host lifecycle hooks (`onLaunch`, `onContextCreated`, and `onClose`) with a scoped `StackchanContext`. Resources acquired through `context` are released in reverse order when the MOD closes or if `setup` throws.

`StackchanContext` exposes 13 capability namespaces so UI, motion, speech, and input implementations can be replaced independently. Full type definitions live in [capabilities.ts](../../host/app/capabilities.ts).

- [StackchanContext](#stackchancontext) describes the 13 runtime capability namespaces passed to MODs.
- [RobotUI](#robotui) controls the Piu application, face, effects, Mini-Apps, and drawer UI.
- [Motion capability](#motion-capability) controls neck pose, servo torque, and gaze movement.
- [Audio capability](#audio-capability) controls speech, singing, recording, tones, and media playback.

## Coordinate system

![coordinate for Stack-chan](../images/coordinate.jpg)

Stack-chan uses a **right-handed** coordinate system. Bend your right thumb, index finger, and middle finger perpendicular to each other: the thumb is the X-axis, the index finger is the Y-axis, and the middle finger is the Z-axis.

When Stack-chan faces forward, the positive direction of each axis points as follows:

- Positive X-axis: front of the face
- Positive Y-axis: left side of the face
- Positive Z-axis: top of the head

Rotation follows the right-hand rule around the positive direction of each axis:

- Positive roll (around X-axis): clockwise head tilt as seen from Stack-chan
- Positive pitch (around Y-axis): Stack-chan looking down
- Positive yaw (around Z-axis): Stack-chan looking to the left

**Coordinates use meters and angles use radians.**
See how the [media player example](../../mods/examples/media_player/look-around.js) passes gaze coordinates to `context.motion.lookAt()`.

<p align="center">
  <img src="../images/axes.svg" alt="Stack-chan follows the green dot with its eyes, then turns its head.">
</p>

## Public types

### StackchanContext

`StackchanContext` exposes 13 capability namespaces:

- `context.face`: `setEmotion(...)`, `setColor(...)`, `setEyeOpen(...)`, `setMouthOpen(...)`
- `context.motion`: `pose`, `lookAt(...)`, `lookAway()`, `setPose(...)`, `setTorque(...)`, `acquireTorque()`, `withTemporaryTorque(...)`
- `context.scene`: `create(timeline)` for synchronized neck, expression, and effect timelines
- `context.audio`: `say(...)`, `sing(...)`, `record(...)`, `tone(...)`, `playAudio(...)`, `setSpeechPlayback(...)`, `microphone`, `speaker`, `media`, `webRadio`
- `context.i18n`: `locale`, `localize(key, values?)`
- `context.input`: `button`, `touch`, `touchPanel`, `imu`
- `context.lighting`: `led`, `lightOn(...)`, `lightOff(...)`, `lightBlink(...)`, `lightRainbow(...)`
- `context.camera?`: `open(...)` for still photo capture (undefined on boards without a camera)
- `context.conversation`: `PushToTalk`, `CascadedConversation`, `LiveConversation`, `remoteSession`
- `context.connectivity`: `network?.ready`, `localPeer`, `HttpServer`
- `context.lifecycle`: `closed`, `signal`, `onClose(...)`, `close()`
- `context.log`: `info(...)`, `warn(...)`, `error(...)`, `debug(...)`
- `context.ui`: `showBalloon(...)`, `drawer.addDrawerButton(...)`, `miniApps.register(...)`, `setMain(...)`, `addEffect(...)`

`context.audio.microphone` and `context.audio.speaker` supply the paired endpoints for a voice conversation pipeline. See the [Voice quickstart](../voice/voice-quickstart.md) for working examples.

Input devices are optional. `context.input.touch` is defined only when the platform exposes `config.Touch`, and `context.input.touchPanel` is defined only when the platform exposes `config.TouchPanel`. Check for `undefined` before attaching handlers.

`context.connectivity.network?.ready` resolves to `connected`, `skipped`, or `failed`. Network-dependent MODs can await it without importing host-internal network modules. Local peer sessions support ESP-NOW and BLE Serial through the same API; see [Local peer messaging](./local-peer-communication.md).

`options.tail` in `context.ui.showBalloon(text, options)` accepts `top-left`, `top-right`, `bottom-left`, or `bottom-right`. When omitted, bottom placement uses `top-left`, and an explicit `top` position uses `bottom-left`.

Use `context.i18n.localize(key, values?)` for text shown in a MOD Drawer button or Piu `Label`. It resolves the MOD catalog first, then the host catalog, and finally the key itself. See [Firmware localization](./localization.md) for catalog setup.

The legacy flat aliases are removed. Use the namespaced API on `StackchanContext`; see the [MOD Implementation Guide](./implementation-guide.md) for recipes.

### Lifecycle and errors

Runtime resources use `close()` as the release verb, and scoped handles implement `[Symbol.dispose]()` or `[Symbol.asyncDispose]()` for `using` and `await using` blocks.
`close()` is idempotent, and the app runtime releases owned resources in reverse order when the MOD closes.
`pause()` and `resume()` are operation-specific methods, not ownership release methods.

Optional hardware capabilities are `undefined` when the platform does not provide the device. For example, `context.camera`, `context.input.touch`, `context.input.touchPanel`, `context.input.imu`, and `context.connectivity.network` are optional.

Operations that can fail at runtime (audio playback and recording, asynchronous motion, camera, HTTP server, `localPeer.open()`, conversation, and context closure) return `Result` or `AsyncResult` (`Promise<Result>`). Branch on `result.ok` and inspect `result.error.code` (see [mod-operation-error.d.ts](../../typings/mod-operation-error.d.ts)). Once a local-peer session is open, `LocalPeerSession` methods (`discover()`, `send()`, `broadcast()`) return plain promises and reject with `LocalPeerError` on failure (such as `'timeout'`). Simple state updates and queries return plain values directly.

The wasm audio bridge is the only current public-capability implementation that polls an asynchronous host operation. Its 50 ms interval is declared as `WASM_AUDIO_BRIDGE_POLL_INTERVAL_MS` in the bridge contract and is limited to browser audio record and play status checks.

### RobotUI

`RobotUI` is the UI capability underlying `context.ui`.
It provides face and effect operations, drawer registration (`context.ui.drawer`), Mini-App registration (`context.ui.miniApps`), and fullscreen screen swaps (`setMain` / `showFace`) without requiring MODs to reach through `ui.application`.

### Motion capability

The public motion API exposes `pose`, `lookAt`, `lookAway`, `setPose`, `setTorque`, `acquireTorque`, and `withTemporaryTorque`.
For one-shot neck movements, await `context.motion.acquireTorque()`, handle `!acquired.ok`, and then attach `await using lease = acquired.value` to the unwrapped `MotionTorqueLease` so torque releases automatically when the block ends.
Low-level driver objects are internal to `host/modules/motion` and are not exposed to MODs.

### Audio capability

`context.audio.say(text)` uses the configured `SpeechPlayback` provider, which owns synthesis and playback as one operation. A MOD can replace it while audio is idle. `setSpeechPlayback(player)` returns a `Result` containing the previous player on success; pass that player back to restore it. The runtime borrows the installed player, installs its mouth-animation callbacks, and detaches those callbacks on replacement. It does not close either player. Do not use or change the installed player independently while the runtime owns its callbacks.

```ts
const previous = context.audio.setSpeechPlayback(player)
if (previous.ok) {
	try {
		const spoken = await context.audio.say('Hello')
		if (!spoken.ok) context.ui.showBalloon(spoken.error.message)
	} finally {
		const restored = context.audio.setSpeechPlayback(previous.value)
		if (!restored.ok) context.ui.showBalloon(restored.error.message)
	}
}
```

For bundled clips, import `SpeechPlayback` from `speech-playback-local`. Voice conversations instead take a synthesis-only `TTS` that produces an audio source. The pipeline's speaker owns playback and its completion.

`sing(koe, volume?)` plays stackchan-voice singing notation when the active speech player supports it.
It returns a failed `Result` for providers without singing support; it never sends the notation to ordinary speech synthesis as text.

`playAudio(buffer)` reports success only after playback completes. A buffer that was not played returns an error. The caller retains ownership of the buffer.

- [Using Text To Speech (TTS)](../voice/text-to-speech.md)
- [stackchan-voice speech and singing](../voice/stackchan-voice.md)
