# 音声通話の着信を受ける

対応するHost API 9では、`context.connectivity.audioCall` でブラウザからのWebRTC通話を受けられます。MODの起動時にプロパティの有無を確かめてください。

1. `listen({ endpoint })` にシグナリングサーバーのHTTPSオリジンと端末トークンを渡します。サーバー専用の証明書が必要な場合は、信頼するPEM証明書を `endpoint.certificate` に渡してください。トークンはMODの非公開設定に置きます。
2. `subscribeIncoming` で着信を受けて応答操作を表示します。利用者が応答を選び、着信音の再生が終わるまで待ちます。
3. 音声だけの通話には `incoming.accept({ neckControl: false })` を使います。首の遠隔操作も許可する場合は、応答操作にその旨を表示し、利用者が選んだときに `neckControl: true` を渡します。
4. 応答で得たセッションを使い、マイクのミュート、状態や再生レベルの購読、終了を行います。

`incoming.cameraAvailable` が `true` のときは、スタックチャンのカメラ画像も共有できます。応答操作にカメラ共有の説明を表示し、利用者が許可したときだけ `incoming.accept` に `camera: true` を渡します。通話相手がブラウザから画像を要求すると、Hostがカメラを開きます。画像共有の停止または通話終了でカメラを解放します。カメラが利用できない場合も音声通話は続きます。

CoreS3の通話デモは、96×96のRGB565画像をWebRTCのDataChannelで最大2秒に1枚送ります。操作メッセージを画像より優先します。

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

例の `context` はMODの `setup` に渡されます。`showAnswerButton` はMODの応答UIに置き換えてください。[通話MODの実装](../../mods/examples/phone_call/mod.js)

着信の `subscribeState` は `ringing`、`accepting`、`closed` を通知します。セッションの `subscribeState` は `connecting`、`connected`、`closed` と、首操作の状態 `disabled`、`active`、`unavailable` を通知します。どちらも登録時に現在の状態を渡し、戻り値の関数で購読を解除できます。`subscribePlaybackLevel` は受信音のレベルを0〜1の数値で通知します。

本体で応答した後にHostがマイクの音声を送ります。首操作は、シグナリングサーバーが登録済みの相手に操作を許可し、本体でも応答時に許可した場合に有効になります。制御接続を失ったときは首の遠隔指令を止め、音声通話は続けられます。マイクをミュートするには `await session.setMuted(true)` を呼びます。通話だけを終了するには `await session.close()`、着信受付も終了するには `await listener.close()` を呼びます。着信リスナーは所有するコンテキストを閉じたときにも解放されます。
