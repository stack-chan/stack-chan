# Receive an audio call

On a compatible Host API 9 build, `context.connectivity.audioCall` listens for WebRTC calls from a browser. Check for the property before using it.

1. Pass the HTTPS origin and the device token in `listen({ endpoint })`. Pass the trusted PEM certificate as `endpoint.certificate` when the server requires one. Keep the token in the MOD's private configuration.
2. Use `subscribeIncoming` to show an answer control. Wait for the user to choose it and for any ringtone playback to finish.
3. Call `incoming.accept({ neckControl: false })` to accept an audio-only call. Offer a control that explains remote neck movement before passing `neckControl: true`.
4. Use the returned session to mute the local microphone, subscribe to state or playback levels, or end the call.

If `incoming.cameraAvailable` is `true`, the MOD can also offer to share images from the Stack-chan camera. Explain camera sharing on the answer control. Pass `camera: true` to `incoming.accept` only when the user chooses that control. The Host opens the camera when the connected browser requests images. Stopping the preview or ending the call releases the camera. An unavailable camera leaves the audio call active.

The CoreS3 phone demo sends 96 × 96 RGB565 images at up to one frame every two seconds over its WebRTC DataChannel. Pending control messages take priority over image chunks.

```ts
import type { AudioCallEndpoint, IncomingAudioCall } from 'capabilities'

function listen(endpoint: AudioCallEndpoint) {
  const audioCall = context.connectivity.audioCall
  if (!audioCall) return
  const opened = audioCall.listen({ endpoint })
  if (!opened.ok) {
    context.log.warn(opened.error.code)
    return
  }
  opened.value.subscribeIncoming((incoming) => showAnswerButton(() => accept(incoming)))
}

async function accept(incoming: IncomingAudioCall) {
  const accepted = await incoming.accept({ neckControl: false })
  if (!accepted.ok) {
    context.log.warn(accepted.error.code)
    return
  }
  const session = accepted.value
  session.subscribeState(({ state }) => context.log.info(state))
}
```

The sample uses `context` from the MOD's `setup` and a `showAnswerButton` callback supplied by the MOD. See the [phone call MOD](../../mods/examples/phone_call/mod.js) for a complete example.

`incoming.subscribeState` reports `ringing`, `accepting`, or `closed`. `session.subscribeState` reports `connecting`, `connected`, or `closed`, with a `neckControl` value of `disabled`, `active`, or `unavailable`. These two subscriptions deliver the current state at registration and return an unsubscribe function. `subscribePlaybackLevel` reports the received audio level as a number from 0 to 1.

The Host sends microphone audio only after local acceptance. To enable neck control, the signaling server must authorize the registered caller and the local acceptance must request it. Control loss stops remote movement while the voice call can continue. Call `await session.setMuted(true)` to mute the local microphone. Call `await session.close()` to end only this call, or `await listener.close()` to stop listening and end any active call. The Host closes the listener when its owning context closes.
