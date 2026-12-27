# Local peer messaging

[日本語](./local-peer-communication_ja.md)

ESP32 Stack-chan targets expose nearby P2P messaging through `context.connectivity.localPeer` without requiring the Internet. The host hides transport differences behind one API that supports ESP-NOW and BLE Serial.

When `transport` is omitted, the host prefers ESP-NOW. The 4 MB `esp32/m5stack` build omits ESP-NOW and defaults to BLE.

## Open a session

```ts
const localPeer = context.connectivity.localPeer
if (!localPeer) {
	context.log.warn('localPeer is not supported on this device')
	return
}

const opened = await localPeer.open({
	service: 'com.example.my-mod',
	displayName: 'living-room',
	transport: 'ble', // pairs with the browser example below; use 'espnow' for device-to-device, or omit for platform default
})
if (!opened.ok) {
	context.ui.showBalloon(`localPeer: ${opened.error.code}`)
	return
}
const session = opened.value
```

Sessions with different `service` values do not receive each other's messages.
Only one session can be open at a time.
Requesting a transport that the board does not support returns `error.code === 'unsupported'` from `open()`.
Keep `const session = opened.value` for MOD-lifetime subscriptions and let `context.lifecycle.close()` release it when the MOD exits. Use `using session` or `session.close()` only when closing a short-lived session before `setup` returns.

## Discover and send

```ts
const peers = await session.discover({ timeoutMs: 750 })
if (peers.length > 0) {
	const receipt = await session.send(peers[0].id, 'pose.changed', {
		pan: 0.2,
		tilt: -0.1,
	})
	context.log.info(`delivery confirmed after ${receipt.attempts} attempt(s)`)
}
```

`send()` resolves once the remote local-peer layer reassembles the message and returns an acknowledgement. It does not guarantee that the remote MOD handler finished without error.
If no acknowledgement arrives, the host sends up to 3 total attempts (1 initial attempt and up to 2 retries) and then rejects with a `LocalPeerError` whose `code` is `'timeout'`.

## Subscribe and broadcast

```ts
const unsubscribe = session.subscribe('pose.changed', (message) => {
	const { payload } = message
	if (typeof payload !== 'object' || payload === null || Array.isArray(payload) || typeof payload.pan !== 'number') {
		return
	}
	context.log.info(`from=${message.peer.id}, pan=${payload.pan}`)
})

await session.broadcast('presence', { online: true })

// Keep subscribed while the MOD is running, or call unsubscribe() earlier when done.
context.lifecycle.onClose(unsubscribe)
```

Use `subscribe('*', handler)` to receive all message types.
`broadcast()` does not wait for acknowledgements or retry delivery.

## Limits and security

- `service` and `type` must be 1 to 64 UTF-8 bytes. `displayName` must be at most 32 bytes.
- `payload` must be JSON-compatible. The encoded message (including `service` and `type`) is limited to 2 KiB.
- ESP-NOW peers must share the same Wi-Fi radio channel. An offline device defaults to channel 1, while a Wi-Fi-connected device uses its access point's channel.
- Setting `sharedKey` (16 to 64 UTF-8 bytes, identical on all peers) authenticates unicast sends and acknowledgements after discovery. ESP-NOW also encrypts payloads, whereas BLE Serial HMAC detects tampering without encrypting message contents.
- Discovery and broadcast are unauthenticated and unencrypted. Do not broadcast secrets.
- A peer `id` is an opaque identifier. Do not parse its format or reuse it for another purpose.

## BLE Serial transport

Over BLE, Stack-chan advertises the Nordic UART Service as `STK`.
Connect from a Web Bluetooth browser on a PC or phone using the reusable client at [`web/local-peer/ble-local-peer.mjs`](../../../../../web/local-peer/ble-local-peer.mjs) from a user gesture that can open the browser device chooser.

```js
import BLELocalPeerCapability from './ble-local-peer.mjs'

const localPeer = new BLELocalPeerCapability()
const session = await localPeer.open({
	transport: 'ble',
	service: 'com.example.my-mod',
	displayName: 'browser',
})
const [stackchan] = await session.discover()
if (!stackchan) throw new Error('No matching Stack-chan peer found')
await session.send(stackchan.id, 'pose.changed', { pan: 0.2, tilt: -0.1 })
```

The BLE transport supports one connected central at a time.
`discover()` returns that connected central, and `broadcast()` sends to it without acknowledgement. A broadcast sent while disconnected is dropped.
Setup mode closes its BLE preference server before normal boot. A MOD that directly starts another BLE server cannot run alongside the BLE local-peer transport.

BLE unicast also supports `sharedKey`, authenticating sender, recipient, and payload with the same derived HMAC as ESP-NOW. BLE pairing or bonding alone does not set `peer.secure` to `true`.

See the [`pose_sync`](../../mods/examples/pose_sync/) example for a working MOD.
