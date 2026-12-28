# Local Peer Messaging (ESP-IDF / C++ MOD)

[日本語](./local-peer-communication_ja.md)

The ESP-IDF C++ host exposes local P2P messaging without Internet access through `ctx.connectivity.localPeer` ([`local_peer.hpp`](../../../../sdk/core/include/stackchan/local_peer.hpp) and [`peer_abi.h`](../../../../abi/include/stackchan/peer_abi.h)). One API covers both **ESP-NOW** and **BLE Serial** (Nordic UART Service).

## Transports and Error Codes

Select the transport via `sc_peer_open::transport`:

| `transport` value | Backend | Notes |
| --- | --- | --- |
| `0` (default) or `1` | ESP-NOW | Device-to-device over Wi-Fi radio ([`stackchan_peer.cpp`](../../target/stackchan_peer.cpp)) |
| `2` | BLE Serial (NUS) | Pairs with a PC or phone browser via Web Bluetooth ([`stackchan_peer_ble.cpp`](../../target/stackchan_peer_ble.cpp)) |

All `localPeer` and `LocalPeerSession` methods return `PeerResult<T>` or `PeerStatus` with `SC_PEER_*` error codes:

- `SC_PEER_RESULT_OK`: succeeded
- `SC_PEER_NOT_SUPPORTED`: unknown transport value or backend disabled
- `SC_PEER_INVALID`: invalid options, session already open, malformed peer ID, non-JSON payload, or wildcard `*` used as outgoing type
- `SC_PEER_UNAVAILABLE`: Wi-Fi radio unavailable, target peer unreachable/disconnected, or receive queue empty
- `SC_PEER_TOO_LARGE`: encoded message exceeds 2,048 bytes
- `SC_PEER_TIMEOUT`: no unicast acknowledgement received after 3 attempts
- `SC_PEER_CLOSED`: session was closed or invalidated
- `SC_PEER_TRANSPORT`: low-level ESP-NOW, BLE, or memory failure (or subscriber table full)

Retrieve this device's 12-character uppercase hex peer ID at any time with `ctx.connectivity.localPeer.id(idBuf)`.

## Open and Close a Session

Only one local-peer session can be active at a time. Sessions with different `service` strings ignore each other's frames.

```cpp
#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

LocalPeerSession session;

sc_status toStatus(PeerError err) {
    switch (err) {
    case SC_PEER_INVALID:
        return SC_INVALID;
    case SC_PEER_NOT_SUPPORTED:
    case SC_PEER_UNAVAILABLE:
        return SC_UNAVAILABLE;
    case SC_PEER_TOO_LARGE:
        return SC_LIMIT;
    default:
        return SC_IO;
    }
}

Status setup(StackchanContext& ctx) {
    // transport: 0/1 = ESP-NOW, 2 = BLE Serial
    constexpr sc_peer_open options{"com.example.my-mod", "living-room", "", 2};
    auto opened = ctx.connectivity.localPeer.open(options);
    if (opened.isErr()) {
        ctx.ui.showBalloon("localPeer open failed");
        return Status::err(toStatus(opened.error()));
    }
    session = opened.value();
    return Status::ok({});
}

Status teardown(StackchanContext&) {
    auto closed = session.close();
    return closed.isOk() ? Status::ok({}) : Status::err(toStatus(closed.error()));
}
} // namespace
```

Keep `session` across callbacks while the MOD runs and call `session.close()` in `onClose` (the host also closes any active endpoint automatically when the MOD exits). If the MOD should keep running when `open()` fails instead of aborting startup, handle the failure inside your callback and guard later calls with `session.active()`.

## Discover Peers and Send Unicast Messages

```cpp
sc_peer_list peers{};
if (session.discover(peers, 750).isOk() && peers.count > 0) {
    sc_peer_message msg{};
    msg.peer = peers.peers[0];
    detail::copy(msg.type, "pose.changed", 12);
    detail::copy(msg.payload, R"({"pan":0.2,"tilt":-0.1})", 23);

    auto sent = session.send(msg);
    if (sent.isOk()) {
        // msg.attempts holds 1..3; msg.message_id holds an 8-char hex ID.
    }
}
```

- `discover(list, timeoutMs)` waits up to `timeoutMs` (default `750`, maximum `60000`) and fills up to **19** peers (or **6** peers when `key` is set).
- `send(msg)` requires `msg.payload` to be valid JSON. If `msg.peer.id` is not yet in the peer table, the host triggers discovery for up to 750 ms before sending.
- Reliable unicast sends up to **3 attempts** (250 ms ACK wait each). `SC_PEER_RESULT_OK` confirms that the remote local-peer layer reassembled and acknowledged the packet, not that the remote MOD callback succeeded without error.

## Subscribe and Broadcast

Incoming messages trigger `SC_PEER_READY` and are dispatched automatically to handlers registered with `session.subscribe(...)` (up to **8** concurrent subscriptions; use `"*"` to receive all types).

```cpp
#include "stackchan/json_view.hpp"
#include "stackchan/mod.hpp"

void onPose(const sc_peer_message& msg, void* user) {
    unsigned len = 0;
    while (len < sizeof(msg.payload) && msg.payload[len])
        ++len;
    auto json = stackchan::JsonView::parse(msg.payload, len);
    float pan{};
    if (!json.uniqueAsciiIdentifier("pan").number(pan))
        return;
    auto& ctx = *static_cast<stackchan::StackchanContext*>(user);
    (void)ctx;
}

// Inside setup after opening session:
auto sub = session.subscribe("pose.changed", onPose, &ctx);

sc_peer_message presence{};
detail::copy(presence.type, "presence", 8);
detail::copy(presence.payload, R"({"online":true})", 15);
session.broadcast(presence);
```

- Remove a handler early with `session.unsubscribe(sub.value())`.
- `broadcast()` does not wait for acknowledgements and does not retry.

## Limits and Security

- **Field sizes**: `service` and `type` must be 1–64 UTF-8 bytes (`type` cannot be `"*"`); `name` is up to 32 bytes; `payload` must be valid JSON (nesting depth <= 32). The serialized envelope (`{"service":...,"type":...,"payload":...}`) cannot exceed **2,048 bytes** (`SC_PEER_TOO_LARGE`).
- **Buffering**: The host queues up to 4 incoming messages, reassembles up to 10 fragments (216 bytes each) within a 2-second window, and deduplicates message IDs for 30 seconds.
- **ESP-NOW Wi-Fi channel**: Connected stations use their access point's channel. Offline robots use `CONFIG_STACKCHAN_PEER_OFFLINE_CHANNEL` (default `1` in [`Kconfig.projbuild`](../../main/Kconfig.projbuild)). Peers must share the same channel.
- **Shared key (`sc_peer_open::key`)**: Leave empty for unauthenticated sessions, or set an identical 16–64 byte UTF-8 key on all peers:
  - Unicast messages and ACKs carry a 16-byte HMAC-SHA256 tag derived with domain `stackchan-local-peer-auth-v1:`.
  - ESP-NOW additionally encrypts unicast packets using an LMK derived with `stackchan-local-peer-v1:`.
  - BLE Serial authenticates unicast messages with HMAC (tamper detection) without encrypting the payload.
  - Discovery and broadcast are always unauthenticated and unencrypted; never broadcast secrets.
- **Peer IDs**: Treat `sc_peer_info::id` (12 hex characters) as an opaque identifier.

## BLE Serial Transport and Browser Interoperability

When opened with `transport = 2`, the host advertises the Nordic UART Service (`6e400001-b5a3-f393-e0a9-e50e24dcca9e`) as device name **`STK`** using the wire-compatible `SLB1` / `SLP1` framing ([`ble_record.cpp`](../../../../runtime/local_peer/ble_record.cpp)).

Connect from a Web Bluetooth browser using [`web/local-peer/ble-local-peer.mjs`](../../../../../web/local-peer/ble-local-peer.mjs) from a user gesture:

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

BLE transport constraints:

- Only one connected central is supported at a time. `discover()` returns that connected central, and `broadcast()` while disconnected succeeds locally while dropping the packet.
- NimBLE allows only one active GATT profile owner. BLE local-peer cannot run simultaneously with other BLE servers (`stk_ble`, `preference_ble`, or `beacon`).
- `peer.secure` becomes `1` only after `key` HMAC authentication succeeds; BLE pairing or bonding alone does not set `peer.secure`.

## Example and Verification

[`packages/examples/pose_sync/mod.cpp`](../../../../packages/examples/pose_sync/mod.cpp) synchronizes neck angles every 100 ms over ESP-NOW (`transport = 0`) without a shared key.

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/pose_sync/mod.cpp --std c++20 -o pose_sync.scmod
python3 ports/esp_idf/tools/mod.py install pose_sync.scmod --port PORT
```

To verify:

1. Install `pose_sync.scmod` on two CoreS3 units on the same Wi-Fi network (or both offline on channel 1).
2. Open the Drawer on both units (`Pose Sync` starts in `Stop`). Set one to `Leader` and the other to `Follower`.
3. Move the Leader's neck by hand and confirm the Follower mirrors the yaw/pitch pose. Use only on a trusted environment because `pose_sync` does not set `key`, and verify neck origin/limits before enabling servos.
