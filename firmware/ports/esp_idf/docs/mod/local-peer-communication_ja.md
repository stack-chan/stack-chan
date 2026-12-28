# ローカルピア通信（ESP-IDF / C++ MOD）

[English](./local-peer-communication.md)

ESP-IDF C++ ホストは、インターネット接続なしで近距離 P2P 通信を行う `ctx.connectivity.localPeer` API を提供します（[`local_peer.hpp`](../../../../sdk/core/include/stackchan/local_peer.hpp)、[`peer_abi.h`](../../../../abi/include/stackchan/peer_abi.h)）。単一の API で **ESP-NOW** と **BLE Serial**（Nordic UART Service）の両方を扱えます。

## トランスポートとエラーコード

使用するトランスポートは `sc_peer_open::transport` で指定します。

| `transport` 値 | 方式 | 備考 |
| --- | --- | --- |
| `0`（既定）または `1` | ESP-NOW | Wi-Fi 無線を使った機体間通信（[`stackchan_peer.cpp`](../../target/stackchan_peer.cpp)） |
| `2` | BLE Serial（NUS） | Web Bluetooth 対応ブラウザ等との接続（[`stackchan_peer_ble.cpp`](../../target/stackchan_peer_ble.cpp)） |

`localPeer` および `LocalPeerSession` の各メソッドは、`SC_PEER_*` エラーコードを持つ `PeerResult<T>` / `PeerStatus` を返します。

- `SC_PEER_RESULT_OK`：成功
- `SC_PEER_NOT_SUPPORTED`：未対応の `transport` 値または無効化された機能
- `SC_PEER_INVALID`：引数不正、セッション多重オープン、不正なピア ID、非 JSON ペイロード、送信種別への `"*"` 指定
- `SC_PEER_UNAVAILABLE`：無線利用不可、相手ピア未到達・切断、受信キュー空
- `SC_PEER_TOO_LARGE`：エンコード後のメッセージが 2,048 バイト超過
- `SC_PEER_TIMEOUT`：3 回試行してもユニキャスト ACK を受信できずタイムアウト
- `SC_PEER_CLOSED`：セッションが閉じられている
- `SC_PEER_TRANSPORT`：ESP-NOW / BLE 層またはメモリ確保の失敗（購読スロット満杯を含む）

自機の 12 桁 16 進ピア ID は `ctx.connectivity.localPeer.id(idBuf)` でいつでも取得できます。

## セッションの開始と終了

同時に開けるローカルピアセッションは 1 つだけです。`service` 文字列が異なるセッション同士はメッセージを相互に受信しません。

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

常駐利用する場合は `session` を保持し、`onClose` で `session.close()` を呼びます（MOD 終了時はホスト側も自動で閉じます）。`open()` 失敗時に MOD 起動を中断せず継続させたい場合は、コールバック内で失敗を処理し、以降の利用前に `session.active()` を確認してください。

## ピア探索とユニキャスト送信

```cpp
sc_peer_list peers{};
if (session.discover(peers, 750).isOk() && peers.count > 0) {
    sc_peer_message msg{};
    msg.peer = peers.peers[0];
    detail::copy(msg.type, "pose.changed", 12);
    detail::copy(msg.payload, R"({"pan":0.2,"tilt":-0.1})", 23);

    auto sent = session.send(msg);
    if (sent.isOk()) {
        // msg.attempts に試行回数 (1..3)、msg.message_id に 8 桁 16 進 ID が入る
    }
}
```

- `discover(list, timeoutMs)` は `timeoutMs`（既定 `750`、最大 `60000`）ミリ秒探索し、最大 **19 台**（共有鍵 `key` 指定時は最大 **6 台**）のピア情報を格納します。
- `send(msg)` の `msg.payload` は有効な JSON 文字列である必要があります。宛先 `msg.peer.id` が未発見の場合、ホストは送信前に最大 750 ms の探索を自動で行います。
- ユニキャストは 250 ms の ACK 待ちで最大 **3 回**送信します。`SC_PEER_RESULT_OK` は相手側のローカルピア層が再構成して ACK を返したことを示し、相手 MOD のハンドラ成功までは保証しません。

## 受信購読とブロードキャスト

メッセージが届くとホストが `SC_PEER_READY` を発火し、`session.subscribe(...)` で登録したハンドラへ自動配送されます（最大 **8 件**登録可能、`"*"` で全種別を受信）。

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

// session 開始後:
auto sub = session.subscribe("pose.changed", onPose, &ctx);

sc_peer_message presence{};
detail::copy(presence.type, "presence", 8);
detail::copy(presence.payload, R"({"online":true})", 15);
session.broadcast(presence);
```

- 途中で解除する場合は `session.unsubscribe(sub.value())` を呼びます。
- `broadcast()` は ACK を待たず、再送も行いません。

## 制限事項とセキュリティ

- **フィールド長・サイズ上限**：`service` と `type` は 1〜64 バイトの UTF-8（送信 `type` に `"*"` は不可）、`name` は最大 32 バイト、`payload` は有効な JSON（入れ子深さ 32 以下）。`service`・`type`・`payload` を含む JSON 全体が **2,048 バイト**を超えると `SC_PEER_TOO_LARGE` を返します。
- **キューと断片再構成**：ホスト受信キューは 4 通、断片再構成は最大 10 断片（各 216 バイト）・保持 2 秒、重複排除は 30 秒です。
- **ESP-NOW の Wi-Fi チャネル**：Wi-Fi 接続中はアクセスポイントのチャネルを使用します。オフライン時は [`Kconfig.projbuild`](../../main/Kconfig.projbuild) の `CONFIG_STACKCHAN_PEER_OFFLINE_CHANNEL`（既定 `1`）を使います。通信する端末は同じチャネルである必要があります。
- **共有鍵（`sc_peer_open::key`）**：空文字なら無認証、全ピアで同一の 16〜64 バイト UTF-8 を指定すると認証が有効になります。
  - ユニキャストと ACK に `stackchan-local-peer-auth-v1:` から導出した鍵の HMAC-SHA256 先頭 16 バイトを付与します。
  - ESP-NOW ではさらに `stackchan-local-peer-v1:` から導出した LMK による暗号化が行われます。
  - BLE Serial は HMAC による改ざん検知のみで、ペイロード自体は暗号化しません。
  - 探索とブロードキャストは常に無認証・平文です。秘匿情報はブロードキャストしないでください。
- **ピア ID**：`sc_peer_info::id`（12 桁 16 進）は不透明な識別子として扱い、形式を前提にした加工は避けてください。

## BLE Serial とブラウザ連携

`transport = 2` で開くと、ホストは Nordic UART Service（`6e400001-b5a3-f393-e0a9-e50e24dcca9e`）をデバイス名 **`STK`** でアドバタイズし、ワイヤー互換の `SLB1` / `SLP1` フレーミングで通信します（[`ble_record.cpp`](../../../../runtime/local_peer/ble_record.cpp)）。

PC やスマートフォンの Web Bluetooth 対応ブラウザからは、[`web/local-peer/ble-local-peer.mjs`](../../../../../web/local-peer/ble-local-peer.mjs) をユーザー操作イベント内から呼び出して接続できます。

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

BLE トランスポートの制約：

- 同時に接続できるセントラルは 1 台のみです。`discover()` は接続中のセントラルを返し、未接続時の `broadcast()` はパケットを破棄します。
- NimBLE の GATT プロファイル所有者は 1 つに限定されるため、`stk_ble`・`preference_ble`・`beacon` など他の BLE サーバーと同時に開くことはできません。
- `peer.secure` は `key` による HMAC 認証に成功した場合のみ `1` になります。BLE ペアリング・ボンディング単体では `1` になりません。

## サンプルと確認方法

[`packages/examples/pose_sync/mod.cpp`](../../../../packages/examples/pose_sync/mod.cpp) は、ESP-NOW（`transport = 0`、共有鍵なし）で首の角度を 100 ms 周期で同期するサンプルです。

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/pose_sync/mod.cpp --std c++20 -o pose_sync.scmod
python3 ports/esp_idf/tools/mod.py install pose_sync.scmod --port PORT
```

確認手順：

1. 同じ Wi-Fi に接続した（または双方オフラインでチャネル 1 の）CoreS3 を 2 台用意し、`pose_sync.scmod` を導入します。
2. 両機体のドロワーで `Pose Sync`（初期状態 `Stop`）を開き、片方を `Leader`、もう片方を `Follower` に設定します。
3. `Leader` 側の首を手で動かし、`Follower` 側が yaw / pitch に追従することを確認します。送信元認証を行わないため信頼できる環境のみで使用し、事前に首の原点と可動範囲を確認してください。
