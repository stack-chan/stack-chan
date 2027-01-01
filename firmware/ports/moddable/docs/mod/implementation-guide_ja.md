# Stack-chan MOD 実装ガイド（Moddable 版・Host API 9）

[English](./implementation-guide.md)

TypeScript / JavaScript は少し書けるけれど、マイコンや組み込み開発は初めてという方向けのガイドです。環境構築とビルド手順は省き、「MOD の仕組み」「なぜその書き方をするのか」「やりたいことから探せるレシピ」に絞って解説します（ESP-IDF / C++ 版 MOD とは別形式です）。

---

## 第 1 部 MOD の基本（まず知っておく 5 つのこと）

### 1. そもそも MOD って何？

Stack-chan の中身は、大きく 2 つに分かれています。

- **本体（Host）**: 顔を表示したり、Wi-Fi につないだり、画面やモーターを動かす土台のプログラム。
- **MOD（モッド）**: あなたが書く追加機能。`.xsa` という小さなファイルにまとめて、本体を丸ごと書き換えずに後から載せられます。

<p align="center">
  <img src="../images/host-mod.svg" alt="同じHostの上で会話や音楽のMODを入れ替える">
</p>

スマホにアプリを入れたり、ゲームに MOD を入れたりする感覚に近いです。まずは一番シンプルな MOD を見てみましょう。

```ts
import { defineMod } from 'mod-kit'

export default defineMod({
	setup(context) {
		context.ui.showBalloon('Hello, Stack-chan!')
		context.log.info('hello shown')
	},
})
```

端末の起動が終わると、この `setup(context)` が 1 回呼ばれます。上のコードなら、起動時に「Hello, Stack-chan!」という吹き出しが出て、ログに `hello shown` と表示されます。

### 2. なぜすべて `context` を通して操作するの？

パソコンのブラウザと違い、Stack-chan のマイコンにはカメラ・マイク・スピーカー・首のモーター・画面が **物理的に 1 つずつ** しかありません。しかも本体もそれらを使っています。

もし MOD がハードウェアを直接いじってしまうと、本体と取り合いになって画面が崩れたり、動かなくなったりします。そこで Stack-chan では、**すべての操作を `context` という窓口から呼ぶ** 仕組みになっています。

![context を通してハードウェアを操作する仕組み](../images/mod-context-gateway.png)

- 画面・表情・首・音声・カメラ・通信は、すべて `context.○○` から呼び出します。
- 本体の内部モジュール（`http-server-service` や `stackchan/voice` など）を直接 `import` すると、ビルド時のチェックがエラーで止めてくれます（型だけ参照する `import type` は使えます）。
- 機種によってカメラやマイクが無いこともあります。無いかもしれない機能は TypeScript の型で `?`（optional）が付いているので、`if (!context.camera) return` のように存在確認してから使います。

#### `context` で使える機能一覧

| 名前空間 | できること | 機種によっては無い機能（`?`） |
| --- | --- | --- |
| `context.ui` | 吹き出し、メニュー（`ui.drawer`）、全画面表示、Mini-App 登録 | `pauseFaceMotion`, `showBalloonLines` |
| `context.face` | 表情、目・口の開閉、顔の色 | なし |
| `context.motion` | 首を動かす、視線を向ける、サーボのトルクを借りる（`acquireTorque`） | なし |
| `context.scene` | 首・表情・エフェクトをタイミング合わせでまとめて再生する | なし |
| `context.audio` | しゃべる（`say`）、歌う、ビープ音、録音・再生、ネットラジオ | `microphone`, `media`, `webRadio`, `volume` |
| `context.input` | 物理ボタン、画面タッチ、頭タッチ、傾きセンサー（IMU） | `button`, `touch`, `touchPanel`, `imu` |
| `context.lighting` | LED を光らせる・点滅させる | `led`（搭載数は機種依存） |
| `context.camera?` | カメラで写真を撮る | 名前空間ごと `undefined` になる機種あり |
| `context.conversation` | 音声会話（話しかけて返事をもらう機能） | `remoteSession`, `openRealtimePerformance` |
| `context.connectivity` | HTTP サーバー、Wi-Fi 接続待ち、近くの端末との BLE 通信 | `network`, `localPeer` |
| `context.i18n` | 本体の言語設定に合わせたテキスト取得 | なし |
| `context.log` | デバッグ用ログ出力（`info`, `warn`, `error`, `debug`） | なし |
| `context.lifecycle` | 終了したかの確認（`closed`）、終了時に実行したい後処理（`onClose`） | なし |

### 3. 「所有権（借りる・返す）」って何？管理しないと何が困るの？

組み込み開発で一番つまずきやすいのが、**「使ったハードウェアやメモリを返し忘れる問題」** です。

マイコンはメモリがとても小さく、ハードウェアも 1 つしかありません。もし「借りたまま返し忘れる」と、次のような困ったことが起きます。

- **カメラを返し忘れる** -> 撮影が終わったあともカメラが動いたままになり、メモリ不足で落ちたり、タッチパネルが反応しないまま戻らなくなったりする（機種によってはカメラとタッチが同じ資源を共有しているため）。
- **首のモーター（トルク）を返し忘れる** -> 首が固まったままになり、他の動きや自然なキョロキョロが止まる。
- **HTTP のポートや BLE を返し忘れる** -> 次に開こうとしても「使用中」で失敗する。
- **ボタンの待ち受け（`subscribe`）を消し忘れる** -> 画面を閉じたはずなのに、ボタンを押すたびに裏で古い処理が動き続ける。

#### Stack-chan MOD でのルールは 2 つだけ

![自動解放と using による即時解放](../images/mod-ownership-using.png)

こうした事故を防ぐため、Stack-chan の MOD では「借りたら誰が返すか（所有権）」を次の 2 つのルールで管理します。

1. **基本は自動で返してくれる**
   `context` 経由で登録したメニュー・吹き出し・ボタン待ち受け・HTTP サーバー・会話・カメラなどは、その MOD や Mini-App が終わるとき（あるいは起動途中でエラーになったとき）に、本体が逆順で自動的に片付けてくれます。
   独自のタイマーなど `context` の外で作ったものを止めたいときだけ、`context.lifecycle.onClose(() => ...)` に片付け処理を渡します。
2. **「使い終わったらすぐ返したいもの」だけ `using` / `await using` を書く**
   カメラで 1 枚撮る、首を 1 回動かす、MP3 を 1 曲再生する、といった単発の処理では、MOD の終了まで待たずにすぐ返したいはずです。そういうときは変数の前に `using` または `await using` を付けます。

```ts
const acquired = await context.motion.acquireTorque()
if (!acquired.ok) return
await using motion = acquired.value // このブロック { } を抜けた瞬間に自動で返却される
await motion.setPose({ position: { x: 0, y: 0, z: 0 }, rotation: { r: 0, p: -0.1, y: 0.3 } }, 0.5)
```

`using` / `await using` を付けておけば、途中で `return` してもエラーが起きても、ブロックを抜けた瞬間に必ず片付け（返却）が実行されます。手動で返却したものは自動片付けリストからも外れるため、二重に返してしまう心配もありません。

| 書き方 | 対象 | ブロックを抜けるとどうなるか |
| --- | --- | --- |
| `using h = ...` | `CameraFrame`（撮影した画像データ）、`HttpListener`、`LocalPeerSession`、吹き出し・メニューの戻り値 | 同期的にすぐ解放される |
| `await using h = ...` | `MotionTorqueLease`（首のトルク）、`CameraSession`、`ModConversation`、`MediaSession`、`WebRadioSession` | 停止完了まで待ってから解放される |

### 4. なぜ `try / catch` ではなく `if (!res.ok)` で書くの？（Fail と Defect の違い）

![Fail（Result）と Defect（例外）の違い](../images/mod-fail-vs-defect.png)

エラーには大きく 2 種類あります。関数型プログラミングや ROP（Railway Oriented Programming）の考え方では、これらを **Fail** と **Defect** に分けて扱います。

| 種類 | 意味 | Stack-chan MOD での具体例 | 扱い方 |
| --- | --- | --- | --- |
| **Fail**（想定内の失敗） | コードは正しくても、実行時の状況次第で普通に起きうる失敗 | カメラやマイクが使用中、Wi-Fi がオフライン、ポート競合、非対応機種 | **`Result` で返す**。`if (!res.ok)` で分岐して画面案内や再試行をする |
| **Defect**（バグ・想定外の異常） | コードの誤りや、本来ありえない前提が崩れた状態 | `undefined` の参照、型を無視した不正な値の受け渡し、終了時クリーンアップの失敗 | **例外（`throw`）になる**。握りつぶさず原因を直す |

マイコンでは Fail が日常的に起きます。もし Fail まで例外（`throw`）にしてしまうと、`try / catch` を書き忘れただけでマイコン全体が止まってしまいます。そこで Stack-chan の MOD では、**Fail は例外を投げず、成功か失敗かを示す箱（`Result`）で返す** ようにしています。

- 成功したとき: `{ ok: true, value: 結果 }`
- 失敗したとき（Fail）: `{ ok: false, error: { code: '失敗の種類', message: '説明' } }`

```ts
const opened = await context.connectivity.localPeer?.open({ transport: 'ble', service: 'my-service' })
if (!opened) return // BLE 非搭載機種
if (!opened.ok) {
	context.ui.showBalloon(`BLE failed: ${opened.error.code}`)
	return
}
using session = opened.value // ここでは必ず成功していることが保証される
```

`if (!opened.ok)` を書き忘れていきなり `opened.value` を読もうとすると、TypeScript がビルド時にエラーで教えてくれます。逆に、単純な状態変更（吹き出し表示、表情変更、LED 点灯）には Fail がないため `Result` を返さずそのまま呼べます。

よく見るエラーコード（`error.code`）は次のとおりです（全一覧は [mod-operation-error.d.ts](../../typings/mod-operation-error.d.ts)）。

- `camera-busy` / `audio-busy` / `busy` — 他の機能がカメラ・音声・首を使っている最中
- `camera-failed` / `audio-failed` / `motion-failed` / `connectivity-failed` / `conversation-failed` — 機器操作や通信の失敗
- `http-invalid-options` / `http-listen-failed` — HTTP サーバーの設定ミスやポート使用中
- `unsupported` — この機種・ビルドでは未対応
- `context-closed` — MOD や画面が閉じたあとに操作した

### 5. 常駐 MOD と Mini-App の使い分け

Stack-chan の拡張機能には 2 つの置き場所があります。

![常駐 MOD と Mini-App のライフサイクル](../images/mod-vs-miniapp.png)

- **常駐 MOD（`setup(context)`）**: 電源を入れている間ずっと動かしたい機能（ボタンを押したら喋る、メニューを追加する、HTTP サーバーを立てるなど）。
- **Mini-App（`context.ui.miniApps.register`）**: ランチャーから開いて使い、終わったら閉じる専用画面（カウンター、タイマー、リモコン画面など）。

Mini-App を作るときに 1 つだけ大事なルールがあります。**Mini-App の中では、必ず `create({ context })` に渡される引数 `context` を使ってください。** 外側の `setup(context)` を使ってしまうと、Mini-App を閉じてもボタン反応や音が止まらなくなります（うっかり書いてもビルド時のチェックがエラーで教えてくれます）。

---

## 第 2 部 やりたいことから逆引きレシピ

### やりたいこと早見表

| やりたいこと | 使う場所 | ひとことメモ |
| --- | --- | --- |
| 吹き出し・メニューを出す | `context.ui.showBalloon` / `ui.drawer.addDrawerButton` | 終了時に自動で消える |
| 表情・首・LED を 1 回動かす | `context.face` / `motion.acquireTorque` / `lighting` | 首のトルクは `await using` で即返却 |
| 首・表情・エフェクトを合わせて再生 | `context.scene.create` -> `play()` | まとめてタイミング同期できる |
| ボタンや頭タッチに反応する | `button.subscribe` / `touchPanel.subscribe` | 終了時に自動で解除される |
| しゃべる・音を鳴らす・録音再生する | `context.audio.say` / `tone` / `record` / `playAudio` | すべて `if (!res.ok)` で結果確認 |
| AI と音声会話する | `context.conversation.{Cascaded,Live}Conversation` | 設定検証（`create`）と開始（`start`）の 2 段階 |
| ランチャーから開く専用画面を作る | `context.ui.miniApps.register` | `create({ context })` の `context` を使う |
| スマホ等から叩ける HTTP API を立てる | `context.connectivity.HttpServer.create` -> `start` | 同じ LAN 内からアクセス可能（認証なし） |
| 近くの端末と BLE でやり取りする | `context.connectivity.localPeer?.open` | `using session` で使い終わったら返却 |
| ネットの MP3 やラジオを流す | `context.audio.media?.open` / `webRadio?.open` | 再生が終わるまで `await session.done` |
| カメラで 1 枚写真を撮る | `context.camera?.open` -> `capture` | `session` も `frame` も `using` で即返却 |
| Wi-Fi 接続を待つ・ログを出す | `context.connectivity.network?.ready` / `context.log` | ログ末尾の `\n` は不要 |

---

### レシピ 1 吹き出しとメニューボタンを出す

画面のメニュー（Drawer）にボタンを 1 つ足して、押されたら吹き出しを出す最小の例です。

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

### レシピ 2 表情・首・LED を単発で動かす

表情と LED を変えて、首を 1 回だけ動かします。首を動かす前に `acquireTorque()` でモーターの制御権を借り、`await using` で動き終わったらすぐ返します。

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

### レシピ 3 首・表情・エフェクトを合わせて再生する（Scene）

「0 秒目に笑顔＋ハート、0.6 秒後に通常の顔に戻す」のように、時間軸で演出をまとめたいときは `context.scene` を使います。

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

### レシピ 4 ボタンや頭タッチに反応する

物理ボタン（`a`, `b`, `c`, `power`）も頭タッチ（`touchPanel`）も `subscribe` で受け取ります。

```ts
context.input.button?.a?.subscribe((event) => {
	if (event.pressed) context.ui.showBalloon('A pressed')
})
```

### レシピ 5 録音して再生する・しゃべる・ビープ音を鳴らす

2 秒間マイクで録音して、そのままスピーカーから再生する例です。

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

途中で画面や MOD が閉じられても、閉じたあとの `playAudio()` は安全に中断され、`showBalloon()` も何もしないためクラッシュしません。
その他の音声操作は次の 1 行で呼べます。

- しゃべる: `await context.audio.say('こんにちは')`
- 歌う: `await context.audio.sing(koe)`
- ビープ音: `await context.audio.tone(880, 200)`

### レシピ 6 音声会話（Cascaded / Live）を組み込む

設定を `create(...)` で検証してから、`start()` で会話を始めます。

<p align="center">
  <img src="../images/talk.svg" alt="人が話しかけると、ｽﾀｯｸﾁｬﾝが声で返事をする">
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

1 回の関数内で会話してすぐ終わらせたい場合は `await using session = opened.value` も使えます。`LiveConversation` も同じ流れで開始します。

### レシピ 7 ランチャーから開ける Mini-App を作る

画面パーツ（`Container` や `Label`）は Moddable の UI ライブラリ `piu/MC` で作ります。`createCounterApp` のようにトップレベル関数で書き、引数 `{ context }` を使うのがコツです。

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

### レシピ 8 ローカル HTTP サーバーを立てる

同じ Wi-Fi 内の PC やスマホから `http://<IP>:8080/status` を開くと JSON を返す例です。メニューから起動・停止でき、停止（`close()`）すれば同じポートで再開できます。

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

暗号化されていない HTTP は同じ LAN 内の誰でもアクセスできるため、秘密情報や危険な操作は公開しないでください。

### レシピ 9 近くの端末と BLE でやり取りする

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

### レシピ 10 ネット上の MP3 やラジオを再生する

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

### レシピ 11 カメラで 1 枚写真を撮ってすぐ返す

カメラはメモリ消費が大きく、撮影中はタッチパネルを一時停止する機種もあります。カメラ本体（`session`）も撮影した画像バッファ（`frame`）も `using` で確実に返します。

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

### レシピ 12 Wi-Fi 接続完了を待つ・ログ・多言語テキスト

起動直後はまだ Wi-Fi がつながっていないことがあります。ネット通信をする前に `network.ready` を待ちます。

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

本体の言語設定に合わせたテキストを使いたいときは `context.i18n` を使います。

---

## 第 3 部 つまずきやすいポイントと対処

### ビルド・書き込み時にツールが教えてくれるミス

うっかりやりがちなミスは、実機に書き込む前に TypeScript やビルド CLI が止めてくれます。

| 出るエラー | なぜ起きたか | 直し方 |
| --- | --- | --- |
| `Property 'value' does not exist`（`tsc`） | `if (!res.ok)` を確認せずに `res.value` を読んだ | 先に `if (!res.ok) return` で失敗を処理する |
| `use context for HTTP and voice`（ビルド CLI） | 内部モジュールを直接 `import` した | 実行は `context.*` を使い、型だけ `import type` にする |
| `mini-app create() must use its own ({ context })`（ビルド CLI） | Mini-App の中から外側の `setup(context)` を使ってしまった | `create({ context })` の引数 `context` を使う |
| `check the Result and manage the returned handle` / `release CameraFrame`（ビルド CLI） | `camera.open` や `acquireTorque` の結果を受け取らず捨てた、または撮った `frame` を返していない | 戻り値を受け取って `ok` を確認し、`using` / `await using`（または `close()`）で返す |
| `Incompatible MOD host API`（書き込み時） | 本体ファームと MOD の API 世代が違う | 本体と MOD を同じ API 9 でビルドし直す |

### 動かしてみて気づきやすいポイント

| 起きやすいこと | 原因 | 防ぎ方 |
| --- | --- | --- |
| ボタン連打で録音・撮影・演出が失敗する | 前の処理が終わる前に次を動かした | 実行中フラグや `await` で連打を防ぎ、`busy` 系のエラー時は案内を出す |
| カメラや首が他の機能から使えなくなる | 単発操作なのに `using` を付けず借りっぱなしにした | 1 回だけの撮影・首動かし・再生には `using` / `await using` を付ける |
| 画面を閉じたあとに余計なログや `fetch` が走る | 長い `await` のあとに終了確認せず外部処理を実行した | `fetch` やログ出力の前だけ `if (context.lifecycle.closed) return` を入れる |
