# API

[English](./api.md)

Host API 9 の基本概念と逆引きレシピは [MOD 実装ガイド](./implementation-guide_ja.md)から始めてください。
外部 MOD から音声会話を使う場合は、[MOD 実装ガイド](./implementation-guide_ja.md) および [03-conversation](../../tools/mod-cli/examples/03-conversation/) の `context.conversation` を参照してください。ホスト内部の音声パイプラインは [Voice quickstart](../voice/voice-quickstart.md)、独自 STT・TTS の作者は [PCM と音声の契約](../voice/stackchan-voice-adapters.md)を参照してください。

ｽﾀｯｸﾁｬﾝのソースコードには `TSDoc` 形式のコメントがついています。
このリポジトリでは、Node.js 側の検査と API ドキュメント生成のために `firmware/ports/moddable/tsconfig.json` を保持しています。

次のコマンドを実行すると、`docs/api` ディレクトリ配下にドキュメントを生成できます。

```console
$ npm run generate-apidoc
```

## 構成

Host API 9 の MOD は `mod-kit` の `defineMod` でエントリポイントを定義します。

```ts
import { defineMod } from 'mod-kit'

export default defineMod({
	setup(context) {
		context.ui.showBalloon('Hello, Stack-chan!')
	},
})
```

`defineMod` は低レベルのホストフック（`onLaunch`、`onContextCreated`、`onClose`）をラップし、スコープ付きの `StackchanContext` を渡します。`context` 経由で確保したリソースは、MOD の終了時や `setup` の例外発生時に逆順で自動解放されます。

`StackchanContext` は UI・motion・speech・input などの実装を独立して差し替えられるよう、13 の capability 名前空間を公開します。型定義の全体は [capabilities.ts](../../host/app/capabilities.ts) を参照してください。

- [StackchanContext](#stackchancontext): MOD に渡される 13 の runtime capability 名前空間
- [RobotUI](#robotui): Piu Application、顔、エフェクト、Mini-App、ドロワー UI の制御
- [Motion capability](#motion-capability): 公開 motion API による首姿勢・サーボトルク・視線移動の制御
- [Audio capability](#audio-capability): 公開 audio API による発話・歌唱・録音・メディア再生

## 座標系

![ｽﾀｯｸﾁｬﾝの座標系](../images/coordinate.jpg)

ｽﾀｯｸﾁｬﾝの座標系は **右手系** です。
右手の親指、人差し指と中指がそれぞれ直交するように曲げたとき、
親指が X 軸、人差し指が Y 軸、中指が Z 軸となります。

ｽﾀｯｸﾁｬﾝの顔が正面を向いているとき、各軸の正の方向は次のとおりです。

- X 軸の正方向: 顔の前側
- Y 軸の正方向: 顔の左側
- Z 軸の正方向: 頭側

また、回転の向きは軸の正の方向に対して右ねじが進む向きとなります。
ｽﾀｯｸﾁｬﾝの顔でいうと、各軸の周りを正の方向へ回転する場合次のようになります。

- ロール軸（X 軸まわりの回転）の正方向: ｽﾀｯｸﾁｬﾝから見て時計回りに首をかしげる動き
- ピッチ軸（Y 軸まわりの回転）の正方向: ｽﾀｯｸﾁｬﾝが下を向く動き
- ヨー軸（Z 軸まわりの回転）の正方向: ｽﾀｯｸﾁｬﾝが左を向く動き

ｽﾀｯｸﾁｬﾝの API においては **座標の単位はメートル、角度の単位はラジアンになります**。
座標系との対応は実際のソースコード（[`mods/examples/media_player/look-around.js`](../../mods/examples/media_player/look-around.js) など）も参考にしてください。

<p align="center">
  <img src="../images/axes.svg" alt="緑の点を目で追い、続いて首を動かすｽﾀｯｸﾁｬﾝ">
</p>

## 型

### StackchanContext

`StackchanContext` は次の 13 の名前空間を公開します。

- `context.face`: `setEmotion(...)`、`setColor(...)`、`setEyeOpen(...)`、`setMouthOpen(...)`
- `context.motion`: `pose`、`lookAt(...)`、`lookAway()`、`setPose(...)`、`setTorque(...)`、`acquireTorque()`、`withTemporaryTorque(...)`
- `context.scene`: 首・表情・エフェクトを同期再生する `create(timeline)`
- `context.audio`: `say(...)`、`sing(...)`、`record(...)`、`tone(...)`、`playAudio(...)`、`setSpeechPlayback(...)`、`microphone`、`speaker`、`media`、`webRadio`
- `context.i18n`: `locale`、`localize(key, values?)`
- `context.input`: `button`、`touch`、`touchPanel`、`imu`
- `context.lighting`: `led`、`lightOn(...)`、`lightOff(...)`、`lightBlink(...)`、`lightRainbow(...)`
- `context.camera?`: 静止画撮影の `open(...)`（カメラ非搭載機種では `undefined`）
- `context.conversation`: `PushToTalk`、`CascadedConversation`、`LiveConversation`、`remoteSession`
- `context.connectivity`: `network?.ready`、`localPeer`、`HttpServer`
- `context.lifecycle`: `closed`、`signal`、`onClose(...)`、`close()`
- `context.log`: `info(...)`、`warn(...)`、`error(...)`、`debug(...)`
- `context.ui`: `showBalloon(...)`、`drawer.addDrawerButton(...)`、`miniApps.register(...)`、`setMain(...)`、`addEffect(...)`

`context.audio.microphone` と `context.audio.speaker` は音声対話パイプラインのエンドポイントとして利用できます。実装例は [Voice quickstart](../voice/voice-quickstart.md) を参照してください。

input device は optional です。
`context.input.touch` は platform が `config.Touch` を公開している場合だけ定義されます。
`context.input.touchPanel` は platform が `config.TouchPanel` を公開している場合だけ定義されます。
MOD は touch handler を登録する前に `undefined` を確認してください。

`context.connectivity.network?.ready` は `connected`、`skipped`、`failed` のいずれかへ解決されます。
network が必要な MOD は、host 内部の network module を import せずにこれを await し、`skipped` や `failed` を扱えます。
local peer session では ESP-NOW と BLE Serial を同じ API で利用できます。詳しくは [ローカル P2P メッセージ通信](./local-peer-communication_ja.md) を参照してください。

`context.ui.showBalloon(text, options)` の `options.tail` では、吹き出しのトンガリを
`top-left`、`top-right`、`bottom-left`、`bottom-right` から選べます。
未指定時は、下配置なら `top-left`、`top` を指定した上配置なら `bottom-left` が選ばれます。

MOD の Drawer Button や Piu `Label` に表示する文字列は `context.i18n.localize(key, values?)` で取得します。
MOD 自身の辞書、host 辞書、キー文字列の順に解決されます。
辞書の追加方法は [Firmware のローカライズ](./localization_ja.md) を参照してください。

旧 flat API は廃止しました。名前空間付き API の書き方は [MOD 実装ガイド](./implementation-guide_ja.md) を参照してください。

### ライフサイクルとエラー

runtime resource の解放には `close()` を使い、単発ハンドルは `using` / `await using`（`[Symbol.dispose]()` / `[Symbol.asyncDispose]()`）にも対応しています。
`close()` は冪等であり、app runtime は MOD の終了時に所有リソースを逆順で解放します。
`pause()` と `resume()` は個別操作の一時停止と再開を表す名前であり、所有権の解放には使いません。

platform が device を提供しない optional hardware capability は `undefined` で表します。
たとえば `context.camera`、`context.input.touch`、`context.input.touchPanel`、`context.input.imu`、`context.connectivity.network` は optional です。

実行時に失敗しうる操作（音声の再生・録音、非同期モーション、カメラ、HTTP サーバー、`localPeer.open()`、会話、コンテキストの解放など）は `Result` または `AsyncResult`（`Promise<Result>`）を返します。`result.ok` と `result.error.code`（全一覧は [mod-operation-error.d.ts](../../typings/mod-operation-error.d.ts)）で分岐してください。セッションを開いた後の `LocalPeerSession` メソッド（`discover()`、`send()`、`broadcast()`）は通常の Promise を返し、失敗時（タイムアウトなど）は `LocalPeerError` で reject します。単純な状態変更や読み取りはそのまま値を返します。

wasm audio bridge は、現在の public capability 実装で唯一、非同期 host 操作を polling します。
50 ms の間隔は bridge contract の `WASM_AUDIO_BRIDGE_POLL_INTERVAL_MS` として宣言し、browser audio の record/play status 確認に限定します。

### RobotUI

`RobotUI` は `context.ui` の基盤となる UI capability です。
顔、エフェクト、ドロワー登録（`context.ui.drawer`）、Mini-App 登録（`context.ui.miniApps`）、全画面切り替え（`setMain` / `showFace`）を扱い、MOD が `ui.application` の内部へ到達しなくてよい API を提供します。

### Motion capability

公開 motion API は、`pose`、`lookAt`、`lookAway`、`setPose`、`setTorque`、`acquireTorque`、`withTemporaryTorque` を提供します。
単発の首動作では `const acquired = await context.motion.acquireTorque()` の結果を確認し、`!acquired.ok` を処理したうえで `await using lease = acquired.value` のように取り出した `MotionTorqueLease` へ `await using` を付けると、ブロック終了時に自動でトルクを解放できます。
低レイヤの driver object は `host/modules/motion` の内部実装であり、MOD には公開しません。

### Audio capability

`context.audio.say(text)` は設定済みの `SpeechPlayback` を使います。この方式は音声合成から再生完了までを一つの操作として扱います。音声が使われていないとき、`setSpeechPlayback(player)` で方式を差し替えられます。成功した場合、`Result` の `value` は取り外した方式です。同じメソッドに渡すと元に戻せます。

```ts
const previous = context.audio.setSpeechPlayback(player)
if (previous.ok) {
	try {
		const spoken = await context.audio.say('こんにちは')
		if (!spoken.ok) context.ui.showBalloon(spoken.error.message)
	} finally {
		const restored = context.audio.setSpeechPlayback(previous.value)
		if (!restored.ok) context.ui.showBalloon(restored.error.message)
	}
}
```

runtime は取り付けた方式を借用し、口パクのコールバックを設定します。差し替え時は古いコールバックを外しますが、どちらの方式も close しません。取り付けた方式を別の場所から直接使ったり、コールバックを書き換えたりしないでください。同梱音声素材には `speech-playback-local` の `SpeechPlayback` を使います。

音声会話の `TTS` はテキストから音声 Source を生成します。再生と再生完了の管理には、会話パイプラインが確保したスピーカーを使います。

`sing(koe, volume?)` は、使用中の `SpeechPlayback` が対応している場合に stackchan-voice の歌唱記法を再生します。
歌唱非対応の provider では失敗結果を返し、歌唱記法を通常の文章として読み上げることはありません。

`playAudio(buffer)` は再生完了時だけ成功します。再生できなかった場合はエラーを返します。バッファーの所有権は呼び出し側に残ります。

- [TTS（音声合成）の使用](../voice/text-to-speech_ja.md)
- [stackchan-voice の発話・歌唱](../voice/stackchan-voice.md)
