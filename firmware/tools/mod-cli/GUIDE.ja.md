# ｽﾀｯｸﾁｬﾝ MOD実装ガイド

対象：Moddable版のM5StackChan CoreS3、ホストAPI 9の変更候補。今使っているファームがそのまま対応するという意味ではありません。ESP-IDF版のMODには別の形式があります。

## 1. 最初のMODを書く

下の `mod.ts` を入れると、ｽﾀｯｸﾁｬﾝが起動したときに「Hello, Stack-chan!」と吹き出しを出します。使うのは画面だけです。このMODからマイク、Wi-Fi、サーボは操作しません。

```ts
import { defineMod } from 'mod-kit'

export default defineMod({
  setup(context) {
    context.ui.showBalloon('Hello, Stack-chan!')
    context.log.info('[mod-guide] hello shown')
  },
})
```

まず `context.ui.showBalloon(...)` の文字を変えてみましょう。`context` はホストから渡される、ｽﾀｯｸﾁｬﾝの機能の入口です。吹き出しは `context.ui`、音は `context.audio`、会話は `context.conversation`、通信は `context.connectivity` にあります。`context.log` の `info`、`warn`、`error`、`debug` でデバッガーにログを出せます。各メソッドは末尾に改行を付けます。

### MODとミニアプリの違い

```text
ｽﾀｯｸﾁｬﾝを起動
  → ホストがインストール済みのMODを読み、setupを実行
      → 顔の動きやメニューを登録できる
      → ミニアプリA、Bなどを複数登録できる
  → 人がランチャーでAを開く → 閉じて顔へ戻る → Bを開く
  → 別のMODをインストールする → ホストを再起動する
```

MODは起動後の振る舞いをまとめたものです。ミニアプリはそのMODから開いて閉じられる画面です。現行のModdableホストには、**MOD全体を再起動なしで閉じて読み直す、標準のユーザー操作はありません**。一方、同じMOD内のミニアプリはその場で閉じて、また開けます。

## 2. npmでMODだけをビルドする

`npm run build` は型を確認し、`.xsa` を作ります。ホストのビルド、ESP-IDF、USB書き込みは行いません。実機でこのMODを動かすには、事前にホストAPI 9の対応ファームが必要です。ホストとMODは同じAPIバージョンにそろえてください。

同梱のビルドツールはLinux x64（WSLを含む）用です。Node.js 22以上、npm、GNU Make、glibcとGLib 2が必要です。ModdableのMODコンパイラーはnpmパッケージに入っているので、SDKを別にセットアップする必要はありません。Windowsネイティブ、macOS、Linux ARMの同梱版は未検証です。

### 添付のサンプルで始める

ZIPを展開し、端末で展開先に移動します。WSLなら、まずLinuxのホームの下に置くとパスの問題を避けやすくなります。

```sh
cd stackchan-mod-workshop
npm ci
npm run build -- examples/00-hello/manifest.json
```

`examples/00-hello/dist/00-hello.xsa` ができます。以降は `examples/00-hello/mod.ts` を編集し、最後の1行だけ繰り返します。依存パッケージを入れた後は、ビルドにクラウドサービスは不要です。

### 自分のプロジェクトを作る

```sh
mkdir my-first-mod
cd my-first-mod
npm init -y
npm install --save-dev /path/to/stackchan-mod-tools-0.1.0.tgz
npm pkg set 'scripts.build=stackchan-mod build'
```

`/path/to/...` は添付ZIPに入っている `.tgz` へのパスです。第1章のコードを `mod.ts` に保存します。同じ場所に次の `manifest.json` を作ります。

```json
{
  "modules": { "mod": "./mod" }
}
```

`npm run build` で `dist/my-first-mod.xsa` ができます。公開型とホストAPIの印はツールがアーカイブに入れます。npmレジストリには未公開なので、パッケージ名だけでなく同梱ファイルを指定します。

### 実機で確認する

互換ホストに既存のMOD管理画面がある場合は、`.xsa` を対応するmicroSDのルートにある `mods` フォルダに保存します。CoreS3向けの対応ホストでは、起動後に電源ボタンのショートカットでMOD管理画面を開き、該当するファイルを選んで「インストール」を確定します。再起動後に吹き出しが出れば、このMODが動いています。互換性エラーが出たら、チェックを外すのではなく、アーカイブとホストを同じ世代にそろえます。

## 3. MODの構造と失敗の受け取り方

対応Hostで着信を扱うMODは [`context.connectivity.audioCall` のガイド](../../docs/mod/audio-call_ja.md) を参照してください。古いAPI 9 Hostではプロパティの有無で対応を判定できます。

最初の例では、ホストが呼ぶ関数を `defineMod` でまとめています。`setup` に「起動した後に何をするか」を書きます。`defineMod` 自体が画面を出すわけではありません。実際に吹き出しが出るのはホストから `setup` が呼ばれたときです。

吹き出しとドロワーボタンを登録する操作は `Disposable` を返します。ポートを開く、マイクを借りる、Sceneを最後まで再生するといった、**起こりうる失敗を持つ操作**は `Result` で返すのが公開APIの方針です。`ok` を見ると、成功側の `value` と失敗側の `error` に型が分かれます。確認しないまま `value` を取るコードはビルドで止まります。

```ts
const prepared = context.connectivity.HttpServer.create({
  port: PORT,
  routes: [{ method: 'GET', path: '/status', handle: c => c.json({ status: 'ready' }) }],
})
if (!prepared.ok) {
  context.ui.showBalloon(prepared.error.message)
  return
}
const opened = prepared.value.start()
if (!opened.ok) {
  context.ui.showBalloon(opened.error.message)
  return
}
server = opened.value
```

HTTPも会話も、`create(options)` は設定を受け取るだけです。HTTPはポートを開かず、会話はマイク・スピーカーを借りたり、外部サービスに接続したりしません。準備した値の `start()` が成功すると、動作中のハンドルが返ります。HTTPのポート競合や会話の音声機器の競合はこの段階で `Err` になります。ハンドルの `close()` は、その待ち受けまたは会話だけを終了します。コンテキストの終了時には、ホストが動作中のものを終了します。

呼び出しの入口を一つにするため、HTTPとvoiceの内部モジュールの実行用importは同梱のビルドツールが拒否します。`import type` で型だけを参照することはできます。これは開発時のチェックであり、セキュリティのために端末のコードを隔離する仕組みとは別です。

### 片付けを書く場所

`setup(context)` の `context` は、そのMOD専用です。吹き出し、ドロワーボタン、ミニアプリの登録、入力の購読、通信や音声のセッション、カメラ、Sceneなどは、この `context` の終了時にホストが解放します。`setup` が途中で失敗した場合も、登録した順序の逆順で片付けます。

終了前に自分で解放することもできます。吹き出しとドロワーボタンは、返されたハンドルの `[Symbol.dispose]()` を呼びます。吹き出しのハンドルは、その吹き出しがまだ表示中の場合だけ閉じます。ドロワーボタンのコールバックには、選択肢の値がある場合に `value` が渡されます。

タイマーなどを自分で作ったら、`context.lifecycle.onClose(() => Timer.clear(timer))` のように終了時の処理を登録します。録音などの処理が `await` から戻ったら、`context.lifecycle.closed` を確認して、終了後に再生や描画を始めないようにします。キャンセルに対応する操作には `context.lifecycle.signal` を渡せます。電源断時に終了処理が実行されることは保証されません。

## 4. やりたいことからコードを選ぶ

以下は同梱サンプルのコードの抜粋です。前後を含む実行可能なコードは、各フォルダの `mod.ts` にあります。

### 頭をタップしてSceneを再生する

頭のタッチで演出を開始します。顔の描画とタッチを使います。首の姿勢を含むSceneではサーボも使います。再生の完了を待つので、前の動きが残ったまま次の演出に進みません。

```ts
const result = await scene.play()
if (stopped) return
if (!result.ok) {
  context.log.error(`[01-scene] play: ${result.error.code}`)
}
```

出典：`examples/01-scene/mod.ts`

### 自分の声を録音して再生する

Aを押すと、2秒だけ録音し、その音を本体から出します。Aボタン、マイク、スピーカーを使います。もう一度Aを押すと録音結果は捨てられます。録音した音はサーバーへ送りません。

`button.subscribe(onButton)` は購読を解除する関数を返します。MODを閉じると、ホストが購読を解除します。先に解除したいときは、返された関数を呼びます。

```ts
button.subscribe(onButton)
```

```ts
const captured = await context.audio.record(RECORDING_MS)
if (context.lifecycle.closed) return
if (!captured.ok) {
  context.ui.showBalloon(`Record failed: ${captured.error.code}`)
  return
}
if (context.lifecycle.closed || cancelRecording) return

state = 'playing'
context.ui.showBalloon('Playing recording.')
const played = await context.audio.playAudio(captured.value)
```

出典：`examples/02-ptt/mod.ts`

### Aを押して話し、離すと返事を出す

Aボタン、マイク、スピーカー、吹き出しを使います。このサンプルは録音バイト数を模擬の聞き取り結果にして、固定の返事とテスト音を出します。本番の文字起こし・エージェント・音声合成は同じ入出力で差し替えます。

```ts
const turn = context.conversation.PushToTalk.create()
if (!turn.ok) {
  context.ui.showBalloon(turn.error.message)
  return
}
const ptt = turn.value
const prepared = context.conversation.CascadedConversation.create({
  provider: {
    stt: makeLocalStt(context.audio.pcm),
    agent: localAgent,
    tts: makeLocalToneTts(context.audio.pcm),
    turnDetector: ptt.detector,
    voice: 'local-tone-fixture',
  },
  microphoneMuted: false,
  onEvent(event) {
    if (context.lifecycle.closed) return
    if (event.type === 'input.transcript') context.ui.showBalloon(`Local STT fixture: ${event.value.text}`)
    else if (event.type === 'output.text') context.ui.showBalloon(event.delta)
    else if (event.type === 'turn.ended') context.ui.showBalloon(`Local turn ${event.status}; press/release A to retry.`)
    else if (event.type === 'error') context.ui.showBalloon(`Conversation fixture: ${event.code}`)
  },
})
if (!prepared.ok) {
  context.ui.showBalloon(prepared.error.message)
  return
}
const opened = await prepared.value.start()
if (!opened.ok) {
  context.ui.showBalloon(opened.error.message)
  return
}
button.subscribe((event) => {
  if (context.lifecycle.closed || event.kind !== 'button') return
  if (event.pressed) ptt.press()
  else ptt.release()
})
```

出典：`examples/03-conversation/mod.ts`

### ランチャーからカウンターを開く

画面とタッチを使います。カウンターを押すと数字が増えます。閉じてもう一度開くと、最初の状態から始まります。別のミニアプリを同じMODから登録することもできます。

```ts
context.ui.miniApps.register(counterApp)
```

MODが終了すると、ホストがカウンターの登録を解除します。ミニアプリの `create(app)` に渡される `app.context` は、画面を開くたびに作られる専用のコンテキストです。画面で使う購読やセッションはこのコンテキストから開きます。画面を閉じるとそれらが解放され、MOD本体の購読やセッションは引き続き使えます。カウンターでは `app.context.lifecycle.onClose` に画面の状態を更新する処理を登録しています。

出典：`examples/04-miniapp/mod.ts`

### ブラウザからｽﾀｯｸﾁｬﾝの状態を読む

Wi-FiとTCPポートを使います。メニューで「Start local HTTP」を選びます。たとえば端末のIPが `192.168.1.20` なら、同じネットワークのブラウザで `http://192.168.1.20:8080/status` を開きます。認証は付かないため、サンプルは固定の状態だけを返します。停止後に、同じポートで開き直せます。

```ts
// This is a deliberately read-only fixture; the listener is not private.
const prepared = context.connectivity.HttpServer.create({
  port: PORT,
  maxRequestBodyBytes: 0,
  routes: [{ method: 'GET', path: '/status', handle: c => c.json({ device: 'Stack-chan', status: 'ready', readOnly: true }) }],
})
if (!prepared.ok) {
  context.ui.showBalloon('HTTP: ' + prepared.error.code)
  return
}

const configuration = prepared.value

function stop() {
  if (!server) return
  const closed = server.close()
  if (!closed.ok) context.log.error(closed.error.message)
  else server = undefined
}

function start() {
  if (server) return
  const opened = configuration.start()
  if (!opened.ok) {
    context.ui.showBalloon(`HTTP: ${opened.error.code}`)
    context.log.error(`[api-study] 05-web-server start failed: ${opened.error.code}`)
    return
  }
  server = opened.value
  context.log.info(`[api-study] 05-web-server listening on port ${opened.value.port}`)
}
```

出典：`examples/05-web-server/mod.ts`

### 近くの対向機にBLEで返事をする

BLEを使います。対応する対向機がPINGを送ると、このｽﾀｯｸﾁｬﾝがPONGを返します。Wi-Fiは不要です。接続できる対向機がないと、往復の確認はできません。

```ts
const result = await localPeer.open({ transport: 'ble', service: SERVICE, displayName: 'api-study-06' })
if (!result.ok) throw new Error(result.error.message)
const opened = result.value
if (selectedGeneration !== generation) {
  opened.close()
  return
}
session = opened
```

出典：`examples/06-ble/mod.ts`

### MP3を再生して一時停止する

Wi-Fiとスピーカーを使い、指定したURLのMP3を鳴らします。URLは初期状態では未設定です。一時停止・再開・停止の操作は、自分が開いた再生にだけ送ります。

```ts
const playback = context.audio.createCancelScope()
opening = playback
try {
  const result = await media.open({ mode: 'finite', url: mediaUrl }, {
    signal: playback.signal,
    onStateChanged: (state) => { if (!context.lifecycle.closed) context.log.info(`[07-media] state=${state}`) },
  })
  if (!result.ok) {
    if (!playback.signal.aborted) throw new Error(result.error.message)
    return
  }
  const opened = result.value
  if (context.lifecycle.closed || playback.signal.aborted) {
    await opened.close()
    return
  }
  session = opened
  const clear = () => {
    if (session === opened) session = undefined
    playback.dispose()
  }
  void opened.done.then(clear, clear)
} finally {
  opening = undefined
  if (!session) playback.dispose()
}
```

`audio.webRadio.open(options)`でもライブ再生を開始できます。成功時は`result.value`から再生状態を確認し、音量を調整できます。再生を終了するにはセッションの`close()`を呼びます。

出典：`examples/07-media/mod.ts`

### 写真を1枚だけ撮ってサイズを確認する

カメラと画面を使います。撮影した画像は外部へ送らず、画像のサイズを表示したら解放します。最初は対応機で明るい被写体を置いて確認してください。

```ts
const opened = await context.camera?.open(CAPTURE)
if (!opened) return
if (!opened.ok) throw new Error(opened.error.message)
await using session = opened.value
const captured = await session.capture(CAPTURE)
if (!captured.ok) throw new Error(captured.error.message)
const frame = captured.value
try {
  if (frame) context.ui.showBalloon(`Captured ${frame.width}x${frame.height}`)
} finally {
  frame?.close?.()
}
```

カメラ非対応の機種では `context.camera` は `undefined` です。`await using` を使うと、そのスコープを抜けるときに撮影セッションが閉じ、タッチパネルが再開します。例外でスコープを抜けた場合も同じです。画像は使い終わった時点で `frame.close?.()` で解放します。

HTTPリスナーとローカルピアセッションには `using`、会話・メディア再生・Webラジオのセッションには `await using` を使えます。

出典：`examples/08-camera/mod.ts`

## 5. テスト時の観点

PCで型と失敗分岐を確認してから、実機で物理的な結果を確認します。再生ログが出たことと、スピーカーで聴けたことは別です。目視や聴取は別に記録します。

| 対象 | 正常時 | 失敗・連続操作時 |
| --- | --- | --- |
| Scene | 頭をタップして表情・演出が変わる。首を使う場合は指定時間内に動く | 連打で再生やトルクが重ならない。次のSceneの前に前のリソースが解放される |
| 録音・会話 | 入力が録れ、音がスピーカーから出る | 再生中の操作で別の音を止めない。終了後にマイクをもう一度使える |
| ミニアプリ | 開く、操作する、顔へ戻る、別の画面を開く | 閉じた画面に遅い応答が描画されない。開き直すと画面の状態が初期化される |
| HTTP | LAN上の別端末から固定の状態表示を読める | 停止すると到達できない。同じポートで開き直せる。開始失敗はResultで返る |
| BLE | 対向機で送信元とメッセージを確認できる | 対向が消えても終了でき、再接続しても同じ結果が二重に届かない |
| メディア | 再生、一時停止、再開、停止が聞いて分かる | 停止した後に古い音が出ない。音切れと再生位置のずれを記録する |
| カメラ | 実機で被写体が写る | 連打・画面を閉じた後に画像が残らない。連続撮影でメモリが減り続けない |

同じ操作を10回試すなら、タップから反応までと、終了後に次の操作ができるまでを分けて記録します。音の途切れは時間と回数、メモリは開始前と終了後を記録します。機種、ホストAPI、MODの版も書くと比較できます。

### ベストプラクティス集

- 開くたびに初期化する値は、その画面のインスタンスに置きます。MOD全体に置くと、開き直しても古いカウンターやリクエストが残ります。
- Sceneの完了を知るために定期的に状態を見ません。`await scene.play()` で自然に再生し終わり、使ったリソースを返すまで待てます。開始したことだけ知りたいときは `start()` です。
- 録音や撮影のデータをログや配列にためません。必要な時だけ使い、再生や表示が終わったら参照を捨てます。
- 実機の出音・無線・サーボを模擬入力で確認した場合は「実機未確認」です。

## 6. 困ったら

- `npm ci` が止まる：同梱の `.tgz` が展開されていることと、Node.js/npmの版を確認します。Linuxに `make` とGLib 2がなければOS側で用意します。
- HTTPと会話は `create(options)` で準備し、返った値の `start()` で開始します。
- `Property 'value' does not exist...`：`Result` の失敗側には `value` がありません。先に `if (!opened.ok) return` などで失敗を扱います。
- XSAが起動しない：使用中のホストの世代を確認します。ModdableのXSAとESP-IDFのMODは別です。
- ミニアプリを閉じたのに音が続く：メディアを開くときに `create(app)` が受け取った `app.context.audio` を使っているか確認します。

章立ては [VS Code Extension API](https://code.visualstudio.com/api) の「最初のサンプル → 基本の仕組み → 機能別の例 → テスト」を参考にしています。XSAの仕組みは [ModdableのMOD公式ガイド](https://github.com/Moddable-OpenSource/moddable/blob/public/documentation/xs/mods.md) を参照できます。
