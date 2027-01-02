# Stack-chan MOD Implementation Guide (Moddable / Host API 9)

[日本語](./implementation-guide_ja.md)

This guide is for developers who know basic TypeScript or JavaScript, even if you have never done embedded development before. Environment setup and build steps are omitted so you can focus on how MODs work, why the APIs are shaped the way they are, and copy-pasteable recipes for common tasks. (This guide covers the Moddable JS/XSA edition; ESP-IDF C++ MODs use a different format.)

---

## Part 1: Five Basics to Know Before Writing a MOD

### 1. What is a MOD?

Inside Stack-chan, software is split into two parts:

- **Host (base firmware)**: The foundation that draws the face, connects to Wi-Fi, and drives the screen, audio, and motors.
- **MOD**: Your custom add-on, packaged into a small `.xsa` file that loads on top of the host without reflashing the whole firmware.

<p align="center">
  <img src="../images/host-mod.svg" alt="Switch between conversation and music MODs on the same host.">
</p>

Think of it like installing an app on a phone or a mod in a game. Here is the smallest possible MOD:

```ts
import { defineMod } from 'mod-kit'

export default defineMod({
	setup(context) {
		context.ui.showBalloon('Hello, Stack-chan!')
		context.log.info('hello shown')
	},
})
```

Once the device finishes booting, `setup(context)` runs once. This example shows a speech balloon reading `"Hello, Stack-chan!"` and prints `hello shown` to the log.

### 2. Why does everything go through `context`?

Unlike a PC browser, a microcontroller has **only one physical copy** of each hardware resource: one camera, one microphone, one speaker, one set of neck servos, and one screen. The host firmware uses them too.

If a MOD touched hardware directly, it would collide with the host, corrupt the screen, or freeze the device. Instead, every action goes through `context` as a single gateway.

![Accessing hardware through context](../images/mod-context-gateway.png)

- Use `context.*` for UI, expressions, neck motion, audio, camera, and networking.
- Importing host-internal modules (`http-server-service`, `stackchan/voice`, etc.) at runtime is blocked at build time by the MOD CLI. Type-only `import type` statements are allowed.
- Some boards do not have a camera or microphone. Capabilities that may be absent are marked optional (`?`) in TypeScript, so check for existence first (for example, `if (!context.camera) return`).

#### Capabilities available on `context`

Full type definitions live in [capabilities.ts](../../host/app/capabilities.ts).

| Namespace | What you can do | Optional members (`?`) depending on board/build |
| --- | --- | --- |
| `context.ui` | Speech balloons, Drawer menu (`ui.drawer`), fullscreen views, Mini-App registration | `pauseFaceMotion`, `showBalloonLines` |
| `context.face` | Expressions, eye/mouth openness, face colors | None |
| `context.motion` | Neck pose, gaze, temporary servo torque (`acquireTorque`) | None |
| `context.scene` | Synchronized neck, expression, and effect timelines | None |
| `context.audio` | Speech (`say`), singing, beep tones, recording/playback, web radio | `microphone`, `media`, `webRadio`, `volume` |
| `context.input` | Physical buttons, screen touch, head touch panel, IMU | `button`, `touch`, `touchPanel`, `imu` |
| `context.lighting` | Turn LEDs on, blink, rainbow | `led` (available keys depend on hardware) |
| `context.camera?` | Capture still photos | The whole namespace is `undefined` on boards without a camera |
| `context.conversation` | Voice conversation (Cascaded / Live) and Push-to-Talk | `remoteSession`, `openRealtimePerformance` |
| `context.connectivity` | Local HTTP server, Wi-Fi readiness, nearby BLE / ESP-NOW (`localPeer`) | `network`, `localPeer` |
| `context.i18n` | Localized strings matching the device language | None |
| `context.log` | Debug logging (`info`, `warn`, `error`, `debug`; trailing newline added automatically) | None |
| `context.lifecycle` | Scope state (`closed`, `signal`) and custom teardown hooks (`onClose`) | None |

### 3. What is ownership (borrowing and returning), and why does it matter?

The most common pitfall in embedded development is **forgetting to return hardware or memory when you are done with it**.

Microcontrollers have very little RAM and only one of each peripheral. Forgetting to release a resource causes real problems:

- **Forgetting to release the camera** -> The camera stays active after a photo, consuming RAM and leaving the touch panel unresponsive on boards where camera and touch share resources.
- **Forgetting to release servo torque** -> The neck stays stiff and other animations or natural movements stop working.
- **Forgetting to close an HTTP port or BLE session** -> Reopening it later fails because the port or radio is still busy.
- **Forgetting to unsubscribe a button listener** -> Old callbacks keep firing in the background even after you close a screen.

#### Two simple rules in Stack-chan MODs

![Auto release and using blocks](../images/mod-ownership-using.png)

1. **Everything through `context` is returned automatically.**
   Menus, balloons, button subscriptions, HTTP servers, conversations, cameras, and torque leases acquired through `context` are automatically released in reverse order when your MOD or Mini-App ends (or if `setup` throws halfway through).
   You only need `context.lifecycle.onClose(() => ...)` for things you created outside `context` (such as a custom timer or an in-flight promise).
2. **Use `using` / `await using` when you want to return something right away.**
   For one-shot tasks like taking a single photo, moving the neck once, or playing one MP3, you want to give the hardware back as soon as the block ends rather than waiting for the MOD to exit. Prefix the variable with `using` or `await using`:

```ts
const acquired = await context.motion.acquireTorque()
if (!acquired.ok) return
await using motion = acquired.value // Automatically released when leaving this { } block
await motion.setPose({ position: { x: 0, y: 0, z: 0 }, rotation: { r: 0, p: -0.1, y: 0.3 } }, 0.5)
```

With `using` / `await using`, the resource is always returned when leaving the block, even on an early `return` or an exception. Releasing early also detaches it from automatic teardown so it is never closed twice.

| Syntax | Handles | What happens when leaving the block |
| --- | --- | --- |
| `using h = ...` | `CameraFrame`, `HttpListener`, `LocalPeerSession`, `showBalloon` / `addDrawerButton` handles | Synchronously released via `[Symbol.dispose]()` |
| `await using h = ...` | `MotionTorqueLease`, `CameraSession`, `ModConversation`, `MediaSession`, `WebRadioSession` | Awaits `close()` via `[Symbol.asyncDispose]()` |

### 4. Why `if (!res.ok)` instead of `try / catch`? (Fail vs. Defect)

![Fail vs Defect](../images/mod-fail-vs-defect.png)

In functional programming and Railway Oriented Programming (ROP), errors fall into two distinct categories:

| Category | Meaning | Examples in a Stack-chan MOD | How it is handled |
| --- | --- | --- | --- |
| **Fail** (expected failure) | Your code is valid, but runtime conditions can legitimately fail | Camera or mic is busy, Wi-Fi is offline, port is in use, unsupported board | **Returned as `Result`**. Branch with `if (!res.ok)` to show a message or retry |
| **Defect** (bug / broken invariant) | A mistake in code or an unexpected failure of an invariant | Reading a property of `undefined`, invalid runtime types, teardown failure in `using` | **Thrown as an exception (`throw`)**. Do not swallow it; fix the root cause |

On a microcontroller, expected failures happen all the time. If those threw exceptions, forgetting one `try / catch` would halt the device. Therefore, operations that can fail return a `Result` box instead of throwing:

- Success: `{ ok: true, value: ... }`
- Failure (Fail): `{ ok: false, error: { code: '...', message: '...' } }`

```ts
const opened = await context.connectivity.localPeer?.open({ transport: 'ble', service: 'my-service' })
if (!opened) return // Board without BLE
if (!opened.ok) {
	context.ui.showBalloon(`BLE failed: ${opened.error.code}`)
	return
}
using session = opened.value // TypeScript guarantees this succeeded
```

If you forget `if (!opened.ok)` and access `opened.value` directly, TypeScript stops the build with a type error. Simple state updates that cannot fail (showing a balloon, setting an expression, turning on an LED) do not return a `Result` and can be called directly.

Common `error.code` values (full list in [mod-operation-error.d.ts](../../typings/mod-operation-error.d.ts)):

- `camera-busy` / `audio-busy` / `busy` — Another feature currently owns the camera, audio, or motion
- `camera-failed` / `audio-failed` / `motion-failed` / `connectivity-failed` / `conversation-failed` — Hardware or I/O operation failed
- `http-invalid-options` / `http-listen-failed` — Invalid HTTP config or port already in use
- `unsupported` — Not supported on this board or firmware build
- `context-closed` — Called after the MOD or Mini-App already closed

### 5. Resident MOD vs. Mini-App

Stack-chan gives you two places to put your features:

![Resident MOD and Mini-App lifecycle](../images/mod-vs-miniapp.png)

- **Resident MOD (`setup(context)`)**: Features that stay active from boot until restart (button shortcuts, Drawer menu items, HTTP server, background behaviors).
- **Mini-App (`context.ui.miniApps.register`)**: Dedicated screens opened from the launcher and closed when done (counter, timer, remote control UI).

One important rule for Mini-Apps: **always use the `context` passed into `create({ context })`**. If you capture the outer `setup(context)` instead, buttons and audio will keep running after the user closes the Mini-App (the MOD CLI also flags this at build time).

---

## Part 2: Recipes by Goal

### Quick Reference

| What you want to do | API to use | Key tip |
| --- | --- | --- |
| Show a balloon or Drawer button | `context.ui.showBalloon` / `ui.drawer.addDrawerButton` | Cleaned up automatically on exit |
| Move face, neck, and LED once | `context.face` / `motion.acquireTorque` / `lighting` | Use `await using` on the torque lease |
| Play a synchronized neck + face + effect animation | `context.scene.create` -> `play()` | `play()` waits until finished |
| React to physical buttons or head touch | `button.subscribe` / `touchPanel.subscribe` | Unsubscribed automatically on exit |
| Speak, beep, or record and play audio | `context.audio.say` / `tone` / `record` / `playAudio` | Always check `if (!res.ok)` |
| Run AI voice conversation | `context.conversation.{Cascaded,Live}Conversation` | Validate with `create`, begin with `start` |
| Build a launcher screen (Mini-App) | `context.ui.miniApps.register` | Use `context` from `create({ context })` |
| Start a local HTTP API | `context.connectivity.HttpServer.create` -> `start` | Reachable on your LAN (no auth) |
| Communicate with nearby devices over BLE | `context.connectivity.localPeer?.open` | Wrap with `using session` |
| Stream an MP3 or web radio URL | `context.audio.media?.open` / `webRadio?.open` | Wait on `await session.done` |
| Take one camera photo | `context.camera?.open` -> `capture` | Use `await using session` and `using frame` |
| Wait for Wi-Fi or log messages | `context.connectivity.network?.ready` / `context.log` | No `\n` needed in `context.log` |

---

### Recipe 1: Add a Drawer Button and Show a Balloon

```ts
import { defineMod } from 'mod-kit'

export default defineMod({
	setup(context) {
		context.ui.drawer.addDrawerButton({
			key: 'my-mod-ping',
			label: 'Say Hello',
			callback: () => {
				context.ui.showBalloon('Hello from Drawer!')
			},
		})
	},
})
```

### Recipe 2: Change Expression, LED, and Move the Neck Once

Borrow servo torque with `acquireTorque()` and release it immediately when the block finishes using `await using`.

```ts
import { Emotion } from 'face-state'

context.face.setEmotion(Emotion.HAPPY)
context.lighting.lightOn('head', 0, 128, 255, 1000)

const acquired = await context.motion.acquireTorque()
if (!acquired.ok) {
	context.log.warn(`motion acquire failed: ${acquired.error.code}`)
	return
}
await using motion = acquired.value
const moved = await motion.setPose(
	{ position: { x: 0, y: 0, z: 0 }, rotation: { r: 0, p: -0.1, y: 0.3 } },
	0.5,
)
if (!moved.ok) {
	context.log.warn(`motion failed: ${moved.error.code}`)
}
```

### Recipe 3: Play a Synchronized Scene

Use `context.scene` when you want to coordinate expressions, effects, and neck movement on a timeline.

```ts
import { Emotion } from 'face-state'
import { defineMod } from 'mod-kit'
import type { Timeline } from 'stackchan/scene'

const timeline: Timeline = {
	durationMs: 1200,
	cues: [
		{ atMs: 0, frame: { expression: Emotion.HAPPY, effect: 'heart' } },
		{ atMs: 600, frame: { expression: Emotion.NEUTRAL, effect: null } },
	],
}

export default defineMod({
	setup(context) {
		const created = context.scene.create(timeline)
		if (!created.ok) {
			context.ui.showBalloon(`Scene error: ${created.error.code}`)
			return
		}
		const scene = created.value
		const panel = context.input.touchPanel
		if (!panel) return

		panel.subscribe((event) => {
			if (!event.tap) return
			void scene.play().then((result) => {
				if (!context.lifecycle.closed && !result.ok) {
					context.log.info(`scene: ${result.error.code}`)
				}
			})
		})
	},
})
```

### Recipe 4: React to Buttons and Head Touch

```ts
context.input.button?.a?.subscribe((event) => {
	if (event.pressed) context.ui.showBalloon('A pressed')
})
```

### Recipe 5: Record Audio, Play Audio, Speak, and Beep

```ts
async function recordAndPlay() {
	const captured = await context.audio.record(2000)
	if (!captured.ok) {
		context.ui.showBalloon(`Record: ${captured.error.code}`)
		return
	}
	const played = await context.audio.playAudio(captured.value)
	if (!played.ok) {
		context.ui.showBalloon(`Play: ${played.error.code}`)
	}
}
```

If the MOD or Mini-App closes while recording, subsequent `playAudio()` calls safely return `context-closed` and `showBalloon()` is a no-op. Other audio shortcuts:

- Speak: `await context.audio.say('Hello!')`
- Sing: `await context.audio.sing(koe)`
- Beep: `await context.audio.tone(880, 200)`

### Recipe 6: Voice Conversation (Cascaded / Live)

<p align="center">
  <img src="../images/talk.svg" alt="Stack-chan listens and replies aloud.">
</p>

```ts
const turn = context.conversation.PushToTalk.create()
if (!turn.ok) return
const ptt = turn.value

const prepared = context.conversation.CascadedConversation.create({
	provider: { stt, agent, tts, turnDetector: ptt.detector, voice: 'default' },
	microphoneMuted: false,
	onEvent(event) {
		if (event.type === 'output.text') context.ui.showBalloon(event.delta)
		else if (event.type === 'error') context.ui.showBalloon(`Error: ${event.code}`)
	},
})
if (!prepared.ok) return

const opened = await prepared.value.start()
if (!opened.ok) {
	context.ui.showBalloon(`Start failed: ${opened.error.code}`)
	return
}
context.input.button?.a?.subscribe((event) => {
	if (event.pressed) ptt.press()
	else ptt.release()
})
```

For a single-function session, you can also use `await using session = opened.value`. `LiveConversation` follows the same `create` -> `start` pattern.

### Recipe 7: Build a Launcher Mini-App

Build UI widgets (`Container`, `Label`) with Moddable's `piu/MC` library. Keep `createCounterApp` as a top-level function and use the `{ context }` parameter.

```ts
import { defineMod } from 'mod-kit'
import { Container, Label, Skin, Style } from 'piu/MC'
import type { MiniAppContext, MiniAppDefinition } from 'mini-app'

const ink = new Style({ font: 'k8x12-12', color: '#111111', horizontal: 'center', vertical: 'middle' })
const bg = new Skin({ fill: '#ffffff' })

function createCounterApp({ width, height, context }: MiniAppContext): Container {
	let count = 0
	const label = new Label(null, { left: 0, right: 0, top: 0, bottom: 0, style: ink, string: 'Count: 0' })

	context?.input.button?.a?.subscribe((event) => {
		if (!event.pressed) return
		count += 1
		label.string = `Count: ${count}`
	})

	return new Container(null, { left: 0, top: 0, width, height, skin: bg, contents: [label] })
}

const counterApp: MiniAppDefinition = {
	id: 'example.counter',
	title: 'Counter',
	create: createCounterApp,
}

export default defineMod({
	setup(context) {
		context.ui.miniApps.register(counterApp)
	},
})
```

### Recipe 8: Start a Local HTTP Server

```ts
import type { HttpListener } from 'capabilities'
import { defineMod } from 'mod-kit'

export default defineMod({
	setup(context) {
		let server: HttpListener | undefined
		const prepared = context.connectivity.HttpServer.create({
			port: 8080,
			maxRequestBodyBytes: 0,
			routes: [{ method: 'GET', path: '/status', handle: (c) => c.json({ device: 'Stack-chan', status: 'ready' }) }],
		})
		if (!prepared.ok) {
			context.ui.showBalloon(`HTTP config: ${prepared.error.code}`)
			return
		}
		const config = prepared.value

		context.ui.drawer.addDrawerButton({
			key: 'http-start',
			label: 'Start HTTP',
			callback: () => {
				if (server) return
				const opened = config.start()
				if (!opened.ok) {
					context.ui.showBalloon(`HTTP listen: ${opened.error.code}`)
					return
				}
				server = opened.value
			},
		})
		context.ui.drawer.addDrawerButton({
			key: 'http-stop',
			label: 'Stop HTTP',
			callback: () => {
				if (!server) return
				if (server.close().ok) server = undefined
			},
		})
	},
})
```

Plain HTTP is reachable by any device on the same LAN. Do not expose secrets or dangerous actions without authentication.

### Recipe 9: Communicate with Nearby Devices over BLE

```ts
const localPeer = context.connectivity.localPeer
if (!localPeer) return

const result = await localPeer.open({
	transport: 'ble',
	service: 'tech.stackchan.example.ble-v1',
	displayName: 'my-stackchan',
})
if (!result.ok) {
	context.ui.showBalloon(`BLE: ${result.error.code}`)
	return
}
using session = result.value
const peers = await session.discover({ timeoutMs: 3000 })
```

### Recipe 10: Stream an MP3 or Web Radio URL

```ts
const media = context.audio.media
if (!media) return

const cancelScope = context.audio.createCancelScope()
try {
	const opened = await media.open(
		{ mode: 'finite', url: mediaUrl },
		{
			signal: cancelScope.signal,
			onStateChanged: (state) => context.log.info(`media state=${state}`),
		},
	)
	if (!opened.ok) {
		context.ui.showBalloon(`Media: ${opened.error.code}`)
		return
	}
	await using session = opened.value
	await session.done
} finally {
	cancelScope.dispose()
}
```

### Recipe 11: Capture One Photo and Release Immediately

Cameras consume significant RAM and may pause the touch panel while active. Release both `session` and `frame` with `await using` / `using`.

```ts
const CAPTURE = { width: 160, height: 120, imageType: 'rgb565le' } as const

const opened = await context.camera?.open(CAPTURE)
if (!opened) {
	context.ui.showBalloon('Camera is not supported on this device.')
	return
}
if (!opened.ok) {
	context.ui.showBalloon(`Camera open: ${opened.error.code}`)
	return
}

await using session = opened.value
const captured = await session.capture(CAPTURE)
if (!captured.ok) {
	context.ui.showBalloon(`Camera capture: ${captured.error.code}`)
	return
}
using frame = captured.value
if (!frame) {
	context.ui.showBalloon('Camera returned no image.')
	return
}
context.ui.showBalloon(`${frame.width}x${frame.height} ${frame.imageType}, ${frame.buffer.byteLength} bytes`)
```

### Recipe 12: Wait for Wi-Fi, Logging, and Localization

```ts
const network = context.connectivity.network
if (network) {
	const ready = await network.ready
	if (ready.status === 'connected') {
		context.log.info('Wi-Fi connected')
	} else {
		context.log.warn(`Offline: ${ready.reason}`)
	}
}
```

Use `context.i18n` to resolve localized strings matching the device's language setting.

---

## Part 3: Common Pitfalls and How to Fix Them

### Caught automatically at build or flash time

| Error message | Cause | Fix |
| --- | --- | --- |
| `Property 'value' does not exist` (`tsc`) | Accessed `res.value` without checking `if (!res.ok)` | Branch on `if (!res.ok) return` first |
| `use context for HTTP and voice` (MOD CLI) | Value-imported an internal host module | Call runtime APIs through `context.*` and use `import type` for types |
| `mini-app create() must use its own ({ context })` (MOD CLI) | Mini-App `create()` referenced the outer `setup(context)` | Use the `context` passed to `create({ context })` |
| `check the Result and manage the returned handle` / `release CameraFrame` (MOD CLI) | Ignored the return value of `camera.open` / `acquireTorque`, or did not release `CameraFrame` | Store the `Result`, check `ok`, and release with `using` / `await using` (or `close()`) |
| `Incompatible MOD host API` (flash preflight) | Host firmware and MOD were built for different Host API versions | Rebuild the MOD for the same Host API 9 generation as the host |

### Things to watch out for at runtime

| Symptom | Cause | How to prevent it |
| --- | --- | --- |
| Rapid button taps cause recording, camera, or scene failures | Started a new operation before the previous one finished | Guard with an in-progress flag or `await`, and handle `busy` / `audio-busy` / `camera-busy` |
| Camera or neck stays locked out from other features | Left a one-shot handle open until MOD exit | Attach `using` / `await using` to one-shot camera, torque, and playback handles |
| Unwanted logs or `fetch` requests run right after closing | Continued external side effects after a long `await` | Check `if (context.lifecycle.closed) return` before external `fetch` calls or log output |
